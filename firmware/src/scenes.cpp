// Dayspeck Bedside Display — the lively scenes (see scenes.h)
#include "scenes.h"
#include <Arduino.h>
#include <math.h>
#include <string.h>

VillageLife villageLife = {};

static const uint16_t W = SSD1306_WHITE, B = SSD1306_BLACK;

// ---- Small tools: the ESP8266 has no floating point unit, so what moves every frame uses whole numbers -------

// A sine wave: angle 0..255 is a full turn, the result -127..127
static int wave(int angle) {
    static const uint8_t QUARTER[17] = { 0, 12, 25, 37, 49, 60, 71, 81, 90, 98, 106, 112, 117, 122, 125, 126, 127 };
    angle &= 255;
    int half = angle & 127, a = half > 64 ? 128 - half : half;
    int v = QUARTER[a >> 2];
    if (a & 3) v += (QUARTER[(a >> 2) + 1] - v) * (a & 3) / 4;
    return angle & 128 ? -v : v;
}
static int waveTo(int angle, int size) {   // rounded, -size..size
    int v = wave(angle) * size;
    return (v + (v >= 0 ? 63 : -63)) / 127;
}

// A fixed "random" number for n, 0..limit-1
static int scatter(uint32_t n, int limit) {
    n = (n + 1) * 2654435761u;
    n ^= n >> 15;
    return (int)((n >> 4) % (uint32_t)limit);
}

static int textWidth(const char* s, int size) { return (int)strlen(s) * 6 * size - size; }

static void text(Adafruit_SSD1306 &d, int x, int y, int size, const char* s) {
    d.setTextWrap(false);
    d.setTextColor(W);
    d.setTextSize(size);
    d.setCursor(x, y);
    d.print(s);
    d.setTextSize(1);
}
static void textMid(Adafruit_SSD1306 &d, int cx, int y, int size, const char* s) {
    text(d, cx - textWidth(s, size) / 2, y, size, s);
}

// ---- The moon --------------------------------------------------------------------------------------------------

void drawMoonPhase(Adafruit_SSD1306 &d, int cx, int cy, int r, float phase, bool south, bool craters) {
    static const int8_t CRATERS[6][3] = { {-9, -8, 5}, {6, -11, 3}, {9, 4, 5}, {-6, 8, 4}, {-14, 3, 2}, {3, 15, 2} };
    float k = cosf(2 * PI * phase);
    int edge = r * r + r * 6 / 10;
    for (int y = -r; y <= r; y++) {
        int half = (int)sqrtf((float)(edge - y * y));
        float limit = half * k;
        for (int x = -half; x <= half; x++) {
            bool lit = phase < 0.5f ? x > limit : x < -limit;
            bool rim = r > 6 && x * x + y * y > (r - 1) * (r - 1) && ((x + y) & 1);
            if (craters && lit && ((x + y) & 1)) {
                for (const auto &c : CRATERS) {
                    int dx = x - c[0], dy = y - c[1];
                    if (dx * dx + dy * dy <= c[2] * c[2]) lit = false;
                }
            }
            d.drawPixel(cx + (south ? -x : x), cy + (south ? -y : y), lit || rim ? W : B);
        }
    }
}

void renderMoonView(Adafruit_SSD1306 &d, float phase, bool south, bool nl) {
    d.clearDisplay();
    for (int k = 0; k < 14; k++) {
        int x = scatter(k + 3, 128), y = scatter(k + 50, 64);
        if (x < 60 || y < 18 || y > 46) d.drawPixel(x, y, W);
    }
    drawMoonPhase(d, 30, 32, 25, phase, south, true);
    const char* name;
    char next[16];
    int full = nightsUntilPhase(phase, 0.5f), dark = nightsUntilPhase(phase, 0.0f);
    if (full == 0) name = nl ? "Volle maan" : "Full moon";
    else if (dark == 0) name = nl ? "Nieuwe maan" : "New moon";
    else if (nightsUntilPhase(phase, 0.25f) == 0 || nightsUntilPhase(phase, 0.75f) == 0) name = nl ? "Halve maan" : "Half moon";
    else if (phase < 0.5f) name = nl ? "Wassend" : "Growing";
    else name = nl ? "Afnemend" : "Shrinking";
    if (full == 0 || dark == 0) snprintf(next, sizeof(next), "%s", nl ? "vannacht" : "tonight");
    else if (full < dark) snprintf(next, sizeof(next), nl ? "vol in %d" : "full in %d", full);
    else snprintf(next, sizeof(next), nl ? "nieuw in %d" : "new in %d", dark);
    text(d, textWidth(name, 1) > 63 ? 62 : 64, 23, 1, name);
    text(d, textWidth(next, 1) > 63 ? 128 - textWidth(next, 1) : 64, 36, 1, next);
}

