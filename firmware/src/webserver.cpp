// Dayspeck Bedside Display — Embedded Web Server Implementation
//
// Security model:
//  * every route requires the admin password (HTTP Basic auth, user "admin"); repeated failures
//    lock the device out for a minute
//  * state-changing routes must be POST and carry the per-boot token in the X-Dayspeck header.
//    The token can only be read by same-origin script (/api/token), which defeats cross-site
//    request forgery against a browser that has cached the Basic credentials
//  * OTA uploads live on /update-<token> behind the same password; with a key compiled in, every
//    update (uploaded or pulled from the relay, see ota.h) must carry a valid signature
//  * secrets (WiFi password, API key) are never sent back to the browser
//  * Basic auth is not encrypted: anyone who can sniff the LAN can read the password.
#include "webserver.h"
#include "config.h"
#include "weather.h"
#include "app_state.h"
#include "security.h"
#include "version.h"
#include "ota.h"
#include "touch.h"
#include <LittleFS.h>
#include <ArduinoJson.h>
#include <ESP8266WiFi.h>
#include "energy.h"
#include "multi.h"
#include "json_io.h"
#include "config_policy.h"
#include <StreamDev.h>
#include <stdlib.h>
#include <vector>
#include <lwip/tcp.h>

ESP8266WebServer server(80);

#define MAX_SSID_LOCATIONS   10
#define MAX_SSID_LEN         32
#define MAX_PLACE_NAME_LEN   64
#define MAX_API_URL_LEN      128
#define AUTH_MAX_FAILURES    10
#define AUTH_LOCKOUT_MS      60000UL

static String csrfToken;
static String otaPath = "/update";
static unsigned long rebootAtMs = 0;

static uint8_t authFailures = 0;
static unsigned long authLockUntilMs = 0;

// The page, firmware/web/index.html, gzipped at build time by tools/pio_webui.py (index_html_gz[])
#include "index_html_gz.h"

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

DeserializationError parseJsonStream(JsonDocument& doc, Stream& stream, JsonDocument* filter) {
    if (filter) return deserializeJson(doc, stream, DeserializationOption::Filter(*filter));
    JsonDocument allowAll;
    allowAll.set(true);
    return deserializeJson(doc, stream, DeserializationOption::Filter(allowAll));
}

DeserializationError parseJsonText(JsonDocument& doc, const String& text) {
    StreamConstPtr src(text);
    return parseJsonStream(doc, src);
}

size_t formatJsonText(const JsonDocument& doc, String& out) {
    return serializeJson(doc, out);
}

static __attribute__((noinline)) void sendJson(int code, const JsonDocument& doc) {
    String output;
    formatJsonText(doc, output);
    server.send(code, "application/json", output);
}

static JsonObject ensureObj(JsonDocument& doc, const char* key) {
    return doc[key].is<JsonObject>() ? doc[key].as<JsonObject>() : doc[key].to<JsonObject>();
}

static __attribute__((noinline)) void jCStr(JsonObject& o, const char* k, const char* v) { o[k] = v; }
static __attribute__((noinline)) void jStr(JsonObject& o, const char* k, const String& v) { o[k] = v; }
static __attribute__((noinline)) void jInt(JsonObject& o, const char* k, int v) { o[k] = v; }
static __attribute__((noinline)) void jUlong(JsonObject& o, const char* k, unsigned long v) { o[k] = v; }
static __attribute__((noinline)) void jFlt(JsonObject& o, const char* k, float v) { o[k] = v; }
static __attribute__((noinline)) void jBool(JsonObject& o, const char* k, bool v) { o[k] = v; }

static __attribute__((noinline)) void sendMessage(int code, const char* message) {
    JsonDocument doc;
    doc["message"] = message;
    sendJson(code, doc);
}

static void sendMessage(int code, const String& message) {
    sendMessage(code, message.c_str());
}

// Basic auth with a failure lockout. Sends the 401/429 response itself when it returns false.
static bool authorized() {
    unsigned long now = millis();
    if (authLockUntilMs != 0) {
        if ((long)(now - authLockUntilMs) < 0) {
            sendMessage(429, "Too many failed attempts, try again in a minute");
            return false;
        }
        authLockUntilMs = 0;   // expired: forget it, or ~25 days on it would look like a future deadline again
    }
    if (server.authenticate(ADMIN_USER, effectivePassword().c_str())) {
        authFailures = 0;
        authLockUntilMs = 0;
        return true;
    }
    // The initial request has no credentials; a browser can make several such requests before
    // showing its login dialog. Only an actual rejected credential counts toward the lockout.
    if (server.hasHeader("Authorization") && ++authFailures >= AUTH_MAX_FAILURES) {
        authFailures = 0;
        authLockUntilMs = (now + AUTH_LOCKOUT_MS) | 1;   // | 1: never 0, which means unlocked
        logMessage("Web UI locked for 60 s after repeated failed logins");
    }
    server.requestAuthentication(BASIC_AUTH, "Dayspeck");
    return false;
}

// Read-only route: authentication only
static ESP8266WebServer::THandlerFunction guarded(void (*handler)()) {
    return [handler]() {
        if (!authorized()) return;
        handler();
    };
}

// State-changing route: authentication, POST and the CSRF token
static ESP8266WebServer::THandlerFunction guardedPost(void (*handler)()) {
    return [handler]() {
        if (!authorized()) return;
        if (server.method() != HTTP_POST) {
            sendMessage(405, "POST required");
            return;
        }
        if (server.header("X-Dayspeck") != csrfToken) {
            sendMessage(403, "Missing or invalid request token, reload the page");
            return;
        }
        handler();
    };
}

// Parse a numeric form field strictly (no empty values, no trailing garbage) within [lo, hi]
static bool argFloat(const char* name, float lo, float hi, float& out) {
    String v = server.arg(name);
    v.trim();
    if (v.length() == 0) return false;
    float f;
    if (!parseDecimal(v.c_str(), f) || f < lo || f > hi) return false;
    out = f;
    return true;
}

