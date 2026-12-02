#include "AuthManager.h"
#include "GatewayMacToken.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QEventLoop>
#include <QFile>
#include <QMessageAuthenticationCode>
#include <QProcess>
#include <QRegularExpression>
#include <QTimer>
#include <QDebug>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>
#include <vector>
#elif defined(Q_OS_MACOS)
#include <QCoreApplication>
#include <QDir>
#include <QHostAddress>
#include <QUdpSocket>
#endif

namespace {

void appendUniqueMac(QStringList &out, const QString &mac)
{
    const QString norm = AuthManager::normalizeMacAddress(mac);
    if (!norm.isEmpty() && !out.contains(norm)) {
        out.append(norm);
    }
}

} // namespace

QString AuthManager::normalizeMacAddress(const QString &raw)
{
    const QString cleaned = raw.trimmed().toLower().replace(':', '-');
    const QStringList parts = cleaned.split('-');
    if (parts.size() != 6) return QString();

    QStringList padded;
    padded.reserve(6);
    for (const QString &p : parts) {
        bool ok = false;
        const int val = p.toInt(&ok, 16);
        if (!ok || val < 0 || val > 255) return QString();
        padded << QStringLiteral("%1").arg(val, 2, 16, QLatin1Char('0'));
    }

    const QString mac = padded.join('-');
    if (mac == QStringLiteral("00-00-00-00-00-00") || mac == QStringLiteral("ff-ff-ff-ff-ff-ff")) {
        return QString();
    }
    return mac;
}

QStringList AuthManager::parseMacOsRouteGateways(const QString &routeOutput)
{
    QStringList gatewayIps;
    static const QRegularExpression gwRe(QStringLiteral(R"(gateway:\s*([0-9]+\.[0-9]+\.[0-9]+\.[0-9]+))"));
    auto it = gwRe.globalMatch(routeOutput);
    while (it.hasNext()) {
        const QString gw = it.next().captured(1);
        if (!gatewayIps.contains(gw)) {
            gatewayIps << gw;
        }
    }
    return gatewayIps;
}

QStringList AuthManager::parseMacOsNetstatGateways(const QString &netstatOutput)
{
    QStringList gatewayIps;
    static const QRegularExpression ipv4Re(QStringLiteral(R"(^(?:\d{1,3}\.){3}\d{1,3}$)"));
    const QStringList lines = netstatOutput.split(QLatin1Char('\n'));
    for (const QString &rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty()) continue;
        const QStringList cols = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (cols.size() >= 2 && cols[0] == QStringLiteral("default") && ipv4Re.match(cols[1]).hasMatch()) {
            if (!gatewayIps.contains(cols[1])) {
                gatewayIps << cols[1];
            }
        }
    }
    return gatewayIps;
}

QStringList AuthManager::parseMacOsNetstatArpMacs(const QString &netstatOutput, const QStringList &gatewayIps)
{
    QStringList macs;
    if (gatewayIps.isEmpty()) {
        return macs;
    }
    const QStringList lines = netstatOutput.split(QLatin1Char('\n'));
    for (const QString &rawLine : lines) {
        const QString line = rawLine.trimmed();
        if (line.isEmpty()) continue;
        const QStringList cols = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (cols.size() >= 2 && gatewayIps.contains(cols[0])) {
            appendUniqueMac(macs, parseArpMacFromOutput(cols[1]));
        }
    }
    return macs;
}

QString AuthManager::createSignedGatewayMacPayload(const QStringList &macs, qint64 epochSecs)
{
    QStringList normalized;
    for (const QString &raw : macs) {
        appendUniqueMac(normalized, raw);
    }
    const QString body = QStringLiteral("%1|%2|%3")
        .arg(QLatin1String(DeskmonGatewayMac::kTokenVersion))
        .arg(epochSecs)
        .arg(normalized.join(QLatin1Char(',')));
    const QByteArray sig = QMessageAuthenticationCode::hash(
        body.toUtf8(),
        QByteArray(DeskmonGatewayMac::kHmacKey),
        QCryptographicHash::Sha256).toHex();
    return body + QLatin1Char('|') + QString::fromLatin1(sig);
}