// ---- The village -----------------------------------------------------------------------------------------------

struct VillageWindow { uint8_t x, y, w, h; };   // in the 64x50 picture; in the order they light up
static const VillageWindow WINDOWS[VILLAGE_WINDOWS] = {
    { 20, 26, 2, 2 }, { 5, 7, 3, 2 }, { 41, 22, 2, 4 }, { 26, 26, 3, 2 }, { 20, 32, 4, 2 },
    { 12, 7, 2, 2 }, { 23, 26, 2, 2 }, { 10, 13, 4, 2 }, { 9, 7, 2, 2 },
};
static const int SCENE_LEFT = 64, SCENE_TOP = 10, STREET = 46;

static void drawSmoke(Adafruit_SSD1306 &d, int x, int y, int windKmh, unsigned long frame, int shift) {
    for (int k = 0; k < 3; k++) {
        int age = (int)((frame + k * 10 + shift) % 30);   // a puff lives 2 s
        int py = y - 2 - age * 11 / 30, px = x + age * windKmh * 3 / 100 + waveTo(age * 9 + shift * 20, 1);
        if (px > 125 || py < 11) continue;
        if (age > 20) {                                    // thinning out
            d.drawPixel(px - 1, py, W);
            d.drawPixel(px + 1, py - 1, W);
            d.drawPixel(px, py + 1, W);
        } else {
            int r = age < 10 ? 1 : 2;
            d.fillCircle(px, py, r, B);
            d.drawCircle(px, py, r, W);
        }
    }
}

// The sky white, the village a silhouette with its lit windows, and the bolt
static void drawLightning(Adafruit_SSD1306 &d, int bolt) {
    for (int x = SCENE_LEFT; x < 128; x++) {
        int y = SCENE_TOP;
        while (y < STREET && !d.getPixel(x, y)) y++;
        d.drawFastVLine(x, 0, y, W);
        if (y + 1 < STREET) d.drawFastVLine(x, y + 1, STREET - y - 1, B);
    }
    for (int i = 0; i < villageLife.windows && i < VILLAGE_WINDOWS; i++) {
        const VillageWindow &w = WINDOWS[i];
        d.fillRect(SCENE_LEFT + w.x, SCENE_TOP + w.y, w.w, w.h, W);
    }
    static const int8_t BOLT[6][2] = { {8, 0}, {3, 7}, {7, 8}, {0, 16}, {4, 17}, {-2, 25} };
    for (int i = 0; i < 5; i++) {
        for (int o = 0; o < 2; o++) {
            d.drawLine(bolt + BOLT[i][0] + o, BOLT[i][1], bolt + BOLT[i + 1][0] + o, BOLT[i + 1][1], B);
        }
    }
}

