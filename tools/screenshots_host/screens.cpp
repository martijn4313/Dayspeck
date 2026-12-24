// Host build of the firmware's own drawing code (firmware/src/display.cpp, Adafruit GFX, motologic) that draws
// the pictures of the manual: the picture screens, the village, the countdown and the weather report.
// Built and run by tools/screen_pictures.py, which turns the frames into PNGs and GIFs.
//
// Output: for every frame a line "=== <picture> <index>", then 64 lines of 128 '#' (on) or '.' (off).

#include <stdio.h>
#include <assert.h>
#include "Arduino.h"
#include "config.h"
#include "display.h"
#include "motologic.h"
#include "scenes.h"

unsigned long hostMillis = 0;
static unsigned long seedValue = 1;
void hostSeed(unsigned long seed) { seedValue = seed; }
long random(long howBig) {
    seedValue = seedValue * 1103515245ul + 12345ul;
    return howBig > 0 ? (long)((seedValue >> 16) % (unsigned long)howBig) : 0;
}
long random(long howSmall, long howBig) { return howBig > howSmall ? howSmall + random(howBig - howSmall) : howSmall; }
unsigned long millis() { return hostMillis; }

static Adafruit_SSD1306 d;
static const KidsLimits LIMITS = { KIDS_HOT_FROM_C, KIDS_SHORTS_FROM_C, KIDS_SWEATER_BELOW_C, KIDS_COAT_BELOW_C,
                                   KIDS_FREEZE_BELOW_C, KIDS_WINDY_GUST_KMH };

static void frame(const char* picture, int index) {
    printf("=== %s %d\n", picture, index);
    for (int y = 0; y < 64; y++) {
        char row[129];
        for (int x = 0; x < 128; x++) row[x] = d.px[y][x] ? '#' : '.';
        row[128] = '\0';
        puts(row);
    }
}

// ---- A day of forecast hours ------------------------------------------------------------------------------

struct Hour { float t, rainMm, gust; int code; };
typedef Hour (*HourFn)(int hour);

struct Day {
    int  now;                 // local hour of hours[0]
    int  sunrise, sunset;     // local hours, for the night pictures
    Hour hours[36];
    size_t count;
};

static Day makeDay(int now, int sunrise, int sunset, HourFn f, size_t count = 24) {
    Day day = { now, sunrise, sunset, {}, count };
    for (size_t i = 0; i < count; i++) day.hours[i] = f((now + (int)i) % 24);
    return day;
}

// The kids columns of a day, as the firmware's kidsColumns() makes them
static size_t columns(const Day& day, KidsColumn* cols, KidsPart* parts, size_t max, bool nightColumn = false,
                      int evening = KIDS_DINNER_HOUR) {
    KidsHour hours[36];
    int localHours[36];
    for (size_t i = 0; i < day.count; i++) {
        int h = (day.now + (int)i) % 24;
        const Hour& x = day.hours[i];
        int light = h < day.sunrise || h > day.sunset ? KIDS_LIGHT_DARK
                  : h >= day.sunset - 1 ? KIDS_LIGHT_DUSK : KIDS_LIGHT_DAY;   // dusk: an hour before sunset on
        hours[i] = KidsHour{ x.t, x.rainMm, x.gust, x.code, h < day.sunrise || h >= day.sunset, true, light };
        localHours[i] = h;
    }
    size_t np = kidsDayParts(localHours, day.count, parts, max, evening, nightColumn);
    for (size_t i = 0; i < np; i++) {
        KidsOutlook o = kidsPartOutlook(hours, parts[i], LIMITS);
        int shown = kidsShownPart(parts[i].part, parts[i].now, day.now, evening);
        KidsColumn& c = cols[i];
        c = KidsColumn{};
        c.part = shown;
        c.valid = o.valid;
        c.outfit = o.outfit;
        c.weather = o.weather;
        c.light = o.light;
        c.temp = o.tempC;
        c.precip = o.precip;
        c.umbrella = o.umbrella;
        c.hours = (uint8_t)kidsPartTimeline(hours, parts[i], LIMITS, c.hourWeather, c.hourPrecip,
                                            KIDS_MAX_PART_HOURS, c.hourSky);
    }
    return np;
}

