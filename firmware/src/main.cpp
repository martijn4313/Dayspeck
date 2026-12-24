// Dayspeck Bedside Display — Main Entry Point
// PlatformIO project for ESP-01 (ESP8266) + SSD1306 OLED
// Rewritten: Event driven architecture, non-blocking, reliable timing

#include <Arduino.h>
#include <time.h>
#include <ESP8266WiFi.h>
#include <ESP8266mDNS.h>
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <ESP8266HTTPUpdateServer.h>

#include "config.h"
#include "app_state.h"
#include "motologic.h"   // direct include so PlatformIO links the library (headers in firmware/include are not scanned)
#include "bitmaps.h"
#include "display.h"
#include "weather.h"
#include "touch.h"
#include "webserver.h"
#include "security.h"
#include "ota.h"
#include "energy.h"
#include "multi.h"
#include "json_io.h"
#include "scenes.h"
#include <sys/time.h>

// Display object
Adafruit_SSD1306 display(OLED_WIDTH, OLED_HEIGHT);

// HTTP Update Server
ESP8266HTTPUpdateServer httpUpdater;

// System state - single source of truth (shared via app_state.h)
SystemState state = {};

std::vector<SsidLocation> ssidLocations;

// Configuration from JSON
float configLat = 51.5074;  // Default: London
float configLon = -0.1278;

// Location source flags
bool manualConfigPresent = false;   // config.json defines a location
bool manualLocation = false;        // user picked a location in the web UI
bool ssidBasedLocation = false;
static float baseLat, baseLon;      // the location without a network of its own (config.json, or the default)

// Display options (loaded from config.json)
int  previewHr = DEFAULT_PREVIEW_HR;
bool displayDimAtNight = true;
int  displayNightBrightness = DEFAULT_NIGHT_BRIGHTNESS_PCT;
int  displaySleepMinutes = 0;
int  quietStartHr = -1;
int  quietEndHr = -1;
bool displayAlwaysSleep = false;
bool displayTouchEnabled = true;
int  displayCycleSeconds = 0;
// Screens: the rider set by default (the web UI has a kids preset)
ScreenList screensTap  = { { SCREEN_RIDE, SCREEN_RIDE_OTHER }, 2 };
ScreenList screensHold = { { SCREEN_WEEK, SCREEN_HOURS, SCREEN_CLOCK }, 3 };
int  screensReturnSeconds = DEFAULT_SCREENS_RETURN_SEC;
String displayLanguage = "en";
String locationName;
String deviceName;   // set in setup(): from config.json, or a new dayspeck-xxxx

// WiFi configuration (loaded from config.json)
String wifiSsid = WIFI_SSID;  // Default to compile-time values
String wifiPassword = WIFI_PASS;

// Show connection details once per boot, after the first successful connection.
static bool bootInfoPending = true;
static bool bootInfoVisible = false;
static unsigned long bootInfoStartMs = 0;
static constexpr unsigned long BOOT_INFO_DURATION_MS = 5000UL;

// Weather API configuration (loaded from config.json)
String weatherApiUrl = DEFAULT_WEATHER_API_URL;
String weatherModel = DEFAULT_WEATHER_MODEL;
String weatherUnits = DEFAULT_WEATHER_UNITS;
bool weatherDebug = DEFAULT_WEATHER_DEBUG;

#define WIFI_AP_DELAY_FIRST_MS    0UL        // no network saved: setup immediately
#define WIFI_AP_DELAY_SAVED_MS    90000UL    // a saved network at power-on: give it 90 s
#define WIFI_AP_DELAY_OUTAGE_MS   300000UL   // lost a working connection: AP only after 5 min
#define WIFI_STA_RETRY_INTERVAL_MS 30000UL   // AP up: retry the saved network this often (if nobody is connected to the AP)
#define WIFI_STA_RETRY_WINDOW_MS   15000UL   // ...for this long
#define WIFI_USER_ATTEMPT_MS       30000UL
#define WIFI_CHANGE_RESPONSE_MS    1000UL
#define WIFI_AP_RETRY_MS           10000UL
#define AP_SSID                   "Dayspeck"
#define MIN_VALID_EPOCH           1600000000L // anything earlier means NTP has not synced


/**
 * Rollover-safe timing check (unsigned subtraction handles millis() wrap at 49 days)
 */
bool intervalPassed(unsigned long lastRun, unsigned long interval) {
    return intervalElapsed(millis(), lastRun, interval);
}


/**
 * Read a [startHour, hours] ride window from config, ignoring invalid values
 */
static void loadWindow(JsonVariantConst v, RideWindow &w) {
    if (!v.is<JsonArrayConst>() || v.size() < 2) return;
    int start = v[0] | -1;
    int hours = v[1] | 0;
    if (start >= 0 && start < 24 && hours >= 1 && hours <= 12) {
        w.startHour = (uint8_t)start;
        w.hours = (uint8_t)hours;
    }
}

static __attribute__((noinline)) void cfgFloat(JsonObjectConst o, const char* k, float& dst) {
    JsonVariantConst v = o[k];
    if (v.is<float>()) dst = v.as<float>();
}
static __attribute__((noinline)) void cfgBool(JsonObjectConst o, const char* k, bool& dst) {
    JsonVariantConst v = o[k];
    if (v.is<bool>()) dst = v.as<bool>();
}
static __attribute__((noinline)) void cfgInt(JsonObjectConst o, const char* k, int& dst, int lo, int hi) {
    JsonVariantConst v = o[k];
    if (v.is<int>()) dst = constrain(v.as<int>(), lo, hi);
}
static __attribute__((noinline)) void cfgStr(JsonObjectConst o, const char* k, String& dst) {
    JsonVariantConst v = o[k];
    if (v.is<const char*>()) dst = v.as<const char*>();
}

/**
 * Load config from LittleFS. Missing or invalid files leave the defaults in place.
 */
void loadConfig() {
    // Recover from an interrupted atomic save (see webserver.cpp: updateConfig)
    if (!LittleFS.exists("/config.json") && LittleFS.exists("/config.tmp")) {
        LittleFS.rename("/config.tmp", "/config.json");
    }

    File file = LittleFS.open("/config.json", "r");
    if (!file) {
        logMessage("config.json not found, using defaults");
        return;
    }

    JsonDocument doc;
    DeserializationError error = parseJsonStream(doc, file);
    file.close();
    if (error) {
        char buf[64];
        snprintf(buf, sizeof(buf), "config.json invalid (%s), using defaults", error.c_str());
        logMessage(buf);
        return;
    }

    JsonObjectConst root = doc.as<JsonObjectConst>();

    // WiFi credentials
    JsonObjectConst wifi = root["wifi"];
    if (!wifi.isNull() && (wifi["ssid"] | "")[0] != '\0') {
        cfgStr(wifi, "ssid", wifiSsid);
        cfgStr(wifi, "password", wifiPassword);
    }

    // Admin / setup AP password (empty or invalid = device default)
    JsonObjectConst auth = root["auth"];
    if (!auth.isNull()) {
        String pw;
        cfgStr(auth, "password", pw);
        if (pw.length() >= PASSWORD_MIN_LEN && pw.length() <= PASSWORD_MAX_LEN) {
            adminPassword = pw;
        }
        String dflt;
        cfgStr(auth, "defaultPassword", dflt);
        if (dflt.length() >= PASSWORD_MIN_LEN && dflt.length() <= PASSWORD_MAX_LEN) {
            defaultPassword = dflt;
        }
    }

    // Location
    if (root["lat"].is<float>() && root["lon"].is<float>()) {
        configLat = root["lat"];
        configLon = root["lon"];
        manualConfigPresent = true;
    }
    cfgBool(root, "manualLocation", manualLocation);
    cfgStr(root, "locationName", locationName);
    {
        String name;
        cfgStr(root, "hostname", name);
        name.toLowerCase();
        if (hostnameValid(name.c_str())) deviceName = name;
    }

    // Config schema version (see CONFIG_VERSION in config.h)
    int version = root["version"] | 0;
    if (version > CONFIG_VERSION) {
        logMessage("config.json is from a newer firmware, some settings may be ignored");
    }

    // Thresholds
    JsonObjectConst th = root["thresholds"];
    if (!th.isNull()) {
        cfgFloat(th, "maxRainMm", maxRainMm);
        cfgFloat(th, "maxWindKmh", maxWindKmh);
        cfgFloat(th, "minTempC", minTempC);
        cfgFloat(th, "warnWindKmh", warnWindKmh);
        cfgFloat(th, "rainProbPct", rainProbPct);
    }

    // Kids outfit limits: all or nothing, and only when they go from warm to cold
    JsonObjectConst o = root["kids"];
    if (!o.isNull()) {
        KidsLimits k = kidsLimits;
        cfgFloat(o, "hotFromC", k.hotFromC);
        cfgFloat(o, "shortsFromC", k.shortsFromC);
        cfgFloat(o, "sweaterBelowC", k.sweaterBelowC);
        cfgFloat(o, "coatBelowC", k.coatBelowC);
        cfgFloat(o, "freezeBelowC", k.freezeBelowC);
        cfgFloat(o, "windyGustKmh", k.windyGustKmh);
        if (kidsLimitsValid(k)) kidsLimits = k;
        else logMessage("config.json: the kids limits are not ordered from warm to cold, using the defaults");
        cfgInt(o, "dinnerHour", kidsDinnerHour, KIDS_DINNER_MIN_HR, KIDS_DINNER_MAX_HR);
        cfgBool(o, "nightColumn", kidsNightColumn);
        cfgBool(o, "umbrella", kidsUmbrella);
        if (o["evening"].is<const char*>()) kidsSunsetColumn = strcmp(o["evening"].as<const char*>(), "sunset") == 0;

        // Countdowns: [{"date": "YYYY-MM-DD", "initial": "A"}], the holidays and the range in sleeps
        if (o["birthdays"].is<JsonArrayConst>()) {
            size_t i = 0;
            for (JsonObjectConst b : o["birthdays"].as<JsonArrayConst>()) {
                if (i >= KIDS_MAX_BIRTHDAYS) break;
                KidsBirthday kb = {};
                if (parseIsoDate(b["date"] | "", kb.year, kb.month, kb.day)) {
                    kb.initial = kidsInitial(b["initial"] | "");
                    kidsBirthdays[i++] = kb;
                }
            }
        }
        const char* const HOLIDAY_KEYS[] = { "halloween", "sinterklaas", "christmas", "intocht" };
        const int HOLIDAY_KINDS[] = { KIDS_EVENT_HALLOWEEN, KIDS_EVENT_SINTERKLAAS, KIDS_EVENT_CHRISTMAS,
                                      KIDS_EVENT_INTOCHT };
        for (int i = 0; i < 4; i++) {
            JsonVariantConst hv = o[HOLIDAY_KEYS[i]];
            if (!hv.is<bool>()) continue;
            if (hv.as<bool>()) kidsHolidays |= KIDS_HOLIDAY(HOLIDAY_KINDS[i]);
            else kidsHolidays &= ~KIDS_HOLIDAY(HOLIDAY_KINDS[i]);
        }
        KidsDate j = {};
        if (parseIsoDate(o["journaal"] | "", j.year, j.month, j.day)) kidsJournaal = j;
        cfgInt(o, "countdownDays", kidsCountdownDays, 1, KIDS_MAX_COUNTDOWN_DAYS);
    }

    // Ride windows: [start hour, length in hours]
    loadWindow(root["wd_am"], weekdayAM);
    loadWindow(root["wd_pm"], weekdayPM);
    loadWindow(root["we_am"], weekendAM);
    loadWindow(root["we_pm"], weekendPM);

    // Display options
    cfgInt(root, "previewHr", previewHr, 0, 24);
    JsonObjectConst d = root["display"];
    bool hasScreens = false;
    if (!d.isNull()) {
        cfgBool(d, "dimAtNight", displayDimAtNight);
        cfgInt(d, "nightBrightness", displayNightBrightness, 1, 100);
        cfgInt(d, "sleepMinutes", displaySleepMinutes, 0, 600);
        cfgInt(d, "quietStart", quietStartHr, -1, 23);
        cfgInt(d, "quietEnd", quietEndHr, -1, 23);
        cfgBool(d, "alwaysSleep", displayAlwaysSleep);
        cfgBool(d, "touchEnabled", displayTouchEnabled);
        if (d["cycleSeconds"].is<int>()) {
            int secs = d["cycleSeconds"];
            displayCycleSeconds = (secs >= 2) ? constrain(secs, 2, 3600) : 0;   // 0 = off; 1 s would be a flicker
        }
        JsonObjectConst screens = d["screens"];
        if (!screens.isNull()) {
            hasScreens = true;
            auto readList = [](JsonVariantConst v, ScreenList &out) {
                out.count = 0;
                if (v.isNull()) return true;                  // no hold list: a long press acts as a tap
                if (!v.is<JsonArrayConst>()) return false;
                for (JsonVariantConst e : v.as<JsonArrayConst>()) {
                    int id = screenFromName(e | "");
                    if (id < 0 || out.count >= MAX_SCREEN_SLOTS) return false;
                    out.ids[out.count++] = (uint8_t)id;
                }
                return true;
            };
            ScreenList tap = {}, hold = {};
            if (readList(screens["tap"], tap) && readList(screens["hold"], hold) && screenListsValid(tap, hold)) {
                screensTap = tap;
                screensHold = hold;
            } else {
                logMessage("config.json: display.screens is not valid, using the default screens");
            }
            cfgInt(screens, "returnSeconds", screensReturnSeconds, 0, 3600);
        }
        String lang;
        cfgStr(d, "language", lang);
        if (lang == "en" || lang == "nl") displayLanguage = lang;
    }
    if (!hasScreens && !o.isNull()) {
        // A config from the former kids firmware (only it wrote "kids"): keep showing the kids screens
        screensTap = ScreenList{ { SCREEN_WEATHER, SCREEN_CLOTHES, SCREEN_COUNTDOWN }, 3 };
        screensHold = ScreenList{ { SCREEN_REPORT }, 1 };
    }
    if (!displayTouchEnabled && displayAlwaysSleep) {
        displayAlwaysSleep = false;   // nothing could wake the screen again
        logMessage("config.json: display.alwaysSleep needs the touch sensor, ignored");
    }

    // Weather API config
    {
        String model;
        cfgStr(root, "weatherModel", model);
        if (model == "best_match" || model == "knmi_seamless") weatherModel = model;
    }
    cfgStr(root, "weatherApiUrl", weatherApiUrl);
    cfgStr(root, "energyUrl", energyUrl);
    cfgStr(root, "weatherUnits", weatherUnits);
    cfgBool(root, "weatherDebug", weatherDebug);

    // Pull updates
    JsonObjectConst ota = root["ota"];
    if (!ota.isNull()) {
        cfgStr(ota, "url", otaServerUrl);
        cfgBool(ota, "autoCheck", otaAutoCheck);
    }

    // Multi-device row configuration
    JsonObjectConst m = root["multi"];
    if (!m.isNull()) {
        multiRole = multiRoleFromName(m["role"] | "off");
        if (m["key"].is<const char*>()) {
            String k = m["key"].as<const char*>();
            if (k.length() == 0 || multiKeyValid(k.c_str())) multiKey = k;
        }
        multiMemberCount = 0;
        if (m["members"].is<JsonArrayConst>()) {
            for (JsonObjectConst item : m["members"].as<JsonArrayConst>()) {
                if (multiMemberCount >= MULTI_MAX_DEVICES) break;
                uint32_t id = 0;
                if (!multiParseId(item["id"] | "", id)) continue;
                bool dup = false;
                for (uint8_t j = 0; j < multiMemberCount; j++) {
                    if (multiMembers[j].id == id) { dup = true; break; }
                }
                if (dup) continue;
                multiMembers[multiMemberCount].id = id;
                snprintf(multiMembers[multiMemberCount].name, sizeof(multiMembers[multiMemberCount].name),
                         "%s", item["name"] | "");
                multiMemberCount++;
            }
        }
    }

    // SSID locations
    if (root["ssidLocations"].is<JsonArrayConst>()) {
        ssidLocations.clear();
        for (JsonObjectConst item : root["ssidLocations"].as<JsonArrayConst>()) {
            SsidLocation loc;
            loc.ssid = item["ssid"] | "";
            loc.lat = item["lat"];
            loc.lon = item["lon"];
            ssidLocations.push_back(loc);
        }
    }
}