void drawVillageLife(Adafruit_SSD1306 &d, bool night, int windKmh) {
    const VillageLife &v = villageLife;
    if (!v.active) return;
    for (int i = 0; i < VILLAGE_WINDOWS; i++) {
        const VillageWindow &w = WINDOWS[i];
        bool lit = i < v.windows;
        d.fillRect(SCENE_LEFT + w.x, SCENE_TOP + w.y, w.w, w.h, lit ? W : B);
        if (!lit) d.drawPixel(SCENE_LEFT + w.x, SCENE_TOP + w.y + w.h - 1, W);
    }
    if (night && v.moonPhase >= 0) {
        d.fillRect(116, 0, 12, 10, B);
        drawMoonPhase(d, 121, 5, 5, v.moonPhase, v.south, false);
    }
    static const uint8_t CHIMNEYS[2][2] = { { 91, 24 }, { 111, 21 } };
    for (int c = 0; c < 2; c++) {
        d.fillRect(CHIMNEYS[c][0], CHIMNEYS[c][1], 4, 6, B);
        d.drawRect(CHIMNEYS[c][0], CHIMNEYS[c][1], 4, 6, W);
        if (v.smoke) drawSmoke(d, CHIMNEYS[c][0] + 2, CHIMNEYS[c][1], windKmh, v.frame, c * 4);
    }
    if (v.thunder) {
        // Once in every 8 s, somewhere in it: two flashes and an after-glow
        uint32_t round = v.frame / 120;
        int at = (int)(v.frame % 120) - scatter(round, 100);
        if (at == 0 || at == 1 || at == 4) drawLightning(d, 74 + scatter(round + 77, 42));
    }
}

// ---- The sun's path --------------------------------------------------------------------------------------------

void renderSunView(Adafruit_SSD1306 &d, const SunPath &p, float phase, bool south, bool nl) {
    d.clearDisplay();
    if (!p.valid) {
        textMid(d, 64, 28, 1, nl ? "Zon: nog onbekend" : "Sun: not known yet");
        return;
    }
    const int cx = 64, horizon = 46, rx = 54, ry = 38;
    int at = (int)(p.progress * 128);   // half a turn is 128
    for (int i = 0; i <= 42; i++) {
        int a = i * 128 / 42;
        int x = cx - waveTo(a + 64, rx), y = horizon - waveTo(a, ry);
        d.drawPixel(x, y, W);
        if (!p.night && a < at) d.drawPixel(x, y + 1, W);
    }
    int x = cx - waveTo(at + 64, rx), y = horizon - waveTo(at, ry);
    d.fillCircle(x, y, 9, B);
    if (p.night) {
        drawMoonPhase(d, x, y, 6, phase, south, false);
    } else {
        d.fillCircle(x, y, 4, W);
        for (int i = 0; i < 8; i++) {
            d.drawLine(x + waveTo(i * 32 + 64, 6), y + waveTo(i * 32, 6), x + waveTo(i * 32 + 64, 8), y + waveTo(i * 32, 8), W);
        }
    }
    d.fillRect(0, horizon + 1, 128, 17, B);
    d.drawFastHLine(0, horizon, 128, W);
    char b[12];
    snprintf(b, sizeof(b), "%dh%02d", p.minutesLeft / 60 % 100, p.minutesLeft % 60);
    textMid(d, cx, 25, 2, b);
    snprintf(b, sizeof(b), "%d:%02d", p.fromMinute / 60 % 24, p.fromMinute % 60);
    text(d, 0, 54, 1, b);
    snprintf(b, sizeof(b), "%d:%02d", p.toMinute / 60 % 24, p.toMinute % 60);
    text(d, 128 - textWidth(b, 1), 54, 1, b);
    textMid(d, cx, 54, 1, p.night ? (nl ? "nog nacht" : "to sunrise") : (nl ? "daglicht" : "daylight"));
}

// ---- Rain in the next two hours -------------------------------------------------------------------------------