QStringList AuthManager::verifySignedGatewayMacPayload(const QString &payload, qint64 nowEpochSecs,
                                                         qint64 maxAgeSecs, bool *isValid)
{
    if (isValid) {
        *isValid = false;
    }
    const QString trimmed = payload.trimmed();
    const QStringList parts = trimmed.split(QLatin1Char('|'));
    if (parts.size() != 4 || parts[0] != QLatin1String(DeskmonGatewayMac::kTokenVersion)) {
        return {};
    }

    bool okTs = false;
    const qint64 ts = parts[1].toLongLong(&okTs);
    if (!okTs) {
        return {};
    }
    if ((nowEpochSecs - ts) > maxAgeSecs || (ts - nowEpochSecs) > DeskmonGatewayMac::kTokenMaxFutureSkewSecs) {
        return {};
    }

    const QString body = parts[0] + QLatin1Char('|') + parts[1] + QLatin1Char('|') + parts[2];
    const QByteArray expectedHex = QMessageAuthenticationCode::hash(
        body.toUtf8(),
        QByteArray(DeskmonGatewayMac::kHmacKey),
        QCryptographicHash::Sha256).toHex();
    const QByteArray providedHex = parts[3].trimmed().toLower().toLatin1();

    if (expectedHex.size() != 64 || providedHex.size() != expectedHex.size()) {
        return {};
    }
    unsigned char diff = 0;
    for (int i = 0; i < expectedHex.size(); ++i) {
        diff |= static_cast<unsigned char>(expectedHex.at(i) ^ providedHex.at(i));
    }
    if (diff != 0) {
        return {};
    }

    if (isValid) {
        *isValid = true;
    }

    QStringList macs;
    if (!parts[2].isEmpty()) {
        for (const QString &entry : parts[2].split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            appendUniqueMac(macs, entry);
        }
    }
    return macs;
}

QString AuthManager::parseArpMacFromOutput(const QString &arpOrNeighOutput)
{
    static const QRegularExpression macRe(QStringLiteral(R"(([0-9a-fA-F]{1,2}:[0-9a-fA-F]{1,2}:[0-9a-fA-F]{1,2}:[0-9a-fA-F]{1,2}:[0-9a-fA-F]{1,2}:[0-9a-fA-F]{1,2}))"));
    const QRegularExpressionMatch m = macRe.match(arpOrNeighOutput);
    return m.hasMatch() ? normalizeMacAddress(m.captured(1)) : QString();
}

QStringList AuthManager::parseLinuxProcNetRouteGateways(const QString &procRouteContent)
{
    QStringList gatewayIps;
    const QStringList lines = procRouteContent.split(QLatin1Char('\n'));
    for (int i = 1; i < lines.size(); ++i) {
        const QString line = lines[i].trimmed();
        if (line.isEmpty()) continue;
        const QStringList cols = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (cols.size() >= 3 && cols[1] == QStringLiteral("00000000")) {
            bool ok = false;
            const quint32 gwVal = cols[2].toUInt(&ok, 16);
            if (ok && gwVal != 0) {
                const QString ip = QStringLiteral("%1.%2.%3.%4")
                    .arg(gwVal & 0xFF)
                    .arg((gwVal >> 8) & 0xFF)
                    .arg((gwVal >> 16) & 0xFF)
                    .arg((gwVal >> 24) & 0xFF);
                if (!gatewayIps.contains(ip)) gatewayIps << ip;
            }
        }
    }
    return gatewayIps;
}