/**
 * Initialize display with graceful failure
 */
bool initDisplay() {
    if (display.begin(SSD1306_SWITCHCAPVCC, OLED_I2C_ADDR)) {
        display.setRotation(2);  // Flip display 180 degrees since screen is mounted upside down
        display.clearDisplay();
        showFrame(display);
        return true;
    }
    return false;
}


/**
 * Demo mode (web UI, Display card): about a minute and a half of the screens and their animations with made-up weather,
 * so you can see the rain, snow, gusts, leaves, confetti and the report blowing away without waiting for the
 * weather. The real forecast is left alone; a touch stops it.
 */
struct DemoScene {
    uint8_t screen;
    uint8_t seconds;
    char    rating;      // RIDE_*
    int8_t  tempC;
    uint8_t windKmh, gustKmh;
    uint8_t rainTenthMm;
    uint8_t condition;   // WEATHER_*
    uint8_t code;        // WMO weather code
    bool    night;
    uint8_t countdown;   // 0 = none, 1 = a birthday in 6 sleeps, 2 = Christmas is today
    bool    blowAway;    // the scene ends with the report blowing away
};
static const DemoScene DEMO_SCENES[] = {
    { SCREEN_RIDE,         5, RIDE_GOOD,    18, 12, 18,  0, WEATHER_CLEAR,  1, false, 0, false },   // a good day
    { SCREEN_RIDE,         6, RIDE_CAUTION,  9, 20, 30, 12, WEATHER_RAIN,  63, false, 0, false },   // rain
    { SCREEN_RIDE,         5, RIDE_DONT,    12,  4,  8, 80, WEATHER_RAIN,  65, false, 0, false },   // a downpour, no wind
    { SCREEN_RIDE,         6, RIDE_DONT,    10, 80, 100, 60, WEATHER_RAIN, 82, false, 0, false },   // driving rain in a gale
    { SCREEN_RIDE,         5, RIDE_DONT,    -2, 15, 25,  6, WEATHER_SNOW,  73, false, 0, false },   // snow
    { SCREEN_RIDE,         7, RIDE_DONT,     8, 45, 70,  0, WEATHER_WIND,   3, true,  0, false },   // a stormy autumn night
    { SCREEN_VILLAGE,      5, RIDE_CAUTION, 14,  6, 10,  8, WEATHER_RAIN,  51, false, 0, false },   // kids home, drizzle
    { SCREEN_VILLAGE,      6, RIDE_DONT,    11, 40, 60, 50, WEATHER_RAIN,  95, false, 0, false },   // slanting rain and lightning
    { SCREEN_VILLAGE,      7, RIDE_GOOD,    11, 30, 55,  0, WEATHER_WIND,   2, false, 0, false },   // leaves
    { SCREEN_VILLAGE,      6, RIDE_GOOD,     6,  8, 12,  0, WEATHER_CLEAR,  1, true,  0, false },   // a calm evening
    { SCREEN_WEATHER,      6, RIDE_GOOD,    11, 30, 55,  0, WEATHER_WIND,   2, false, 0, false },
    { SCREEN_CLOTHES,      5, RIDE_GOOD,    11, 30, 55,  0, WEATHER_WIND,   2, false, 0, false },
    { SCREEN_COUNTDOWN,    4, RIDE_GOOD,    11, 10, 15,  0, WEATHER_CLEAR,  1, false, 1, false },
    { SCREEN_COUNTDOWN,    5, RIDE_GOOD,    11, 10, 15,  0, WEATHER_CLEAR,  1, false, 2, false },   // confetti
    { SCREEN_REPORT,       5, RIDE_GOOD,    11, 30, 65,  0, WEATHER_WIND,   2, false, 0, true  },   // blows away
    { SCREEN_HOURS,        4, RIDE_GOOD,    11, 20, 30,  0, WEATHER_CLEAR,  2, false, 0, false },
    { SCREEN_RIDE_HOURS,   4, RIDE_GOOD,    11, 20, 30,  0, WEATHER_CLEAR,  2, false, 0, false },
    { SCREEN_CAT,          5, RIDE_GOOD,    11, 20, 30,  0, WEATHER_CLEAR,  2, false, 0, false },
    { SCREEN_WEEK,         4, RIDE_GOOD,    11, 20, 30,  0, WEATHER_CLEAR,  2, false, 0, false },
    { SCREEN_CLOCK,        4, RIDE_GOOD,    11, 20, 30,  0, WEATHER_CLEAR,  2, false, 0, false },
    { SCREEN_MOON,         4, RIDE_GOOD,    11, 20, 30,  0, WEATHER_CLEAR,  2, true,  0, false },
    { SCREEN_AQUARIUM,     8, RIDE_GOOD,    22, 10, 15,  0, WEATHER_CLEAR,  1, false, 0, false },
    // Spanned scenes shown only when acting as Leader of a multi-device row
    { SCREEN_SPAN_BOTH,    6, RIDE_GOOD,    14, 20, 30,  0, WEATHER_CLEAR,  2, false, 0, false },
    { SCREEN_SPAN_CLOCK,   5, RIDE_GOOD,    14, 20, 30,  0, WEATHER_CLEAR,  2, false, 0, false },
    { SCREEN_SPAN_WEATHER, 6, RIDE_GOOD,    11, 30, 55, 12, WEATHER_RAIN,  63, false, 0, false },
    { SCREEN_SPAN_TRAIN,  13, RIDE_GOOD,    14, 20, 30,  0, WEATHER_CLEAR,  2, false, 0, false },
};
#define DEMO_BASE_COUNT 22
#define DEMO_ALL_COUNT  (sizeof(DEMO_SCENES) / sizeof(DEMO_SCENES[0]))
#define DEMO_HOURS 36

static struct {
    bool          active;
    bool          repeat;
    bool          blown;          // the report of this scene has blown away
    uint8_t       scene;
    unsigned long sceneStartMs;
} demo = {};
static HourSlice demoHours[DEMO_HOURS];
static WeatherDemo demoWeather = {};

static const DemoScene& demoScene() {
    return DEMO_SCENES[demo.scene];
}

static size_t demoSceneCount() {
    return (multiRole == MULTI_ROLE_LEADER && multiLeaderCount() >= 2) ? DEMO_ALL_COUNT : DEMO_BASE_COUNT;
}

static int desiredContrast() {
    bool touched = !intervalPassed(state.lastActivityMs, 30000UL);
    return (state.isNight && displayDimAtNight && !touched)
           ? contrastForPercent(displayNightBrightness) : DAY_CONTRAST;
}

static void applyContrast(uint8_t contrast) {
    static int applied = -1;
    if ((int)contrast != applied) {
        display.ssd1306_command(SSD1306_SETCONTRAST);
        display.ssd1306_command(contrast);
        applied = contrast;
    }
}

static void setDisplayPower(bool off) {
    if (off != state.displayOff) {
        state.displayOff = off;
        display.ssd1306_command(off ? SSD1306_DISPLAYOFF : SSD1306_DISPLAYON);
        if (!off) state.displayDirty = true;
    }
}

/**
 * Update day/night state from NTP time and the forecast's sunrise/sunset.
 * Without synced time it assumes day rather than guessing from a bogus clock.
 */
void updateDayNight() {
    uint8_t idSlot = 0;
    if (multiIdentifyActive(idSlot)) {
        applyContrast(DAY_CONTRAST);
        return;
    }
    if (multiFollowerSynced()) {
        applyContrast(multiFollowerState().contrast);
        return;
    }

    static unsigned long lastCheckMs = 0;
    if (!intervalPassed(lastCheckMs, 1000)) return;
    lastCheckMs = millis();

    time_t now = time(nullptr);
    state.timeSynced = (now > MIN_VALID_EPOCH);

    bool night = false;
    if (state.timeSynced) {
        if (sunriseTime > 0 && sunsetTime > 0) {
            night = isNightAt((long)now, (long)sunriseTime, (long)sunsetTime);
        } else {
            int hour = localHour();
            night = (hour >= 21 || hour < 6);
        }
    }

    if (demo.active) night = demoScene().night;
    if (night != state.isNight) {
        state.isNight = night;
        state.displayDirty = true;
    }

    // Dimmer at night (this is a bedside display), but full brightness for 30 s after a touch.
    // Not the library's dim(): that sets contrast 0, which is completely dark on some panels.
    applyContrast((uint8_t)desiredContrast());

    // After previewHr the default view is tomorrow; a tap flips it relative to that default
    bool preview = state.timeSynced && previewHr < 24 && localHour() >= previewHr;
    if (preview != state.previewActive) {
        state.previewActive = preview;
        state.displayDirty = true;
    }
}


/**
 * Main render function - draws the primary view into the buffer
 */
static int currentScreen() {
    if (demo.active) return demoScene().screen;
    return screenAt(state.screen, screensTap, screensHold);
}