// loopMs 0: the still pictures (each column's summary); otherwise the time-lapse at elapsedMs
static void dayStrip(const Day& day, bool weather, bool nightColumn = false, int evening = KIDS_DINNER_HOUR,
                     unsigned long elapsedMs = 0, unsigned long loopMs = 0) {
    KidsPart parts[3];
    KidsColumn cols[3];
    size_t np = columns(day, cols, parts, 3, nightColumn, evening);
    int nowColumn = -1, nightBefore = -1;
    for (size_t i = 0; i < np; i++) {
        if (parts[i].now) nowColumn = (int)i;
        if (parts[i].afterSleep && i > 0 && nightBefore < 0) nightBefore = (int)i;
    }
    renderKidsDayStrip(d, cols, np, nowColumn, nightBefore, weather, elapsedMs, loopMs);
}

// 10:00 in autumn: 12 in the morning, warming up to 19, rain in the evening
static Hour autumnMorning(int h) {
    Hour x = { h <= 15 ? 12 + (h - 10) * 1.4f : 19 - (h - 15) * 1.0f, 0, 15, h < 12 ? 1 : 2 };
    if (h == 19 || h == 20) { x.rainMm = 2.0f; x.code = 63; }
    return x;
}
// 19:00: a dry evening of 15, rain tomorrow morning, a windy afternoon
static Hour autumnEvening(int h) {
    Hour x = { h >= 19 ? 15 - (h - 19) * 0.8f : (h < 7 ? 10.0f : 9 + (h - 7) * 0.8f), 0, 20, h >= 19 ? 0 : 3 };
    if (h >= 7 && h < 12) { x.rainMm = 0.8f; x.code = 61; }
    if (h >= 12 && h < 18) { x.gust = 60; x.code = 1; }
    return x;
}
// 08:00 in winter: snow in the morning, a grey afternoon around freezing, a cold clear evening
static Hour winterMorning(int h) {
    Hour x = { h < 12 ? -3.0f : (h < 16 ? 1.0f : -2.0f), 0, 15, h < 12 ? 73 : (h < 17 ? 3 : 0) };
    if (h < 12) x.rainMm = 0.5f;
    return x;
}
// 08:00 on a foggy day: fog until noon, then the sun comes through; clear by dinner
static Hour foggyMorning(int h) {
    return Hour{ h < 12 ? 6.0f : (h < 18 ? 13.0f : 9.0f), 0, 5, h < 12 ? 45 : (h < 18 ? 2 : 0) };
}
// 10:00 on a wet day: drizzle this morning, heavy rain this afternoon, a downpour with thunder at dinner
static Hour wetDay(int h) {
    if (h < 12) return Hour{ 13, 0.3f, 15, 51 };
    if (h < 18) return Hour{ 15, 3.0f, 20, 63 };
    return Hour{ 12, 8.0f, 30, 95 };
}
// A changeable day: a shower at 16:00, rain at dinner that clears up at 19:00, tomorrow morning sun at first,
// clouds at 10:00 and rain at 11:00
static Hour changeableDay(int h) {
    if (h == 16) return Hour{ 17, 1.5f, 20, 63 };
    if (h == 18) return Hour{ 15, 2.5f, 25, 63 };
    if (h == 10) return Hour{ 12, 0, 20, 3 };
    if (h == 11) return Hour{ 13, 1.0f, 20, 61 };
    return Hour{ h >= 12 && h < 19 ? 17.0f : 11.0f, 0, 15, 0 };
}
// 10:00 in winter: light snow this morning, heavy snow this afternoon, snowing hard at dinner
static Hour snowDay(int h) {
    if (h < 12) return Hour{ -1, 0.3f, 10, 71 };
    if (h < 18) return Hour{ -2, 3.0f, 15, 73 };
    return Hour{ -4, 6.0f, 15, 75 };
}

// 13:00 in summer: hot and sunny, a thunderstorm in the evening
static Hour summerAfternoon(int h) {
    Hour x = { h < 18 ? 28.0f : 22.0f, 0, 20, h < 18 ? 0 : (h < 20 ? 95 : 2) };
    if (h >= 18 && h < 20) x.rainMm = 3.0f;
    return x;
}