QStringList AuthManager::parseLinuxProcNetArpMacs(const QString &procArpContent, const QStringList &gatewayIps)
{
    QStringList macs;
    if (gatewayIps.isEmpty()) return macs;
    const QStringList lines = procArpContent.split(QLatin1Char('\n'));
    for (int i = 1; i < lines.size(); ++i) {
        const QString line = lines[i].trimmed();
        if (line.isEmpty()) continue;
        const QStringList cols = line.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
        if (cols.size() >= 4 && gatewayIps.contains(cols[0])) {
            appendUniqueMac(macs, cols[3]);
        }
    }
    return macs;
}

QStringList AuthManager::parseLinuxIpRouteGateways(const QString &ipRouteOutput)
{
    QStringList gatewayIps;
    static const QRegularExpression viaRe(QStringLiteral(R"(via\s+([0-9]+\.[0-9]+\.[0-9]+\.[0-9]+))"));
    auto it = viaRe.globalMatch(ipRouteOutput);
    while (it.hasNext()) {
        const QString gw = it.next().captured(1);
        if (!gatewayIps.contains(gw)) gatewayIps << gw;
    }
    return gatewayIps;
}

AuthManager::AuthManager(ApiClient *apiClient, UserRepository *userRepo, QObject *parent)
    : QObject(parent)
    , m_apiClient(apiClient)
    , m_userRepo(userRepo)
{
}

void AuthManager::setGatewayMacProvider(GatewayMacProvider provider)
{
    m_gatewayMacProvider = std::move(provider);
}