void renderRainView(Adafruit_SSD1306 &d, const uint8_t* quarters, int minutesIntoFirst,
                    unsigned long frame, bool nl) {
    d.clearDisplay();
    if (!quarters) {
        textMid(d, 64, 22, 1, nl ? "Regen komende 2 uur" : "Rain, next 2 hours");
        textMid(d, 64, 36, 1, nl ? "geen gegevens" : "no data");
        return;
    }
    for (int c = 0; c < RAIN_QUARTERS; c++) {
        int x0 = c * 16, q = quarters[c];
        d.drawFastVLine(x0, 40, c % 4 == 0 ? 4 : 2, W);
        if (q < RAIN_WET) continue;
        bool more = c > 0 && quarters[c - 1] >= RAIN_WET;
        int r = q >= 100 ? 5 : q >= 40 ? 4 : 3;
        d.fillCircle(x0 + 5, 6, r - 1, W);
        d.fillCircle(x0 + 11, 5, r, W);
        d.fillRect(x0 + (more ? 0 : 4), 6, more ? 16 : 12, 4, W);
        int n = q < 25 ? 3 : q < 50 ? 6 : q < 100 ? 10 : 15;
        for (int k = 0; k < n; k++) {
            int y = 12 + (int)((scatter(c * 31 + k, 26) + frame) % 26);
            d.drawFastVLine(x0 + 1 + scatter(c * 17 + k * 7 + 5, 14), y, y > 36 ? 2 : 3, W);
        }
    }
    d.drawFastHLine(0, 39, 128, W);
    int now = 1 + minutesIntoFirst;                      // 15 minutes, 16 pixels
    d.fillTriangle(now - 2, 45, now + 2, 45, now, 42, W);
    text(d, 24, 43, 1, nl ? "nu" : "now");
    text(d, 66, 43, 1, nl ? "+1u" : "+1h");
    char b[24];
    RainOutlook o = rainOutlook(quarters, minutesIntoFirst);
    if (o.changeInMin < 0) snprintf(b, sizeof(b), "%s", o.wetNow ? (nl ? "Regen, 2 uur lang" : "Rain for 2 hours")
                                                                 : (nl ? "2 uur droog" : "Dry for 2 hours"));
    else if (o.wetNow) snprintf(b, sizeof(b), nl ? "Droog over %d min" : "Dry in %d min", o.changeInMin);
    else snprintf(b, sizeof(b), nl ? "Regen over %d min" : "Rain in %d min", o.changeInMin);
    textMid(d, 64, 54, 1, b);
}

// ---- The solar flower -----------------------------------------------------------------------------------------

void renderFlowerView(Adafruit_SSD1306 &d, int32_t todayWh, float growth, bool record, unsigned long frame, bool nl) {
    d.clearDisplay();
    if (growth < 0) growth = 0;
    if (growth > 1) growth = 1;
    const int cx = 34, ground = 52;
    d.fillRect(cx - 9, ground, 19, 3, W);
    for (int y = 0; y < 8; y++) d.drawFastHLine(cx - 7 + y / 4, ground + 4 + y, 15 - y / 4 * 2, W);
    int height = 4 + (int)(growth * 28), sway = wave((int)(frame * 4));   // a sway takes about 4 s
    int tx = cx, ty = ground;
    for (int k = 0; k < height; k++) {
        tx = cx + sway * k * k / (127 * 700) + waveTo(k * 5, 1);
        ty = ground - 1 - k;
        d.drawFastHLine(tx, ty, 2, W);
        if (k % 9 == 6) {                                // a leaf, left and right in turn
            int s = (k / 9) % 2 ? 1 : -1;
            d.fillTriangle(tx, ty, tx + s * 4, ty - 4, tx + s * 9, ty - 3, W);
            d.fillTriangle(tx, ty, tx + s * 5, ty, tx + s * 9, ty - 3, W);
        }
    }
    if (growth < 0.35f) {
        d.fillCircle(tx, ty - 1, 2, W);                  // still a bud
    } else {
        int r = 3 + (int)(growth * 3), petal = growth > 0.7f ? 4 : growth > 0.5f ? 3 : 2;
        for (int i = 0; i < 8; i++) {
            int px = tx + waveTo(i * 32 + 64, r + petal), py = ty - 2 + waveTo(i * 32, r + petal);
            d.fillCircle(px, py, petal, W);
            d.drawPixel(px, py, B);
        }
        d.fillCircle(tx, ty - 2, r, B);
        d.drawCircle(tx, ty - 2, r - 1, W);
        if (growth > 0.8f) {                             // a good day: it smiles
            d.drawPixel(tx - 2, ty - 4, W);
            d.drawPixel(tx + 2, ty - 4, W);
            d.drawPixel(tx - 2, ty - 1, W);
            d.drawPixel(tx + 2, ty - 1, W);
            d.drawFastHLine(tx - 1, ty, 3, W);
        }
    }
    char b[12];
    if (todayWh < 0) snprintf(b, sizeof(b), "-");
    else snprintf(b, sizeof(b), "%ld.%ld", (long)(todayWh / 1000 % 1000), (long)(todayWh % 1000 / 100));
    text(d, 72, 20, textWidth(b, 2) > 56 ? 1 : 2, b);
    text(d, nl ? 61 : 72, 38, 1, nl ? "kWh vandaag" : "kWh today");
    if (!record) return;
    text(d, 72, 52, 1, "Record!");
    for (int k = 0; k < 7; k++) {
        if ((frame / 5 + k) % 3 == 0) continue;
        int x = 4 + scatter(k, 118), y = 2 + scatter(k + 9, 13);
        d.drawFastHLine(x - 1, y, 3, W);
        d.drawFastVLine(x, y - 1, 3, W);
    }
}