static void kidsScreens() {
    // Clothes: a summer afternoon, an autumn morning, an autumn evening
    dayStrip(makeDay(13, 6, 21, summerAfternoon), false);  frame("kids-clothes", 0);
    dayStrip(makeDay(10, 7, 19, autumnMorning), false);    frame("kids-clothes", 1);
    dayStrip(makeDay(19, 7, 19, autumnEvening), false);    frame("kids-clothes", 2);
    // Weather: the same days and a winter day
    dayStrip(makeDay(10, 7, 19, autumnMorning), true);     frame("kids-weather", 0);
    dayStrip(makeDay(8, 8, 17, winterMorning), true);      frame("kids-weather", 1);
    dayStrip(makeDay(13, 6, 21, summerAfternoon), true);   frame("kids-weather", 2);
    dayStrip(makeDay(19, 7, 19, autumnEvening), true);     frame("kids-weather", 3);
    // A foggy morning that clears up
    dayStrip(makeDay(8, 7, 19, foggyMorning), true);       frame("kids-fog", 0);
    // Dinner at 18:00 seen at noon: in summer, at sunset in autumn, in the dark in winter
    dayStrip(makeDay(13, 6, 21, summerAfternoon), true);   frame("kids-dinner", 0);
    dayStrip(makeDay(12, 7, 18, autumnMorning), true);     frame("kids-dinner", 1);
    dayStrip(makeDay(12, 8, 16, winterMorning), true);     frame("kids-dinner", 2);
    // The night column after dinner: weather and clothes
    dayStrip(makeDay(19, 7, 19, autumnEvening), true, true);   frame("kids-night", 0);
    dayStrip(makeDay(19, 7, 19, autumnEvening), false, true);  frame("kids-night", 1);
    // The sunset evening instead of dinner: a summer afternoon and a winter morning
    dayStrip(makeDay(13, 6, 21, summerAfternoon), true, false, KIDS_SUNSET_EVENING);   frame("kids-sunset", 0);
    dayStrip(makeDay(8, 8, 17, winterMorning), true, false, KIDS_SUNSET_EVENING);      frame("kids-sunset", 1);
    // Rain and snow falling on the numbers, from drizzle to a downpour
    for (int f = 0; f < 45; f++) {
        dayStrip(makeDay(10, 7, 19, wetDay), true, false, KIDS_DINNER_HOUR, f * 66UL, 12000);  frame("kids-rain", f);
    }
    for (int f = 0; f < 45; f++) {
        dayStrip(makeDay(10, 8, 17, snowDay), true, false, KIDS_DINNER_HOUR, f * 66UL, 12000); frame("kids-snow", f);
    }
    // The time-lapse of a changeable day at 15:00, played in 8 s: a shower this afternoon, clearing up after the
    // rain at dinner, tomorrow morning clouding over into rain
    for (int f = 0; f < 122; f++) {
        dayStrip(makeDay(15, 7, 19, changeableDay), true, false, KIDS_DINNER_HOUR, f * 66UL, 8000);
        frame("kids-timelapse", f);
    }
    // The umbrella: a shower this afternoon, a wet dinner, tomorrow morning clouding over into rain
    dayStrip(makeDay(15, 7, 19, changeableDay), false);   frame("kids-umbrella", 0);

    // Leaves blowing over the autumn evening's weather screen
    initWindAnimation(WIND_AREA_KIDS);
    hostSeed(11);
    Day evening = makeDay(19, 7, 19, autumnEvening);
    for (int i = 0; i < 80; i++) {
        updateWindAnimation(30, false, true);
        if (i < 20) continue;   // warm up: let the leaves come in
        dayStrip(evening, true);
        frame("kids-wind", i - 20);
    }
    initWindAnimation(WIND_AREA_KIDS);
}

static void countdowns() {
    hostMillis = 1500;   // confetti on the day itself
    const KidsCountdown c[6] = {
        { true, KIDS_EVENT_BIRTHDAY, 6, 5, 'E' },
        { true, KIDS_EVENT_HALLOWEEN, 12, 0, 0 },
        { true, KIDS_EVENT_JOURNAAL, 4, 0, 0 },
        { true, KIDS_EVENT_INTOCHT, 9, 0, 0 },
        { true, KIDS_EVENT_SINTERKLAAS, 3, 0, 0 },
        { true, KIDS_EVENT_CHRISTMAS, 0, 0, 0 },
    };
    for (int i = 0; i < 6; i++) {
        renderKidsCountdown(d, c[i], hostMillis);
        frame("kids-countdown", i);
    }
}

// ---- The village ------------------------------------------------------------------------------------------

struct VillageScene {
    Day  day;
    bool night;
    int  condition;      // WEATHER_*
    int  windKmh;
    const char* temp;
    char trend;
};