QStringList AuthManager::collectGatewayMacs()
{
    QStringList macs;

#ifdef Q_OS_WIN
    ULONG tableSize = 0;
    if (GetIpForwardTable(nullptr, &tableSize, FALSE) == ERROR_INSUFFICIENT_BUFFER && tableSize > 0) {
        std::vector<BYTE> buffer(tableSize);
        auto *fwdTable = reinterpret_cast<PMIB_IPFORWARDTABLE>(buffer.data());
        if (GetIpForwardTable(fwdTable, &tableSize, FALSE) == NO_ERROR) {
            QList<DWORD> gatewayIps;
            for (DWORD i = 0; i < fwdTable->dwNumEntries; ++i) {
                const MIB_IPFORWARDROW &row = fwdTable->table[i];
                if (row.dwForwardDest == 0 && row.dwForwardNextHop != 0) {
                    if (!gatewayIps.contains(row.dwForwardNextHop)) {
                        gatewayIps.append(row.dwForwardNextHop);
                    }
                }
            }

            for (DWORD gwIp : gatewayIps) {
                ULONG macAddr[2] = {0, 0};
                ULONG macLen = 6;
                if (SendARP(gwIp, 0, macAddr, &macLen) == NO_ERROR && macLen == 6) {
                    const auto *b = reinterpret_cast<const unsigned char *>(macAddr);
                    const QString formatted = QString::asprintf("%02x-%02x-%02x-%02x-%02x-%02x",
                                                                b[0], b[1], b[2], b[3], b[4], b[5]);
                    appendUniqueMac(macs, formatted);
                }
            }

            if (macs.isEmpty() && !gatewayIps.isEmpty()) {
                ULONG netSize = 0;
                if (GetIpNetTable(nullptr, &netSize, FALSE) == ERROR_INSUFFICIENT_BUFFER && netSize > 0) {
                    std::vector<BYTE> netBuf(netSize);
                    auto *netTable = reinterpret_cast<PMIB_IPNETTABLE>(netBuf.data());
                    if (GetIpNetTable(netTable, &netSize, FALSE) == NO_ERROR) {
                        for (DWORD i = 0; i < netTable->dwNumEntries; ++i) {
                            const MIB_IPNETROW &row = netTable->table[i];
                            if (gatewayIps.contains(row.dwAddr) && row.dwPhysAddrLen == 6) {
                                const auto *b = row.bPhysAddr;
                                const QString formatted = QString::asprintf("%02x-%02x-%02x-%02x-%02x-%02x",
                                                                            b[0], b[1], b[2], b[3], b[4], b[5]);
                                appendUniqueMac(macs, formatted);
                            }
                        }
                    }
                }
            }
        }
    }
#elif defined(Q_OS_MACOS)
    const auto runMacCmd = [](const QString &absPath, const QString &fallbackName, const QStringList &args,
                              int timeoutMs = 1000, bool warnOnNonZero = true) -> QString {
        const QString bin = QFile::exists(absPath) ? absPath : fallbackName;
        QProcess proc;
        proc.start(bin, args);
        if (!proc.waitForFinished(timeoutMs)) {
            qWarning() << "[AuthManager] macOS command timeout:" << bin << args << "err:" << proc.errorString();
            proc.kill();
            return QString();
        }
        const QString stdOut = QString::fromUtf8(proc.readAllStandardOutput());
        if (proc.exitCode() != 0) {
            if (warnOnNonZero) {
                const QString stdErr = QString::fromUtf8(proc.readAllStandardError()).trimmed();
                qWarning() << "[AuthManager] macOS command failed:" << bin << args
                           << "exit:" << proc.exitCode() << "out:" << stdOut.trimmed() << "err:" << stdErr;
            }
            return QString();
        }
        return stdOut;
    };

    QStringList gatewayIps = parseMacOsRouteGateways(
        runMacCmd(QStringLiteral("/sbin/route"), QStringLiteral("route"),
                  {QStringLiteral("-n"), QStringLiteral("get"), QStringLiteral("default")}));

    QString netstatOut = runMacCmd(QStringLiteral("/usr/sbin/netstat"), QStringLiteral("netstat"),
                                   {QStringLiteral("-rn"), QStringLiteral("-f"), QStringLiteral("inet")});
    for (const QString &gw : parseMacOsNetstatGateways(netstatOut)) {
        if (!gatewayIps.contains(gw)) {
            gatewayIps << gw;
        }
    }

    for (const QString &mac : parseMacOsNetstatArpMacs(netstatOut, gatewayIps)) {
        appendUniqueMac(macs, mac);
    }

    QString arpAllCache;
    const auto resolveGatewayMacFromArp = [&](const QString &gw, bool refreshAllCache) -> bool {
        const int before = macs.size();
        const QString arpOut = runMacCmd(QStringLiteral("/usr/sbin/arp"), QStringLiteral("arp"),
                                         {QStringLiteral("-n"), gw}, 1000, false);
        appendUniqueMac(macs, parseArpMacFromOutput(arpOut));
        if (macs.size() > before) {
            return true;
        }

        if (refreshAllCache || arpAllCache.isEmpty()) {
            arpAllCache = runMacCmd(QStringLiteral("/usr/sbin/arp"), QStringLiteral("arp"),
                                    {QStringLiteral("-an")});
        }
        const QString targetToken = QStringLiteral("(%1)").arg(gw);
        for (const QString &line : arpAllCache.split(QLatin1Char('\n'))) {
            if (line.contains(targetToken)) {
                appendUniqueMac(macs, parseArpMacFromOutput(line));
            }
        }
        return macs.size() > before;
    };

    if (macs.isEmpty()) {
        for (const QString &gw : gatewayIps) {
            if (resolveGatewayMacFromArp(gw, false)) {
                break;
            }
        }
    }

    const auto readVerifiedHelperFile = [&](bool &helperValid) {
        helperValid = false;
        const QString dataPath = QLatin1String(DeskmonGatewayMac::kMacHelperDataPath);
        const QFileInfo fi(dataPath);
        if (!fi.exists() || !fi.isFile() || fi.isSymLink()) {
            return;
        }
        if (fi.ownerId() != 0 || (fi.permissions() & (QFileDevice::WriteGroup | QFileDevice::WriteOther))) {
            qWarning() << "[AuthManager] Refusing untrusted macOS helper data file permissions/owner:" << dataPath;
            return;
        }
        QFile f(dataPath);
        if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            return;
        }
        const QString content = QString::fromUtf8(f.readAll());
        const QStringList helperMacs = verifySignedGatewayMacPayload(
            content, QDateTime::currentSecsSinceEpoch(), DeskmonGatewayMac::kTokenMaxAgeSecs, &helperValid);
        if (helperValid) {
            for (const QString &mac : helperMacs) {
                appendUniqueMac(macs, mac);
            }
            qInfo() << "[AuthManager] Loaded verified macOS helper gateway MACs:" << macs;
        } else {
            qWarning() << "[AuthManager] macOS helper token invalid or expired:" << dataPath;
        }
    };

    if (macs.isEmpty()) {
        bool helperValid = false;
        readVerifiedHelperFile(helperValid);

        static bool s_macHelperInstallAttempted = false;
        const QString plistPath = QLatin1String(DeskmonGatewayMac::kMacHelperPlistPath);
        if (!helperValid && !s_macHelperInstallAttempted && !QFile::exists(plistPath)
            && !qEnvironmentVariableIsSet("DESKMON_DISABLE_MAC_HELPER_PROMPT")) {
            const QString bundledHelper = QDir::cleanPath(
                QCoreApplication::applicationDirPath() + QStringLiteral("/../Helpers/deskmon-mac-helper"));
            if (QFile::exists(bundledHelper)) {
                s_macHelperInstallAttempted = true;
                auto shellSingleQuote = [](QString s) {
                    s.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
                    return QLatin1Char('\'') + s + QLatin1Char('\'');
                };

                const QString helperDirQ = shellSingleQuote(QLatin1String(DeskmonGatewayMac::kMacHelperDir));
                const QString helperBinQ = shellSingleQuote(QLatin1String(DeskmonGatewayMac::kMacHelperBinaryPath));
                const QString bundledQ = shellSingleQuote(bundledHelper);
                const QString plistQ = shellSingleQuote(plistPath);
                const QString labelQ = QLatin1String(DeskmonGatewayMac::kMacHelperPlistLabel);

                const QString shellCmd = QStringLiteral(
                    "mkdir -p %1 && "
                    "chown root:wheel %1 && chmod 755 %1 && "
                    "cp %2 %3 && "
                    "chown root:wheel %3 && chmod 755 %3 && "
                    "cat > %4 <<'PLISTEOF'\n"
                    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                    "<plist version=\"1.0\">\n"
                    "<dict>\n"
                    "    <key>Label</key>\n"
                    "    <string>%5</string>\n"
                    "    <key>ProgramArguments</key>\n"
                    "    <array>\n"
                    "        <string>%6</string>\n"
                    "    </array>\n"
                    "    <key>RunAtLoad</key>\n"
                    "    <true/>\n"
                    "    <key>StartInterval</key>\n"
                    "    <integer>30</integer>\n"
                    "    <key>WatchPaths</key>\n"
                    "    <array>\n"
                    "        <string>/Library/Preferences/SystemConfiguration</string>\n"
                    "    </array>\n"
                    "</dict>\n"
                    "</plist>\n"
                    "PLISTEOF\n"
                    "chown root:wheel %4 && chmod 644 %4 && "
                    "/bin/launchctl bootout system/%5 >/dev/null 2>&1 || true && "
                    "/bin/launchctl bootstrap system %4 && "
                    "%3")
                    .arg(helperDirQ, bundledQ, helperBinQ, plistQ, labelQ,
                         QLatin1String(DeskmonGatewayMac::kMacHelperBinaryPath));

                QProcess osa;
                osa.start(QStringLiteral("/usr/bin/osascript"), {
                    QStringLiteral("-e"), QStringLiteral("on run argv"),
                    QStringLiteral("-e"), QStringLiteral("do shell script (item 1 of argv) with administrator privileges"),
                    QStringLiteral("-e"), QStringLiteral("end run"),
                    shellCmd
                });
                if (osa.waitForFinished(60000) && osa.exitCode() == 0) {
                    readVerifiedHelperFile(helperValid);
                } else {
                    qWarning() << "[AuthManager] macOS helper installation canceled or failed:"
                               << osa.exitCode() << QString::fromUtf8(osa.readAllStandardError()).trimmed();
                }
            }
        }
    }

    if (macs.isEmpty()) {
        for (const QString &gw : gatewayIps) {
            // Trigger both kernel ARP resolution and macOS Local Network privacy prompt (with NSLocalNetworkUsageDescription)
            QUdpSocket probeSocket;
            probeSocket.writeDatagram(QByteArray(1, '\0'), QHostAddress(gw), 9);

            runMacCmd(QStringLiteral("/sbin/ping"), QStringLiteral("ping"),
                      {QStringLiteral("-c"), QStringLiteral("1"), QStringLiteral("-W"), QStringLiteral("300"), gw},
                      800, false);
            resolveGatewayMacFromArp(gw, true);
        }
        if (macs.isEmpty()) {
            netstatOut = runMacCmd(QStringLiteral("/usr/sbin/netstat"), QStringLiteral("netstat"),
                                   {QStringLiteral("-rn"), QStringLiteral("-f"), QStringLiteral("inet")});
            for (const QString &mac : parseMacOsNetstatArpMacs(netstatOut, gatewayIps)) {
                appendUniqueMac(macs, mac);
            }
        }
    }

    if (macs.isEmpty()) {
        qWarning() << "[AuthManager] No gateway MAC resolved on macOS. Detected gateways:" << gatewayIps
                   << "netstat:" << netstatOut.left(600)
                   << "arp -an:" << arpAllCache.left(600)
                   << "Hint: check System Settings > Privacy & Security > Local Network permission or Network Helper LaunchDaemon.";
    }