// The ride screens: the default day is today, or tomorrow after previewHr; "rideOther" is the other one
static bool rideShowsTomorrow() {
    return (currentScreen() == SCREEN_RIDE_OTHER) != state.previewActive;
}

// Tonight's moon; the demo has a moon of its own, and without the clock it stays the plain crescent (-1)
static float moonNow() {
    if (demo.active) return 0.35f;
    return state.timeSynced ? moonPhase((uint32_t)time(nullptr)) : -1.0f;
}

static int localMinuteNow() {
    return (int)((time(nullptr) + utcOffsetSeconds) % 86400 / 60);
}

// What moves in the village: the windows by the clock, smoke from the chimneys when it is cold enough for a fire,
// the moon's phase and lightning in a thunderstorm
static void updateVillageLife(const WeatherData& w) {
    VillageLife& v = villageLife;
    v.active = true;
    v.windows = state.isNight ? VILLAGE_WINDOWS : 0;
    if (!demo.active && state.timeSynced && timezoneKnown()) {
        SunPath sun = sunPath((long)time(nullptr), (long)sunriseTime, (long)sunsetTime, utcOffsetSeconds);
        int minute = localMinuteNow();
        v.windows = (uint8_t)villageWindows(state.isNight, sun.valid && sun.night ? (minute - sun.fromMinute + 1440) % 1440 : -1,
                                            minute);
    }
    v.smoke = w.tempC < VILLAGE_SMOKE_BELOW_C;
    v.thunder = w.code >= 95;
    v.moonPhase = moonNow();
    v.south = configLat < 0;
    v.frame = millis() / RAIN_FRAME_INTERVAL;
}

void renderDisplay() {
    WeatherData weather = getCurrentWeather();
    updateVillageLife(weather);

    char rating = rideShowsTomorrow() ? getTomorrowRating() : getTodayRating();
    char badgeType = 0;   // unknown rating: ring only
    if (rating == RIDE_GOOD) badgeType = BADGE_CHECK;
    else if (rating == RIDE_CAUTION) badgeType = BADGE_WARN;
    else if (rating == RIDE_DONT) badgeType = BADGE_X;

    // Temperature (the API is always metric; convert for display)
    char tempStr[8];
    if (weatherUnits == "imperial") {
        snprintf(tempStr, sizeof(tempStr), "%dF", (int)lroundf(weather.tempC * 9.0f / 5.0f + 32.0f));
    } else {
        snprintf(tempStr, sizeof(tempStr), "%dC", (int)lroundf(weather.tempC));   // whole: never "-0C"
    }

    renderPrimaryView(display, badgeType, state.isNight, weather.condition,
                     (weather.condition == WEATHER_RAIN ? 2 :
                      weather.condition == WEATHER_SNOW ? 1 : 0),
                     (int)weather.windKmh, tempStr, weather.trend, weather.precipMm);
}

// Temperature as shown on the kids screens (the API is always metric)
static int kidsShownTemp(float tempC) {
    if (isnan(tempC)) return 0;
    return (int)lroundf(weatherUnits == "imperial" ? tempC * 9.0f / 5.0f + 32.0f : tempC);
}

static bool nightAt(time_t t) {
    if (sunriseTime > 0 && sunsetTime > 0) return isNightAt((long)t, (long)sunriseTime, (long)sunsetTime);
    int h = localHourOf(t);
    return h >= 21 || h < 6;
}

// Sun, setting sun or moon at a moment (without sunrise and sunset: by the hour)
static int lightOf(time_t t) {
    if (sunriseTime > 0 && sunsetTime > 0) return lightAt((long)t, (long)sunriseTime, (long)sunsetTime);
    return nightAt(t) ? KIDS_LIGHT_DARK : KIDS_LIGHT_DAY;
}

/**
 * Kids variant: the nearest birthday or holiday within range, from the local date (none until the clock is set)
 */
static KidsCountdown kidsCountdownNow() {
    KidsCountdown none = {};
    if (demo.active) {
        if (demoScene().countdown == 1) return KidsCountdown{ true, KIDS_EVENT_BIRTHDAY, 6, 5, 'E' };
        if (demoScene().countdown == 2) return KidsCountdown{ true, KIDS_EVENT_CHRISTMAS, 0, 0, 0 };
        return none;
    }
    if (!state.timeSynced || !timezoneKnown()) return none;
    struct tm t = {};
    time_t local = time(nullptr) + utcOffsetSeconds;
    gmtime_r(&local, &t);
    return nextKidsCountdown(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, kidsBirthdays, KIDS_MAX_BIRTHDAYS,
                             kidsHolidays, kidsCountdownDays, kidsJournaal);
}

/**
 * Kids screens: forecast hours from the current one on (at most `max`), the current hour with the conditions of
 * now, and their local hours. Returns how many.
 */
static size_t kidsHours(KidsHour* hours, int* localHours, size_t max) {
    const HourSlice* slices = nullptr;
    time_t firstEpoch = 0;
    size_t n = getUpcomingHours(slices, firstEpoch);
    size_t count = 0;
    for (; count < n && count < max; count++) {
        const HourSlice& s = slices[count];
        time_t t = firstEpoch + (time_t)count * 3600;
        hours[count] = KidsHour{ (float)s.tempC, s.rainTenthMm / 10.0f, (float)s.gustKmh,
                                 s.code == 255 ? -1 : (int)s.code, nightAt(t + 1800), s.valid, lightOf(t) };
        localHours[count] = localHourOf(t);
    }
    if (count > 0) {
        WeatherData w = getCurrentWeather();
        hours[0] = KidsHour{ w.tempC, w.precipMm, w.gustKmh, w.code, state.isNight, true, lightOf(time(nullptr)) };
    }
    return count;
}

/**
 * Kids screens: the next parts of the day (morning, afternoon, dinner and maybe the night; at most `max`, the
 * current one first) with their outlook. Returns how many.
 */
// Where the kids' evening starts: dinner time, or KIDS_SUNSET_EVENING for the sunset evening
static int kidsEveningStart() {
    return kidsSunsetColumn ? KIDS_SUNSET_EVENING : kidsDinnerHour;
}

static size_t kidsColumns(KidsColumn* cols, KidsPart* parts, size_t max, bool nightColumn) {
    static KidsHour hours[56];
    static int localHours[56];
    size_t count = kidsHours(hours, localHours, 56);
    size_t np = kidsDayParts(localHours, count, parts, max, kidsEveningStart(), nightColumn);
    for (size_t i = 0; i < np; i++) {
        // One number per part, shown on the weather screen and the one the outfit goes by
        KidsOutlook o = kidsPartOutlook(hours, parts[i], kidsLimits);
        int shown = kidsShownPart(parts[i].part, parts[i].now, localHours[0], kidsEveningStart());
        KidsColumn& c = cols[i];
        c = KidsColumn{};
        c.part = shown;
        c.valid = o.valid;
        c.outfit = o.outfit;
        c.weather = o.weather;
        c.light = o.light;
        c.temp = kidsShownTemp((float)o.tempC);
        c.precip = o.precip;
        c.umbrella = o.umbrella && kidsUmbrella;
        c.hours = (uint8_t)kidsPartTimeline(hours, parts[i], kidsLimits, c.hourWeather, c.hourPrecip,
                                            KIDS_MAX_PART_HOURS, c.hourSky);
    }
    return np;
}

/**
 * Kids variant: the next three parts of the day, as outfits or as weather
 */
static bool kidsWeatherMoving = false;   // the weather screen shows rain, snow or changing weather: it animates

// How long the weather screen's time-lapse takes: the time the screen is shown (the demo scene, the cycle time,
// or until it returns home); a screen that stays loops in KIDS_TIMELAPSE_DEFAULT_MS
static unsigned long kidsTimelapseMs() {
    if (demo.active) return (unsigned long)demoScene().seconds * 1000UL;
    if (displayCycleSeconds > 0) return (unsigned long)displayCycleSeconds * 1000UL;
    bool home = state.screen.list == 0 && state.screen.slot == 0;
    if (!home && screensReturnSeconds > 0) return (unsigned long)screensReturnSeconds * 1000UL;
    return KIDS_TIMELAPSE_DEFAULT_MS;
}

void renderKids(bool weather) {
    KidsPart parts[3];
    KidsColumn cols[3];
    size_t np = kidsColumns(cols, parts, 3, kidsNightColumn);
    int nowColumn = -1, nightBefore = -1;
    bool moving = false;
    for (size_t i = 0; i < np; i++) {
        if (parts[i].now) nowColumn = (int)i;
        if (parts[i].afterSleep && i > 0 && nightBefore < 0) nightBefore = (int)i;
        moving |= kidsColumnAnimates(cols[i]);
    }
    kidsWeatherMoving = weather && moving;
    unsigned long shownSince = demo.active ? demo.sceneStartMs : state.screenEnteredMs;
    renderKidsDayStrip(display, cols, np, nowColumn, nightBefore, weather, millis() - shownSince, kidsTimelapseMs());
}

// Multi-device spanned weather cache (shared by Leader rendering and UDP state sync)
static KidsColumn spanCols[MULTI_MAX_DEVICES];
static bool       spanIsNow[MULTI_MAX_DEVICES];
static bool       spanAfterSleep[MULTI_MAX_DEVICES];
static size_t     spanColCount = 0;
static bool       spanWeatherMoving = false;
static bool       spanWeatherReady = false;

static void refreshSpanWeather() {
    if (!state.weatherValid && !demo.active) {
        spanColCount = 0;
        spanWeatherMoving = false;
        spanWeatherReady = false;
        return;
    }
    KidsPart parts[MULTI_MAX_DEVICES];
    spanColCount = kidsColumns(spanCols, parts, MULTI_MAX_DEVICES, kidsNightColumn);
    spanWeatherMoving = false;
    for (size_t i = 0; i < spanColCount; i++) {
        spanIsNow[i] = parts[i].now;
        spanAfterSleep[i] = parts[i].afterSleep && i > 0;
        spanWeatherMoving |= kidsColumnAnimates(spanCols[i]);
    }
    spanWeatherReady = true;
}

static uint8_t activeSpanMode(int screen) {
    if (screen == SCREEN_SPAN_CLOCK) return MULTI_MODE_CLOCK;
    if (screen == SCREEN_SPAN_WEATHER) return MULTI_MODE_WEATHER;
    if (screen == SCREEN_SPAN_BOTH) return MULTI_MODE_BOTH;
    if (screen == SCREEN_SPAN_TRAIN) return MULTI_MODE_TRAIN;
    return MULTI_MODE_NONE;
}

static void syncLeaderState(bool immediate) {
    if (multiRole != MULTI_ROLE_LEADER) return;
    static MultiState st;
    memset(&st, 0, sizeof(st));

    int scr = currentScreen();
    bool blockingView = bootInfoVisible || (!demo.active && !state.wifiConnected &&
        (state.staAttempt == WifiAttempt::User || state.apModeStarted || state.apStartFailed));
    st.mode = blockingView ? MULTI_MODE_NONE : activeSpanMode(scr);

    bool tv = (state.timeSynced && timezoneKnown()) || demo.active;
    if (tv) st.flags |= MULTI_STATE_TIME_VALID;
    if (state.weatherValid || demo.active) st.flags |= MULTI_STATE_WEATHER_OK;
    if (state.isNight) st.flags |= MULTI_STATE_NIGHT;
    if (state.displayOff) st.flags |= MULTI_STATE_DISPLAY_OFF;
    if (displayLanguage == "nl") st.flags |= MULTI_STATE_NL;
    if (weatherUnits == "imperial") st.flags |= MULTI_STATE_FAHRENHEIT;
    st.contrast = (uint8_t)desiredContrast();

    WeatherData cw = getCurrentWeather();
    st.windKmh = (uint8_t)constrain((int)lroundf(cw.windKmh), 0, 255);

    if (state.timeSynced && timezoneKnown()) {
        timeval tvNow = {};
        gettimeofday(&tvNow, nullptr);
        st.epochSec = (uint32_t)tvNow.tv_sec;
        st.subSecMs = (uint16_t)(tvNow.tv_usec / 1000L);
        st.utcOffsetSec = (int32_t)utcOffsetSeconds;
    } else if (demo.active) {
        unsigned long ms = millis();
        st.epochSec = (uint32_t)(1792059300UL + ms / 1000UL);
        st.subSecMs = (uint16_t)(ms % 1000UL);
        st.utcOffsetSec = 0;
    }
    unsigned long shownSince = demo.active ? demo.sceneStartMs : state.screenEnteredMs;
    st.animElapsedMs = (uint32_t)(millis() - shownSince);
    st.timelapseLoopMs = (uint32_t)kidsTimelapseMs();

    if (st.mode == MULTI_MODE_WEATHER || st.mode == MULTI_MODE_BOTH) {
        if (!spanWeatherReady) refreshSpanWeather();
        st.weatherCount = (uint8_t)min(spanColCount, (size_t)MULTI_MAX_DEVICES);
        for (uint8_t i = 0; i < st.weatherCount; i++) {
            const KidsColumn& src = spanCols[i];
            MultiWeatherSlot& dst = st.weather[i];
            dst.part = (uint8_t)src.part;
            dst.weather = (uint8_t)src.weather;
            dst.light = (uint8_t)src.light;
            dst.precip = (uint8_t)src.precip;
            dst.temp = src.valid ? (int8_t)constrain(src.temp, -127, 127) : MULTI_TEMP_INVALID;
            dst.flags = (src.valid ? MULTI_SLOT_VALID : 0) |
                        (spanIsNow[i] ? MULTI_SLOT_NOW : 0) |
                        (spanAfterSleep[i] ? MULTI_SLOT_AFTER_SLEEP : 0);
            uint8_t hc = src.hours > MULTI_MAX_TIMELINE_HOURS ? MULTI_MAX_TIMELINE_HOURS : src.hours;
            dst.hourCount = hc;
            for (uint8_t k = 0; k < hc; k++) {
                size_t si = multiSelectHourIndex(k, hc, src.hours);
                dst.hours[k] = multiPackHour(src.hourSky[si], src.hourPrecip[si], src.hourWeather[si] == KIDS_WEATHER_WIND);
            }
        }
    }
    multiLeaderSetState(st, immediate);
}