static void village(const VillageScene& s, int windFrames) {
    KidsHour hours[36];
    for (size_t i = 0; i < s.day.count; i++) {
        const Hour& x = s.day.hours[i];
        int h = (s.day.now + (int)i) % 24;
        hours[i] = KidsHour{ x.t, x.rainMm, x.gust, x.code, h < s.day.sunrise || h >= s.day.sunset, true, KIDS_LIGHT_DAY };
    }
    KidsOutlook o = kidsNowOutlook(hours, s.day.count, LIMITS);
    int part = partOfDay(s.day.now, KIDS_DINNER_HOUR);
    KidsColumn col = {};
    col.part = kidsShownPart(part, true, s.day.now, KIDS_DINNER_HOUR);
    col.valid = o.valid;
    col.outfit = o.outfit;
    col.weather = o.weather;
    col.light = o.light;
    col.temp = o.tempC;
    col.precip = o.precip;
    col.umbrella = o.umbrella;
    bool any = s.day.count > 0;
    initWindAnimation(WIND_AREA_RIDE);
    hostSeed(5);
    bool gusts = s.condition == WEATHER_WIND;
    for (int i = 0; i < windFrames; i++) updateWindAnimation(s.windKmh, gusts, true);
    villageLife = VillageLife{ true, (uint8_t)(s.night ? 6 : 0), o.tempC < 15, false, 0.32f, false, 12 };
    renderKidsVillageView(d, col, any, s.night, s.condition, 0, s.windKmh, s.temp, s.trend);
}

static Hour windyAutumnMorning(int h) { return Hour{ h < 12 ? 9.0f + (h - 8) : 14.0f, 0, 40, 2 }; }
static Hour hotAfternoon(int h) { return Hour{ h < 19 ? 27.0f : 22.0f, 0, 15, 0 }; }
static Hour coldEvening(int h) { return Hour{ h >= 18 || h < 12 ? 2.0f : 6.0f, 0, 15, h >= 18 || h < 7 ? 0 : 3 }; }

static void villages() {
    VillageScene scenes[3] = {
        { makeDay(8, 7, 19, windyAutumnMorning), false, WEATHER_WIND, 38, "11C", 'u' },
        { makeDay(14, 6, 21, hotAfternoon), false, WEATHER_CLEAR, 10, "27C", 'u' },
        { makeDay(22, 8, 17, coldEvening), true, WEATHER_CLEAR, 8, "2C", 'd' },   // after 22:00: sleeping
    };
    for (int i = 0; i < 3; i++) {
        village(scenes[i], i == 0 ? 10 : 0);
        frame("kids-village", i);
    }
    initWindAnimation(WIND_AREA_RIDE);
}

// ---- The weather report -----------------------------------------------------------------------------------

static void report(const Day& day, int lang, char (*lines)[REPORT_COLS + 1], size_t& count) {
    ReportHour hours[36];
    for (size_t i = 0; i < day.count; i++) {
        const Hour& x = day.hours[i];
        int prob = x.rainMm > 0 ? 80 : 20;
        hours[i] = ReportHour{ (day.now + (int)i) % 24, x.t, x.rainMm, x.gust, prob, x.code, true };
    }
    WeatherReport r;
    weatherReport(hours, day.count, lang, r);
    count = fitReport(r, lines, 7);
}

// 07:00: a fresh sunny morning, rain from 19:00
static Hour freshMorning(int h) {
    float t = h < 7 || h >= 22 ? 9.0f : h < 11 ? 10 + (h - 7) * 1.8f : h < 17 ? 17.0f : 17 - (h - 16) * 0.8f;
    if (h >= 19 && h < 22) return Hour{ t, 1.2f, 20, 61 };
    return Hour{ t, 0, 20, h < 12 ? 0 : 1 };
}
// 20:00: a dry evening, tomorrow a shower around 14:00 and strong gusts
static Hour showerTomorrow(int h) {
    float t = h >= 20 || h < 7 ? 9.0f : h < 14 ? 8 + (h - 7) * 1.1f : 16 - (h - 14) * 0.5f;
    float gust = h >= 12 && h < 18 ? 65.0f : 30.0f;
    if (h == 14 || h == 15) return Hour{ t, 2.0f, gust, 81 };
    return Hour{ t, 0, gust, 2 };
}
// 09:00: rain until 15:00
static Hour rainUntil15(int h) {
    float t = 12 + (h >= 12 && h < 18 ? 2.0f : 0);
    if (h >= 7 && h < 15) return Hour{ t, 1.5f, 30, 63 };
    return Hour{ t, 0, 30, 3 };
}
// 07:00: frost and sun
static Hour frostySun(int h) {
    return Hour{ h < 9 ? -3.0f : h < 15 ? -3 + (h - 9) * 1.2f : 4 - (h - 15) * 0.8f, 0, 15, 0 };
}

