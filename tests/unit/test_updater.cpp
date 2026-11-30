#include <QtTest>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>

#include "MockHttpServer.h"
#include "core/network/ApiClient.h"
#include "features/updater/UpdateManager.h"

namespace {

QByteArray createTestZipBytes(const QTemporaryDir &workDir, const QString &innerRelPath, const QByteArray &content)
{
    const QString srcRoot = workDir.filePath(QStringLiteral("zip_src"));
    const QString payloadFile = QDir(srcRoot).filePath(innerRelPath);
    QDir().mkpath(QFileInfo(payloadFile).absolutePath());

    QFile f(payloadFile);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return {};
    }
    f.write(content);
    f.close();

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    const QString archiveExt = QStringLiteral("tar.gz");
#else
    const QString archiveExt = QStringLiteral("zip");
#endif

    const QString archiveOut = workDir.filePath(QStringLiteral("test_payload.") + archiveExt);
    QFile::remove(archiveOut);

    QProcess proc;
#ifdef Q_OS_WIN
    proc.start(QStringLiteral("tar"), {QStringLiteral("-a"), QStringLiteral("-cf"), QDir::toNativeSeparators(archiveOut), QStringLiteral("-C"), QDir::toNativeSeparators(srcRoot), innerRelPath});
#elif defined(Q_OS_MACOS)
    proc.start(QStringLiteral("ditto"), {QStringLiteral("-c"), QStringLiteral("-k"), srcRoot, archiveOut});
#else
    proc.start(QStringLiteral("tar"), {QStringLiteral("-czf"), archiveOut, QStringLiteral("-C"), srcRoot, innerRelPath});
#endif
    if (!proc.waitForFinished(10000) || proc.exitCode() != 0) {
#ifdef Q_OS_WIN
        QProcess ps;
        const QString cmd = QStringLiteral("Compress-Archive -Path '%1\\*' -DestinationPath '%2' -Force")
            .arg(QDir::toNativeSeparators(srcRoot), QDir::toNativeSeparators(archiveOut));
        ps.start(QStringLiteral("powershell.exe"), {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"), QStringLiteral("-Command"), cmd});
        ps.waitForFinished(10000);
#elif defined(Q_OS_MACOS)
        QProcess zipFallback;
        zipFallback.setWorkingDirectory(srcRoot);
        zipFallback.start(QStringLiteral("zip"), {QStringLiteral("-q"), QStringLiteral("-r"), archiveOut, innerRelPath});
        zipFallback.waitForFinished(10000);
#endif
    }

    QFile zf(archiveOut);
    if (!zf.open(QIODevice::ReadOnly)) {
        return {};
    }
    return zf.readAll();
}

QString testArchiveType()
{
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    return QStringLiteral("tar.gz");
#else
    return QStringLiteral("zip");
#endif
}

} // namespace

class TestUpdater : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        m_tempDir = std::make_unique<QTemporaryDir>();
        QVERIFY(m_tempDir->isValid());