void invalidateSpanWeather() {
    spanWeatherReady = false;
    syncLeaderState(true);
}

static bool leaderTileAnimates(int screen) {
    if (screen == SCREEN_SPAN_WEATHER) return spanWeatherMoving;
    if (screen == SCREEN_SPAN_BOTH) {
        uint8_t count = multiRole == MULTI_ROLE_LEADER ? multiLeaderCount() : 1;
        uint8_t clkCount = spanBothClockCount(count);
        uint8_t slot = multiRole == MULTI_ROLE_LEADER ? multiLeaderSlot() : 0;
        return (clkCount == 0 || slot >= clkCount) && spanWeatherMoving;
    }
    return false;
}

static void spanLocalTm(bool& valid, struct tm& t) {
    valid = (state.timeSynced && timezoneKnown()) || demo.active;
    memset(&t, 0, sizeof(t));
    if (state.timeSynced && timezoneKnown()) {
        time_t local = time(nullptr) + utcOffsetSeconds;
        gmtime_r(&local, &t);
    } else if (demo.active) {
        time_t local = (time_t)(1792059300UL + millis() / 1000UL);
        gmtime_r(&local, &t);
    }
}

static void renderSpanClock() {
    bool valid = false;
    struct tm t;
    spanLocalTm(valid, t);
    uint8_t slot = multiRole == MULTI_ROLE_LEADER ? multiLeaderSlot() : 0;
    uint8_t count = multiRole == MULTI_ROLE_LEADER ? multiLeaderCount() : 1;
    renderSpanClockTile(display, slot, count, valid, t.tm_hour, t.tm_min, t.tm_sec, (t.tm_sec % 2) == 0,
                        t.tm_wday, t.tm_mday, t.tm_mon + 1, t.tm_year + 1900, displayLanguage == "nl");
}

static void renderSpanWeather() {
    if (!spanWeatherReady) refreshSpanWeather();
    uint8_t slot = multiRole == MULTI_ROLE_LEADER ? multiLeaderSlot() : 0;
    uint8_t count = multiRole == MULTI_ROLE_LEADER ? multiLeaderCount() : 1;
    unsigned long shownSince = demo.active ? demo.sceneStartMs : state.screenEnteredMs;
    unsigned long elapsed = millis() - shownSince;
    unsigned long loopMs = kidsTimelapseMs();
    if (count <= 1) {
        renderKids(true);
        spanWeatherMoving = kidsWeatherMoving;
        return;
    }
    if (slot < spanColCount) {
        renderSpanWeatherTile(display, spanCols[slot], spanIsNow[slot], spanAfterSleep[slot], elapsed, loopMs);
    } else {
        KidsColumn empty = {};
        renderSpanWeatherTile(display, empty, false, false, elapsed, loopMs);
    }
}

static void renderSpanBoth() {
    if (!spanWeatherReady) refreshSpanWeather();
    bool valid = false;
    struct tm t;
    spanLocalTm(valid, t);
    uint8_t slot = multiRole == MULTI_ROLE_LEADER ? multiLeaderSlot() : 0;
    uint8_t count = multiRole == MULTI_ROLE_LEADER ? multiLeaderCount() : 1;
    unsigned long shownSince = demo.active ? demo.sceneStartMs : state.screenEnteredMs;
    renderSpanBothTile(display, slot, count, valid, t.tm_hour, t.tm_min, t.tm_sec, (t.tm_sec % 2) == 0,
                       t.tm_wday, t.tm_mday, t.tm_mon + 1, t.tm_year + 1900, displayLanguage == "nl",
                       spanCols, spanIsNow, spanAfterSleep, spanColCount, millis() - shownSince, kidsTimelapseMs());
}

/**
 * Kids home screen: what to wear right now (at night: sleeping) next to the village of the ride screen, with
 * its sun or moon, rain, snow, gusts and leaves
 */
void renderKidsVillage() {
    KidsHour hours[4];
    int localHours[4];
    size_t count = kidsHours(hours, localHours, 4);
    KidsOutlook o = kidsNowOutlook(hours, count, kidsLimits);
    int part = count ? partOfDay(localHours[0], kidsEveningStart()) : KIDS_PART_MORNING;
    KidsColumn col = {};
    col.part = count ? kidsShownPart(part, true, localHours[0], kidsEveningStart()) : part;
    col.valid = o.valid;
    col.outfit = o.outfit;
    col.weather = o.weather;
    col.light = o.light;
    col.temp = kidsShownTemp((float)o.tempC);
    col.precip = o.precip;
    col.umbrella = o.umbrella && kidsUmbrella;
    WeatherData weather = getCurrentWeather();
    updateVillageLife(weather);
    char tempStr[8];
    snprintf(tempStr, sizeof(tempStr), "%d%c", kidsShownTemp(weather.tempC), weatherUnits == "imperial" ? 'F' : 'C');
    renderKidsVillageView(display, col, count > 0, state.isNight, weather.condition,
                          weather.condition == WEATHER_RAIN ? 2 : weather.condition == WEATHER_SNOW ? 1 : 0,
                          (int)weather.windKmh, tempStr, weather.trend);
}

/**
 * The device's address for the boot and loading screens: name.local, or just the name when that is too long
 */
static String deviceAddress() {
    String address = deviceName + ".local";
    return address.length() <= 21 ? address : deviceName;
}

/**
 * Get initialization status text for loading screen
 */
void getInitStatus(const char* &line1, const char* &line2) {
    if (!state.wifiConnected) {
        if (state.apModeStarted) {
            line1 = "AP Mode";
            line2 = "192.168.4.1";
        } else {
            line1 = state.apStartFailed ? "Setup failed" : "Connecting";
            line2 = state.apStartFailed ? "Retrying..." : "WiFi...";
        }
    } else if (!state.weatherValid) {
        line1 = "Fetching";
        line2 = "Weather...";
    } else {
        line1 = "Ready";
        line2 = "";
    }
}


/**
 * WiFi signal as 0-4 bars, -1 when not connected
 */
int wifiBars() {
    if (!state.wifiConnected) return -1;
    int rssi = state.wifiSignal;
    return rssi > -55 ? 4 : rssi > -65 ? 3 : rssi > -75 ? 2 : rssi > -85 ? 1 : 0;
}


/**
 * Autumn at the location (the leaves in the wind animation). Needs the synced time and the time zone;
 * the southern hemisphere has its autumn in March-May.
 */
static bool autumnNow() {
    if (demo.active) return true;   // the leaves are part of the show
    if (!state.timeSynced || !timezoneKnown()) return false;
    struct tm t = {};
    time_t local = time(nullptr) + utcOffsetSeconds;
    gmtime_r(&local, &t);
    return isAutumn(t.tm_mon + 1, configLat < 0);
}


/**
 * Draw the clock screen from NTP time and the location's UTC offset
 */
void renderClock() {
    bool valid = state.timeSynced && timezoneKnown();
    struct tm t = {};
    if (valid) {
        time_t local = time(nullptr) + utcOffsetSeconds;
        gmtime_r(&local, &t);
    }
    renderClockView(display, valid, t.tm_hour, t.tm_min, (t.tm_sec % 2) == 0,
                    t.tm_wday, t.tm_mday, t.tm_mon + 1, t.tm_year + 1900, displayLanguage == "nl");
}


/**
 * Ride rating of the next hours: each hour rated on its own, the best 2 hour ride marked, and when to go
 */
void renderRideHours() {
    const HourSlice* hours = nullptr;
    time_t firstEpoch = 0;
    size_t count = getUpcomingHours(hours, firstEpoch);
    if (count > 8) count = 8;
    char ratings[8];
    for (size_t i = 0; i < count; i++) ratings[i] = getHourRating(hours[i]);
    int leaveHour = 0;
    int leave = state.timeSynced ? getBestLeave(leaveHour) : LEAVE_NONE;
    int firstHour = localHourOf(firstEpoch);
    int bestStart = leave == LEAVE_NOW ? 0 : leave == LEAVE_AT ? (leaveHour - firstHour + 24) % 24 : -1;
    renderRideHoursView(display, ratings, count, firstHour, bestStart, leave, leaveHour, displayLanguage == "nl");
}

/**
 * The lucky cat, with the current temperature
 */
void renderLuckyCat() {
    WeatherData w = getCurrentWeather();
    renderLuckyCatView(display, millis() / RAIN_FRAME_INTERVAL, kidsShownTemp(w.tempC), !isnan(w.tempC));
}

static bool isEnergyScreen(int screen) {
    return screen == SCREEN_HEATPUMP || screen == SCREEN_SOLAR || screen == SCREEN_ENERGY || screen == SCREEN_FLOWER;
}

// The best solar day, kept in a file of its own. Written at most once an hour, and when a new day starts: flash
// memory wears out.
static SolarRecord solarRecord = {};
#define SOLAR_FILE "/solar.dat"
#define SOLAR_SAVE_MS 3600000UL

// The flower is in a screen list: then the yield is followed in the background too, or a day nobody looked at
// would count as a bad one
static bool flowerInUse() {
    for (int i = 0; i < screensTap.count; i++) if (screensTap.ids[i] == SCREEN_FLOWER) return true;
    for (int i = 0; i < screensHold.count; i++) if (screensHold.ids[i] == SCREEN_FLOWER) return true;
    return false;
}

static void loadSolarRecord() {
    File f = LittleFS.open(SOLAR_FILE, "r");
    SolarRecord r;
    if (f && f.size() == sizeof(r) && f.read((uint8_t*)&r, sizeof(r)) == sizeof(r) && r.best >= 0 && r.today >= 0) solarRecord = r;
    if (f) f.close();
}

static void noteSolarYield() {
    int32_t wh = energyData().pvTodayWh;
    if (wh == ENERGY_NONE || wh < 0 || !state.timeSynced || !timezoneKnown()) return;
    static unsigned long lastSaveMs = 0;
    static int32_t saved = 0;
    int32_t day = (int32_t)((time(nullptr) + utcOffsetSeconds) / 86400);
    bool newDay = day != solarRecord.day;
    solarRecordUpdate(solarRecord, day, wh);
    if (!newDay && (solarRecord.today <= saved || !intervalPassed(lastSaveMs, SOLAR_SAVE_MS))) return;
    File f = LittleFS.open(SOLAR_FILE ".tmp", "w");
    if (!f) return;
    bool ok = f.write((const uint8_t*)&solarRecord, sizeof(solarRecord)) == sizeof(solarRecord);
    f.close();
    if (ok) LittleFS.rename(SOLAR_FILE ".tmp", SOLAR_FILE);
    lastSaveMs = millis();
    saved = solarRecord.today;
}

// The host (and port) of an address, for the "no data from" line: http://192.168.1.20:8080/energy.json
static String urlHost(const String& url) {
    int start = url.indexOf("://");
    start = start < 0 ? 0 : start + 3;
    int end = url.indexOf('/', start);
    return url.substring(start, end < 0 ? url.length() : end);
}