// ---- The aquarium ---------------------------------------------------------------------------------------------

static void drawFish(Adafruit_SSD1306 &d, int x, int y, int size, int dir, int tail, bool asleep) {
    d.fillCircle(x, y, size, W);
    d.fillCircle(x - dir * size / 2, y, size - 1, W);
    int root = x - dir * (size + size / 2 - 1), end = x - dir * (2 * size + 2);
    d.fillTriangle(root, y, end, y - size + tail, end, y + size - tail, W);
    if (size < 3) return;
    int eye = x + dir * (size / 2);
    if (asleep) d.drawFastHLine(eye - 1, y - 1, 3, B);
    else d.fillRect(eye, y - 2, 1, size > 4 ? 2 : 1, B);
    if (size > 4) d.drawFastVLine(x - dir, y - 2, 5, B);   // a stripe
}

static int seabed(int x) { return 59 + waveTo(x * 4, 1); }

void renderAquariumView(Adafruit_SSD1306 &d, int count, bool night, unsigned long frame) {
    d.clearDisplay();
    int f = (int)(frame % 7680);                         // every movement below fits a whole number of times
    for (int x = 0; x < 128; x++) {
        d.drawPixel(x, 1 + waveTo(x * 8 + f * 6, 1), W);
        d.drawPixel(x, seabed(x), W);
        if (scatter(x, 5) == 0) d.drawPixel(x, seabed(x) + 2, W);
    }
    static const uint8_t PLANTS[5][2] = { { 10, 26 }, { 17, 16 }, { 96, 20 }, { 104, 32 }, { 112, 18 } };
    for (const auto &p : PLANTS) {
        for (int k = 0; k < p[1]; k++) {
            int x = p[0] + wave(k * 9 + f * 4 + p[0] * 40) * k / 900;
            d.drawPixel(x, 58 - k, W);
            int leaf = k % 5 == 2 ? -1 : k % 5 == 4 ? 1 : 0;
            if (leaf) {
                d.drawPixel(x + leaf, 57 - k, W);
                d.drawPixel(x + 2 * leaf, 56 - k, W);
            }
        }
    }
    d.drawRoundRect(48, 50, 16, 9, 2, W);                // a treasure chest
    d.drawFastHLine(48, 54, 16, W);
    d.fillRect(54, 53, 4, 3, W);
    for (int k = 0; k < (night ? 2 : 6); k++) {          // its bubbles
        int a = (f + k * 20) % 120;
        if (a < 75) d.drawCircle(56 + waveTo(a * 10 + k * 40, 2), 48 - a * 45 / 75, k % 3 == 0 ? 2 : 1, W);
    }
    static const struct { uint8_t y, size; int8_t dir; uint8_t speed, start, bed; } FISH[5] = {
        { 17, 6, 1, 8, 30, 84 }, { 33, 4, -1, 6, 90, 26 }, { 25, 5, -1, 4, 150, 113 }, { 42, 4, 1, 10, 60, 104 },
        { 11, 3, 1, 12, 0, 45 },
    };
    for (int i = 0; i < count && i < 5; i++) {
        const auto &s = FISH[i];
        int tail = (int)(f / 3 + i) % 2;
        if (night) {                                     // asleep just above the sand, breathing
            drawFish(d, s.bed, seabed(s.bed) - s.size - 2 + waveTo(f * 2 + i * 50, 1), s.size, s.dir, 0, true);
            continue;
        }
        int along = (s.start * 8 + f * s.speed) / 8 % 160 - 16;
        drawFish(d, s.dir > 0 ? along : 127 - along, s.y + waveTo(f * 4 + i * 60, 2), s.size, s.dir, tail, false);
    }
    if (night) return;
    for (int k = 0; k < 4; k++) {                        // a school of little ones
        int along = (f + 120) % 192 - 32 - k * 6 - (k % 2) * 4;
        drawFish(d, along, 40 + (k % 3) * 5, 2, 1, (f / 2 + k) % 2, false);
    }
}