        m_updatesDir = m_tempDir->filePath(QStringLiteral("updates"));
        m_server = std::make_unique<MockHttpServer>();
        QVERIFY(m_server->start());
    }

    void cleanup()
    {
        m_server.reset();
        m_tempDir.reset();
    }

    void testUpToDateVersionRemainsIdle()
    {
        m_server->setHandler([](const RecordedHttpRequest &req) {
            Q_UNUSED(req);
            QJsonObject obj;
            obj.insert(QStringLiteral("version"), QStringLiteral("2.0.0.0"));
            obj.insert(QStringLiteral("releaseNotes"), QStringLiteral("No changes"));
            return MockHttpResponse{200, "OK", QJsonDocument(obj).toJson(), "application/json", false};
        });

        ApiClient api;
        UpdateManager mgr(&api, QStringLiteral("2.0.0.0"));
        mgr.setUpdatesRootDir(m_updatesDir);
        mgr.setManifestUrlOverride(m_server->baseUrl() + QStringLiteral("/version.json"));

        QSignalSpy notifSpy(&mgr, &UpdateManager::showNotification);
        mgr.checkForUpdates(true);
        QTRY_COMPARE_WITH_TIMEOUT(mgr.updateState(), QStringLiteral("idle"), 5000);
        QCOMPARE(m_server->requests().size(), 1);
        QCOMPARE(notifSpy.count(), 0);

        mgr.checkForUpdates(false);
        QTRY_COMPARE_WITH_TIMEOUT(notifSpy.count(), 1, 5000);
        QCOMPARE(mgr.updateState(), QStringLiteral("idle"));
    }

    void testAutoDownloadVerifyAndStageRealZip()
    {
        const QByteArray expectedBytes = QByteArray("Deskmon v2.1.0.0 binary payload");
        const QByteArray zipBytes = createTestZipBytes(*m_tempDir, QStringLiteral("Deskmon/version.txt"), expectedBytes);
        QVERIFY(!zipBytes.isEmpty());

        const QString sha256Hex = QString::fromLatin1(QCryptographicHash::hash(zipBytes, QCryptographicHash::Sha256).toHex());
        const QString platformKey = UpdateManager::candidatePlatformKeys().first();
        const QString archiveType = testArchiveType();
        const QString assetPath = QStringLiteral("/Deskmon-2.1.0.0.") + archiveType;
        const QString assetUrl = m_server->baseUrl() + assetPath;

        m_server->setHandler([zipBytes, assetPath, assetUrl, sha256Hex, platformKey, archiveType](const RecordedHttpRequest &req) {
            if (req.path == QStringLiteral("/version.json")) {
                QJsonObject asset;
                asset.insert(QStringLiteral("url"), assetUrl);
                asset.insert(QStringLiteral("sha256"), sha256Hex);
                asset.insert(QStringLiteral("type"), archiveType);

                QJsonObject platforms;
                platforms.insert(platformKey, asset);

                QJsonObject manifest;
                manifest.insert(QStringLiteral("version"), QStringLiteral("2.1.0.0"));
                manifest.insert(QStringLiteral("releaseNotes"), QStringLiteral("New auto-update engine"));
                manifest.insert(QStringLiteral("platforms"), platforms);
                return MockHttpResponse{200, "OK", QJsonDocument(manifest).toJson(), "application/json", false};
            }
            if (req.path == assetPath) {
                return MockHttpResponse{200, "OK", zipBytes, "application/octet-stream", false};
            }
            return MockHttpResponse{404, "Not Found", "missing", "text/plain", false};
        });

        ApiClient api;
        UpdateManager mgr(&api, QStringLiteral("2.0.0.0"));
        mgr.setUpdatesRootDir(m_updatesDir);
        mgr.setManifestUrlOverride(m_server->baseUrl() + QStringLiteral("/version.json"));

        QSignalSpy readySpy(&mgr, &UpdateManager::updateReadyToRestart);
        mgr.checkForUpdates(true);

        QTRY_COMPARE_WITH_TIMEOUT(mgr.updateState(), QStringLiteral("ready"), 15000);
        QCOMPARE(mgr.updateProgress(), 100);
        QVERIFY(mgr.isReadyToRestart());
        QCOMPARE(mgr.availableVersion(), QStringLiteral("2.1.0.0"));
        QCOMPARE(mgr.releaseNotes(), QStringLiteral("New auto-update engine"));
        QCOMPARE(readySpy.count(), 1);

        const StagedUpdateInfo staged = UpdateManager::loadReadyMetadata(m_updatesDir);
        QVERIFY(staged.valid);
        QCOMPARE(staged.version, QStringLiteral("2.1.0.0"));
        QVERIFY(QFile::exists(QDir(staged.payloadDir).filePath(QStringLiteral("version.txt"))));

        // Re-running startup bootstrapper with SAME version cleans up staging instead of looping
        const bool launchedOnSameVersion = UpdateManager::tryApplyStagedUpdateOnStartup(
            QStringLiteral("2.1.0.0"),
            m_tempDir->path(),
            m_tempDir->filePath(QStringLiteral("Deskmon.exe")),
            1234,
            m_updatesDir);
        QVERIFY(!launchedOnSameVersion);
        QVERIFY(!UpdateManager::loadReadyMetadata(m_updatesDir).valid);
    }

    void testSha256MismatchRejectsStagedUpdate()
    {
        const QByteArray zipBytes = createTestZipBytes(*m_tempDir, QStringLiteral("version.txt"), QByteArray("tampered"));
        QVERIFY(!zipBytes.isEmpty());

        const QString platformKey = UpdateManager::candidatePlatformKeys().first();
        const QString archiveType = testArchiveType();
        const QString assetUrl = m_server->baseUrl() + QStringLiteral("/bad.") + archiveType;

        m_server->setHandler([zipBytes, assetUrl, platformKey, archiveType](const RecordedHttpRequest &req) {
            if (req.path == QStringLiteral("/version.json")) {
                QJsonObject asset;
                asset.insert(QStringLiteral("url"), assetUrl);
                asset.insert(QStringLiteral("sha256"), QStringLiteral("0000000000000000000000000000000000000000000000000000000000000000"));
                asset.insert(QStringLiteral("type"), archiveType);

                QJsonObject platforms;
                platforms.insert(platformKey, asset);

                QJsonObject manifest;
                manifest.insert(QStringLiteral("version"), QStringLiteral("2.2.0.0"));
                manifest.insert(QStringLiteral("releaseNotes"), QStringLiteral("Broken hash"));
                manifest.insert(QStringLiteral("platforms"), platforms);
                return MockHttpResponse{200, "OK", QJsonDocument(manifest).toJson(), "application/json", false};
            }
            return MockHttpResponse{200, "OK", zipBytes, "application/zip", false};
        });

        ApiClient api;
        UpdateManager mgr(&api, QStringLiteral("2.0.0.0"));
        mgr.setUpdatesRootDir(m_updatesDir);
        mgr.setManifestUrlOverride(m_server->baseUrl() + QStringLiteral("/version.json"));

        mgr.checkForUpdates(false);
        QTRY_COMPARE_WITH_TIMEOUT(mgr.updateState(), QStringLiteral("error"), 10000);
        QVERIFY(!mgr.isReadyToRestart());
        QVERIFY(!mgr.updateErrorMessage().isEmpty());
        QVERIFY(!mgr.updateErrorMessage().contains(QStringLiteral("http://")));
        QVERIFY(!mgr.updateErrorMessage().contains(m_tempDir->path()));
        QVERIFY(!UpdateManager::loadReadyMetadata(m_updatesDir).valid);
    }

    void testManualFallbackWhenPlatformMissing()
    {
        m_server->setHandler([](const RecordedHttpRequest &req) {
            Q_UNUSED(req);
            QJsonObject manifest;
            manifest.insert(QStringLiteral("version"), QStringLiteral("2.3.0.0"));
            manifest.insert(QStringLiteral("releaseNotes"), QStringLiteral("Manual download only"));
            manifest.insert(QStringLiteral("releasePageUrl"), QStringLiteral("https://gitlab.example.com/deskmon/-/releases"));
            return MockHttpResponse{200, "OK", QJsonDocument(manifest).toJson(), "application/json", false};
        });

        ApiClient api;
        UpdateManager mgr(&api, QStringLiteral("2.0.0.0"));
        mgr.setUpdatesRootDir(m_updatesDir);
        mgr.setManifestUrlOverride(m_server->baseUrl() + QStringLiteral("/version.json"));

        QSignalSpy availableSpy(&mgr, &UpdateManager::updateAvailable);
        mgr.checkForUpdates(true);

        QTRY_COMPARE_WITH_TIMEOUT(mgr.updateState(), QStringLiteral("manual"), 5000);
        QCOMPARE(availableSpy.count(), 1);
        QCOMPARE(mgr.releasePageUrl(), QStringLiteral("https://gitlab.example.com/deskmon/-/releases"));
    }

    void testBuildSwapScriptContentPerOs()
    {
        const QString winRestart = UpdateManager::buildSwapScriptContent(
            QStringLiteral("windows"), 4242, QStringLiteral("C:/upd/payload"),
            QStringLiteral("C:/Apps/Deskmon"), QStringLiteral("C:/upd/staged"),
            QStringLiteral("C:/Apps/Deskmon/Deskmon.exe"), true);
        QVERIFY(winRestart.contains(QStringLiteral("$targetPid = 4242")));
        QVERIFY(winRestart.contains(QStringLiteral("$relaunch = $true")));
        QVERIFY(winRestart.contains(QStringLiteral("robocopy")));
        QVERIFY(winRestart.contains(QStringLiteral("$quotedSelf = '\"' + $PSCommandPath + '\"'")));
        QVERIFY(winRestart.contains(QStringLiteral("'-File',$quotedSelf,'-Elevated'")));

        const QString macQuit = UpdateManager::buildSwapScriptContent(
            QStringLiteral("macos"), 777, QStringLiteral("/tmp/upd/payload"),
            QStringLiteral("/Applications/Deskmon.app/Contents/MacOS"), QStringLiteral("/tmp/upd/staged"),
            QStringLiteral("/Applications/Deskmon.app/Contents/MacOS/Deskmon"), false);
        QVERIFY(macQuit.contains(QStringLiteral("RELAUNCH=0")));
        QVERIFY(macQuit.contains(QStringLiteral("TARGET_BUNDLE='/Applications/Deskmon.app'")));
        QVERIFY(macQuit.contains(QStringLiteral("ditto")));
        QVERIFY(macQuit.contains(QStringLiteral("apply_update.log")));
        QVERIFY(macQuit.contains(QStringLiteral("trap cleanup_on_exit EXIT")));

        const QString linuxRestart = UpdateManager::buildSwapScriptContent(
            QStringLiteral("linux"), 999, QStringLiteral("/tmp/upd/payload"),
            QStringLiteral("/opt/deskmon"), QStringLiteral("/tmp/upd/staged"),
            QStringLiteral("/opt/deskmon/Deskmon"), true);
        QVERIFY(linuxRestart.contains(QStringLiteral("RELAUNCH=1")));
        QVERIFY(linuxRestart.contains(QStringLiteral("pkexec")));
        QVERIFY(linuxRestart.contains(QStringLiteral("cp -af")));
        QVERIFY(linuxRestart.contains(QStringLiteral("deskmon.sh")));
        QVERIFY(linuxRestart.contains(QStringLiteral("nohup \"$APP_DIR/deskmon.sh\"")));
        QVERIFY(linuxRestart.contains(QStringLiteral("apply_update.log")));
    }

    void testPeriodicCheckTriggersSilentUpdateCheck()
    {
        QCOMPARE(UpdateManager::kDefaultPeriodicCheckIntervalMs, 180000);

        m_server->setHandler([](const RecordedHttpRequest &req) {
            Q_UNUSED(req);
            QJsonObject obj;
            obj.insert(QStringLiteral("version"), QStringLiteral("2.0.0.0"));
            obj.insert(QStringLiteral("releaseNotes"), QStringLiteral("Same version"));
            return MockHttpResponse{200, "OK", QJsonDocument(obj).toJson(), "application/json", false};
        });

        ApiClient api;
        UpdateManager mgr(&api, QStringLiteral("2.0.0.0"));
        mgr.setUpdatesRootDir(m_updatesDir);
        mgr.setManifestUrlOverride(m_server->baseUrl() + QStringLiteral("/version.json"));

        QVERIFY(!mgr.isPeriodicCheckActive());
        mgr.startPeriodicCheck(60);
        QVERIFY(mgr.isPeriodicCheckActive());

        QTRY_VERIFY_WITH_TIMEOUT(m_server->requests().size() >= 2, 2000);
        mgr.stopPeriodicCheck();
        QVERIFY(!mgr.isPeriodicCheckActive());
        QTRY_COMPARE_WITH_TIMEOUT(mgr.updateState(), QStringLiteral("idle"), 2000);
    }

private:
    std::unique_ptr<QTemporaryDir> m_tempDir;
    QString m_updatesDir;
    std::unique_ptr<MockHttpServer> m_server;
};

QTEST_MAIN(TestUpdater)
#include "test_updater.moc"