/**
 * The heat pump, solar and energy flow screens, from the energy monitor (docs/energy.md)
 */
void renderEnergy(int screen) {
    bool nl = displayLanguage == "nl";
    if (energyUrl.length() == 0) {
        renderEnergyMissingView(display, screen, nl ? "Energiemonitor" : "Energy monitor",
                                nl ? "niet ingesteld" : "not set up");
        return;
    }
    if (!energyFresh()) {
        renderEnergyMissingView(display, screen, nl ? "Geen gegevens van" : "No data from", urlHost(energyUrl).c_str());
        return;
    }
    const EnergyData& e = energyData();
    unsigned long frame = millis() / RAIN_FRAME_INTERVAL;
    if (screen == SCREEN_HEATPUMP) {
        renderHeatpumpView(display, e, frame, nl, weatherUnits == "imperial");
    } else if (screen == SCREEN_SOLAR) {
        int hourNow = state.timeSynced && timezoneKnown() ? localHourOf(time(nullptr)) : 23;
        renderSolarView(display, e, hourNow, state.isNight, nl);
    } else if (screen == SCREEN_FLOWER) {
        int32_t wh = e.pvTodayWh == ENERGY_NONE ? -1 : e.pvTodayWh;
        renderFlowerView(display, wh, solarGrowth(solarRecord, wh), solarIsRecord(solarRecord, wh), frame, nl);
    } else {
        renderEnergyFlowView(display, e, frame, nl);
    }
}

// The screens that do not need the forecast to show something
static bool isSceneScreen(int screen) {
    return screen == SCREEN_MOON || screen == SCREEN_SUN || screen == SCREEN_RAIN || screen == SCREEN_AQUARIUM ||
           screen == SCREEN_SPAN_TRAIN;
}

static bool rainFalling = false;   // the rain screen has rain on it: it animates

/**
 * The moon, the sun's path, the rain of the next two hours, the aquarium and the train
 */
static void renderScene(int screen) {
    bool nl = displayLanguage == "nl";
    unsigned long frame = millis() / RAIN_FRAME_INTERVAL;
    float moon = moonNow();
    if (screen == SCREEN_MOON) {
        if (moon >= 0) renderMoonView(display, moon, configLat < 0, nl);
        else renderClock();                             // "waiting for the time"
    } else if (screen == SCREEN_SUN) {
        SunPath sun = {};
        if (state.timeSynced && timezoneKnown()) {
            sun = sunPath((long)time(nullptr), (long)sunriseTime, (long)sunsetTime, utcOffsetSeconds);
        }
        renderSunView(display, sun, moon < 0 ? 0.35f : moon, configLat < 0, nl);
    } else if (screen == SCREEN_RAIN) {
        uint8_t quarters[RAIN_QUARTERS];
        int into = 0;
        rainFalling = false;
        if (getRainQuarters(quarters, into)) {
            for (uint8_t q : quarters) rainFalling |= q >= RAIN_WET;
            renderRainView(display, quarters, into, frame, nl);
        } else {
            renderRainView(display, nullptr, 0, frame, nl);
        }
    } else if (screen == SCREEN_AQUARIUM) {
        WeatherData w = getCurrentWeather();
        int fish = !state.weatherValid && !demo.active ? 3 : constrain(2 + (int)w.tempC / 8, 2, 5);   // 24 degrees: all five
        renderAquariumView(display, fish, state.isNight, frame);
    } else {
        unsigned long shownSince = demo.active ? demo.sceneStartMs : state.screenEnteredMs;
        bool leader = multiRole == MULTI_ROLE_LEADER;
        renderTrainTile(display, leader ? multiLeaderSlot() : 0, leader ? multiLeaderCount() : 1, millis() - shownSince);
    }
}

/**
 * Draw the hourly view from the stored forecast
 */
void renderHourly() {
    const HourSlice* hours = nullptr;
    time_t firstEpoch = 0;
    size_t count = getUpcomingHours(hours, firstEpoch);
    if (count > 6) count = 6;

    int leaveHour = 0;
    int leave = state.timeSynced ? getBestLeave(leaveHour) : LEAVE_NONE;

    int updHour = -1, updMin = 0;
    if (lastUpdateEpoch > 0) {
        time_t local = lastUpdateEpoch + utcOffsetSeconds;
        updHour = (int)((local / 3600) % 24);
        updMin = (int)((local / 60) % 60);
    }
    renderHourlyView(display, hours, count, localHourOf(firstEpoch), leave, leaveHour, updHour, updMin,
                     displayLanguage == "nl");
}


/**
 * The weather report: a few sentences in the display language, word wrapped. The least important ones are left
 * out when they do not fit.
 */
#define REPORT_MAX_LINES 7
static char reportLines[REPORT_MAX_LINES][REPORT_COLS + 1];   // as last shown: what blows away
static size_t reportLineCount = 0;

void renderReport() {
    const HourSlice* slices = nullptr;
    time_t firstEpoch = 0;
    size_t n = getUpcomingHours(slices, firstEpoch);
    ReportHour hours[36];
    size_t count = 0;
    for (; count < n && count < 36; count++) {
        const HourSlice& s = slices[count];
        hours[count] = ReportHour{ localHourOf(firstEpoch + (time_t)count * 3600), (float)s.tempC, s.rainTenthMm / 10.0f,
                                   (float)s.gustKmh, s.rainProb == 255 ? -1 : (int)s.rainProb,
                                   s.code == 255 ? -1 : (int)s.code, s.valid };
    }
    if (count > 0) {   // the current hour as measured now
        WeatherData w = getCurrentWeather();
        hours[0].tempC = w.tempC;
        hours[0].rainMm = w.precipMm;
        hours[0].code = w.code;
        hours[0].valid = true;
    }

    bool nl = displayLanguage == "nl";
    static WeatherReport report;   // static: about 400 bytes off the stack
    weatherReport(hours, count, nl ? REPORT_LANG_NL : REPORT_LANG_EN, report);
    if (report.count == 0) {
        report.count = 1;
        strcpy(report.sentences[0], nl ? "Nog geen verwachting." : "No forecast yet.");
        report.priority[0] = 4;
    }
    reportLineCount = fitReport(report, reportLines, REPORT_MAX_LINES);
    renderReportView(display, reportLines, reportLineCount);
}

// Leaving the report automatically (cycle, return home) while it is windy: the text blows away first, then the next screen shows
static struct {
    bool      active;
    int       frame;
    float     strength;
    ScreenNav next;
} reportBlow = {};

#define REPORT_BLOW_MAX_FRAMES 60   // 4 s at most, whatever happens


/**
 * Screens that can be shown right now (bit 1 << id): the clock needs the time, the countdown a birthday or
 * holiday within range
 */
static uint32_t availableScreens() {
    uint32_t available = 0xFFFFFFFFu;
    if (!state.timeSynced || !timezoneKnown()) available &= ~((uint32_t)1 << SCREEN_CLOCK);
    if (!kidsCountdownNow().active) available &= ~((uint32_t)1 << SCREEN_COUNTDOWN);
    return available;
}

static const WindArea *windAnimationArea = nullptr;   // where the running gusts and leaves blow
static void stopWindAnimation();

// The area gusts and leaves blow in on a screen; nullptr for the screens without them
static const WindArea *windAreaFor(int screen) {
    if (screen == SCREEN_RIDE || screen == SCREEN_RIDE_OTHER || screen == SCREEN_VILLAGE) return &WIND_AREA_RIDE;
    if (screen == SCREEN_WEATHER || screen == SCREEN_CLOTHES) return &WIND_AREA_KIDS;
    return nullptr;
}

static void switchScreen(ScreenNav nav) {
    // Between screens with the same area the leaves fly on where they were (a seamless switch); on a screen
    // without them they pause. Only a screen with the other area starts them afresh, so leaves from one
    // area are never drawn in the other.
    int nextScreen = screenAt(nav, screensTap, screensHold);
    const WindArea *next = windAreaFor(nextScreen);
    if (state.windAnimationActive && next && next != windAnimationArea) stopWindAnimation();
    // The same screen again (the cycle or a tap with only one screen): it stays, and its time-lapse plays on
    // instead of starting over just before the end of its loop
    bool same = nav.list == state.screen.list && nav.slot == state.screen.slot;
    state.screen = nav;
    if (!same) state.screenEnteredMs = millis();
    if (nextScreen == SCREEN_SPAN_WEATHER || nextScreen == SCREEN_SPAN_BOTH) refreshSpanWeather();
    state.displayDirty = true;
    syncLeaderState(true);
}

// blowAway: the report's text may blow away first; only for automatic changes, not for a touch
static void showScreen(ScreenNav nav, bool blowAway = false) {
    if (reportBlow.active) {
        if (nav.list == reportBlow.next.list && nav.slot == reportBlow.next.slot) return;   // it is on its way there
        reportBlow.active = false;   // another touch: skip the rest of the animation
        switchScreen(nav);
        return;
    }
    // From the report on a windy day (gusts that show the wind picture), the text blows away first
    WeatherData w = getCurrentWeather();
    bool toOther = nav.list != state.screen.list || nav.slot != state.screen.slot;
    if (blowAway && currentScreen() == SCREEN_REPORT && toOther && state.weatherValid && !state.displayOff &&
        reportLineCount > 0 && w.gustKmh > kidsLimits.windyGustKmh) {
        reportBlow.active = true;
        reportBlow.frame = 0;
        reportBlow.strength = constrain(w.gustKmh / 65.0f, 0.7f, 1.6f);
        reportBlow.next = nav;
        state.screenEnteredMs = millis();   // no return-home timeout in the middle of it
        state.displayDirty = true;
        return;
    }
    switchScreen(nav);
}

// The demo's made-up forecast: an autumn day of 5-15 degrees, sun in the morning, a shower around 13:00, windy
// in the daytime and rain in the evening. Hour 0 is the current hour.
static void buildDemoHours() {
    time_t now = state.timeSynced ? time(nullptr) : 0;
    time_t first = now - now % 3600;
    for (size_t i = 0; i < DEMO_HOURS; i++) {
        int h = localHourOf(first + (time_t)i * 3600);
        HourSlice& s = demoHours[i];
        s.valid = true;
        s.tempC = (int8_t)lroundf(10 + 5 * cosf((h - 15) * 2 * PI / 24));
        s.gustKmh = h >= 8 && h < 20 ? 55 : 30;
        s.rainTenthMm = 0;
        s.rainProb = 20;
        s.code = h >= 7 && h < 12 ? 1 : h >= 12 && h < 18 ? 2 : 3;
        if (h == 13) { s.rainTenthMm = 8; s.rainProb = 60; s.code = 80; }
        if (h >= 19 && h < 22) { s.rainTenthMm = 15; s.rainProb = 80; s.code = 63; }
    }
    demoWeather.hours = demoHours;
    demoWeather.count = DEMO_HOURS;
    demoWeather.firstEpoch = first;
}

static void stopDemoNow();

static void demoEnterScene(size_t i) {
    if (i >= demoSceneCount()) {
        if (!demo.repeat) { stopDemoNow(); return; }
        i = 0;
    }
    demo.scene = (uint8_t)i;
    demo.sceneStartMs = millis();
    demo.blown = false;
    const DemoScene& s = demoScene();
    demoWeather.current = WeatherData{ (float)s.tempC, (float)s.windKmh, (float)s.gustKmh, s.rainTenthMm / 10.0f,
                                       s.condition, 'u', s.code };
    demoWeather.rating = s.rating;
    state.isNight = s.night;
    const WindArea *area = windAreaFor(s.screen);   // the leaves fly on within an area, as between screens
    if (state.windAnimationActive && area && area != windAnimationArea) stopWindAnimation();
    if (s.screen == SCREEN_SPAN_WEATHER || s.screen == SCREEN_SPAN_BOTH) refreshSpanWeather();
    state.displayDirty = true;
    syncLeaderState(true);
}

void startDemo(bool repeat) {
    reportBlow.active = false;
    demo.active = true;
    demo.repeat = repeat;
    buildDemoHours();
    setWeatherDemo(&demoWeather);
    state.lastActivityMs = millis();
    if (state.displayOff) {   // wake the panel, as a touch does
        setDisplayPower(false);
    }
    demoEnterScene(0);
    logMessage(repeat ? "Demo started (repeating)" : "Demo started");
}