static void reports() {
    char lines[7][REPORT_COLS + 1];
    size_t n;
    report(makeDay(7, 7, 19, freshMorning), REPORT_LANG_NL, lines, n);        renderReportView(d, lines, n); frame("report", 0);
    report(makeDay(20, 7, 19, showerTomorrow, 30), REPORT_LANG_NL, lines, n); renderReportView(d, lines, n); frame("report", 1);
    report(makeDay(9, 7, 19, rainUntil15), REPORT_LANG_EN, lines, n);         renderReportView(d, lines, n); frame("report", 2);
    report(makeDay(7, 8, 17, frostySun), REPORT_LANG_EN, lines, n);           renderReportView(d, lines, n); frame("report", 3);

    // The windy evening's report blows away, then the village of a windy autumn morning shows
    report(makeDay(20, 7, 19, showerTomorrow, 30), REPORT_LANG_NL, lines, n);
    int f = 0;
    for (int i = 0; i < 8; i++) { renderReportView(d, lines, n); frame("report-wind", f++); }
    for (int i = 0; renderReportBlowFrame(d, lines, n, i, 1.0f) && i < 60; i++) frame("report-wind", f++);
    for (int i = 0; i < 3; i++) frame("report-wind", f++);   // the empty screen
    VillageScene after = { makeDay(8, 7, 19, windyAutumnMorning), false, WEATHER_WIND, 38, "11C", 'u' };
    village(after, 10);
    for (int i = 0; i < 12; i++) frame("report-wind", f++);
}

// The ride hours: a dry afternoon (go now), a wet morning that clears up (go at 12:00), a day of rain
static void rideHours() {
    const char now[8] = { RIDE_GOOD, RIDE_GOOD, RIDE_GOOD, RIDE_CAUTION, RIDE_DONT, RIDE_DONT, RIDE_CAUTION, RIDE_GOOD };
    const char later[8] = { RIDE_DONT, RIDE_DONT, RIDE_CAUTION, RIDE_GOOD, RIDE_GOOD, RIDE_GOOD, RIDE_CAUTION, RIDE_CAUTION };
    const char none[8] = { RIDE_DONT, RIDE_DONT, RIDE_DONT, RIDE_DONT, RIDE_DONT, RIDE_CAUTION, RIDE_DONT, RIDE_DONT };
    renderRideHoursView(d, now, 8, 13, 0, LEAVE_NOW, 13);        frame("ride-hours", 0);
    renderRideHoursView(d, later, 8, 9, 3, LEAVE_AT, 12);        frame("ride-hours", 1);
    renderRideHoursView(d, none, 8, 15, -1, LEAVE_NO_RIDE, 0);   frame("ride-hours", 2);
}

// The lucky cat: one beckon of the paw (16 frames), with 11 degrees
static void luckyCat() {
    for (int f = 0; f < 16; f++) { renderLuckyCatView(d, f, 11, true); frame("lucky-cat", f); }
}

// Connection details: check the full address/password at their supported limits and the location row.
static void assertTextRow(const char* text, int y) {
    Adafruit_SSD1306 expected;
    expected.setTextWrap(false);
    expected.setTextSize(1);
    expected.setTextColor(SSD1306_WHITE);
    expected.setCursor(0, y);
    expected.print(text);
    for (int row = y; row < y + 8; row++) {
        for (int x = 0; x < 128; x++) assert(d.px[row][x] == expected.px[row][x]);
    }
}

static void bootInfo() {
    renderConnectedInfoView(d, "dayspeck-a1b2.local", "k7mw3hqx9c", "Utrecht");
    assertTextRow("dayspeck-a1b2.local", 8);
    assertTextRow("Loc: Utrecht", 56);
    frame("boot-info", 0);

    renderConnectedInfoView(d, "abcdefghijklmnopqrstuvwx.local",
                            "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789!", "Amsterdam");
    assertTextRow("abcdefghijklmnopqrstu", 8);
    assertTextRow("vwx.local", 16);
    assertTextRow("ABCDEFGHIJKLMNOPQRSTU", 32);
    assertTextRow("VWXYZabcdefghijklmnop", 40);
    assertTextRow("qrstuvwxyz0123456789!", 48);
    assertTextRow("Loc: Amsterdam", 56);
    frame("boot-info", 1);

    renderConnectedInfoView(d, "kitchen.local", "example-password", "-90.000,-180.000");
    assertTextRow("Loc: -90.000,-180.000", 56);
    frame("boot-info", 2);

    renderConnectedInfoView(d, "bedroom.local", "example-password", "Amsterdam Zuidoost");
    assertTextRow("Loc: Amsterdam Zui...", 56);
    frame("boot-info", 3);

    // The following views expect text to stay on its row even at the right edge.
    d.setCursor(126, 0);
    d.print("AB");
    assert(d.getCursorY() == 0);
}