// ---- The train ------------------------------------------------------------------------------------------------

static void drawWheel(Adafruit_SSD1306 &d, int x, int r, int turn) {
    int y = 56 - r;
    d.fillCircle(x, y, r, B);
    d.drawCircle(x, y, r, W);
    d.drawLine(x, y, x + waveTo(turn + 64, r - 1), y + waveTo(turn, r - 1), W);
}

void renderTrainTile(Adafruit_SSD1306 &d, uint8_t slot, uint8_t count, unsigned long elapsedMs) {
    d.clearDisplay();
    if (slot >= count) slot = 0;
    int left = slot * TRAIN_TILE_PX;                     // this display's window on the landscape
    for (int x = 0; x < 128; x++) {
        int at = x + left, hill = 33 - waveTo(at * 7 / 8, 7) - waveTo(at * 2 + 40, 4);
        d.drawPixel(x, hill, W);
        if (at % 23 == 9) d.drawFastVLine(x, hill + 3, 2, W);
        if (at % 6 < 3) d.drawFastVLine(x, 59, 2, W);
    }
    d.drawFastHLine(0, 57, 128, W);

    int front = trainFront(elapsedMs, count);            // where the engine's cab is, in the whole landscape
    int x = front - left, turn = front * 9;
    for (int k = 8; k >= 0; k--) {                       // smoke: puffs stay where the chimney left them
        int age = (front + 2000) % 12 / 6 + k * 2;
        int px = x + 33 - age * 6, py = 25 - age, r = 2 + age / 3;
        if (px < -8 || px > 135 || py - r < 0) continue;
        if (k < 6) {
            d.fillCircle(px, py, r, B);
            d.drawCircle(px, py, r, W);
        } else {
            for (int q = 0; q < 5; q++) d.drawPixel(px + waveTo(q * 53 + 64, r), py + waveTo(q * 53, r), W);
        }
    }
    for (int c = 0; c < 3; c++) {                        // the carriages
        int cx = x - 36 - c * 34;
        if (cx > 128 || cx < -36) continue;
        d.fillRect(cx, 36, 31, 16, B);
        d.drawRect(cx, 36, 31, 16, W);
        d.drawFastHLine(cx - 1, 35, 33, W);
        for (int w = 0; w < 4; w++) d.fillRect(cx + 3 + w * 7, 40, 5, 5, W);
        d.drawFastHLine(cx + 31, 50, 5, W);
        drawWheel(d, cx + 6, 3, turn);
        drawWheel(d, cx + 25, 3, turn);
    }
    if (x > 130 || x < -46) return;
    d.fillRect(x, 31, 14, 21, B);                        // the engine: cab, boiler, chimney, dome, cowcatcher
    d.drawRect(x, 31, 14, 21, W);
    d.fillRect(x + 3, 35, 8, 6, W);
    d.drawFastHLine(x - 2, 30, 18, W);
    d.fillRect(x + 14, 39, 24, 13, W);
    d.fillRect(x + 31, 30, 5, 9, W);
    d.drawFastHLine(x + 30, 29, 7, W);
    d.fillCircle(x + 22, 38, 3, W);
    d.fillTriangle(x + 38, 50, x + 44, 56, x + 38, 56, W);
    drawWheel(d, x + 6, 5, turn);
    drawWheel(d, x + 19, 5, turn);
    drawWheel(d, x + 32, 4, turn);
}