static void stopDemoNow() {
    if (!demo.active) return;
    demo.active = false;
    reportBlow.active = false;
    setWeatherDemo(nullptr);
    if (state.windAnimationActive) stopWindAnimation();
    if (state.rainAnimationActive) {
        initRainAnimation();
        state.rainAnimationActive = false;
    }
    state.isNight = timezoneKnown() && state.timeSynced && sunriseTime > 0 && sunsetTime > 0 &&
                    isNightAt((long)time(nullptr), (long)sunriseTime, (long)sunsetTime);
    spanWeatherReady = false;
    switchScreen(ScreenNav{ 0, 0 });
    logMessage("Demo stopped");
}

void stopDemo() {
    stopDemoNow();
}

bool demoActive() {
    return demo.active;
}

// Next scene when this one's time is up; a report scene first blows away
static void demoLoop() {
    if (!demo.active) return;
    state.lastActivityMs = millis();   // keeps the panel on and at full brightness
    state.lastCycleMs = millis();
    if (reportBlow.active) return;      // the scene ends when the text has blown away
    const DemoScene& s = demoScene();
    if (!intervalPassed(demo.sceneStartMs, (unsigned long)s.seconds * 1000UL)) return;
    if (s.blowAway && !demo.blown && reportLineCount > 0) {
        demo.blown = true;
        reportBlow.active = true;
        reportBlow.frame = 0;
        reportBlow.strength = 1.0f;
        reportBlow.next = state.screen;
        state.displayDirty = true;
        return;
    }
    demoEnterScene(demo.scene + 1);
}

static bool followerWeatherMoving = false;

static void renderFollower() {
    const MultiState& fs = multiFollowerState();
    uint32_t epochSec = 0;
    uint16_t subSecMs = 0;
    unsigned long animElapsedMs = 0;
    multiFollowerNow(epochSec, subSecMs, animElapsedMs);
    (void)subSecMs;

    bool tv = (fs.flags & MULTI_STATE_TIME_VALID) != 0;
    bool nl = (fs.flags & MULTI_STATE_NL) != 0;
    struct tm t = {};
    if (tv) {
        time_t local = (time_t)epochSec + fs.utcOffsetSec;
        gmtime_r(&local, &t);
    }
    bool colon = (t.tm_sec % 2) == 0;

    static KidsColumn fCols[MULTI_MAX_DEVICES];
    static bool fIsNow[MULTI_MAX_DEVICES];
    static bool fAfterSleep[MULTI_MAX_DEVICES];
    for (uint8_t i = 0; i < fs.weatherCount && i < MULTI_MAX_DEVICES; i++) {
        const MultiWeatherSlot& ws = fs.weather[i];
        KidsColumn& c = fCols[i];
        c = KidsColumn{};
        c.part = ws.part;
        c.valid = (ws.flags & MULTI_SLOT_VALID) != 0 && ws.temp != MULTI_TEMP_INVALID;
        c.weather = ws.weather;
        c.light = ws.light;
        c.precip = ws.precip;
        c.temp = ws.temp;
        c.hours = ws.hourCount > KIDS_MAX_PART_HOURS ? KIDS_MAX_PART_HOURS : ws.hourCount;
        for (uint8_t k = 0; k < c.hours; k++) {
            uint8_t sky = 0, precip = 0;
            bool windy = false;
            multiUnpackHour(ws.hours[k], sky, precip, windy);
            c.hourSky[k] = sky;
            c.hourPrecip[k] = precip;
            c.hourWeather[k] = windy ? KIDS_WEATHER_WIND : sky;
        }
        fIsNow[i] = (ws.flags & MULTI_SLOT_NOW) != 0;
        fAfterSleep[i] = (ws.flags & MULTI_SLOT_AFTER_SLEEP) != 0;
    }

    followerWeatherMoving = false;
    if (fs.mode == MULTI_MODE_CLOCK) {
        renderSpanClockTile(display, fs.slot, fs.count, tv, t.tm_hour, t.tm_min, t.tm_sec, colon,
                            t.tm_wday, t.tm_mday, t.tm_mon + 1, t.tm_year + 1900, nl);
    } else if (fs.mode == MULTI_MODE_WEATHER) {
        if (fs.slot < fs.weatherCount) {
            followerWeatherMoving = kidsColumnAnimates(fCols[fs.slot]);
            renderSpanWeatherTile(display, fCols[fs.slot], fIsNow[fs.slot], fAfterSleep[fs.slot],
                                  animElapsedMs, fs.timelapseLoopMs);
        } else {
            KidsColumn empty = {};
            renderSpanWeatherTile(display, empty, false, false, animElapsedMs, fs.timelapseLoopMs);
        }
    } else if (fs.mode == MULTI_MODE_BOTH) {
        uint8_t clkCount = spanBothClockCount(fs.count);
        if (clkCount == 0 && fs.weatherCount > 0) {
            followerWeatherMoving = kidsColumnAnimates(fCols[0]);
        } else if (clkCount > 0 && fs.slot >= clkCount) {
            uint8_t wIdx = fs.slot - clkCount;
            if (wIdx < fs.weatherCount) followerWeatherMoving = kidsColumnAnimates(fCols[wIdx]);
        }
        renderSpanBothTile(display, fs.slot, fs.count, tv, t.tm_hour, t.tm_min, t.tm_sec, colon,
                           t.tm_wday, t.tm_mday, t.tm_mon + 1, t.tm_year + 1900, nl,
                           fCols, fIsNow, fAfterSleep, fs.weatherCount, animElapsedMs, fs.timelapseLoopMs);
    } else if (fs.mode == MULTI_MODE_TRAIN) {
        renderTrainTile(display, fs.slot, fs.count, animElapsedMs);
    } else {
        renderClockView(display, tv, t.tm_hour, t.tm_min, colon,
                        t.tm_wday, t.tm_mday, t.tm_mon + 1, t.tm_year + 1900, nl);
    }
}


/**
 * Flush the right view to the display
 */
void render() {
    if (bootInfoVisible) {
        String address = deviceName + ".local";
        String location = !ssidBasedLocation && locationName.length() > 0
                        ? locationName : String(configLat, 3) + "," + String(configLon, 3);
        renderConnectedInfoView(display, address.c_str(), effectivePassword().c_str(), location.c_str());
        showFrame(display);
        state.displayDirty = false;
        return;
    }

    uint8_t idSlot = 0;
    if (multiIdentifyActive(idSlot)) {
        renderIdentifyView(display, idSlot, deviceName.c_str());
        showFrame(display);
        state.displayDirty = false;
        return;
    }

    if (multiFollowerSynced()) {
        renderFollower();
        showFrame(display);
        state.displayDirty = false;
        return;
    }

    int screen = currentScreen();
    KidsCountdown countdown = {};
    if (screen == SCREEN_COUNTDOWN) {
        countdown = kidsCountdownNow();
        if (!countdown.active) {               // the countdown ended (midnight) while it was shown
            state.screen = ScreenNav{ 0, 0 };
            screen = currentScreen();
        }
    }

    if (reportBlow.active) {
        if (!renderReportBlowFrame(display, reportLines, reportLineCount, reportBlow.frame, reportBlow.strength) ||
            reportBlow.frame >= REPORT_BLOW_MAX_FRAMES) {
            reportBlow.active = false;   // blown away: on to the next screen (drawn on the next pass)
            if (demo.active) demoEnterScene(demo.scene + 1);
            else switchScreen(reportBlow.next);
        } else {
            state.displayDirty = false;   // the next frame comes with the frame tick
        }
        showFrame(display);
        return;
    } else if (!demo.active && !state.wifiConnected && state.staAttempt == WifiAttempt::User) {
        renderLoadingView(display, "Connecting", "Please wait...", millis(), deviceAddress().c_str());
    } else if (!demo.active && !state.wifiConnected && state.apModeStarted) {
        String ip = WiFi.softAPIP().toString();
        renderApInfoView(display, AP_SSID, effectivePassword().c_str(), ip.c_str());
    } else if (!demo.active && !state.wifiConnected && state.apStartFailed) {
        renderLoadingView(display, "Setup failed", "Retrying...", millis(), deviceAddress().c_str());
    } else if (screen == SCREEN_CLOCK || (screen == SCREEN_SPAN_CLOCK && (state.timeSynced && timezoneKnown()))) {
        if (screen == SCREEN_SPAN_CLOCK) renderSpanClock();
        else renderClock();
    } else if (isEnergyScreen(screen) && !demo.active) {
        renderEnergy(screen);   // its own data: it does not wait for the forecast
    } else if (isSceneScreen(screen)) {
        renderScene(screen);
    } else if (!state.weatherValid && !demo.active) {
        const char* line1;
        const char* line2;
        getInitStatus(line1, line2);
        renderLoadingView(display, line1, line2, millis(), deviceAddress().c_str());
    } else {
        switch (screen) {
        case SCREEN_WEATHER:      renderKids(true); break;
        case SCREEN_CLOTHES:      renderKids(false); break;
        case SCREEN_COUNTDOWN:    renderKidsCountdown(display, countdown, millis()); break;
        case SCREEN_WEEK:         renderWeeklyMatrix(display, weekAM, weekPM, weekStartDow, weekBestDay,
                                                              displayLanguage == "nl"); break;
        case SCREEN_HOURS:        renderHourly(); break;
        case SCREEN_REPORT:       renderReport(); break;
        case SCREEN_VILLAGE:      renderKidsVillage(); break;
        case SCREEN_RIDE_HOURS:   renderRideHours(); break;
        case SCREEN_CAT:          renderLuckyCat(); break;
        case SCREEN_SPAN_CLOCK:   renderSpanClock(); break;
        case SCREEN_SPAN_WEATHER: renderSpanWeather(); break;
        case SCREEN_SPAN_BOTH:    renderSpanBoth(); break;
        default:
            renderDisplay();
            renderStatusMarks(display, rideShowsTomorrow(), wifiBars());
        }
    }

    // Status marks in the free top-left corner of the rider screens (the kids screens have no room for them)
    bool riderScreen = screen == SCREEN_RIDE || screen == SCREEN_RIDE_OTHER || screen == SCREEN_WEEK || screen == SCREEN_HOURS ||
                       screen == SCREEN_RIDE_HOURS;
    if (riderScreen && state.weatherValid && state.weatherStale && !demo.active) {
        // Data is old (offline or the API keeps failing)
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(0, 0);
        display.print("OLD");
    } else if (state.weatherValid && !demo.active && otaStatus.available && (screen == SCREEN_RIDE || screen == SCREEN_RIDE_OTHER)) {
        // A firmware update is waiting in the web UI (the OLD mark wins the corner)
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(0, 0);
        display.print("UPD");
    }
    showFrame(display);
    state.displayDirty = false;
}


/**
 * Automatic screen cycling (display.cycleSeconds): steps through the tap list like a tap, skipping the screens
 * that cannot be shown right now
 */
static void cycleScreens() {
    if (multiFollowerSynced()) {
        state.lastCycleMs = millis();
        return;
    }
    // Nothing to cycle while it is off, the panel is off or there is no forecast yet: hold the timer
    if (displayCycleSeconds <= 0 || state.displayOff || !state.weatherValid || demo.active) {
        state.lastCycleMs = millis();
        return;
    }
    if (!intervalPassed(state.lastCycleMs, (unsigned long)displayCycleSeconds * 1000UL)) return;
    state.lastCycleMs = millis();
    showScreen(screenNextTap(state.screen, screensTap, availableScreens()), true);
}


/**
 * Touch: a tap steps through the tap list (from the hold list it goes home), a long press through the hold
 * list (after its last screen home; without a hold list it is a tap).
 * touch_get_event() consumes the event, so it must be read exactly once per iteration.
 */
void handleTouch() {
    int event = touch_get_event();

    if (multiFollowerSynced()) {
        if (event != TOUCH_NONE) {
            state.lastActivityMs = millis();
            multiSendInput(event == TOUCH_LONG ? MULTI_INPUT_HOLD : MULTI_INPUT_TAP);
        }
        return;
    }

    if (multiRole == MULTI_ROLE_LEADER && event == TOUCH_NONE) {
        event = multiPopRemoteTouch();
    }

    if (event != TOUCH_NONE && demo.active) {
        stopDemoNow();   // a touch ends the demo
        return;
    }
    if (event != TOUCH_NONE) {
        state.lastActivityMs = millis();
        state.lastCycleMs = millis();   // the screen you just chose stays for a full cycle time
        if (state.displayOff) {
            // The first touch only wakes the panel
            setDisplayPower(false);
            syncLeaderState(true);
            return;
        }
    }

    if (event == TOUCH_SHORT) {
        showScreen(screenNextTap(state.screen, screensTap, availableScreens()));
    } else if (event == TOUCH_LONG) {
        showScreen(screenNextHold(state.screen, screensTap, screensHold, availableScreens()));
    }

    // Back to the home screen after screensReturnSeconds. While the screens cycle by themselves, every screen
    // stays for the cycle time instead.
    bool home = state.screen.list == 0 && state.screen.slot == 0;
    if (!home && !demo.active && displayCycleSeconds == 0 && screensReturnSeconds > 0 &&
        intervalPassed(state.screenEnteredMs, (unsigned long)screensReturnSeconds * 1000UL)) {
        showScreen(ScreenNav{ 0, 0 }, true);
    }
}