// ---- The energy monitor: heat pump, solar, flow -------------------------------------------------------------

static EnergyData heatPump(int mode, int powerW, float cop, float flow, float ret, float outside, float hotWater) {
    EnergyData e;
    energyClear(e);
    e.mode = (uint8_t)mode;
    e.hpPowerW = powerW;
    e.hpCop10 = energyTenths(cop);
    e.flowC10 = energyTenths(flow);
    e.returnC10 = energyTenths(ret);
    e.outsideC10 = energyTenths(outside);
    e.hotWaterC10 = energyTenths(hotWater);
    return e;
}

// A sunny day: Wh per hour until `hour` (its own hour so far), and the power now
static EnergyData solarDay(int hour, int powerW, int gridW) {
    static const uint16_t DAY[24] = { 0, 0, 0, 0, 0, 0, 80, 420, 1100, 1900, 2600, 3100, 3350, 3420, 3000, 2350,
                                      1600, 880, 520, 90, 0, 0, 0, 0 };
    EnergyData e;
    energyClear(e);
    e.pvPowerW = powerW;
    e.gridW = gridW;
    e.hasHours = true;
    long today = 0;
    for (int i = 0; i < 24; i++) {
        e.pvHourWh[i] = i < hour ? DAY[i] : i == hour ? DAY[i] / 3 : 0;
        today += e.pvHourWh[i];
    }
    e.pvTodayWh = (int32_t)today;
    return e;
}

static void energyScreens() {
    renderHeatpumpView(d, heatPump(ENERGY_MODE_HEATING, 850, 3.8f, 35.2f, 30.1f, 4.5f, 48.2f), 0, false, false);
    frame("energy-heatpump", 0);
    renderHeatpumpView(d, heatPump(ENERGY_MODE_HOT_WATER, 1620, 2.6f, 55.1f, 47.2f, 4.5f, 43.0f), 0, false, false);
    frame("energy-heatpump", 1);
    renderHeatpumpView(d, heatPump(ENERGY_MODE_DEFROST, 420, NAN, 21.0f, 26.8f, -1.8f, 47.6f), 0, true, false);
    frame("energy-heatpump", 2);
    renderHeatpumpView(d, heatPump(ENERGY_MODE_STANDBY, 0, NAN, 28.7f, 28.3f, 11.2f, 49.8f), 0, true, false);
    frame("energy-heatpump", 3);

    renderSolarView(d, solarDay(13, 3240, -2410), 13, false, false);  frame("energy-solar", 0);
    renderSolarView(d, solarDay(18, 310, 890), 18, false, false);     frame("energy-solar", 1);
    renderSolarView(d, solarDay(23, 0, 640), 23, true, true);         frame("energy-solar", 2);

    EnergyData sunny = solarDay(13, 3240, -2410);
    sunny.mode = ENERGY_MODE_STANDBY;
    sunny.hpPowerW = 0;
    renderEnergyFlowView(d, sunny, 0, false);                          frame("energy-flow", 0);
    EnergyData evening = solarDay(18, 310, 890);
    evening.mode = ENERGY_MODE_HEATING;
    evening.hpPowerW = 850;
    renderEnergyFlowView(d, evening, 0, false);                        frame("energy-flow", 1);
    // The flow, moving: sunny, the heat pump running on the sun, the rest to the grid
    EnergyData moving = solarDay(13, 3240, -1560);
    moving.mode = ENERGY_MODE_HEATING;
    moving.hpPowerW = 850;
    for (int f = 0; f < 18; f++) { renderEnergyFlowView(d, moving, f, false); frame("energy-flow-anim", f); }
    // Nothing to show: no address yet, or no answer
    renderEnergyMissingView(d, SCREEN_HEATPUMP, "Energy monitor", "not set up");      frame("energy-missing", 0);
    renderEnergyMissingView(d, SCREEN_SOLAR, "No data from", "192.168.1.20:8080");    frame("energy-missing", 1);
}

