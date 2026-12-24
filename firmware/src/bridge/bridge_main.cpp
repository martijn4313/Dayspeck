// Dayspeck OTA Bridge (Step 1 of 2)
//
// Minimal signed firmware for upgrading older ESP-01 (1 MB / 64 KB FS) devices whose running
// image leaves too little free OTA flash space to accept a full dayspeck.bin.gz directly.
// Keeps /config.json strictly read-only, connects with the saved Wi-Fi/admin/hostname settings
// (falling back to the Dayspeck setup AP), shows status on the OLED, verifies the RSA-2048
// signature on uploaded updates, and serves a single upload page for dayspeck.bin.gz.

#include "config.h"
#include "security.h"
#include "ota_pubkey.h"
#include "version.h"
#include "wifi_policy.h"
#include <Arduino.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <ArduinoJson.h>
#include <LittleFS.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <ESP8266HTTPUpdateServer.h>
#include <ESP8266mDNS.h>
#include <Updater.h>
#include <lwip/tcp.h>
#include <memory>
extern "C" {
#include <bearssl/bearssl_rsa.h>
#include <StackThunk.h>
}

#define AP_SSID                    "Dayspeck"
#define HOSTNAME_MAX_LEN           24
#define OTA_SIG_LEN                256
#define OTA_MIN_BLOCK_BYTES        8000
#define AUTH_MAX_FAILURES          10
#define AUTH_LOCKOUT_MS            60000UL
#define WIFI_AP_DELAY_FIRST_MS     0UL
#define WIFI_AP_DELAY_SAVED_MS     30000UL
#define WIFI_AP_RETRY_MS           10000UL
#define WIFI_STA_RETRY_INTERVAL_MS 60000UL
#define WIFI_STA_RETRY_WINDOW_MS   15000UL

static Adafruit_SSD1306 display(OLED_WIDTH, OLED_HEIGHT, &Wire, -1);
static ESP8266WebServer server(80);
static ESP8266HTTPUpdateServer httpUpdater;

static String wifiSsid = WIFI_SSID;
static String wifiPassword = WIFI_PASS;
static String deviceName;
static String otaPath = "/update";
static String otaPass;

static bool oledReady = false;
static bool wifiConnected = false;
static bool apModeStarted = false;
static bool apStartFailed = false;
static bool mdnsStarted = false;
static WifiAttempt staAttempt = WifiAttempt::Idle;
static unsigned long staRetryStartMs = 0;
static unsigned long lastStaRetryMs = 0;
static unsigned long disconnectedSinceMs = 0;
static unsigned long lastApAttemptMs = 0;

static uint8_t authFailures = 0;
static unsigned long authLockUntilMs = 0;

static uint32_t freeOtaSpace() {
    uint32_t free = ESP.getFreeSketchSpace();
    return free > 0x1000 ? ((free - 0x1000) & 0xFFFFF000UL) : 0;
}