/**
 * Switch the panel off during quiet hours and after an idle period at night
 */
void managePower() {
    uint8_t idSlot = 0;
    if (multiIdentifyActive(idSlot)) {
        setDisplayPower(false);
        return;
    }
    if (multiFollowerSynced()) {
        setDisplayPower((multiFollowerState().flags & MULTI_STATE_DISPLAY_OFF) != 0);
        return;
    }

    static unsigned long lastCheckMs = 0;
    if (!intervalPassed(lastCheckMs, 1000)) return;
    lastCheckMs = millis();

    bool awake = !intervalPassed(state.lastActivityMs, 30000UL);   // 30 s after a touch it stays on
    bool quiet = false;
    if (state.timeSynced && quietStartHr >= 0 && quietEndHr >= 0) {
        int h = localHour();
        quiet = (quietStartHr <= quietEndHr) ? (h >= quietStartHr && h < quietEndHr)
                                             : (h >= quietStartHr || h < quietEndHr);
    }
    bool sleepy = displaySleepMinutes > 0 && state.isNight &&
                  intervalPassed(state.lastActivityMs, (unsigned long)displaySleepMinutes * 60000UL);
    bool off = ((quiet || displayAlwaysSleep) && !awake) || sleepy;

    if (off != state.displayOff) {
        setDisplayPower(off);
        syncLeaderState(true);
    }
}


/**
 * One-time work when a WiFi connection is (re)established
 */
void onWifiConnected() {
    state.everConnected = true;
    state.disconnectedSinceMs = 0;

    // Setup AP is no longer needed
    if (state.apModeStarted) {
        WiFi.softAPdisconnect(true);
        WiFi.mode(WIFI_STA);
        state.apModeStarted = false;
    }
    state.staAttempt = WifiAttempt::Idle;
    state.forceSetupAp = false;
    state.apStartFailed = false;
    WiFi.setAutoReconnect(true);
    Serial.printf_P(PSTR("WiFi connected, IP %s\n"), WiFi.localIP().toString().c_str());

    // Network time (needed for sunrise/sunset and ride windows); runs in the background
    if (!state.ntpStarted) {
        configTime(0, 0, "pool.ntp.org", "time.google.com");
        state.ntpStarted = true;
    }

    if (!state.mdnsStarted) {
        // http://<deviceName>.local; on failure it is tried again with the next connection
        if (MDNS.begin(deviceName.c_str())) {
            MDNS.addService("http", "tcp", 80);
            state.mdnsStarted = true;
            logMessage(("mDNS started: " + deviceName + ".local").c_str());
        } else {
            logMessage(("mDNS failed to start for " + deviceName + ".local").c_str());
        }
    }

    // Pick the location for this network
    if (!manualLocation) {
        String currentSsid = WiFi.SSID();
        ssidBasedLocation = false;
        configLat = baseLat;   // not the location of the network it was on before
        configLon = baseLon;
        for (const auto& loc : ssidLocations) {
            if (loc.ssid == currentSsid) {
                configLat = loc.lat;
                configLon = loc.lon;
                ssidBasedLocation = true;
                break;
            }
        }

    }

    if (bootInfoPending) {
        bootInfoPending = false;
        bootInfoVisible = true;
        bootInfoStartMs = millis();
        state.lastActivityMs = bootInfoStartMs;   // keep the panel awake and bright for the details
        setDisplayPower(false);
        state.displayDirty = true;
    }

    multiOnWifiChanged(true);
    syncLeaderState(true);
    state.fetchNow = true;   // location may have changed
}


/**
 * WiFi supervision. The station keeps retrying in the background (auto-reconnect); the
 * setup AP is added alongside it (never replaces it) when there is no usable connection.
 */
void manageWifi() {
    unsigned long now = millis();
    if (state.wifiChangePending && wifiElapsed(now, state.wifiChangeRequestedMs, WIFI_CHANGE_RESPONSE_MS)) {
        state.wifiChangePending = false;
        state.everConnected = false;
        state.disconnectedSinceMs = now;
        state.forceSetupAp = false;
        WiFi.setAutoReconnect(false);
        WiFi.disconnect();
        WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str());
        state.staAttempt = WifiAttempt::User;
        state.staRetryStartMs = now;
        state.displayDirty = true;
        Serial.println(F("WiFi: trying submitted settings"));
    }
    bool connected = (WiFi.status() == WL_CONNECTED);

    if (connected) {
        if (!state.wifiConnected) {
            state.wifiConnected = true;
            onWifiConnected();
        }
        state.wifiSignal = WiFi.RSSI();
        return;
    }

    if (state.wifiConnected) {
        // Connection just dropped
        state.wifiConnected = false;
        multiOnWifiChanged(false);
        if (state.mdnsStarted) {
            MDNS.close();
            state.mdnsStarted = false;
        }
    }

    if (state.disconnectedSinceMs == 0) {
        state.disconnectedSinceMs = now ? now : now - 1;   // never 0 once set, and never ahead of now
    }

    unsigned long delayMs = state.everConnected ? WIFI_AP_DELAY_OUTAGE_MS
                          : wifiSsid.length() > 0 ? WIFI_AP_DELAY_SAVED_MS : WIFI_AP_DELAY_FIRST_MS;
    bool apDue = state.forceSetupAp || wifiElapsed(now, state.disconnectedSinceMs, delayMs);
    bool apRetryDue = !state.apStartFailed || wifiElapsed(now, state.lastApAttemptMs, WIFI_AP_RETRY_MS);
    if (!state.apModeStarted && state.staAttempt != WifiAttempt::User && apDue && apRetryDue) {
        char msg[80];
        snprintf(msg, sizeof(msg), "WiFi: no connection to \"%.32s\" (status %d), starting setup",
                 wifiSsid.c_str(), (int)WiFi.status());
        logMessage(msg);
        // A station endlessly searching for an absent network hops channels, which starves the
        // AP (slow pages, failing scans). Keep it idle and retry only in short windows.
        WiFi.setAutoReconnect(false);
        WiFi.disconnect();
        bool modeOk = WiFi.mode(wifiSsid.length() ? WIFI_AP_STA : WIFI_AP);
        bool apOk = modeOk && WiFi.softAP(AP_SSID, effectivePassword().c_str());
        state.lastApAttemptMs = now;
        state.apStartFailed = !apOk;
        state.staAttempt = WifiAttempt::Idle;
        state.lastStaRetryMs = now;
        state.apModeStarted = apOk;
        state.displayDirty = true;
        if (apOk) {
            Serial.printf_P(PSTR("Setup AP ready, IP %s\n"), WiFi.softAPIP().toString().c_str());
            // Start the listener on an active interface. begin() also retries a silent initial
            // listener failure when the radio was off during setup().
            restartWebServer();
        }
        else Serial.printf_P(PSTR("Setup AP failed (mode %d, AP %d); retrying\n"), modeOk, apOk);
    }

    static int lastApClients = -1;
    int apClients = state.apModeStarted ? (int)WiFi.softAPgetStationNum() : -1;
    if (apClients != lastApClients) {
        lastApClients = apClients;
        if (apClients >= 0) Serial.printf_P(PSTR("Setup AP: %d connected client(s)\n"), apClients);
    }

    if (state.staAttempt != WifiAttempt::Idle) {
        bool apClient = state.apModeStarted && WiFi.softAPgetStationNum() > 0;
        unsigned long window = state.staAttempt == WifiAttempt::User ? WIFI_USER_ATTEMPT_MS : WIFI_STA_RETRY_WINDOW_MS;
        if (wifiStopAttempt(state.staAttempt, apClient, now, state.staRetryStartMs, window)) {
            bool userAttempt = state.staAttempt == WifiAttempt::User;
            Serial.printf_P(PSTR("WiFi attempt ended, status %d\n"), (int)WiFi.status());
            WiFi.disconnect();
            state.staAttempt = WifiAttempt::Idle;
            state.lastStaRetryMs = now;
            state.displayDirty = true;
            if (userAttempt && !state.apModeStarted) state.forceSetupAp = true;
        }
    } else if (state.apModeStarted && !state.wifiChangePending) {
        if (wifiStartAutomatic(wifiSsid.length() > 0, WiFi.softAPgetStationNum() > 0,
                               now, state.lastStaRetryMs, WIFI_STA_RETRY_INTERVAL_MS)) {
            WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str());
            state.staAttempt = WifiAttempt::Automatic;
            state.staRetryStartMs = now;
        }
    }
}


/**
 * Fetch weather when due (blocking, but only once per interval)
 */
void handleWeatherFetch() {
    if (!state.wifiConnected || multiFollowerSynced()) return;

    // After local midnight the cached week is shifted by a day: refresh
    if (state.weatherValid && forecastIsFromPastDay() && intervalPassed(state.lastFetchMs, 60000UL)) {
        state.fetchNow = true;
    }

    if (!state.fetchNow && !intervalPassed(state.lastFetchMs, state.nextFetchIntervalMs)) return;

    // The fetch blocks for up to a few seconds: show a dot in the corner while it runs
    if (state.weatherValid) {
        display.fillRect(124, 60, 3, 3, SSD1306_WHITE);
        showFrame(display);
    }

    unsigned long serverInterval = fetchWeather(configLat, configLon);

    if (serverInterval > 0) {
        // 60-120 second jitter to avoid thundering herd
        state.nextFetchIntervalMs = serverInterval + random(60000, 120000);

        // At night run at 1/4 frequency
        if (state.isNight) {
            state.nextFetchIntervalMs *= 4;
        }

        // Cap maximum interval at 2 hours
        if (state.nextFetchIntervalMs > 7200000UL) {
            state.nextFetchIntervalMs = 7200000UL;
        }

        state.weatherValid = true;
        state.lastSuccessMs = millis();
        state.lastGoodIntervalMs = state.nextFetchIntervalMs;   // incl. jitter and the night multiplier
        state.weatherAge = 0;
        state.fetchFailures = 0;
    } else {
        // On failure keep showing the last good data and back off: 1, 2, 4, 8, then 15 minutes
        if (state.fetchFailures < 250) state.fetchFailures++;
        unsigned long backoff = 60000UL << min((int)state.fetchFailures - 1, 4);
        state.nextFetchIntervalMs = min(backoff, 900000UL);
    }

    state.fetchNow = false;
    state.lastFetchMs = millis();
    state.displayDirty = true;
    updateDayNight();   // sunrise/sunset may have changed
    if (serverInterval > 0) invalidateSpanWeather();
}


/**
 * Pull update progress: the install blocks the loop, so draw straight to the panel
 */
void drawOtaProgress(int percent) {
    multiStop();
    setDisplayPower(false);
    char line[8];
    snprintf(line, sizeof(line), "%d%%", percent);
    renderLoadingView(display, "Updating", line, millis());
    showFrame(display);
}


/**
 * Mount LittleFS without formatting it on a failed mount: right after power-on a mount can fail once, and the
 * core's default (format on failure) would then wipe the settings. Only a filesystem that keeps failing is
 * formatted, so a new device still gets one.
 */
static void mountFilesystem() {
    LittleFSConfig cfg;
    cfg.setAutoFormat(false);
    LittleFS.setConfig(cfg);
    for (int attempt = 1; attempt <= 3; attempt++) {
        if (LittleFS.begin()) {
            if (attempt > 1) logMessage(("LittleFS mounted at attempt " + String(attempt)).c_str());
            return;
        }
        delay(100);
    }
    logMessage("LittleFS: no filesystem, formatting");
    cfg.setAutoFormat(true);
    LittleFS.setConfig(cfg);
    LittleFS.begin();
}

/**
 * Setup function - boot sequence, NO BLOCKING
 */