#else
    QStringList gatewayIps;
    QFile routeFile(QStringLiteral("/proc/net/route"));
    if (routeFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        gatewayIps = parseLinuxProcNetRouteGateways(QString::fromUtf8(routeFile.readAll()));
    }

    if (!gatewayIps.isEmpty()) {
        QFile arpFile(QStringLiteral("/proc/net/arp"));
        if (arpFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
            for (const QString &m : parseLinuxProcNetArpMacs(QString::fromUtf8(arpFile.readAll()), gatewayIps)) {
                appendUniqueMac(macs, m);
            }
        }
    }

    if (macs.isEmpty()) {
        QProcess ipRoute;
        ipRoute.start(QStringLiteral("ip"), {QStringLiteral("route"), QStringLiteral("show"), QStringLiteral("default")});
        if (ipRoute.waitForFinished(400) && ipRoute.exitCode() == 0) {
            const QStringList viaGateways = parseLinuxIpRouteGateways(QString::fromUtf8(ipRoute.readAllStandardOutput()));
            for (const QString &gw : viaGateways) {
                QProcess neighProc;
                neighProc.start(QStringLiteral("ip"), {QStringLiteral("neigh"), QStringLiteral("show"), gw});
                if (neighProc.waitForFinished(400) && neighProc.exitCode() == 0) {
                    appendUniqueMac(macs, parseArpMacFromOutput(QString::fromUtf8(neighProc.readAllStandardOutput())));
                }
            }
        }
    }
