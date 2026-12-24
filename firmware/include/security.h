// Dayspeck Bedside Display — Device credentials
// One per-device password protects the setup access point and the web UI / OTA updates.

#ifndef SECURITY_H
#define SECURITY_H

#include <Arduino.h>

#define ADMIN_USER          "admin"
#define PASSWORD_MIN_LEN    8     // WPA2 minimum
#define PASSWORD_MAX_LEN    63    // WPA2 maximum

// Password chosen by the user (config.json "auth.password"); empty = use the device default
extern String adminPassword;

// This device's own default password (config.json "auth.defaultPassword"): random, made on the first boot
// without one. Shown on the OLED with the setup access point and for a few seconds after connecting.
extern String defaultPassword;

// A new random default password: 10 characters that are easy to tell apart on the OLED
String randomPassword();

// The default password of older firmware, "moto" and the chip ID: everyone nearby can work it out from the MAC
// address. Only for the OTA bridge, which may find the settings of such a firmware.
String legacyDefaultPassword();

// Password currently in force: adminPassword, or the device default when unset
String effectivePassword();

bool adminPasswordIsDefault();

#endif // SECURITY_H
