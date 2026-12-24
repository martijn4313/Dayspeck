// Dayspeck Bedside Display — Device credentials

#include "security.h"

String adminPassword = "";
String defaultPassword = "";

String randomPassword() {
    static const char ALPHABET[] = "abcdefghijkmnpqrstuvwxyz23456789";   // 32: no l, o, 0 or 1
    String pw;
    for (int i = 0; i < 10; i++) {
        delayMicroseconds(50);   // let the hardware generator gather new noise
        pw += ALPHABET[RANDOM_REG32 & 31];
    }
    return pw;
}

String legacyDefaultPassword() {
    char buf[16];
    snprintf(buf, sizeof(buf), "moto%06x", (unsigned int)(ESP.getChipId() & 0xFFFFFF));
    return String(buf);
}

String effectivePassword() {
    if (adminPassword.length() > 0) return adminPassword;
    return defaultPassword.length() > 0 ? defaultPassword : legacyDefaultPassword();
}

bool adminPasswordIsDefault() {
    return adminPassword.length() == 0;
}