#endif

    return macs;
}

bool AuthManager::tryAutoLogin()
{
    int userId = -1;
    QString username, email, token;
    if (m_userRepo && m_userRepo->findUserWithToken(userId, username, email, token)) {
        m_isTokenErrorVisible = false;
        if (!email.isEmpty()) {
            m_userRepo->saveLastLoginEmail(email);
        }
        setCurrentUserInfo(userId, username, email, token);
        qDebug() << "Auto login as user ID:" << userId << "Username:" << username;
        emit loggedIn();
        return true;
    }
    return false;
}

void AuthManager::setCurrentUserInfo(int userId, const QString &username, const QString &email, const QString &token)
{
    m_currentUserId = userId;
    m_currentUsername = username;
    m_currentUserEmail = email;
    m_userEmail = email;
    m_authToken = token;

    if (m_apiClient) {
        m_apiClient->setAuthToken(token);
    }

    emit currentUserIdChanged();
    emit currentUsernameChanged();
    emit currentUserEmailChanged();
    emit userEmailChanged();
    emit authTokenChanged();

    qDebug() << "Current user set - ID:" << userId << ", Username:" << username << ", Email:" << email;
}

QString AuthManager::authenticate(const QString &loginInput, const QString &password)
{
    bool isEmail = loginInput.contains("@");
    QString loginType = isEmail ? "email" : "username";
    qDebug() << "Attempting login with" << loginType << ":" << loginInput;

    QJsonObject jsonPayload;
    if (isEmail) {
        jsonPayload["email"] = loginInput;
    } else {
        QString email = m_userRepo ? m_userRepo->getEmail(loginInput) : "";
        jsonPayload["email"] = email.isEmpty() ? loginInput : email;
    }
    jsonPayload["password"] = password;
    const QStringList gatewayMacs = m_gatewayMacProvider ? m_gatewayMacProvider() : collectGatewayMacs();
    jsonPayload["gateway_macs"] = QJsonArray::fromStringList(gatewayMacs);
    QJsonDocument doc(jsonPayload);
    QByteArray data = doc.toJson();

    qInfo() << "Sending login request for" << loginType << ":" << jsonPayload["email"].toString()
            << "with" << gatewayMacs.size() << "gateway MAC(s):" << gatewayMacs;

    QNetworkReply *reply = m_apiClient->post(m_apiClient->buildUrl("/login"), data, false);
    QEventLoop loop;
    QTimer::singleShot(10000, &loop, &QEventLoop::quit);
    connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();

    if (!reply->isFinished()) {
        reply->abort();
        reply->deleteLater();
        return QStringLiteral("Koneksi ke server gagal atau timeout. Periksa koneksi internet Anda.");
    }

    QByteArray response = reply->readAll();
    QJsonDocument jsonResponse = QJsonDocument::fromJson(response);

    if (jsonResponse.isNull() || !jsonResponse.isObject()) {
        qWarning() << "Invalid JSON response. Network error:" << reply->errorString();
        reply->deleteLater();
        return QStringLiteral("Koneksi ke server gagal. Periksa koneksi internet, username, dan password Anda.");
    }

    QJsonObject jsonObj = jsonResponse.object();
    qInfo() << "API login response received. success:" << jsonObj.value("success").toBool()
            << "message:" << jsonObj.value("message").toString()
            << "verification_method:" << jsonObj.value("verification_method").toString()
            << "reason:" << jsonObj.value("reason").toString()
            << "your_ip:" << jsonObj.value("your_ip").toString();

    if (jsonObj.contains("success") && jsonObj["success"].toBool()) {
        qDebug() << "API login successful. Storing user data...";

        QJsonObject userData = jsonObj["user"].toObject();
        int userId = userData["id"].toInt();
        QString username = userData["name"].toString();
        QString userEmail = userData["email"].toString();
        QString role = userData["role"].toObject()["rolename"].toString();
        QString department = userData["department"].toObject()["rolename"].toString();
        QString token = jsonObj["token"].toString();

        if (m_userRepo) {
            m_userRepo->saveUser(userId, username, password, userEmail, department, role, token);
            const QString rememberedEmail = !userEmail.isEmpty() ? userEmail : loginInput.trimmed();
            if (!rememberedEmail.isEmpty()) {
                m_userRepo->saveLastLoginEmail(rememberedEmail);
            }
        }

        m_isTokenErrorVisible = false;
        setCurrentUserInfo(userId, username, userEmail, token);
        emit loggedIn();

        reply->deleteLater();
        return ""; // Success
    } else {
        QString serverMessage = jsonObj.value("message").toString();
        if (serverMessage == QStringLiteral("Login not allowed from this IP address")) {
            QString ipAddress = jsonObj.value("your_ip").toString();
            if (!ipAddress.isEmpty()) {
                serverMessage.append(". " + ipAddress);
            }
        }
        reply->deleteLater();
        return serverMessage.isEmpty() ? QStringLiteral("Username atau password salah.") : serverMessage;
    }
}

