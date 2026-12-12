// Hardware-independent timing decisions for Wi-Fi setup.
#ifndef WIFI_POLICY_H
#define WIFI_POLICY_H
#include <stdint.h>

enum class WifiAttempt : uint8_t { Idle, Automatic, User };

inline bool wifiElapsed(uint32_t now, uint32_t since, uint32_t duration) {
    return static_cast<uint32_t>(now - since) >= duration;
}
inline bool wifiStartAutomatic(bool hasSsid, bool apClient, uint32_t now, uint32_t last, uint32_t interval) {
    return hasSsid && !apClient && wifiElapsed(now, last, interval);
}
inline bool wifiStopAttempt(WifiAttempt attempt, bool apClient, uint32_t now, uint32_t start, uint32_t window) {
    return attempt != WifiAttempt::Idle &&
        (wifiElapsed(now, start, window) || (attempt == WifiAttempt::Automatic && apClient));
}
#endif