static bool bridgeHostnameValid(const char* name) {
    if (!name) return false;
    size_t len = strlen(name);
    if (len == 0 || len > HOSTNAME_MAX_LEN || name[0] == '-' || name[len - 1] == '-') return false;
    for (size_t i = 0; i < len; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

static void drawBridgeScreen(const char* line1, const char* line2, const char* line3, const char* line4) {
    if (!oledReady) return;
    display.clearDisplay();
    display.fillRect(0, 0, OLED_WIDTH, 11, SSD1306_WHITE);
    display.setTextSize(1);
    display.setTextWrap(false);
    display.setTextColor(SSD1306_BLACK);
    display.setCursor(4, 2);
    display.print(F("OTA BRIDGE  1/2"));
    display.setTextColor(SSD1306_WHITE);
    const char* lines[4] = { line1, line2, line3, line4 };
    for (int i = 0; i < 4; i++) {
        if (!lines[i] || !lines[i][0]) continue;
        display.setCursor(2, 16 + i * 12);
        display.print(lines[i]);
    }
    display.display();
}

static void showStatusOnOled() {
    if (wifiConnected) {
        String host = deviceName + ".local";
        String ip = WiFi.localIP().toString();
        char freeLine[24];
        snprintf(freeLine, sizeof(freeLine), "Free: %lu KB", (unsigned long)(freeOtaSpace() / 1024UL));
        drawBridgeScreen("Ready for upload", host.c_str(), ip.c_str(), freeLine);
    } else if (apModeStarted) {
        String pw = "PW: " + effectivePassword();
        String ip = "IP: " + WiFi.softAPIP().toString();
        drawBridgeScreen("AP: " AP_SSID, pw.c_str(), ip.c_str(), "Upload dayspeck.bin");
    } else if (apStartFailed) {
        drawBridgeScreen("Setup AP failed", "Retrying...", "", "");
    } else {
        drawBridgeScreen("Connecting WiFi", wifiSsid.c_str(), "Wait or use AP", "");
    }
}

// Read saved credentials and hostname without ever formatting or modifying LittleFS.
static void loadBridgeConfig() {
    LittleFSConfig cfg;
    cfg.setAutoFormat(false);
    LittleFS.setConfig(cfg);

    bool mounted = false;
    for (int attempt = 0; attempt < 3; attempt++) {
        if (LittleFS.begin()) {
            mounted = true;
            break;
        }
        delay(100);
    }

    if (mounted) {
        File file = LittleFS.open("/config.json", "r");
        if (!file) file = LittleFS.open("/config.tmp", "r");
        if (file) {
            JsonDocument doc;
            DeserializationError err = deserializeJson(doc, file);
            file.close();
            if (!err) {
                JsonObjectConst root = doc.as<JsonObjectConst>();
                JsonObjectConst wifi = root["wifi"];
                const char* ssid = wifi["ssid"] | "";
                if (ssid[0] != '\0') {
                    wifiSsid = ssid;
                    wifiPassword = wifi["password"] | "";
                }
                JsonObjectConst auth = root["auth"];
                String pw = auth["password"] | "";
                if (pw.length() >= PASSWORD_MIN_LEN && pw.length() <= PASSWORD_MAX_LEN) {
                    adminPassword = pw;
                }
                String dflt = auth["defaultPassword"] | "";
                if (dflt.length() >= PASSWORD_MIN_LEN && dflt.length() <= PASSWORD_MAX_LEN) {
                    defaultPassword = dflt;
                }
                String host = root["hostname"] | "";
                host.trim();
                host.toLowerCase();
                if (bridgeHostnameValid(host.c_str())) {
                    deviceName = host;
                }
            }
        }
        LittleFS.end();
    }

    if (deviceName.length() == 0) {
        char buf[16];
        snprintf(buf, sizeof(buf), "dayspeck-%04x", (unsigned int)(ESP.getChipId() & 0xFFFF));
        deviceName = buf;
    }
}

extern "C" uint32_t otaRsaVerify(const unsigned char* signature, size_t length,
                                 const br_rsa_public_key* key, unsigned char* digest) {
    return br_rsa_i15_pkcs1_vrfy(signature, length, BR_HASH_OID_SHA256, 32, key, digest);
}
make_stack_thunk(otaRsaVerify);
extern "C" uint32_t thunk_otaRsaVerify(const unsigned char* signature, size_t length,
                                       const br_rsa_public_key* key, unsigned char* digest);

static bool verifySignature(const uint8_t* sha256, const void* signature, uint32_t length) {
#if OTA_PUBKEY_SET
    if (length != OTA_SIG_LEN || sizeof(OTA_PUBKEY_N) != OTA_SIG_LEN) return false;
    if (ESP.getMaxFreeBlockSize() < OTA_MIN_BLOCK_BYTES) return false;

    std::unique_ptr<uint8_t[]> n(new (std::nothrow) uint8_t[sizeof(OTA_PUBKEY_N)]);
    if (!n) return false;
    memcpy_P(n.get(), OTA_PUBKEY_N, sizeof(OTA_PUBKEY_N));
    uint8_t e[sizeof(OTA_PUBKEY_E)];
    memcpy_P(e, OTA_PUBKEY_E, sizeof(e));
    br_rsa_public_key key = { n.get(), sizeof(OTA_PUBKEY_N), e, sizeof(e) };

    unsigned char digest[32];
    stack_thunk_add_ref();
    bool ok = thunk_otaRsaVerify((const unsigned char*)signature, length, &key, digest) == 1;
    stack_thunk_del_ref();
    return ok && memcmp(digest, sha256, sizeof(digest)) == 0;
#else
    (void)sha256;
    (void)signature;
    (void)length;
    return false;
#endif
}

class BridgeVerifier : public UpdaterVerifyClass {
  public:
    uint32_t length() override { return OTA_SIG_LEN; }

    bool verify(UpdaterHashClass* hash, const void* signature, uint32_t length) override {
        if (hash->len() != 32) return false;
        return verifySignature((const uint8_t*)hash->hash(), signature, length);
    }
};

static BearSSL::HashSHA256 updateHash;
static BridgeVerifier updateVerifier;

static bool authorized() {
    unsigned long now = millis();
    if (authLockUntilMs != 0) {
        if ((long)(now - authLockUntilMs) < 0) {
            server.send(429, F("text/plain"), F("Too many failed attempts, try again in a minute"));
            return false;
        }
        authLockUntilMs = 0;
    }
    if (server.authenticate(ADMIN_USER, otaPass.c_str())) {
        authFailures = 0;
        authLockUntilMs = 0;
        return true;
    }
    if (server.hasHeader("Authorization") && ++authFailures >= AUTH_MAX_FAILURES) {
        authFailures = 0;
        authLockUntilMs = (now + AUTH_LOCKOUT_MS) | 1;
    }
    server.requestAuthentication(BASIC_AUTH, "Dayspeck");
    return false;
}

static void handleRoot() {
    uint32_t freeBytes = freeOtaSpace();
    String ip = wifiConnected ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
    String page;
    page.reserve(2400);
    page += F("<!DOCTYPE html><html><head><meta charset='utf-8'>"
              "<meta name='viewport' content='width=device-width,initial-scale=1'>"
              "<title>Dayspeck OTA Bridge</title><style>"
              "body{font-family:system-ui,sans-serif;max-width:460px;margin:2rem auto;padding:0 1rem;"
              "color:#1f2328;background:#f6f8fa;line-height:1.5}"
              ".card{background:#fff;border:1px solid #d0d7de;border-radius:10px;padding:1.25rem}"
              "h1{font-size:1.2rem;margin:0 0 .5rem}"
              ".meta{font-size:.9rem;color:#57606a;margin:.75rem 0}"
              "input,button{width:100%;box-sizing:border-box;margin:.5rem 0;padding:.6rem;font-size:1rem}"
              "button{background:#0969da;color:#fff;border:0;border-radius:6px;font-weight:600;cursor:pointer}"
              "code{background:#eef1f4;padding:.1rem .3rem;border-radius:4px}"
              "#fb{margin-top:.75rem;font-weight:600}"
              "</style></head><body><div class='card'>"
              "<h1>Dayspeck OTA Bridge (Step 1 of 2)</h1>"
              "<p>Upload <code>dayspeck.bin.gz</code> to install the full Dayspeck firmware. "
              "Your saved Wi-Fi, location, and display settings are preserved.</p>"
              "<div class='meta'>Device: <b>");
    page += deviceName;
    page += F("</b> &middot; Address: <b>");
    page += ip;
    page += F("</b><br>Free OTA space: <b>");
    page += String(freeBytes / 1024UL);
    page += F(" KB</b> (");
    page += String(freeBytes);
    page += F(" bytes)<br>Bridge build: <code>");
    page += F(FW_VERSION " (" FW_GIT_HASH ")");
    page += F("</code></div>"
              "<form id='f'><input type='file' name='update' accept='.gz,.bin' required>"
              "<button type='submit'>Upload full firmware (dayspeck.bin.gz)</button></form>"
              "<div id='fb'></div></div><script>"
              "document.getElementById('f').addEventListener('submit',function(e){"
              "e.preventDefault();var fb=document.getElementById('fb');"
              "fb.textContent='Uploading and verifying...';"
              "fetch('");
    page += otaPath;
    page += F("',{method:'POST',body:new FormData(this)})"
              ".then(function(r){return r.text().then(function(t){"
              "if(r.ok&&t.indexOf('Update error')!==0){"
              "fb.textContent='Update successful. Restarting into Dayspeck — reload this page in a few seconds.';"
              "}else{fb.textContent='Update failed: '+(r.ok?t:'HTTP '+r.status);}})})"
              ".catch(function(err){fb.textContent='Error: '+err.message;});});"
              "</script></body></html>");
    server.send(200, F("text/html; charset=utf-8"), page);
}

static bool restartWebServer() {
    server.begin();
    bool listening = server.getServer().status() == LISTEN;
    Serial.printf_P(PSTR("Bridge HTTP listener %s\n"), listening ? "ready" : "failed");
    return listening;
}

static void onWifiConnected() {
    if (apModeStarted) {
        WiFi.softAPdisconnect(true);
        WiFi.mode(WIFI_STA);
        apModeStarted = false;
    }
    staAttempt = WifiAttempt::Idle;
    apStartFailed = false;
    WiFi.setAutoReconnect(true);
    Serial.printf_P(PSTR("Bridge WiFi connected, IP %s\n"), WiFi.localIP().toString().c_str());

    if (!mdnsStarted && MDNS.begin(deviceName.c_str())) {
        MDNS.addService("http", "tcp", 80);
        mdnsStarted = true;
    }
    showStatusOnOled();
}

static void manageWifi() {
    unsigned long now = millis();
    if (WiFi.status() == WL_CONNECTED) {
        if (!wifiConnected) {
            wifiConnected = true;
            onWifiConnected();
        }
        return;
    }

    if (wifiConnected) {
        wifiConnected = false;
        disconnectedSinceMs = now ? now : now - 1;
        if (mdnsStarted) {
            MDNS.close();
            mdnsStarted = false;
        }
        showStatusOnOled();
    }

    if (disconnectedSinceMs == 0) {
        disconnectedSinceMs = now ? now : now - 1;
    }

    unsigned long delayMs = wifiSsid.length() > 0 ? WIFI_AP_DELAY_SAVED_MS : WIFI_AP_DELAY_FIRST_MS;
    bool apDue = wifiElapsed(now, disconnectedSinceMs, delayMs);
    bool apRetryDue = !apStartFailed || wifiElapsed(now, lastApAttemptMs, WIFI_AP_RETRY_MS);
    if (!apModeStarted && apDue && apRetryDue) {
        WiFi.setAutoReconnect(false);
        WiFi.disconnect();
        bool modeOk = WiFi.mode(wifiSsid.length() ? WIFI_AP_STA : WIFI_AP);
        bool apOk = modeOk && WiFi.softAP(AP_SSID, otaPass.c_str());
        lastApAttemptMs = now;
        apStartFailed = !apOk;
        staAttempt = WifiAttempt::Idle;
        lastStaRetryMs = now;
        apModeStarted = apOk;
        if (apOk) {
            Serial.printf_P(PSTR("Bridge AP ready, IP %s\n"), WiFi.softAPIP().toString().c_str());
            restartWebServer();
        }
        showStatusOnOled();
    }

    if (staAttempt != WifiAttempt::Idle) {
        bool apClient = apModeStarted && WiFi.softAPgetStationNum() > 0;
        if (wifiStopAttempt(staAttempt, apClient, now, staRetryStartMs, WIFI_STA_RETRY_WINDOW_MS)) {
            WiFi.disconnect();
            staAttempt = WifiAttempt::Idle;
            lastStaRetryMs = now;
        }
    } else if (apModeStarted) {
        bool apClient = WiFi.softAPgetStationNum() > 0;
        if (wifiStartAutomatic(wifiSsid.length() > 0, apClient, now, lastStaRetryMs, WIFI_STA_RETRY_INTERVAL_MS)) {
            WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str());
            staAttempt = WifiAttempt::Automatic;
            staRetryStartMs = now;
        }
    }
}

void setup() {
    Serial.begin(115200, SERIAL_8N1, SERIAL_TX_ONLY);
    Serial.println(F("\nDayspeck OTA Bridge starting"));
    loadBridgeConfig();

    Wire.begin(OLED_SDA, OLED_SCL);
    Wire.setClock(400000);
    if (display.begin(SSD1306_SWITCHCAPVCC, OLED_I2C_ADDR)) {
        oledReady = true;
        display.setRotation(2);
    }
    drawBridgeScreen("Booting...", deviceName.c_str(), "", "");

    otaPass = effectivePassword();
    char token[17];
    snprintf(token, sizeof(token), "%08x%08x", (unsigned int)RANDOM_REG32, (unsigned int)RANDOM_REG32);
    otaPath = String("/update-") + token;

#if OTA_PUBKEY_SET
    Update.installSignature(&updateHash, &updateVerifier);
#endif
    static size_t lastDrawnBytes = 0;
    Update.onProgress([](size_t cur, size_t total) {
        if (cur < lastDrawnBytes) lastDrawnBytes = 0;
        bool edge = cur == 0 || (total > 0 && cur == total);
        if (!edge && (cur - lastDrawnBytes) < 16384U) return;
        lastDrawnBytes = cur;
        char written[24];
        snprintf(written, sizeof(written), "%lu KB written", (unsigned long)(cur / 1024UL));
        drawBridgeScreen("Uploading...", written, "Verifying & reboot", "Do not unplug");
    });

    WiFi.persistent(false);
    WiFi.mode(WIFI_OFF);
    WiFi.setAutoReconnect(false);
    if (wifiSsid.length() > 0) {
        WiFi.mode(WIFI_STA);
        WiFi.disconnect();
        WiFi.hostname(deviceName);
        WiFi.setAutoReconnect(true);
        WiFi.begin(wifiSsid.c_str(), wifiPassword.c_str());
    }

    server.on("/", []() {
        if (authorized()) handleRoot();
    });
    server.onNotFound([]() { server.send(404, F("text/plain"), F("Not found")); });
    httpUpdater.setup(&server, otaPath.c_str(), ADMIN_USER, otaPass.c_str());
    restartWebServer();
    showStatusOnOled();
}

void loop() {
    manageWifi();

    static unsigned long lastListenerRetryMs = 0;
    if (server.getServer().status() != LISTEN && WiFi.getMode() != WIFI_OFF &&
        wifiElapsed(millis(), lastListenerRetryMs, 10000UL)) {
        lastListenerRetryMs = millis();
        restartWebServer();
    }

    server.handleClient();
    if (mdnsStarted) {
        MDNS.update();
    }
}
