#include <QtTest>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QDir>
#include <QImage>
#include <QNetworkProxyFactory>
#include <QPixmap>
#include <QRegularExpression>
#include <QThreadPool>

#include "MockHttpServer.h"
#include "app/AppController.h"
#include "core/database/DatabaseManager.h"
#include "core/database/UserRepository.h"
#include "core/platform/WindowInfoProvider.h"
#include "core/platform/ThemedIconProvider.h"
#include "features/auth/AuthManager.h"

class TestAppControllerAndPlatform : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QNetworkProxyFactory::setUseSystemConfiguration(false);
    }

    void init()
    {
        m_tempDir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_tempDir->isValid());
        qputenv("DESKMON_DB_PATH", m_tempDir->filePath("controller_platform_test.db").toUtf8());
    }

    void cleanup()
    {
        QThreadPool::globalInstance()->waitForDone(3000);
        DatabaseManager::instance().close();
        m_server.reset();
        qunsetenv("DESKMON_API_BASE_URL");
        qunsetenv("DESKMON_UPDATE_URL");
        qunsetenv("DESKMON_DB_PATH");
        m_tempDir.reset();
    }

    void testMacNormalizationAndCrossOsGatewayParsers()
    {
        // Normalization: valid formats (colon, hyphen, uppercase, single-digit hex padding)
        QCOMPARE(AuthManager::normalizeMacAddress("AA:BB:CC:DD:EE:FF"), QStringLiteral("aa-bb-cc-dd-ee-ff"));
        QCOMPARE(AuthManager::normalizeMacAddress("  0:1a:2B:3:4c:5  "), QStringLiteral("00-1a-2b-03-4c-05"));
        QCOMPARE(AuthManager::normalizeMacAddress("12-34-56-78-9a-bc"), QStringLiteral("12-34-56-78-9a-bc"));

        // Normalization: invalid / broadcast / zero MACs must be rejected
        QVERIFY(AuthManager::normalizeMacAddress("").isEmpty());
        QVERIFY(AuthManager::normalizeMacAddress("00:00:00:00:00:00").isEmpty());
        QVERIFY(AuthManager::normalizeMacAddress("FF-FF-FF-FF-FF-FF").isEmpty());
        QVERIFY(AuthManager::normalizeMacAddress("aa:bb:cc:dd:ee").isEmpty());
        QVERIFY(AuthManager::normalizeMacAddress("aa:bb:cc:dd:ee:ff:11").isEmpty());
        QVERIFY(AuthManager::normalizeMacAddress("zz:bb:cc:dd:ee:ff").isEmpty());
        QVERIFY(AuthManager::normalizeMacAddress("100:bb:cc:dd:ee:ff").isEmpty());

        // macOS `route -n get default` + `arp -n` output
        const QString macRouteOut = QStringLiteral(
            "   route to: default\n"
            "destination: default\n"
            "       mask: default\n"
            "    gateway: 192.168.10.1\n"
            "  interface: en0\n");
        QCOMPARE(AuthManager::parseMacOsRouteGateways(macRouteOut), QStringList{QStringLiteral("192.168.10.1")});

        const QString macArpOut = QStringLiteral("? (192.168.10.1) at 0:1a:2b:3c:4:5 on en0 ifscope [ethernet]\n");
        QCOMPARE(AuthManager::parseArpMacFromOutput(macArpOut), QStringLiteral("00-1a-2b-3c-04-05"));
        QVERIFY(AuthManager::parseArpMacFromOutput(QStringLiteral("? (192.168.10.1) at (incomplete) on en0")).isEmpty());

        // macOS fallback `netstat -rn -f inet` (must skip non-IPv4 link# entries from utun/VPN and parse UHLWIir gateway MACs)
        const QString macNetstatOut = QStringLiteral(
            "Routing tables\n"
            "Internet:\n"
            "Destination        Gateway            Flags               Netif Expire\n"
            "default            link#16            UCSIg               utun3\n"
            "default            192.168.10.1       UGScg                 en0\n"
            "127                127.0.0.1          UCS                   lo0\n"
            "192.168.10.1       0:1a:2b:3c:4:5     UHLWIir               en0   1199\n"
            "192.168.10.50      aa:bb:cc:dd:ee:01  UHLWIi                en0    800\n");
        const QStringList macNetstatGws = AuthManager::parseMacOsNetstatGateways(macNetstatOut);
        QCOMPARE(macNetstatGws, QStringList{QStringLiteral("192.168.10.1")});
        QCOMPARE(AuthManager::parseMacOsNetstatArpMacs(macNetstatOut, macNetstatGws),
                 QStringList{QStringLiteral("00-1a-2b-3c-04-05")});

        // Signed gateway MAC helper payload (HMAC-SHA256 + timestamp verification)
        bool tokenValid = false;
        const QString signedOk = AuthManager::createSignedGatewayMacPayload(
            {QStringLiteral("AA:BB:CC:DD:EE:FF"), QStringLiteral("0:1:2:3:4:5")}, 1700000000);
        const QStringList parsedOk = AuthManager::verifySignedGatewayMacPayload(signedOk, 1700000060, 180, &tokenValid);
        QVERIFY(tokenValid);
        QCOMPARE(parsedOk, (QStringList{QStringLiteral("aa-bb-cc-dd-ee-ff"), QStringLiteral("00-01-02-03-04-05")}));

        const QString signedEmpty = AuthManager::createSignedGatewayMacPayload({}, 1700000000);
        const QStringList parsedEmpty = AuthManager::verifySignedGatewayMacPayload(signedEmpty, 1700000030, 180, &tokenValid);
        QVERIFY(tokenValid);
        QVERIFY(parsedEmpty.isEmpty());

        QString tampered = signedOk;
        tampered.replace(QStringLiteral("aa-bb-cc-dd-ee-ff"), QStringLiteral("11-22-33-44-55-66"));
        QVERIFY(AuthManager::verifySignedGatewayMacPayload(tampered, 1700000060, 180, &tokenValid).isEmpty());
        QVERIFY(!tokenValid);

        QVERIFY(AuthManager::verifySignedGatewayMacPayload(signedOk, 1700000250, 180, &tokenValid).isEmpty());
        QVERIFY(!tokenValid);

        QVERIFY(AuthManager::verifySignedGatewayMacPayload(signedOk, 1699999900, 180, &tokenValid).isEmpty());
        QVERIFY(!tokenValid);

        QVERIFY(AuthManager::verifySignedGatewayMacPayload(QStringLiteral("v1|bad"), 1700000000, 180, &tokenValid).isEmpty());
        QVERIFY(!tokenValid);

        // Linux `/proc/net/route` (little-endian hex) + `/proc/net/arp`
        const QString procRoute = QStringLiteral(
            "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n"
            "eth0\t00000000\t0101A8C0\t0003\t0\t0\t100\t00000000\t0\t0\t0\n"
            "eth0\t0001A8C0\t00000000\t0001\t0\t0\t100\t00FFFFFF\t0\t0\t0\n");
        const QStringList linuxGws = AuthManager::parseLinuxProcNetRouteGateways(procRoute);
        QCOMPARE(linuxGws, QStringList{QStringLiteral("192.168.1.1")});

        const QString procArp = QStringLiteral(
            "IP address       HW type     Flags       HW address            Mask     Device\n"
            "192.168.1.50     0x1         0x2         aa:bb:cc:dd:ee:01     *        eth0\n"
            "192.168.1.1      0x1         0x2         ec:08:6b:12:34:56     *        eth0\n"
            "192.168.1.1      0x1         0x0         00:00:00:00:00:00     *        wlan0\n");
        const QStringList arpMacs = AuthManager::parseLinuxProcNetArpMacs(procArp, linuxGws);
        QCOMPARE(arpMacs, QStringList{QStringLiteral("ec-08-6b-12-34-56")});

        // Linux fallback `ip route show default` + `ip neigh show <gw>`
        const QString ipRouteOut = QStringLiteral(
            "default via 10.0.0.1 dev wlan0 proto dhcp metric 600\n"
            "default via 10.0.0.254 dev eth0 proto dhcp metric 100\n");
        const QStringList viaGws = AuthManager::parseLinuxIpRouteGateways(ipRouteOut);
        QCOMPARE(viaGws, (QStringList{QStringLiteral("10.0.0.1"), QStringLiteral("10.0.0.254")}));

        const QString ipNeighOut = QStringLiteral("10.0.0.1 dev wlan0 lladdr a4:cf:12:98:76:54 REACHABLE\n");
        QCOMPARE(AuthManager::parseArpMacFromOutput(ipNeighOut), QStringLiteral("a4-cf-12-98-76-54"));

        // Live OS smoke check: every returned MAC (if host has a gateway) must match normalized pattern
        const QStringList liveMacs = AuthManager::collectGatewayMacs();
        qInfo() << "[TestPlatform] Live host gateway MACs:" << liveMacs;
        QRegularExpression normRe(QStringLiteral("^[0-9a-f]{2}(-[0-9a-f]{2}){5}$"));
        for (const QString &m : liveMacs) {
            QVERIFY2(normRe.match(m).hasMatch(), qPrintable(m));
        }
    }

    void testWindowInfoIsValidWebHost()
    {
        QVERIFY(WindowInfoProvider::isValidWebHost("localhost"));
        QVERIFY(WindowInfoProvider::isValidWebHost("127.0.0.1"));
        QVERIFY(WindowInfoProvider::isValidWebHost("192.168.1.254"));
        QVERIFY(WindowInfoProvider::isValidWebHost("github.com"));
        QVERIFY(WindowInfoProvider::isValidWebHost("  Deskmon.Pranala-DT.co.id "));
        QVERIFY(WindowInfoProvider::isValidWebHost("my-app2.qt.io"));

        // Reject empty, malformed labels, numeric/1-char TLDs
        QVERIFY(!WindowInfoProvider::isValidWebHost(""));
        QVERIFY(!WindowInfoProvider::isValidWebHost("   "));
        QVERIFY(!WindowInfoProvider::isValidWebHost("intranet"));
        QVERIFY(!WindowInfoProvider::isValidWebHost(".example.com"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("example.com."));
        QVERIFY(!WindowInfoProvider::isValidWebHost("-bad.com"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("bad-.com"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("bad_host.com"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("host..com"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("host.123"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("host.x"));

        // Reject source/document/media/archive filenames extracted from window titles
        QVERIFY(!WindowInfoProvider::isValidWebHost("Main.qml"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("AppController.cpp"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("AuthManager.h"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("README.md"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("package.json"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("invoice.pdf"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("avatar.png"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("Deskmon.exe"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("Deskmon.app"));
        QVERIFY(!WindowInfoProvider::isValidWebHost("release.tar.gz"));
    }

    void testThemedIconProviderSvgRenderingAndTinting()
    {
        // Locate repo root so fallback `resources/icons/%1` resolves regardless of working directory
        const QString prevCwd = QDir::currentPath();
        QDir probe(QCoreApplication::applicationDirPath());
        for (int i = 0; i < 4; ++i) {
            if (QFile::exists(probe.filePath("resources/icons/check.svg"))) {
                QDir::setCurrent(probe.absolutePath());
                break;
            }
            probe.cdUp();
        }

        ThemedIconProvider provider;
        QSize outSize;
        QPixmap plain = provider.requestPixmap(QStringLiteral("check.svg"), &outSize, QSize(24, 24));
        QVERIFY(!plain.isNull());
        QVERIFY(outSize.width() >= 48 && outSize.width() <= 256);
        QCOMPARE(plain.size(), outSize);

        // Tinted via ?color=#ff0000
        QSize tintedSize;
        QPixmap tinted = provider.requestPixmap(QStringLiteral("check.svg?color=#ff0000"), &tintedSize, QSize(64, 64));
        QVERIFY(!tinted.isNull());
        const QImage img = tinted.toImage();
        bool foundRedPixel = false;
        for (int y = 0; y < img.height() && !foundRedPixel; ++y) {
            for (int x = 0; x < img.width(); ++x) {
                const QColor c = img.pixelColor(x, y);
                if (c.alpha() > 200) {
                    QVERIFY(c.red() > 200 && c.green() < 30 && c.blue() < 30);
                    foundRedPixel = true;
                    break;
                }
            }
        }
        QVERIFY(foundRedPixel);

        // Non-existent SVG returns null pixmap cleanly
        QPixmap missing = provider.requestPixmap(QStringLiteral("does_not_exist.svg"), &outSize, QSize(32, 32));
        QVERIFY(missing.isNull());

        QDir::setCurrent(prevCwd);
    }

    void testAppControllerLocalHelpersSignalsAndFilters()
    {
        AppController controller;

        // formatDuration boundaries
        QCOMPARE(controller.formatDuration(0), QStringLiteral("0s"));
        QCOMPARE(controller.formatDuration(59), QStringLiteral("59s"));
        QCOMPARE(controller.formatDuration(60), QStringLiteral("1m 0s"));
        QCOMPARE(controller.formatDuration(125), QStringLiteral("2m 5s"));
        QCOMPARE(controller.formatDuration(3600), QStringLiteral("1h 0m 0s"));
        QCOMPARE(controller.formatDuration(3661), QStringLiteral("1h 1m 1s"));

        // Quit & notification signals
        QSignalSpy quitSpy(&controller, &AppController::applicationQuitRequested);
        controller.requestApplicationQuit();
        QCOMPARE(quitSpy.count(), 1);

        QSignalSpy notifySpy(&controller, QOverload<const QString &, const QString &>::of(&AppController::showNotification));
        controller.notify(QStringLiteral("success"), QStringLiteral("Saved!"));
        QCOMPARE(notifySpy.count(), 1);
        QCOMPARE(notifySpy.first().at(0).toString(), QStringLiteral("success"));
        QCOMPARE(notifySpy.first().at(1).toString(), QStringLiteral("Saved!"));

        // Idle threshold persistence & signal
        QSignalSpy idleSpy(&controller, &AppController::idleThresholdChanged);
        controller.setIdleThreshold(420);
        QCOMPARE(controller.getIdleThreshold(), 420);
        QVERIFY(idleSpy.count() >= 1);

        // Initial updater state
        QCOMPARE(controller.updateState(), QStringLiteral("idle"));
        QCOMPARE(controller.updateProgress(), 0);
        QVERIFY(!controller.isUpdateBusy());
        QVERIFY(!controller.isUpdateReadyToRestart());
        QVERIFY(!controller.launchArmedExitUpdateHelper());

        // Log filter & showLogs signals on empty DB
        QSignalSpy logContentSpy(&controller, &AppController::logContentChanged);
        controller.setLogFilter(QStringLiteral("2026-11-01"), QStringLiteral("2026-11-30"));
        controller.clearLogFilter();
        controller.showLogs();
        QVERIFY(logContentSpy.count() >= 1);
    }

    void testAppControllerLoginSyncProductivityAnd401Orchestration()
    {
        m_server = std::make_unique<MockHttpServer>();
        QVERIFY(m_server->start());
        qputenv("DESKMON_API_BASE_URL", m_server->baseUrl().toUtf8());
        qputenv("DESKMON_UPDATE_URL", (m_server->baseUrl() + "/version.json").toUtf8());

        bool return401ForApps = false;
        m_server->setHandler([&return401ForApps](const RecordedHttpRequest &req) -> MockHttpResponse {
            if (req.path == "/login") {
                return {200, "OK", R"({"success":true,"token":"ctrl-token","user":{"id":77,"name":"pranala","email":"p@example.com","role":{"rolename":"Dev"}}})"};
            }
            if (req.path == "/task-by-user/77") {
                return {200, "OK", R"({"success":true,"data":[{"id":901,"title":"Deskmon","description":"Unit Test Task","user_id":77,"duration":2,"total_duration":120,"created_at":"2026-11-30T08:00:00Z","status":"pending"}]})"};
            }
            if (req.path == "/app-request/all") {
                if (return401ForApps) {
                    return {401, "Unauthorized", R"({"success":false,"message":"Unauthenticated."})"};
                }
                return {200, "OK", R"({"success":true,"data":[{"id":1,"application_name":"Qt Creator","process_name":"qtcreator.exe","url":"","productivity_status":"productive","status":"approved","user_id":77},{"id":2,"application_name":"YouTube","process_name":"chrome.exe","url":"youtube.com","productivity_status":"non-productive","status":"approved","user_id":77}]})"};
            }
            if (req.path == "/get-time-at-work/77") {
                return {200, "OK", R"({"success":true,"data":{"raw":300}})"};
            }
            if (req.path == "/version.json") {
                return {200, "OK", R"({"version":"0.0.0.1","releaseNotes":"Old"})"};
            }
            return {200, "OK", R"({"success":true})"};
        });

        AppController controller;
        QSignalSpy appsSpy(&controller, &AppController::productivityAppsChanged);
        QSignalSpy tasksSpy(&controller, &AppController::taskListChanged);

        const QString err = controller.authenticate(QStringLiteral("p@example.com"), QStringLiteral("pass123"));
        QVERIFY2(err.isEmpty(), qPrintable(err));
        QCOMPARE(controller.currentUserId(), 77);
        QCOMPARE(controller.currentUsername(), QStringLiteral("pranala"));
        QCOMPARE(controller.currentUserEmail(), QStringLiteral("p@example.com"));
        QCOMPARE(controller.authToken(), QStringLiteral("ctrl-token"));

        // Wait for async task fetch & QThreadPool worker SQLite sync of /app-request/all
        QTRY_VERIFY_WITH_TIMEOUT(controller.taskList().size() == 1, 4000);
        QTRY_VERIFY_WITH_TIMEOUT(controller.productiveAppsModel()->rowCount() >= 1, 4000);
        QVERIFY(appsSpy.count() >= 1);
        QVERIFY(tasksSpy.count() >= 1);
        QCOMPARE(controller.getTaskName(901), QStringLiteral("Unit Test Task"));

        // Add new productivity app -> posts /app-request/store
        m_server->clearRequests();
        controller.addProductivityApp(QStringLiteral("Figma"), QStringLiteral("Figma"), QString(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(std::any_of(m_server->requests().cbegin(), m_server->requests().cend(),
            [](const RecordedHttpRequest &r) { return r.path == "/app-request/store"; }), 3000);

        // HTTP 401 on fetchAndStoreProductivityApps triggers authTokenError
        return401ForApps = true;
        QSignalSpy tokenErrSpy(&controller, &AppController::authTokenError);
        controller.fetchAndStoreProductivityApps();
        QTRY_COMPARE_WITH_TIMEOUT(tokenErrSpy.count(), 1, 3000);

        // Logout resets session state cleanly
        return401ForApps = false;
        controller.logout();
        QCOMPARE(controller.currentUserId(), -1);
        QVERIFY(controller.authToken().isEmpty());
    }

private:
    std::unique_ptr<QTemporaryDir> m_tempDir;
    std::unique_ptr<MockHttpServer> m_server;
};

QTEST_MAIN(TestAppControllerAndPlatform)
#include "test_app_controller_and_platform.moc"