void setup() {
    Serial.begin(115200, SERIAL_8N1, SERIAL_TX_ONLY);
    Serial.println(F("\nDayspeck starting"));
    mountFilesystem();
    logMessage(("Boot: " + ESP.getResetReason()).c_str());
    Serial.printf_P(PSTR("Reset: %s\n"), ESP.getResetReason().c_str());
    loadConfig();
    loadSolarRecord();
    baseLat = configLat;
    baseLon = configLon;

    // Initialize I2C with ESP01 pins; fast mode so a frame flush fits the animation budget
    Wire.begin(OLED_SDA, OLED_SCL);
    Wire.setClock(400000);

    // Every device needs its own network name (with several on one network, a shared dayspeck.local would
    // reach a random one): without one in config.json it gets dayspeck-xxxx, random and kept from then on
    if (deviceName.length() == 0) {
        char name[16];
        snprintf(name, sizeof(name), "dayspeck-%04x", (unsigned int)((ESP.random() ^ micros()) & 0xFFFF));
        deviceName = name;
        saveHostname(deviceName);
    }

    // The same for the default password: random, so nobody can work it out from the MAC address. (Older firmware
    // did use the chip ID: a device that still had that default gets a new one, shown on the display.)
    if (adminPassword.length() == 0 && defaultPassword.length() == 0) {
        defaultPassword = randomPassword();
        if (!saveDefaultPassword(defaultPassword)) logMessage("Default password not saved, it changes with a restart");
    }

    if (multiRole == MULTI_ROLE_LEADER) {
        uint32_t self = multiSelfId();
        int idx = -1;
        for (uint8_t i = 0; i < multiMemberCount; i++) {
            if (multiMembers[i].id == self) { idx = i; break; }
        }
        if (idx >= 0) {
            snprintf(multiMembers[idx].name, sizeof(multiMembers[idx].name), "%s", deviceName.c_str());
        } else if (multiMemberCount < MULTI_MAX_DEVICES) {
            multiMembers[multiMemberCount].id = self;
            snprintf(multiMembers[multiMemberCount].name, sizeof(multiMembers[multiMemberCount].name), "%s", deviceName.c_str());
            multiMemberCount++;
        }
    }

    initDisplay();
    renderLoadingView(display, "Dayspeck", "Booting...", 0, deviceAddress().c_str());
    showFrame(display);

    if (displayTouchEnabled) touch_init();
    initRainAnimation();
    randomSeed(ESP.getChipId() ^ micros());
    multiInit();

    // Start WiFi connection in background - NO WAITING
    WiFi.persistent(false);          // don't wear the flash with credential writes
    // After a restart the radio can still hold the previous session: start it clean. A power-on or the reset
    // pin starts with a fresh radio already.
    uint32_t resetReason = ESP.getResetInfoPtr()->reason;
    bool restarted = resetReason != REASON_DEFAULT_RST && resetReason != REASON_EXT_SYS_RST;
    if (restarted) WiFi.mode(WIFI_OFF);
    WiFi.setAutoReconnect(false);
    if (wifiSsid.length() > 0) {
        WiFi.mode(WIFI_STA);
        WiFi.disconnect();           // discard any old SDK station credentials in RAM only
        WiFi.hostname(deviceName);   // the name the router lists
        WiFi.setAutoReconnect(true);
        WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str());
        // A restart (after an update, a new password or a crash) comes from a device that was set up and
        // running: give the network as long as after an outage before the setup AP takes over
        if (restarted) state.everConnected = true;
    } else WiFi.mode(WIFI_OFF);

    initWebServer();
    // OTA lives on an unguessable path behind the admin password (see webserver.cpp)
    static String otaUrl = webOtaPath();
    static String otaPass = effectivePassword();
    httpUpdater.setup(&server, otaUrl.c_str(), ADMIN_USER, otaPass.c_str());
    // Every firmware update (pull or upload) must carry a valid signature, once a key is compiled in
    otaInit();
    otaProgressHook = drawOtaProgress;

    state.nextFetchIntervalMs = FETCH_INTERVAL_MS;
    state.fetchNow = true;           // fetch as soon as WiFi is up
    state.lastFrameMs = millis();
    state.lastActivityMs = millis();
    state.displayDirty = true;
}


/**
 * The wind animation runs in one area at a time (the ride screen's right half, or the whole kids screen):
 * coming from a screen with the other area starts it afresh
 */
static void startWindAnimation(const WindArea &area) {
    if (!state.windAnimationActive || windAnimationArea != &area) {
        initWindAnimation(area);
        windAnimationArea = &area;
        state.windAnimationActive = true;
    }
}

static void stopWindAnimation() {
    initWindAnimation(windAnimationArea ? *windAnimationArea : WIND_AREA_RIDE);
    state.windAnimationActive = false;
    state.displayDirty = true;
}


/**
 * Main loop - non-blocking apart from the periodic weather fetch
 */
void loop() {
    if (displayTouchEnabled) touch_update();
    handleTouch();
    cycleScreens();
    demoLoop();

    manageWifi();
    if (bootInfoVisible && (!state.wifiConnected || intervalPassed(bootInfoStartMs, BOOT_INFO_DURATION_MS))) {
        bootInfoVisible = false;
        state.displayDirty = true;
        syncLeaderState(true);
        if (!state.displayOff) render();   // replace the details before a blocking weather fetch
    }
    handleWebServer();
    if (state.mdnsStarted) {
        MDNS.update();
    }

    static bool wasFollowerSynced = false;
    static unsigned long lastLeaderRefreshMs = 0;
    if (multiRole == MULTI_ROLE_LEADER && intervalPassed(lastLeaderRefreshMs, 1000)) {
        lastLeaderRefreshMs = millis();
        syncLeaderState(false);
    }
    multiLoop(state.wifiConnected, state.weatherValid);

    bool followerSynced = multiFollowerSynced();
    if (wasFollowerSynced && !followerSynced) {
        state.displayDirty = true;
        if (!state.weatherValid) state.fetchNow = true;
    }
    wasFollowerSynced = followerSynced;

    updateDayNight();
    managePower();
    // Weather and update checks can block: give the connection details their full display time first.
    if (!bootInfoVisible) {
        handleWeatherFetch();
        // The energy monitor is read while one of its screens is on, and now and then for the flower's best day
        if (!followerSynced && energyFetchIfDue(isEnergyScreen(currentScreen()) && !state.displayOff && !demo.active,
                                                flowerInUse())) {
            noteSolarYield();
            state.displayDirty = true;
        }
        otaLoop(intervalPassed(state.lastActivityMs, 60000UL));   // a check pauses the display: not while in use
    }

    if (state.weatherValid) {
        unsigned long sinceSuccess = millis() - state.lastSuccessMs;
        state.weatherAge = sinceSuccess / 60000UL;
        bool stale = sinceSuccess > 2 * state.lastGoodIntervalMs;
        if (stale != state.weatherStale) {
            state.weatherStale = stale;
            state.displayDirty = true;
        }
    }

    int screen = currentScreen();
    // Every screen redraws after each weather update. The report, kids village and spanned weather also change with the hour.
    if (!followerSynced && timezoneKnown() &&
        (screen == SCREEN_REPORT || screen == SCREEN_VILLAGE ||
         screen == SCREEN_SPAN_WEATHER || screen == SCREEN_SPAN_BOTH ||
         multiRole == MULTI_ROLE_LEADER)) {
        static int lastHour = -1;
        int hour = localHourOf(time(nullptr));
        if (hour != lastHour) {
            lastHour = hour;
            invalidateSpanWeather();
            if (!state.displayOff) state.displayDirty = true;
        }
    }
    // What goes by the minute: the lit windows, the sun's path, the rain screen's "dry in 25 min", the moon
    static long lastMinute = -1;
    long minute = (long)(time(nullptr) / 60);
    if (minute != lastMinute) {
        lastMinute = minute;
        if (!state.displayOff && !followerSynced &&
            (screen == SCREEN_RIDE || screen == SCREEN_RIDE_OTHER || screen == SCREEN_VILLAGE || isSceneScreen(screen))) {
            state.displayDirty = true;
        }
    }
    // Clock screens redraw every second (blinking colon / seconds tile)
    if (!state.displayOff) {
        if (followerSynced) {
            const MultiState& fs = multiFollowerState();
            if (fs.mode == MULTI_MODE_CLOCK || fs.mode == MULTI_MODE_BOTH || fs.mode == MULTI_MODE_NONE) {
                static uint32_t lastFollowerSec = 0;
                uint32_t epochSec = 0;
                uint16_t subSecMs = 0;
                unsigned long animMs = 0;
                multiFollowerNow(epochSec, subSecMs, animMs);
                if (epochSec != lastFollowerSec) {
                    lastFollowerSec = epochSec;
                    state.displayDirty = true;
                }
            }
        } else if (screen == SCREEN_CLOCK || screen == SCREEN_SPAN_CLOCK || screen == SCREEN_SPAN_BOTH) {
            static time_t lastSecond = 0;
            time_t nowSecond = time(nullptr);
            if (nowSecond != lastSecond) {
                lastSecond = nowSecond;
                state.displayDirty = true;
            }
        }
    }

    // Animation frame tick (15 FPS); nothing to draw while the panel is off
    uint8_t idSlot = 0;
    bool identifying = multiIdentifyActive(idSlot);
    if (!state.displayOff && intervalPassed(state.lastFrameMs, RAIN_FRAME_INTERVAL)) {
        if (identifying) {
            // Static Identify frame until timeout
        } else if (followerSynced) {
            const MultiState& fs = multiFollowerState();
            if (fs.mode == MULTI_MODE_TRAIN ||
                ((fs.mode == MULTI_MODE_WEATHER || fs.mode == MULTI_MODE_BOTH) && followerWeatherMoving)) {
                state.displayDirty = true;
            }
        } else if (reportBlow.active) {
            reportBlow.frame++;
            state.displayDirty = true;
        } else if (screen == SCREEN_AQUARIUM || screen == SCREEN_SPAN_TRAIN || (screen == SCREEN_RAIN && rainFalling)) {
            state.displayDirty = true;
        } else if (!state.weatherValid && !demo.active) {
            state.displayDirty = true;   // loading animation
        } else if (screen == SCREEN_RIDE || screen == SCREEN_RIDE_OTHER || screen == SCREEN_VILLAGE) {
            WeatherData weather = getCurrentWeather();
            if (villageLife.smoke || villageLife.thunder) state.displayDirty = true;
            bool rain = weather.condition == WEATHER_RAIN;
            bool gustsOn = weather.condition == WEATHER_WIND;
            bool leavesOn = leavesBlowing(autumnNow(), weather.condition, weather.windKmh);
            if (rain) {
                float rainIntensity = min(weather.precipMm * 2.0f, 20.0f);
                updateRainAnimation((int)weather.windKmh, rainIntensity);
                state.rainAnimationActive = true;
                state.displayDirty = true;
            } else if (state.rainAnimationActive) {
                // Rain stopped - reset animation completely
                initRainAnimation();
                state.rainAnimationActive = false;
                state.displayDirty = true;
            }
            if (!rain && (gustsOn || leavesOn)) {
                startWindAnimation(WIND_AREA_RIDE);
                updateWindAnimation((int)weather.windKmh, gustsOn, leavesOn);
                state.displayDirty = true;
            } else if (state.windAnimationActive) {
                // The wind dropped, or it started to rain: stop the gusts and leaves
                stopWindAnimation();
            }
        } else if (screen == SCREEN_WEATHER || screen == SCREEN_CLOTHES) {
            // Autumn leaves blow across the kids screens
            WeatherData w = getCurrentWeather();
            int weatherNow = kidsWeatherFor(w.code, w.gustKmh, kidsLimits.windyGustKmh);
            if (kidsLeavesBlowing(autumnNow(), weatherNow, w.gustKmh)) {
                startWindAnimation(WIND_AREA_KIDS);
                updateWindAnimation((int)w.gustKmh, false, true);
                state.displayDirty = true;
            } else if (state.windAnimationActive && windAnimationBusy()) {
                updateWindAnimation((int)w.gustKmh, false, false);   // the wind dropped: the leaves on their way blow off
                state.displayDirty = true;
            } else if (state.windAnimationActive) {
                stopWindAnimation();
            }
            if (screen == SCREEN_WEATHER && kidsWeatherMoving) state.displayDirty = true;   // the time-lapse plays
        } else if (leaderTileAnimates(screen)) {
            state.displayDirty = true;
        } else if (screen == SCREEN_CAT || isEnergyScreen(screen)) {
            state.displayDirty = true;   // the paw beckons, the fan turns, the power flows
        } else if (screen == SCREEN_COUNTDOWN) {
            KidsCountdown countdown = kidsCountdownNow();
            if (countdown.active && countdown.sleeps == 0) state.displayDirty = true;   // confetti on the day itself
        }
        state.lastFrameMs = millis();
    }

    // Render ONLY if something actually changed
    if (state.displayDirty && !state.displayOff) {
        render();
    }

    delay(1);   // let the WiFi stack run
}