static void multiScreens() {
    // Check that every spanned numeral 0-9 renders solidly and remains distinct from every other digit
    uint8_t digitBuf[10][64][128];
    for (int dig = 0; dig < 10; dig++) {
        renderSpanClockTile(d, 3, 4, true, 0, dig, 0, false, 4, 15, 10, 2026, false);
        int lit = 0;
        for (int y = 0; y < 64; y++) {
            for (int x = 0; x < 128; x++) {
                digitBuf[dig][y][x] = d.px[y][x];
                if (d.px[y][x]) lit++;
            }
        }
        assert(lit > 400);
        for (int prev = 0; prev < dig; prev++) {
            int diff = 0;
            for (int y = 0; y < 64; y++) {
                for (int x = 0; x < 128; x++) {
                    if (digitBuf[dig][y][x] != digitBuf[prev][y][x]) diff++;
                }
            }
            assert(diff > 100);
        }
    }
    // Check 2-tile clock clearance between digits, colon, and date row across all 24 hours
    for (int hh = 0; hh < 24; hh++) {
        renderSpanClockTile(d, 0, 2, true, hh, 45, 0, true, 4, 15, 10, 2026, false);
        for (int y = 46; y <= 49; y++) {
            for (int x = 0; x < 128; x++) assert(!d.px[y][x]);
        }
        for (int y = 0; y < 50; y++) {
            for (int x = 104; x <= 113; x++) assert(!d.px[y][x]);
        }
    }

    // 4-device spanned clock: 08:45 with date across the two middle tiles
    for (uint8_t s = 0; s < 4; s++) {
        renderSpanClockTile(d, s, 4, true, 8, 45, 22, true, 4, 15, 10, 2026, false);
        frame("multi-clock", s);
    }

    // 3-device spanned parts-of-day weather: Morning sunny 16°, Afternoon shower timelapse 18°, Dinner rain 13°
    KidsColumn wCols[3] = {};
    wCols[0].part = KIDS_PART_MORNING;
    wCols[0].valid = true;
    wCols[0].weather = KIDS_WEATHER_CLEAR;
    wCols[0].light = KIDS_LIGHT_DAY;
    wCols[0].temp = 16;

    wCols[1].part = KIDS_PART_AFTERNOON;
    wCols[1].valid = true;
    wCols[1].weather = KIDS_WEATHER_RAIN;
    wCols[1].light = KIDS_LIGHT_DAY;
    wCols[1].precip = KIDS_PRECIP_RAIN;
    wCols[1].temp = 18;
    wCols[1].hours = 6;
    const uint8_t affW[6] = { KIDS_WEATHER_PARTLY, KIDS_WEATHER_PARTLY, KIDS_WEATHER_CLOUDY,
                              KIDS_WEATHER_RAIN, KIDS_WEATHER_RAIN, KIDS_WEATHER_PARTLY };
    const uint8_t affP[6] = { 0, 0, 0, KIDS_PRECIP_DRIZZLE, KIDS_PRECIP_HEAVY, 0 };
    for (int i = 0; i < 6; i++) {
        wCols[1].hourSky[i] = affW[i];
        wCols[1].hourWeather[i] = affW[i];
        wCols[1].hourPrecip[i] = affP[i];
    }

    wCols[2].part = KIDS_PART_DINNER;
    wCols[2].valid = true;
    wCols[2].weather = KIDS_WEATHER_RAIN;
    wCols[2].light = KIDS_LIGHT_DUSK;
    wCols[2].precip = KIDS_PRECIP_HEAVY;
    wCols[2].temp = 13;

    renderSpanWeatherTile(d, wCols[0], true, false, 0, 0);
    frame("multi-weather", 0);
    renderSpanWeatherTile(d, wCols[1], false, false, 4600, 8000);
    frame("multi-weather", 1);
    renderSpanWeatherTile(d, wCols[2], false, false, 12 * RAIN_FRAME_INTERVAL, 0);
    frame("multi-weather", 2);

    // 4-device combined view: 08:45 on the left 2 screens + Morning / Afternoon weather on the right 2 screens
    KidsColumn bCols[2] = { wCols[0], wCols[2] };
    bCols[1].part = KIDS_PART_AFTERNOON;
    bCols[1].light = KIDS_LIGHT_DAY;
    bCols[1].precip = KIDS_PRECIP_RAIN;
    const bool bNow[2] = { true, false };
    const bool bSleep[2] = { false, false };
    for (uint8_t s = 0; s < 4; s++) {
        renderSpanBothTile(d, s, 4, true, 8, 45, 22, true, 4, 15, 10, 2026, false,
                           bCols, bNow, bSleep, 2, 12 * RAIN_FRAME_INTERVAL, 0);
        frame("multi-both", s);
    }

    // Identify flash overlay for ordering displays left to right
    renderIdentifyView(d, 1, "dayspeck-1");
    frame("multi-identify", 0);
    renderIdentifyView(d, 2, "dayspeck-2");
    frame("multi-identify", 1);
}

