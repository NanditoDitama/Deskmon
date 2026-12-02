#include "features/auth/GatewayMacToken.h"

#include <CommonCrypto/CommonHMAC.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::string trimCopy(const std::string &s)
{
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

std::vector<std::string> splitWhitespace(const std::string &line)
{
    std::vector<std::string> out;
    std::istringstream iss(line);
    std::string tok;
    while (iss >> tok) {
        out.push_back(tok);
    }
    return out;
}

bool isValidIpv4(const std::string &s)
{
    if (s.empty()) return false;
    int dots = 0;
    int octetVal = 0;
    int octetDigits = 0;
    for (char ch : s) {
        if (ch == '.') {
            if (octetDigits == 0 || octetVal > 255) return false;
            ++dots;
            octetVal = 0;
            octetDigits = 0;
        } else if (ch >= '0' && ch <= '9') {
            octetVal = octetVal * 10 + (ch - '0');
            ++octetDigits;
            if (octetDigits > 3 || octetVal > 255) return false;
        } else {
            return false;
        }
    }
    return dots == 3 && octetDigits > 0 && octetVal <= 255;
}

std::string normalizeMac(const std::string &raw)
{
    std::string cleaned = trimCopy(raw);
    for (char &ch : cleaned) {
        if (ch == ':') ch = '-';
        else ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }

    std::vector<std::string> parts;
    std::string cur;
    for (char ch : cleaned) {
        if (ch == '-') {
            parts.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(ch);
        }
    }
    parts.push_back(cur);

    if (parts.size() != 6) return {};

    std::string normalized;
    for (size_t i = 0; i < 6; ++i) {
        const std::string &p = parts[i];
        if (p.empty() || p.size() > 2) return {};
        for (char c : p) {
            if (!std::isxdigit(static_cast<unsigned char>(c))) return {};
        }
        if (i > 0) normalized.push_back('-');
        if (p.size() == 1) normalized.push_back('0');
        normalized += p;
    }

    if (normalized == "00-00-00-00-00-00" || normalized == "ff-ff-ff-ff-ff-ff") {
        return {};
    }
    return normalized;
}

std::string extractArpMac(const std::string &text)
{
    for (size_t i = 0; i < text.size(); ++i) {
        if (!std::isxdigit(static_cast<unsigned char>(text[i]))) continue;
        size_t pos = i;
        int groups = 0;
        bool ok = true;
        while (groups < 6) {
            size_t digits = 0;
            while (pos < text.size() && std::isxdigit(static_cast<unsigned char>(text[pos])) && digits < 2) {
                ++pos;
                ++digits;
            }
            if (digits == 0) {
                ok = false;
                break;
            }
            ++groups;
            if (groups < 6) {
                if (pos >= text.size() || text[pos] != ':') {
                    ok = false;
                    break;
                }
                ++pos;
            }
        }
        if (ok) {
            if (pos < text.size() && (std::isxdigit(static_cast<unsigned char>(text[pos])) || text[pos] == ':')) {
                continue;
            }
            if (i > 0 && (std::isxdigit(static_cast<unsigned char>(text[i - 1])) || text[i - 1] == ':')) {
                continue;
            }
            std::string candidate = normalizeMac(text.substr(i, pos - i));
            if (!candidate.empty()) return candidate;
        }
    }
    return {};
}

void appendUnique(std::vector<std::string> &list, const std::string &val)
{
    if (!val.empty() && std::find(list.begin(), list.end(), val) == list.end()) {
        list.push_back(val);
    }
}

std::string runBinary(const std::string &path, const std::vector<std::string> &args, int *exitCodeOut = nullptr)
{
    int pipefd[2];
    if (pipe(pipefd) != 0) {
        if (exitCodeOut) *exitCodeOut = -1;
        return {};
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        if (exitCodeOut) *exitCodeOut = -1;
        return {};
    }

    if (pid == 0) {
        dup2(pipefd[1], STDOUT_FILENO);
        int devNull = open("/dev/null", O_WRONLY);
        if (devNull >= 0) {
            dup2(devNull, STDERR_FILENO);
            close(devNull);
        }
        close(pipefd[0]);
        close(pipefd[1]);

        std::vector<char *> argv;
        argv.reserve(args.size() + 2);
        argv.push_back(const_cast<char *>(path.c_str()));
        for (const auto &a : args) {
            argv.push_back(const_cast<char *>(a.c_str()));
        }
        argv.push_back(nullptr);

        execv(path.c_str(), argv.data());
        _exit(127);
    }

    close(pipefd[1]);
    std::string output;
    char buf[4096];
    ssize_t n = 0;
    while ((n = read(pipefd[0], buf, sizeof(buf))) > 0) {
        output.append(buf, static_cast<size_t>(n));
    }
    close(pipefd[0]);

    int status = 0;
    if (waitpid(pid, &status, 0) < 0) {
        if (exitCodeOut) *exitCodeOut = -1;
        return output;
    }
    if (exitCodeOut) {
        *exitCodeOut = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    }
    return output;
}

std::vector<std::string> parseRouteGateways(const std::string &routeOut)
{
    std::vector<std::string> gws;
    std::istringstream iss(routeOut);
    std::string line;
    while (std::getline(iss, line)) {
        const size_t pos = line.find("gateway:");
        if (pos != std::string::npos) {
            const std::string gw = trimCopy(line.substr(pos + 8));
            if (isValidIpv4(gw)) {
                appendUnique(gws, gw);
            }
        }
    }
    return gws;
}

std::vector<std::string> parseNetstatGateways(const std::string &netstatOut)
{
    std::vector<std::string> gws;
    std::istringstream iss(netstatOut);
    std::string line;
    while (std::getline(iss, line)) {
        const auto cols = splitWhitespace(line);
        if (cols.size() >= 2 && cols[0] == "default" && isValidIpv4(cols[1])) {
            appendUnique(gws, cols[1]);
        }
    }
    return gws;
}

void appendNetstatArpMacs(const std::string &netstatOut, const std::vector<std::string> &gws,
                          std::vector<std::string> &macs)
{
    if (gws.empty()) return;
    std::istringstream iss(netstatOut);
    std::string line;
    while (std::getline(iss, line)) {
        const auto cols = splitWhitespace(line);
        if (cols.size() >= 2 && std::find(gws.begin(), gws.end(), cols[0]) != gws.end()) {
            appendUnique(macs, extractArpMac(cols[1]));
        }
    }
}

void appendArpCacheMacsForGateway(const std::string &gw, const std::string &arpAllOut,
                                  std::vector<std::string> &macs)
{
    const std::string arpSingle = runBinary("/usr/sbin/arp", {"-n", gw});
    appendUnique(macs, extractArpMac(arpSingle));
    if (!macs.empty()) return;

    const std::string targetToken = "(" + gw + ")";
    std::istringstream iss(arpAllOut);
    std::string line;
    while (std::getline(iss, line)) {
        if (line.find(targetToken) != std::string::npos) {
            appendUnique(macs, extractArpMac(line));
        }
    }
}

std::string hmacSha256Hex(const std::string &body)
{
    unsigned char digest[CC_SHA256_DIGEST_LENGTH] = {0};
    CCHmac(kCCHmacAlgSHA256,
           DeskmonGatewayMac::kHmacKey, std::strlen(DeskmonGatewayMac::kHmacKey),
           body.data(), body.size(), digest);

    static constexpr char hexChars[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(CC_SHA256_DIGEST_LENGTH * 2);
    for (unsigned char b : digest) {
        hex.push_back(hexChars[(b >> 4) & 0x0F]);
        hex.push_back(hexChars[b & 0x0F]);
    }
    return hex;
}

bool ensureRootDirectory(const char *path)
{
    // Caller installs /Library/Application Support/Pranala/Deskmon, ensure intermediate dirs safely if needed
    std::string current;
    std::istringstream iss(path);
    std::string segment;
    while (std::getline(iss, segment, '/')) {
        if (segment.empty()) {
            current = "/";
            continue;
        }
        if (current != "/") current += "/";
        current += segment;
        mkdir(current.c_str(), 0755);
    }
    chmod(path, 0755);
    chown(path, 0, 0);
    struct stat st{};
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

} // namespace

int main()
{
    std::vector<std::string> gws = parseRouteGateways(
        runBinary("/sbin/route", {"-n", "get", "default"}));

    std::string netstatOut = runBinary("/usr/sbin/netstat", {"-rn", "-f", "inet"});
    for (const auto &gw : parseNetstatGateways(netstatOut)) {
        appendUnique(gws, gw);
    }

    std::vector<std::string> macs;
    appendNetstatArpMacs(netstatOut, gws, macs);

    if (macs.empty() && !gws.empty()) {
        std::string arpAll = runBinary("/usr/sbin/arp", {"-an"});
        for (const auto &gw : gws) {
            appendArpCacheMacsForGateway(gw, arpAll, macs);
            if (!macs.empty()) break;
        }
    }

    if (macs.empty() && !gws.empty()) {
        for (const auto &gw : gws) {
            runBinary("/sbin/ping", {"-c", "1", "-W", "300", gw});
        }
        netstatOut = runBinary("/usr/sbin/netstat", {"-rn", "-f", "inet"});
        appendNetstatArpMacs(netstatOut, gws, macs);
        if (macs.empty()) {
            const std::string arpAll = runBinary("/usr/sbin/arp", {"-an"});
            for (const auto &gw : gws) {
                appendArpCacheMacsForGateway(gw, arpAll, macs);
            }
        }
    }

    std::string joinedMacs;
    for (size_t i = 0; i < macs.size(); ++i) {
        if (i > 0) joinedMacs.push_back(',');
        joinedMacs += macs[i];
    }

    const long long nowEpoch = static_cast<long long>(std::time(nullptr));
    const std::string body = std::string(DeskmonGatewayMac::kTokenVersion)
        + "|" + std::to_string(nowEpoch)
        + "|" + joinedMacs;
    const std::string payload = body + "|" + hmacSha256Hex(body) + "\n";

    if (!ensureRootDirectory(DeskmonGatewayMac::kMacHelperDir)) {
        return 1;
    }

    const int fd = open(DeskmonGatewayMac::kMacHelperTempDataPath,
                        O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644);
    if (fd < 0) {
        return 1;
    }
    fchmod(fd, 0644);
    fchown(fd, 0, 0);

    size_t totalWritten = 0;
    while (totalWritten < payload.size()) {
        const ssize_t w = write(fd, payload.data() + totalWritten, payload.size() - totalWritten);
        if (w <= 0) {
            close(fd);
            unlink(DeskmonGatewayMac::kMacHelperTempDataPath);
            return 1;
        }
        totalWritten += static_cast<size_t>(w);
    }
    close(fd);

    if (rename(DeskmonGatewayMac::kMacHelperTempDataPath, DeskmonGatewayMac::kMacHelperDataPath) != 0) {
        unlink(DeskmonGatewayMac::kMacHelperTempDataPath);
        return 1;
    }

    return 0;
}