// Read-modify-write config.json. Writes to a temp file first so that power loss during the
// save cannot leave a truncated config (loadConfig() recovers config.tmp if needed).
// False when the current settings could not be read for another reason than a damaged file (not enough
// memory): saving then would lose everything but the change.
static __attribute__((noinline)) bool beginConfigUpdate(JsonDocument& doc) {
    File file = LittleFS.open("/config.json", "r");
    if (!file) return !LittleFS.exists("/config.json");
    {
        DeserializationError err = parseJsonStream(doc, file);
        file.close();
        if (err && !configFileCorrupt(err)) {
            logMessage("config.json not saved: not enough memory");
            return false;
        }
        if (err) {
            // Keep the broken file for recovery instead of silently destroying it
            doc.clear();
            LittleFS.remove("/config.bad");
            LittleFS.rename("/config.json", "/config.bad");
            logMessage("config.json unreadable, saved as config.bad");
        }
    }
    return true;
}

static __attribute__((noinline)) bool finishConfigUpdate(JsonDocument& doc) {
    doc["version"] = CONFIG_VERSION;
    String json;
    // Only a complete document may replace the settings: all of it in memory, and all of it as text (the String
    // is shorter than what was formatted when it could not grow)
    size_t length = formatJsonText(doc, json);
    if (doc.overflowed() || length == 0 || json.length() != length) return false;
    File out = LittleFS.open("/config.tmp", "w");
    if (!out) return false;
    size_t written = out.write((const uint8_t*)json.c_str(), length);
    out.close();
    // A full filesystem can show only when the file is closed: check what is really there
    File check = LittleFS.open("/config.tmp", "r");
    size_t stored = check ? check.size() : 0;
    check.close();
    if (written != length || stored != length) {
        LittleFS.remove("/config.tmp");
        return false;
    }
    LittleFS.remove("/config.json");
    return LittleFS.rename("/config.tmp", "/config.json");
}

template <typename Fn>
static bool updateConfig(Fn&& mutate) {
    JsonDocument doc;
    if (!beginConfigUpdate(doc)) return false;
    mutate(doc);
    return finishConfigUpdate(doc);
}