// ---- The lively scenes (scenes.cpp) ------------------------------------------------------------------------

static void rideVillage(bool night, int windows, float phase, int windKmh, int condition, const char* temp, bool thunder,
                        unsigned long f) {
    villageLife = VillageLife{ true, (uint8_t)windows, !thunder, thunder, phase, false, f };
    renderPrimaryView(d, BADGE_CHECK, night, condition, 0, windKmh, temp, 'f', 0);
}

static void livelyScenes() {
    initWindAnimation(WIND_AREA_RIDE);
    rideVillage(false, 0, 0.12f, 3, WEATHER_CLEAR, "8C", false, 12);   frame("village-evening", 0);
    rideVillage(true, 5, 0.12f, 8, WEATHER_CLEAR, "6C", false, 12);    frame("village-evening", 1);
    rideVillage(true, 9, 0.5f, 25, WEATHER_CLEAR, "5C", false, 12);    frame("village-evening", 2);
    // Dusk: the windows light up; then a thunderstorm
    for (int f = 0; f < 90; f++) { rideVillage(f >= 15, f < 15 ? 0 : 1 + (f - 15) / 8, 0.35f, 8, WEATHER_CLEAR, "8C", false, f); frame("village-anim", f); }
    for (int f = 0; f < 120; f++) { rideVillage(true, 9, 0.35f, 8, WEATHER_CLEAR, "14C", true, f); if (f % 2 == 0) frame("village-anim", 90 + f / 2); }
    villageLife = VillageLife{};

    static const float MOONS[4] = { 0.12f, 0.25f, 0.5f, 0.83f };
    for (int i = 0; i < 4; i++) { renderMoonView(d, MOONS[i], false, i % 2 == 1); frame("moon", i); }

    const long rise = 1798182720L, set = rise + 7 * 3600 + 43 * 60;    // Amsterdam, late December
    renderSunView(d, sunPath(rise + 3000, rise, set, 3600), 0.32f, false, false);   frame("sun-path", 0);
    renderSunView(d, sunPath(rise + 17000, rise, set, 3600), 0.32f, false, true);   frame("sun-path", 1);
    renderSunView(d, sunPath(set + 17000, rise, set, 3600), 0.32f, false, false);   frame("sun-path", 2);

    const uint8_t showers[RAIN_QUARTERS] = { 15, 60, 110, 30, 0, 0, 12, 48 };
    for (int f = 0; f < 26; f++) { renderRainView(d, showers, 5, f, false); frame("rain-anim", f); }

    renderFlowerView(d, 900, 0.05f, false, 0, false);    frame("flower", 0);
    renderFlowerView(d, 8400, 0.55f, false, 0, true);    frame("flower", 1);
    renderFlowerView(d, 21600, 1, true, 0, false);       frame("flower", 2);
    for (int f = 0; f < 128; f++) {
        float g = f < 64 ? f / 64.0f : 1;
        renderFlowerView(d, (int32_t)(g * 21600), g, f >= 64, f, false);
        frame("flower-anim", f);
    }
    renderAquariumView(d, 5, false, 130);                frame("aquarium", 0);
    renderAquariumView(d, 5, true, 130);                 frame("aquarium", 1);
    for (int f = 0; f < 150; f++) { renderAquariumView(d, 4, false, f); frame("aquarium-anim", f); }
    for (int f = 0; f < 105; f++) for (int s = 0; s < 3; s++) { renderTrainTile(d, s, 3, f * 66UL); frame("train-anim", f * 3 + s); }
}

int main() {
    bootInfo();
    rideHours();
    luckyCat();
    kidsScreens();
    countdowns();
    villages();
    reports();
    energyScreens();
    multiScreens();
    livelyScenes();
    return 0;
}
