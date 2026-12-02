#ifndef GATEWAYMACTOKEN_H
#define GATEWAYMACTOKEN_H

namespace DeskmonGatewayMac {

inline constexpr const char *kMacHelperDir = "/Library/Application Support/Pranala/Deskmon";
inline constexpr const char *kMacHelperBinaryPath = "/Library/Application Support/Pranala/Deskmon/deskmon-mac-helper";
inline constexpr const char *kMacHelperDataPath = "/Library/Application Support/Pranala/Deskmon/gateway_macs.dat";
inline constexpr const char *kMacHelperTempDataPath = "/Library/Application Support/Pranala/Deskmon/.gateway_macs.tmp";
inline constexpr const char *kMacHelperPlistLabel = "com.pranala.deskmon.gatewaymac";
inline constexpr const char *kMacHelperPlistPath = "/Library/LaunchDaemons/com.pranala.deskmon.gatewaymac.plist";

inline constexpr const char *kTokenVersion = "v1";
inline constexpr long long kTokenMaxAgeSecs = 180;
inline constexpr long long kTokenMaxFutureSkewSecs = 60;
inline constexpr const char *kHmacKey = "PranalaDeskmon::GatewayMac::v1::8f3c91a4d7e2b5064c19a8f0e3d2b715";

} // namespace DeskmonGatewayMac

#endif // GATEWAYMACTOKEN_H