static bool validUrl(const String& url) {
    if (url.length() == 0 || url.length() > MAX_API_URL_LEN) return false;
    if (!url.startsWith("http://")) return false;   // plain HTTP only (no TLS on the ESP8266)
    for (size_t i = 0; i < url.length(); i++) {
        char c = url[i];
        if (c <= ' ' || c == '"' || c == '\'' || c == '<' || c == '>' || c == '\\') return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Route handlers
// ---------------------------------------------------------------------------

static void handleRoot() {
    Serial.println(F("HTTP: serving page"));
    // Stored gzipped (a quarter of the size): every browser unpacks it
    server.sendHeader(F("Content-Encoding"), F("gzip"));
    server.send_P(200, "text/html; charset=utf-8", (PGM_P)index_html_gz, sizeof(index_html_gz));
}

// Hands the page its CSRF token and the OTA path. Only same-origin script can read the reply.
static void handleApiToken() {
    JsonDocument doc;
    doc["token"] = csrfToken;
    doc["otaPath"] = otaPath;
    doc["defaultPassword"] = adminPasswordIsDefault();
    sendJson(200, doc);
}

static void handleApiStatus() {
    JsonDocument doc;
    JsonObject root = doc.to<JsonObject>();

    jCStr(root, "firmware", FW_VERSION " (" FW_GIT_HASH ")");
    jFlt(root, "lat", configLat);
    jFlt(root, "lon", configLon);

    jCStr(root, "locationName", manualLocation ? locationName.c_str() : "");
    jCStr(root, "locationSource",
          manualLocation ? "Manual Selection"
          : ssidBasedLocation ? "SSID-based"
          : manualConfigPresent ? "Configuration file"
          : "Default Fallback");

    JsonObject thresholds = doc["thresholds"].to<JsonObject>();
    jFlt(thresholds, "maxRainMm", maxRainMm);
    jFlt(thresholds, "maxWindKmh", maxWindKmh);
    jFlt(thresholds, "minTempC", minTempC);
    jFlt(thresholds, "warnWindKmh", warnWindKmh);
    jFlt(thresholds, "rainProbPct", rainProbPct);

    JsonObject kids = doc["kids"].to<JsonObject>();
    jFlt(kids, "hotFromC", kidsLimits.hotFromC);
    jFlt(kids, "shortsFromC", kidsLimits.shortsFromC);
    jFlt(kids, "sweaterBelowC", kidsLimits.sweaterBelowC);
    jFlt(kids, "coatBelowC", kidsLimits.coatBelowC);
    jFlt(kids, "freezeBelowC", kidsLimits.freezeBelowC);
    jFlt(kids, "windyGustKmh", kidsLimits.windyGustKmh);
    jCStr(kids, "evening", kidsSunsetColumn ? "sunset" : "dinner");
    jInt(kids, "dinnerHour", kidsDinnerHour);
    jBool(kids, "nightColumn", kidsNightColumn);
    jBool(kids, "umbrella", kidsUmbrella);
    JsonArray birthdays = kids["birthdays"].to<JsonArray>();
    for (const KidsBirthday& b : kidsBirthdays) {
        if (b.month == 0) continue;
        JsonObject item = birthdays.add<JsonObject>();
        char date[11];
        snprintf(date, sizeof(date), "%04d-%02d-%02d", b.year, b.month, b.day);
        jCStr(item, "date", date);
        char ini[2] = { b.initial, '\0' };
        jCStr(item, "initial", ini);
    }
    jBool(kids, "halloween", (kidsHolidays & KIDS_HOLIDAY(KIDS_EVENT_HALLOWEEN)) != 0);
    jBool(kids, "sinterklaas", (kidsHolidays & KIDS_HOLIDAY(KIDS_EVENT_SINTERKLAAS)) != 0);
    jBool(kids, "intocht", (kidsHolidays & KIDS_HOLIDAY(KIDS_EVENT_INTOCHT)) != 0);
    jBool(kids, "christmas", (kidsHolidays & KIDS_HOLIDAY(KIDS_EVENT_CHRISTMAS)) != 0);
    jInt(kids, "countdownDays", kidsCountdownDays);
    if (kidsJournaal.month != 0) {
        char date[11];
        snprintf(date, sizeof(date), "%04d-%02d-%02d", kidsJournaal.year, kidsJournaal.month, kidsJournaal.day);
        jCStr(kids, "journaal", date);
    } else {
        jCStr(kids, "journaal", "");
    }

    JsonObject display = doc["display"].to<JsonObject>();
    jInt(display, "previewHr", previewHr);
    jBool(display, "dimAtNight", displayDimAtNight);
    jInt(display, "nightBrightness", displayNightBrightness);
    jInt(display, "sleepMinutes", displaySleepMinutes);
    jBool(display, "alwaysSleep", displayAlwaysSleep);
    jBool(display, "touchEnabled", displayTouchEnabled);
    jInt(display, "cycleSeconds", displayCycleSeconds);
    JsonObject screens = display["screens"].to<JsonObject>();
    JsonArray tapNames = screens["tap"].to<JsonArray>();
    for (int i = 0; i < screensTap.count; i++) tapNames.add(screenName(screensTap.ids[i]));
    JsonArray holdNames = screens["hold"].to<JsonArray>();
    for (int i = 0; i < screensHold.count; i++) holdNames.add(screenName(screensHold.ids[i]));
    jInt(screens, "returnSeconds", screensReturnSeconds);
    jStr(display, "language", displayLanguage);
    jInt(display, "quietStart", quietStartHr);
    jInt(display, "quietEnd", quietEndHr);

    WeatherData current = getCurrentWeather();
    JsonObject cur = doc["current"].to<JsonObject>();
    jFlt(cur, "tempC", current.tempC);
    jFlt(cur, "windKmh", current.windKmh);
    jFlt(cur, "precipMm", current.precipMm);

    JsonObject wifi = doc["wifi"].to<JsonObject>();
    jBool(wifi, "connected", state.wifiConnected);
    jInt(wifi, "signalStrength", state.wifiSignal);
    jStr(wifi, "ssid", wifiSsid);
    jBool(wifi, "passwordSet", wifiPassword.length() > 0);   // the password itself is never sent
    jStr(wifi, "hostname", deviceName);

    JsonObject en = doc["energy"].to<JsonObject>();
    jStr(en, "url", energyUrl);
    jBool(en, "ok", energyFresh());
    if (energyFresh()) jUlong(en, "ageS", energyAgeMs() / 1000);
    jCStr(en, "error", energyLastError());

    JsonObject wapi = doc["weatherApi"].to<JsonObject>();
    jStr(wapi, "url", weatherApiUrl);
    jStr(wapi, "model", weatherModel);
    jStr(wapi, "units", weatherUnits);
    jBool(wapi, "debug", weatherDebug);

    JsonArray ssidLocs = doc["ssidLocations"].to<JsonArray>();
    for (const auto& loc : ssidLocations) {
        JsonObject item = ssidLocs.add<JsonObject>();
        jStr(item, "ssid", loc.ssid);
        jFlt(item, "lat", loc.lat);
        jFlt(item, "lon", loc.lon);
    }

    JsonObject multi = doc["multi"].to<JsonObject>();
    jCStr(multi, "role", multiRoleName(multiRole));
    bool keySet = multiKeyValid(multiKey.c_str());
    jBool(multi, "keySet", keySet);
    uint32_t selfId = multiSelfId();
    char idBuf[9];
    multiFormatId(selfId, idBuf, sizeof(idBuf));
    jCStr(multi, "selfId", idBuf);
    jBool(multi, "synced", multiFollowerSynced());
    jCStr(multi, "leaderName", multiFollowerLeaderName());
    jInt(multi, "slot", multiFollowerSynced() ? multiFollowerState().slot : multiLeaderSlot());
    jInt(multi, "count", multiFollowerSynced() ? multiFollowerState().count : multiLeaderCount());

    JsonArray members = multi["members"].to<JsonArray>();
    for (uint8_t i = 0; i < multiMemberCount; i++) {
        JsonObject m = members.add<JsonObject>();
        multiFormatId(multiMembers[i].id, idBuf, sizeof(idBuf));
        jCStr(m, "id", idBuf);
        jCStr(m, "name", (multiMembers[i].id == selfId) ? deviceName.c_str() : multiMembers[i].name);
        jBool(m, "online", multiMemberOnline(multiMembers[i].id));
    }

    uint8_t myTag[4] = {};
    multiGroupTagNow(myTag);
    JsonArray peers = multi["peers"].to<JsonArray>();
    const MultiPeerTable& pt = multiPeers();
    unsigned long nowMs = millis();
    for (size_t i = 0; i < MULTI_MAX_PEERS; i++) {
        const MultiPeer& p = pt.entries[i];
        if (!p.used || p.chipId == selfId) continue;
        JsonObject po = peers.add<JsonObject>();
        multiFormatId(p.chipId, idBuf, sizeof(idBuf));
        jCStr(po, "id", idBuf);
        jCStr(po, "name", p.name);
        jCStr(po, "role", multiRoleName(p.role));
        jBool(po, "keyMatch", keySet && (p.flags & MULTI_BEACON_HAS_KEY) != 0 && memcmp(p.groupTag, myTag, 4) == 0);
        jUlong(po, "ageS", (unsigned long)((nowMs - p.lastSeenMs) / 1000UL));
    }

    JsonObject debug = doc["debug"].to<JsonObject>();
    jBool(debug, "weatherValid", state.weatherValid);
    jUlong(debug, "weatherAge", state.weatherAge);
    jBool(debug, "mdnsStarted", state.mdnsStarted);

    sendJson(200, doc);
}

static void handleApiThresholds() {
    float rain, wind, temp, warn, prob;
    if (!argFloat("maxRain", 0, 100, rain) || !argFloat("maxWind", 0, 200, wind) ||
        !argFloat("minTemp", -50, 50, temp) || !argFloat("warnWind", 0, 200, warn) ||
        !argFloat("rainProb", 0, 101, prob)) {
        sendMessage(400, "Invalid value: rain 0-100 mm, winds 0-200 km/h, temperature -50 to 50 C, rain chance 0-101 %");
        return;
    }
    if (warn > wind) {
        sendMessage(400, "The warning wind speed cannot exceed the maximum wind speed");
        return;
    }

    bool saved = updateConfig([&](JsonDocument& doc) {
        JsonObject t = ensureObj(doc, "thresholds");
        t["maxRainMm"] = rain;
        t["maxWindKmh"] = wind;
        t["minTempC"] = temp;
        t["warnWindKmh"] = warn;
        t["rainProbPct"] = prob;
    });
    if (!saved) {
        sendMessage(500, "Could not save configuration");
        return;
    }
    maxRainMm = rain;
    maxWindKmh = wind;
    minTempC = temp;
    warnWindKmh = warn;
    rainProbPct = prob;
    state.fetchNow = true;   // ratings are computed from the forecast: refresh with the new limits
    sendMessage(200, "Thresholds saved");
}

static bool argInt(const char* name, int lo, int hi, int& out);

static void handleApiKids() {
    float hot, shorts, sweater, coat, freeze, gust;
    int dinner;
    if (!argFloat("hot", -30, 50, hot) || !argFloat("shorts", -30, 50, shorts) ||
        !argFloat("sweater", -30, 50, sweater) || !argFloat("coat", -30, 50, coat) ||
        !argFloat("freeze", -30, 50, freeze) || !argFloat("gust", 1, 150, gust) ||
        !argInt("dinner", KIDS_DINNER_MIN_HR, KIDS_DINNER_MAX_HR, dinner)) {
        sendMessage(400, "Invalid value: temperatures -30 to 50 C, wind 1-150 km/h, dinner time 15-21");
        return;
    }
    bool nightColumn = server.hasArg("nightColumn");
    bool umbrella = server.hasArg("umbrella");
    String evening = server.arg("evening");
    if (evening != "dinner" && evening != "sunset") {
        sendMessage(400, "The evening column must be dinner or sunset");
        return;
    }
    KidsLimits k = { hot, shorts, sweater, coat, freeze, gust };
    if (!kidsLimitsValid(k)) {
        sendMessage(400, "The limits must go from warm to cold: sun cap from >= shorts from >= sweater below >= winter coat below >= hat below");
        return;
    }

    bool saved = updateConfig([&](JsonDocument& doc) {
        JsonObject o = ensureObj(doc, "kids");
        o["hotFromC"] = hot;
        o["shortsFromC"] = shorts;
        o["sweaterBelowC"] = sweater;
        o["coatBelowC"] = coat;
        o["freezeBelowC"] = freeze;
        o["windyGustKmh"] = gust;
        o["evening"] = evening;
        o["dinnerHour"] = dinner;
        o["nightColumn"] = nightColumn;
        o["umbrella"] = umbrella;
    });
    if (!saved) {
        sendMessage(500, "Could not save configuration");
        return;
    }
    kidsLimits = k;
    kidsDinnerHour = dinner;
    kidsSunsetColumn = evening == "sunset";
    kidsNightColumn = nightColumn;
    kidsUmbrella = umbrella;
    invalidateSpanWeather();
    state.displayDirty = true;
    sendMessage(200, "Clothing settings saved");
}

static bool argInt(const char* name, int lo, int hi, int& out) {
    float v;
    if (!argFloat(name, (float)lo, (float)hi, v) || v != (float)(int)v) return false;
    out = (int)v;
    return true;
}

static void handleApiCountdown() {
    int days;
    if (!argInt("countdownDays", 1, KIDS_MAX_COUNTDOWN_DAYS, days)) {
        sendMessage(400, "Invalid value: show from 1-60 sleeps before the day");
        return;
    }
    KidsBirthday b[KIDS_MAX_BIRTHDAYS] = {};
    String dates[KIDS_MAX_BIRTHDAYS];
    for (int i = 0; i < KIDS_MAX_BIRTHDAYS; i++) {
        String n = String(i + 1);
        dates[i] = server.arg("birthday" + n);
        dates[i].trim();
        if (dates[i].length() == 0) continue;   // not set
        if (!parseIsoDate(dates[i].c_str(), b[i].year, b[i].month, b[i].day)) {
            sendMessage(400, "Invalid birthday: use a date of birth (YYYY-MM-DD)");
            return;
        }
        b[i].initial = kidsInitial(server.arg("initial" + n).c_str());
    }
    KidsDate journaal = {};
    String journaalDate = server.arg("journaal");
    journaalDate.trim();
    if (journaalDate.length() != 0 && !parseIsoDate(journaalDate.c_str(), journaal.year, journaal.month, journaal.day)) {
        sendMessage(400, "Invalid Sinterklaasjournaal date (YYYY-MM-DD)");
        return;
    }
    unsigned holidays = 0;
    if (server.hasArg("halloween")) holidays |= KIDS_HOLIDAY(KIDS_EVENT_HALLOWEEN);
    if (server.hasArg("sinterklaas")) holidays |= KIDS_HOLIDAY(KIDS_EVENT_SINTERKLAAS);
    if (server.hasArg("intocht")) holidays |= KIDS_HOLIDAY(KIDS_EVENT_INTOCHT);
    if (server.hasArg("christmas")) holidays |= KIDS_HOLIDAY(KIDS_EVENT_CHRISTMAS);

    bool saved = updateConfig([&](JsonDocument& doc) {
        JsonObject o = ensureObj(doc, "kids");
        JsonArray list = o["birthdays"].to<JsonArray>();
        for (int i = 0; i < KIDS_MAX_BIRTHDAYS; i++) {
            if (b[i].month == 0) continue;
            JsonObject item = list.add<JsonObject>();
            item["date"] = dates[i];
            item["initial"] = b[i].initial ? String(b[i].initial) : String();
        }
        o["halloween"] = (holidays & KIDS_HOLIDAY(KIDS_EVENT_HALLOWEEN)) != 0;
        o["sinterklaas"] = (holidays & KIDS_HOLIDAY(KIDS_EVENT_SINTERKLAAS)) != 0;
        o["intocht"] = (holidays & KIDS_HOLIDAY(KIDS_EVENT_INTOCHT)) != 0;
        o["christmas"] = (holidays & KIDS_HOLIDAY(KIDS_EVENT_CHRISTMAS)) != 0;
        o["countdownDays"] = days;
        o["journaal"] = journaalDate;   // "" = none
    });
    if (!saved) {
        sendMessage(500, "Could not save configuration");
        return;
    }
    memcpy(kidsBirthdays, b, sizeof(kidsBirthdays));
    kidsHolidays = holidays;
    kidsCountdownDays = days;
    kidsJournaal = journaal;
    state.displayDirty = true;
    sendMessage(200, "Countdowns saved");
}

static void handleApiDisplay() {
    int preview, sleepMin, qStart, qEnd, nightPct;
    if (!argInt("previewHr", 0, 24, preview) || !argInt("sleepMinutes", 0, 600, sleepMin) ||
        !argInt("quietStart", -1, 23, qStart) || !argInt("quietEnd", -1, 23, qEnd) ||
        !argInt("nightBrightness", 1, 100, nightPct)) {
        sendMessage(400, "Invalid value: hours 0-24 (quiet hours -1 to 23), sleep 0-600 minutes, night brightness 1-100 %");
        return;
    }
    if ((qStart < 0) != (qEnd < 0)) {
        sendMessage(400, "Set both the start and the end of the quiet hours, or neither (-1)");
        return;
    }
    bool dim = server.hasArg("dimAtNight");
    bool alwaysSleep = server.hasArg("alwaysSleep");
    bool touchOn = server.hasArg("touchEnabled");
    if (!touchOn && alwaysSleep) {
        sendMessage(400, "Always sleep needs the touch sensor: it is the only way to wake the screen");
        return;
    }
    String language = server.arg("language");
    if (language != "en" && language != "nl") language = "en";

    bool saved = updateConfig([&](JsonDocument& doc) {
        doc["previewHr"] = preview;
        JsonObject d = ensureObj(doc, "display");
        d["dimAtNight"] = dim;
        d["nightBrightness"] = nightPct;
        d["sleepMinutes"] = sleepMin;
        d["alwaysSleep"] = alwaysSleep;
        d["touchEnabled"] = touchOn;
        d["language"] = language;
        d["quietStart"] = qStart;
        d["quietEnd"] = qEnd;
    });
    if (!saved) {
        sendMessage(500, "Could not save configuration");
        return;
    }
    previewHr = preview;
    displayDimAtNight = dim;
    displayNightBrightness = nightPct;
    displaySleepMinutes = sleepMin;
    displayAlwaysSleep = alwaysSleep;
    if (touchOn && !displayTouchEnabled) touch_init();   // switched on while running: set the pin up now
    displayTouchEnabled = touchOn;
    displayLanguage = language;
    quietStartHr = qStart;
    quietEndHr = qEnd;
    invalidateSpanWeather();
    state.displayDirty = true;
    sendMessage(200, "Display settings saved");
}

// A comma-separated list of screen names ("" = empty), at most MAX_SCREEN_SLOTS
static bool parseScreenList(const String& text, ScreenList& out) {
    out.count = 0;
    int start = 0;
    while (start < (int)text.length()) {
        int comma = text.indexOf(',', start);
        if (comma < 0) comma = text.length();
        String name = text.substring(start, comma);
        name.trim();
        int id = screenFromName(name.c_str());
        if (id < 0 || out.count >= MAX_SCREEN_SLOTS) return false;
        out.ids[out.count++] = (uint8_t)id;
        start = comma + 1;
    }
    return true;
}

static void handleApiDemo() {
    String action = server.arg("action");
    if (action == "start") {
        startDemo(server.arg("repeat") == "1");
        sendMessage(200, "Demo started");
    } else if (action == "stop") {
        stopDemo();
        sendMessage(200, "Demo stopped");
    } else {
        sendMessage(400, "action must be start or stop");
    }
}

static void handleApiScreens() {
    ScreenList tap = {}, hold = {};
    int returnSecs, cycleSecs;
    if (!parseScreenList(server.arg("tap"), tap) || !parseScreenList(server.arg("hold"), hold)) {
        sendMessage(400, "Unknown screen, or more than 6 in a list");
        return;
    }
    if (!screenListsValid(tap, hold)) {
        sendMessage(400, "The tap list needs at least one screen, and its first one (the home screen) cannot be the clock or the countdown");
        return;
    }
    if (!argInt("returnSeconds", 0, 3600, returnSecs) || !argInt("cycleSeconds", 0, 3600, cycleSecs) || cycleSecs == 1) {
        sendMessage(400, "Back to home: 0-3600 seconds; cycle: 0 (off) or 2-3600 seconds");
        return;
    }

    bool saved = updateConfig([&](JsonDocument& doc) {
        JsonObject d = ensureObj(doc, "display");
        JsonObject screens = d["screens"].to<JsonObject>();
        JsonArray t = screens["tap"].to<JsonArray>();
        for (int i = 0; i < tap.count; i++) t.add(screenName(tap.ids[i]));
        JsonArray h = screens["hold"].to<JsonArray>();
        for (int i = 0; i < hold.count; i++) h.add(screenName(hold.ids[i]));
        screens["returnSeconds"] = returnSecs;
        d["cycleSeconds"] = cycleSecs;
    });
    if (!saved) {
        sendMessage(500, "Could not save configuration");
        return;
    }
    screensTap = tap;
    screensHold = hold;
    screensReturnSeconds = returnSecs;
    displayCycleSeconds = cycleSecs;
    state.screen = ScreenNav{ 0, 0 };   // start at the (new) home screen
    state.screenEnteredMs = millis();
    state.lastCycleMs = millis();
    invalidateSpanWeather();
    state.displayDirty = true;
    sendMessage(200, "Screens saved");
}

static void handleApiLocation() {
    float lat, lon;
    if (!argFloat("lat", -90, 90, lat) || !argFloat("lon", -180, 180, lon)) {
        sendMessage(400, "Latitude must be -90 to 90 and longitude -180 to 180");
        return;
    }
    // Two decimals (about 1 km) is plenty for a forecast grid of a few km, and does not pinpoint a house
    lat = roundf(lat * 100.0f) / 100.0f;
    lon = roundf(lon * 100.0f) / 100.0f;
    String name = server.arg("place");
    name.trim();
    if (name.length() > MAX_PLACE_NAME_LEN) name = name.substring(0, MAX_PLACE_NAME_LEN);

    bool saved = updateConfig([&](JsonDocument& doc) {
        doc["lat"] = lat;
        doc["lon"] = lon;
        doc["locationName"] = name;
        doc["manualLocation"] = true;
    });
    if (!saved) {
        sendMessage(500, "Could not save configuration");
        return;
    }
    configLat = lat;
    configLon = lon;
    locationName = name;
    manualLocation = true;
    state.fetchNow = true;
    String coords = String(lat, 2) + ", " + String(lon, 2);
    sendMessage(200, "Location set to " + (name.length() ? name + " (" + coords + ")" : coords));
}

static void handleApiWifiScan() {
    JsonDocument doc;
    JsonArray networks = doc["networks"].to<JsonArray>();

    int apCount = WiFi.scanNetworks();
    for (int i = 0; i < apCount; i++) {
        JsonObject ap = networks.add<JsonObject>();
        ap["ssid"] = WiFi.SSID(i);
        ap["signalStrength"] = WiFi.RSSI(i);
        ap["encryptionType"] = WiFi.encryptionType(i);
    }
    WiFi.scanDelete();

    sendJson(200, doc);
}

static void handleApiLogs() {
    JsonDocument doc;
    JsonArray logs = doc["logs"].to<JsonArray>();

    for (size_t i = 0; i < getLogCount(); i++) {
        logs.add(String(getLogEntry(i)));
    }

    logs.add("[SYS] Free heap: " + String(system_get_free_heap_size()) + " bytes");
    logs.add("[SYS] Weather valid: " + String(state.weatherValid ? "yes" : "no"));
    logs.add("[SYS] Weather age: " + String(state.weatherAge) + " min");
    logs.add("[SYS] mDNS: " + String(state.mdnsStarted ? "started" : "not started"));

    sendJson(200, doc);
}

static void handleApiWifiConfig() {
    String newSsid = server.arg("ssid");
    String newPassword = server.arg("password");

    if (newSsid.length() == 0 || newSsid.length() > MAX_SSID_LEN) {
        sendMessage(400, "The network name must be 1-32 characters");
        return;
    }
    // An empty password field means "unchanged" for the current network
    if (newPassword.length() == 0 && newSsid == wifiSsid) {
        newPassword = wifiPassword;
    }
    if (newPassword.length() != 0 && (newPassword.length() < PASSWORD_MIN_LEN || newPassword.length() > PASSWORD_MAX_LEN)) {
        sendMessage(400, "A WiFi password must be 8-63 characters (leave empty for an open network)");
        return;
    }

    bool saved = updateConfig([&](JsonDocument& doc) {
        JsonObject w = ensureObj(doc, "wifi");
        w["ssid"] = newSsid;
        w["password"] = newPassword;
    });
    if (!saved) {
        sendMessage(500, "Could not save configuration");
        return;
    }

    wifiSsid = newSsid;
    wifiPassword = newPassword;

    // Let the response reach the phone before a radio channel change can interrupt it.
    state.wifiChangePending = true;
    state.wifiChangeRequestedMs = millis();
    sendMessage(200, ("WiFi saved. Connecting shortly; your phone may leave Dayspeck. "
                      "If successful, join your WiFi and open http://" + deviceName +
                      ".local or use its address in your router. If it fails, reconnect to Dayspeck.").c_str());
}

static void handleApiEnergy() {
    String url = server.arg("energyUrl");
    url.trim();
    if (url.length() > 0 && !validUrl(url)) {
        sendMessage(400, "The energy monitor address must start with http:// (max 128 characters; https is not supported)");
        return;
    }
    if (!updateConfig([&](JsonDocument& doc) { doc["energyUrl"] = url; })) {
        sendMessage(500, "Could not save configuration");
        return;
    }
    if (url != energyUrl) energyForget();
    energyUrl = url;
    state.displayDirty = true;
    sendMessage(200, url.length() ? "Energy monitor saved" : "Energy monitor switched off");
}

static void handleApiWeatherConfig() {
    String apiUrl = server.arg("apiUrl");
    String model = server.hasArg("weatherModel") ? server.arg("weatherModel") : weatherModel;
    if (model != "best_match" && model != "knmi_seamless") {
        sendMessage(400, "Choose Automatic or Netherlands for the forecast model");
        return;
    }
    String units = server.arg("units");
    bool debug = server.hasArg("weatherDebug");

    apiUrl.trim();
    if (!validUrl(apiUrl)) {
        sendMessage(400, "The API URL must start with http:// (max 128 characters; https is not supported)");
        return;
    }
    if (units != "metric" && units != "imperial") {
        sendMessage(400, "Units must be metric or imperial");
        return;
    }

    bool saved = updateConfig([&](JsonDocument& doc) {
        doc["weatherApiUrl"] = apiUrl;
        doc["weatherModel"] = model;
        doc["weatherUnits"] = units;
        doc["weatherDebug"] = debug;
    });
    if (!saved) {
        sendMessage(500, "Could not save configuration");
        return;
    }

    weatherApiUrl = apiUrl;
    weatherModel = model;
    weatherUnits = units;
    weatherDebug = debug;
    state.fetchNow = true;
    invalidateSpanWeather();
    sendMessage(200, "Weather API configuration saved");
}

static void handleApiMulti() {
    String roleStr = server.arg("role");
    roleStr.trim();
    roleStr.toLowerCase();
    if (roleStr != "off" && roleStr != "leader" && roleStr != "follower") {
        sendMessage(400, "Choose Off, Leader or Follower");
        return;
    }
    uint8_t newRole = multiRoleFromName(roleStr.c_str());

    String key = server.arg("key");
    if (key.length() == 0) {
        if (multiKeyValid(multiKey.c_str())) {
            key = multiKey;
        } else if (newRole != MULTI_ROLE_OFF) {
            sendMessage(400, "Set a group key (4-32 characters)");
            return;
        }
    } else if (!multiKeyValid(key.c_str())) {
        sendMessage(400, "Group key must be 4-32 printable ASCII characters");
        return;
    }

    MultiMember newMembers[MULTI_MAX_DEVICES];
    uint8_t newCount = 0;
    uint32_t selfId = multiSelfId();
    auto resolveMemberName = [&](uint32_t id, char* out, size_t cap) {
        if (id == selfId) {
            snprintf(out, cap, "%s", deviceName.c_str());
            return;
        }
        const MultiPeer* p = multiPeerFind(multiPeers(), id);
        if (p && p->name[0] != '\0') {
            snprintf(out, cap, "%s", p->name);
            return;
        }
        for (uint8_t j = 0; j < multiMemberCount; j++) {
            if (multiMembers[j].id == id && multiMembers[j].name[0] != '\0') {
                snprintf(out, cap, "%s", multiMembers[j].name);
                return;
            }
        }
        out[0] = '\0';
    };

    if (newRole == MULTI_ROLE_LEADER) {
        String membersArg = server.arg("members");
        bool hasSelf = false;
        int start = 0;
        while (start < (int)membersArg.length()) {
            int comma = membersArg.indexOf(',', start);
            String tok = (comma < 0) ? membersArg.substring(start) : membersArg.substring(start, comma);
            tok.trim();
            start = (comma < 0) ? (int)membersArg.length() : comma + 1;
            if (tok.length() == 0) continue;

            uint32_t id = 0;
            if (!multiParseId(tok.c_str(), id)) {
                sendMessage(400, "Invalid device ID in members list");
                return;
            }
            bool dup = false;
            for (uint8_t j = 0; j < newCount; j++) {
                if (newMembers[j].id == id) { dup = true; break; }
            }
            if (dup) continue;
            if (newCount >= MULTI_MAX_DEVICES) {
                sendMessage(400, "At most 6 devices can be grouped");
                return;
            }
            newMembers[newCount].id = id;
            resolveMemberName(id, newMembers[newCount].name, sizeof(newMembers[newCount].name));
            if (id == selfId) hasSelf = true;
            newCount++;
        }
        if (!hasSelf) {
            if (newCount >= MULTI_MAX_DEVICES) {
                sendMessage(400, "At most 6 devices including this leader");
                return;
            }
            newMembers[newCount].id = selfId;
            resolveMemberName(selfId, newMembers[newCount].name, sizeof(newMembers[newCount].name));
            newCount++;
        }
    } else {
        newCount = multiMemberCount;
        for (uint8_t i = 0; i < newCount; i++) newMembers[i] = multiMembers[i];
    }

    bool saved = updateConfig([&](JsonDocument& doc) {
        JsonObject m = doc["multi"].to<JsonObject>();
        m["role"] = multiRoleName(newRole);
        m["key"] = key;
        JsonArray arr = m["members"].to<JsonArray>();
        for (uint8_t i = 0; i < newCount; i++) {
            char buf[9];
            multiFormatId(newMembers[i].id, buf, sizeof(buf));
            JsonObject item = arr.add<JsonObject>();
            item["id"] = buf;
            item["name"] = newMembers[i].name;
        }
    });
    if (!saved) {
        sendMessage(500, "Could not save configuration");
        return;
    }

    multiRole = newRole;
    multiKey = key;
    multiMemberCount = newCount;
    for (uint8_t i = 0; i < newCount; i++) multiMembers[i] = newMembers[i];
    multiNotifyConfigChanged();
    invalidateSpanWeather();
    if (newRole != MULTI_ROLE_FOLLOWER && !state.weatherValid) state.fetchNow = true;
    state.displayDirty = true;
    sendMessage(200, "Multi-device settings saved");
}

static void handleApiMultiIdentify() {
    uint32_t targetId = 0;
    if (!multiParseId(server.arg("id").c_str(), targetId)) {
        sendMessage(400, "Invalid device ID");
        return;
    }
    if (targetId != multiSelfId() && !multiKeyValid(multiKey.c_str())) {
        sendMessage(409, "Set a group key before identifying other devices");
        return;
    }
    uint8_t slotNum = 0;
    for (uint8_t i = 0; i < multiMemberCount; i++) {
        if (multiMembers[i].id == targetId) {
            slotNum = i + 1;
            break;
        }
    }
    if (!multiTriggerIdentify(targetId, slotNum)) {
        sendMessage(404, "Device not reachable on the network");
        return;
    }
    sendMessage(200, "Flashing display...");
}

// Persist the whole ssidLocations list
static bool saveSsidLocations() {
    return updateConfig([](JsonDocument& doc) {
        JsonArray arr = doc["ssidLocations"].to<JsonArray>();
        for (const auto& l : ssidLocations) {
            JsonObject item = arr.add<JsonObject>();
            item["ssid"] = l.ssid;
            item["lat"] = l.lat;
            item["lon"] = l.lon;
        }
    });
}

static void handleApiSsidLocation() {
    String ssid = server.arg("ssid");
    float lat, lon;
    if (ssid.length() == 0 || ssid.length() > MAX_SSID_LEN) {
        sendMessage(400, "The network name must be 1-32 characters");
        return;
    }
    if (!argFloat("lat", -90, 90, lat) || !argFloat("lon", -180, 180, lon)) {
        sendMessage(400, "Latitude must be -90 to 90 and longitude -180 to 180");
        return;
    }
    if (ssidLocations.size() >= MAX_SSID_LOCATIONS) {
        sendMessage(400, "At most 10 network locations can be stored");
        return;
    }

    SsidLocation loc;
    loc.ssid = ssid;
    loc.lat = lat;
    loc.lon = lon;
    ssidLocations.push_back(loc);
    if (!saveSsidLocations()) {
        ssidLocations.pop_back();
        sendMessage(500, "Could not save configuration");
        return;
    }
    sendMessage(200, "Location added for " + ssid);
}

static void handleApiSsidLocationDelete() {
    String arg = server.arg("index");
    int index = arg.toInt();
    if (arg.length() == 0 || index < 0 || index >= (int)ssidLocations.size()) {
        sendMessage(400, "Unknown entry");
        return;
    }

    SsidLocation removed = ssidLocations[index];
    ssidLocations.erase(ssidLocations.begin() + index);
    if (!saveSsidLocations()) {
        ssidLocations.insert(ssidLocations.begin() + index, removed);
        sendMessage(500, "Could not save configuration");
        return;
    }
    sendMessage(200, "Entry removed");
}

// Change the admin / setup-AP password. Takes effect after a reboot (OTA and the AP use it).
static void handleApiPassword() {
    String current = server.arg("current");
    String newPassword = server.arg("newPassword");

    if (current != effectivePassword()) {
        sendMessage(403, "The current password is incorrect");
        return;
    }
    if (newPassword.length() < PASSWORD_MIN_LEN || newPassword.length() > PASSWORD_MAX_LEN) {
        sendMessage(400, "The new password must be 8-63 characters");
        return;
    }

    bool saved = updateConfig([&](JsonDocument& doc) {
        JsonObject a = ensureObj(doc, "auth");
        a["password"] = newPassword;
        a.remove("defaultPassword");
    });
    if (!saved) {
        sendMessage(500, "Could not save configuration");
        return;
    }

    adminPassword = newPassword;
    rebootAtMs = (millis() + 1500) | 1;
    sendMessage(200, "Password changed. The device restarts now; sign in again with the new password.");
}

bool saveDefaultPassword(const String& password) {
    return updateConfig([&](JsonDocument& doc) { ensureObj(doc, "auth")["defaultPassword"] = password; });
}

bool saveHostname(const String& name) {
    return updateConfig([&](JsonDocument& doc) { doc["hostname"] = name; });
}

// Rename the device on the network; it restarts to announce the new name
static void handleApiHostname() {
    String name = server.arg("hostname");
    name.trim();
    name.toLowerCase();
    if (name.endsWith(".local")) name.remove(name.length() - 6);
    if (!hostnameValid(name.c_str())) {
        sendMessage(400, "A device name is 1-24 letters, digits or hyphens (not at the start or end)");
        return;
    }
    if (!saveHostname(name)) {
        sendMessage(500, "Could not save configuration");
        return;
    }
    deviceName = name;
    rebootAtMs = (millis() + 1500) | 1;
    sendMessage(200, ("Renamed. The device restarts now; then open http://" + name + ".local").c_str());
}

// Pull update status for the Firmware Update card
static void handleApiOta() {
    JsonDocument doc;
    doc["current"] = FW_VERSION;
    doc["build"] = FW_GIT_HASH;
    doc["variant"] = OTA_VARIANT;
    doc["keySet"] = otaStatus.keySet;
    doc["url"] = otaServerUrl;
    doc["autoCheck"] = otaAutoCheck;
    doc["checkedMinutesAgo"] = otaStatus.checked ? (long)((millis() - otaStatus.lastCheckMs) / 60000UL) : -1L;
    doc["latest"] = otaStatus.latestVersion;
    doc["notes"] = otaStatus.notes;
    doc["available"] = otaStatus.available;
    doc["size"] = otaStatus.size;
    doc["freeSpace"] = otaFreeSpace();
    doc["error"] = otaStatus.error;
    sendJson(200, doc);
}

static void handleApiOtaCheck() {
    if (!state.wifiConnected) {
        sendMessage(409, "Not connected to WiFi");
        return;
    }
    if (otaServerUrl.length() == 0) {
        sendMessage(409, "Set the update server first");
        return;
    }
    otaRequestCheck();
    sendMessage(202, "Checking for updates...");
}

static void handleApiOtaInstall() {
    if (!otaStatus.keySet) {
        sendMessage(409, "This build has no update key");
        return;
    }
    if (!otaStatus.available) {
        sendMessage(409, "No update available, check first");
        return;
    }
    if (otaStatus.size > otaFreeSpace()) {
        sendMessage(409, "The update does not fit in the free flash, flash it over serial once");
        return;
    }
    otaRequestInstall();
    sendMessage(202, "Installing " + otaStatus.latestVersion + ". The display shows the progress; the device "
                     "restarts when it is done (about a minute). This page reloads by itself.");
}

static void handleApiOtaSettings() {
    String url = server.arg("url");
    bool autoCheck = server.hasArg("autoCheck");
    url.trim();
    while (url.endsWith("/")) url.remove(url.length() - 1);
    if (url.length() > 0 && !validUrl(url)) {
        sendMessage(400, "The update server must start with http:// (max 128 characters; https is not supported)");
        return;
    }

    bool saved = updateConfig([&](JsonDocument& doc) {
        JsonObject ota = ensureObj(doc, "ota");
        ota["url"] = url;
        ota["autoCheck"] = autoCheck;
    });
    if (!saved) {
        sendMessage(500, "Could not save configuration");
        return;
    }
    otaServerUrl = url;
    otaAutoCheck = autoCheck;
    sendMessage(200, "Update settings saved");
}

// ---------------------------------------------------------------------------
// Setup
// ---------------------------------------------------------------------------

String webOtaPath() {
    return otaPath;
}

void initWebServer() {
    // 64 random bits from the hardware RNG, new on every boot
    char token[17];
    snprintf(token, sizeof(token), "%08x%08x", (unsigned int)RANDOM_REG32, (unsigned int)RANDOM_REG32);
    csrfToken = token;
    otaPath = "/update-" + csrfToken;

    server.collectHeaders("X-Dayspeck");

    server.on("/", []() {
        Serial.println(F("HTTP: request for /"));
        if (authorized()) handleRoot();
        else Serial.println(F("HTTP: authentication requested or locked"));
    });
    struct Route { const char* path; void (*fn)(); };
    static const Route GET_ROUTES[] = {
        { "/api/token", handleApiToken },
        { "/api/status", handleApiStatus },
        { "/api/logs", handleApiLogs },
        { "/api/wifi/scan", handleApiWifiScan },
        { "/api/ota", handleApiOta },
    };
    static const Route POST_ROUTES[] = {
        { "/api/thresholds", handleApiThresholds },
        { "/api/display", handleApiDisplay },
        { "/api/screens", handleApiScreens },
        { "/api/demo", handleApiDemo },
        { "/api/kids", handleApiKids },
        { "/api/countdown", handleApiCountdown },
        { "/api/location", handleApiLocation },
        { "/api/wifi/config", handleApiWifiConfig },
        { "/api/weatherconfig", handleApiWeatherConfig },
        { "/api/energy", handleApiEnergy },
        { "/api/multi", handleApiMulti },
        { "/api/multi/identify", handleApiMultiIdentify },
        { "/api/ssidlocation", handleApiSsidLocation },
        { "/api/ssidlocation/delete", handleApiSsidLocationDelete },
        { "/api/password", handleApiPassword },
        { "/api/hostname", handleApiHostname },
        { "/api/ota/check", handleApiOtaCheck },
        { "/api/ota/install", handleApiOtaInstall },
        { "/api/ota/settings", handleApiOtaSettings },
    };
    for (const Route& r : GET_ROUTES) server.on(r.path, guarded(r.fn));
    for (const Route& r : POST_ROUTES) server.on(r.path, guardedPost(r.fn));

    server.onNotFound([]() { sendMessage(404, "Not found"); });
    server.begin();
    Serial.printf_P(PSTR("HTTP: initial listener %s\n"), server.getServer().status() == LISTEN ? "ready" : "failed");
}

bool restartWebServer() {
    server.begin();
    bool listening = server.getServer().status() == LISTEN;
    Serial.printf_P(PSTR("HTTP: listener after setup AP %s\n"), listening ? "ready" : "failed");
    return listening;
}

void handleWebServer() {
    // A failed tcp_new/bind/listen in the core is otherwise silent. Retry without repeatedly
    // closing a working listener or disturbing any active request.
    static unsigned long lastRetry = 0;
    if (server.getServer().status() != LISTEN && WiFi.getMode() != WIFI_OFF &&
        (unsigned long)(millis() - lastRetry) >= 10000UL) {
        lastRetry = millis();
        restartWebServer();
    }
    server.handleClient();
    if (rebootAtMs != 0 && (long)(millis() - rebootAtMs) >= 0) {
        WiFi.disconnect();   // leave the network cleanly, so it lets us back in at once
        ESP.restart();
    }
}