void AuthManager::logout()
{
    if (m_currentUserId == -1 && m_authToken.isEmpty()) {
        return;
    }

    sendLogoutToAPI();

    if (!m_currentUserEmail.isEmpty() && m_userRepo) {
        m_userRepo->saveLastLoginEmail(m_currentUserEmail);
    }

    if (m_currentUserId != -1 && m_userRepo) {
        m_userRepo->clearToken(m_currentUserId);
    }

    m_currentUserId = -1;
    m_currentUsername.clear();
    m_currentUserEmail.clear();
    m_userEmail.clear();
    m_authToken.clear();
    if (m_apiClient) m_apiClient->clearAuthToken();

    emit currentUserIdChanged();
    emit currentUsernameChanged();
    emit currentUserEmailChanged();
    emit userEmailChanged();
    emit authTokenChanged();
    emit loggedOut();

    qDebug() << "User logged out";
}

void AuthManager::sendLogoutToAPI()
{
    if (m_currentUserId == -1 || m_authToken.isEmpty()) return;

    QEventLoop loop;
    QNetworkReply *reply = m_apiClient->post(m_apiClient->buildUrl("/logout"), QJsonDocument(QJsonObject()).toJson(), true);
    connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
    QTimer::singleShot(5000, &loop, &QEventLoop::quit);
    loop.exec();

    if (reply->error() == QNetworkReply::NoError) {
        qDebug() << "Logout API success:" << reply->readAll();
    } else {
        qWarning() << "Logout API failed:" << reply->errorString();
    }
    reply->deleteLater();
}

QString AuthManager::savedUsername() const
{
    if (!m_userRepo) return "";
    int userId = -1;
    QString username, email, token;
    if (m_userRepo->findUserWithToken(userId, username, email, token) && !email.isEmpty()) {
        return email;
    }
    return m_userRepo->lastLoginEmail();
}

QString AuthManager::savedPassword() const
{
    int userId = -1;
    QString username, email, token;
    if (m_userRepo && m_userRepo->findUserWithToken(userId, username, email, token)) {
        return m_userRepo->getPassword(username);
    }
    return "";
}

QString AuthManager::getUserEmail(const QString &username) const
{
    return m_userRepo ? m_userRepo->getEmail(username) : "";
}

QString AuthManager::getUserDepartment(const QString &username) const
{
    return m_userRepo ? m_userRepo->getDepartment(username) : "";
}

QString AuthManager::getUsernameById(int userId) const
{
    return m_userRepo ? m_userRepo->getUsernameById(userId) : "";
}

QString AuthManager::getUserPassword(const QString &username) const
{
    return m_userRepo ? m_userRepo->getPassword(username) : "";
}

bool AuthManager::isUsernameTaken(const QString &username) const
{
    return m_userRepo ? m_userRepo->isUsernameTaken(username) : false;
}

void AuthManager::showAuthTokenErrorMessage()
{
    if (m_isTokenErrorVisible) return;
    m_isTokenErrorVisible = true;
    emit showAuthTokenErrorWindow("Sesi Anda telah berakhir atau tidak valid.\nSilakan login ulang untuk melanjutkan.");
}

void AuthManager::clearToken()
{
    m_authToken.clear();
    if (m_apiClient) m_apiClient->clearAuthToken();
    if (m_currentUserId > 0 && m_userRepo) {
        m_userRepo->clearToken(m_currentUserId);
    }
}
