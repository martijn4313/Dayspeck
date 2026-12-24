// Dayspeck — pure logic

#include "motologic.h"
#include <string.h>
#include <stdio.h>
#include <math.h>

char rateRide(const RideThresholds& t, float precipMm, float gustKmh, float tempC, float rainProbPct) {
    if (precipMm > t.maxRainMm || gustKmh > t.maxWindKmh) {
        return RIDE_DONT;
    }
    if (precipMm > 0 || tempC < t.minTempC || gustKmh > t.warnWindKmh ||
        (!isnan(rainProbPct) && rainProbPct >= t.rainProbPct)) {
        return RIDE_CAUTION;
    }
    return RIDE_GOOD;
}

char rateWindow(const RideThresholds& t, const float* temp, const float* precip, const float* gust,
                const float* prob, size_t count) {
    float rain = 0, maxGust = 0, minTemp = 100, maxProb = NAN;
    bool any = false;
    for (size_t i = 0; i < count; i++) {
        if (!isnan(precip[i])) { rain += precip[i]; any = true; }
        if (!isnan(gust[i]) && gust[i] > maxGust) { maxGust = gust[i]; any = true; }
        if (!isnan(temp[i]) && temp[i] < minTemp) { minTemp = temp[i]; any = true; }
        if (prob && !isnan(prob[i]) && (isnan(maxProb) || prob[i] > maxProb)) { maxProb = prob[i]; }
    }
    if (!any) {
        return RIDE_UNKNOWN;
    }
    return rateRide(t, rain, maxGust, minTemp, maxProb);
}

int scoreWindow(float avgTempC, float rainMm, float maxGustKmh) {
    float score = 100.0f - 3.0f * fabsf(avgTempC - 20.0f) - 20.0f * rainMm;
    if (maxGustKmh > 20.0f) score -= 2.0f * (maxGustKmh - 20.0f);
    if (score < 0) score = 0;
    if (score > 100) score = 100;
    return (int)(score + 0.5f);
}

int scoreWindowHours(const float* temp, const float* precip, const float* gust, size_t count) {
    float rain = 0, maxGust = 0, tempSum = 0;
    size_t tempN = 0;
    bool any = false;
    for (size_t i = 0; i < count; i++) {
        if (!isnan(precip[i])) { rain += precip[i]; any = true; }
        if (!isnan(gust[i])) { if (gust[i] > maxGust) maxGust = gust[i]; any = true; }
        if (!isnan(temp[i])) { tempSum += temp[i]; tempN++; any = true; }
    }
    if (!any) return -1;
    return scoreWindow(tempN ? tempSum / tempN : 20.0f, rain, maxGust);   // no temperature: neutral
}

int scoreDay(int amScore, int pmScore, bool weekend) {
    int best = amScore > pmScore ? amScore : pmScore;
    if (best < 0) return -1;
    return best + (weekend ? 15 : 0);
}

int bestDay(const int* scores, size_t count) {
    int best = -1, bestScore = -1;
    for (size_t i = 0; i < count; i++) {
        if (scores[i] > bestScore) { bestScore = scores[i]; best = (int)i; }
    }
    return best;
}

int bestStartHour(const HourSlice* hours, size_t count, size_t windowLen, size_t from, size_t to,
                  const RideThresholds* t) {
    if (windowLen == 0 || windowLen > 24) return -1;
    int best = -1, bestScore = -1;
    for (size_t start = from; start < to && start + windowLen <= count; start++) {
        float temp[24], rain[24], gust[24], prob[24];
        bool complete = true;
        for (size_t i = 0; i < windowLen; i++) {
            const HourSlice& h = hours[start + i];
            if (!h.valid) { complete = false; break; }
            temp[i] = h.tempC;
            rain[i] = h.rainTenthMm / 10.0f;
            gust[i] = h.gustKmh;
            prob[i] = h.rainProb == 255 ? NAN : h.rainProb;
        }
        if (!complete) continue;
        if (t && rateWindow(*t, temp, rain, gust, prob, windowLen) == RIDE_DONT) continue;
        int score = scoreWindowHours(temp, rain, gust, windowLen);
        if (score > bestScore) { bestScore = score; best = (int)start; }
    }
    return best;
}

int kidsWeatherFor(int code, float windKmh, float warnWindKmh) {
    if (code >= 95) return KIDS_WEATHER_STORM;
    if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) return KIDS_WEATHER_RAIN;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return KIDS_WEATHER_SNOW;
    if (windKmh > warnWindKmh) return KIDS_WEATHER_WIND;
    if (code == 2) return KIDS_WEATHER_PARTLY;
    if (code == 3) return KIDS_WEATHER_CLOUDY;
    if (code == 45 || code == 48) return KIDS_WEATHER_FOG;
    return KIDS_WEATHER_CLEAR;
}

uint8_t contrastForPercent(int percent) {
    if (percent < 1) percent = 1;
    if (percent > 100) percent = 100;
    return (uint8_t)((percent * 255 + 50) / 100);
}

int warmthStep(float tempC, const KidsLimits& l) {
    if (isnan(tempC)) return 2;
    if (tempC >= l.hotFromC) return 0;
    if (tempC >= l.shortsFromC) return 1;
    if (tempC >= l.sweaterBelowC) return 2;
    if (tempC >= l.coatBelowC) return 3;
    if (tempC >= l.freezeBelowC) return 4;
    return 5;
}

int outfitFor(float tempC, int kidsWeather, bool night, const KidsLimits& l) {
    int step = warmthStep(tempC, l);
    if (kidsWeather == KIDS_WEATHER_SNOW || step == 5) return OUTFIT_FREEZING;
    if (step == 4) return OUTFIT_COLD;
    if (kidsWeather == KIDS_WEATHER_RAIN || kidsWeather == KIDS_WEATHER_STORM) return OUTFIT_RAIN;
    if (step == 3) return OUTFIT_COOL;
    if (step == 2) return OUTFIT_MILD;
    bool sunny = kidsWeather == KIDS_WEATHER_CLEAR || kidsWeather == KIDS_WEATHER_PARTLY;
    if (step == 0 && sunny && !night) return OUTFIT_HOT;
    return OUTFIT_WARM;
}

int kidsHourWeather(const KidsHour& h, const KidsLimits& l) {
    int code = h.code >= 0 ? h.code : (h.rainMm >= 0.2f ? 61 : 0);
    return kidsWeatherFor(code, h.gustKmh, l.windyGustKmh);
}

// Precipitation that counts: rain or snow of at least 0.2 mm, or a storm
static bool isWet(const KidsHour& h, int weather) {
    if (weather == KIDS_WEATHER_STORM) return true;
    return (weather == KIDS_WEATHER_RAIN || weather == KIDS_WEATHER_SNOW) && h.rainMm >= 0.2f;
}

static int wetRank(int weather) {
    return weather == KIDS_WEATHER_STORM ? 3 : weather == KIDS_WEATHER_SNOW ? 2 : weather == KIDS_WEATHER_RAIN ? 1 : 0;
}

// The outfit for a temperature and the weather of a stretch: rain for most of it gives the rain coat, less
// rain the dry outfit with an umbrella; the winter outfits beat the rain coat and get the umbrella instead
static void kidsDress(KidsOutlook& o, float tempC, const KidsLimits& l) {
    bool rainy = o.weather == KIDS_WEATHER_RAIN || o.weather == KIDS_WEATHER_STORM;
    bool wet = rainy && o.wetHours * 100 >= o.hours * KIDS_RAIN_COAT_PCT;
    o.outfit = outfitFor(tempC, rainy && !wet ? o.sky : o.weather, o.night, l);
    o.umbrella = rainy && (!wet || o.outfit == OUTFIT_COLD || o.outfit == OUTFIT_FREEZING);
}

KidsOutlook kidsWindowOutlook(const KidsHour* hours, size_t from, size_t to, const KidsLimits& l) {
    KidsOutlook o = { false, OUTFIT_MILD, KIDS_WEATHER_CLEAR, false, 0, 0, (int)from, KIDS_LIGHT_DAY,
                      KIDS_PRECIP_DRIZZLE, false, 0, 0, KIDS_WEATHER_CLEAR };
    float tempSum = 0, tempMax = -1000, wetMm = 0;
    int n = 0, nights = 0, wettest = KIDS_WEATHER_CLEAR;
    int skyCount[8] = { 0, 0, 0, 0, 0, 0, 0, 0 };
    for (size_t i = from; i < to; i++) {
        const KidsHour& h = hours[i];
        if (!h.valid) continue;
        int w = kidsHourWeather(h, l);
        if (isWet(h, w)) {
            if (wetRank(w) > wetRank(wettest)) wettest = w;
            if (h.rainMm > wetMm) wetMm = h.rainMm;
            o.wetHours++;
        } else if (wetRank(w) == 0) {
            skyCount[w]++;
        } else {
            skyCount[KIDS_WEATHER_CLOUDY]++;   // a trace of rain: just clouds
        }
        tempSum += h.tempC;
        if (h.tempC > tempMax) tempMax = h.tempC;
        if (h.night) nights++;
        n++;
    }
    if (n == 0) return o;

    o.valid = true;
    o.hours = n;
    o.night = nights * 2 > n;
    o.light = o.night ? KIDS_LIGHT_DARK : KIDS_LIGHT_DAY;
    static const int sky[5] = { KIDS_WEATHER_CLEAR, KIDS_WEATHER_PARTLY, KIDS_WEATHER_CLOUDY, KIDS_WEATHER_FOG,
                                KIDS_WEATHER_WIND };
    for (int w : sky) {
        if (skyCount[w] > skyCount[o.sky] || (w == KIDS_WEATHER_WIND && skyCount[w] > 0)) o.sky = w;
    }
    if (o.wetHours == n) o.sky = KIDS_WEATHER_CLOUDY;   // no dry hour: the clouds of the rain
    if (wetRank(wettest) > 0) {
        o.weather = wettest;
        o.precip = kidsPrecipLevel(wetMm);
    } else {
        o.weather = o.sky;
    }
    float avg = tempSum / n;
    o.tempC = (int)lroundf(avg);
    o.maxTempC = (int)lroundf(tempMax);
    kidsDress(o, avg, l);
    o.hour = (int)(from + (to - from - 1) / 2);
    return o;
}

// The hours whose weather a part shows: dinner goes by dinner time and the hour after, not rain at 21:00
static size_t kidsPartWeatherEnd(const KidsPart& part) {
    if (part.part == KIDS_PART_DINNER && part.to > part.from + KIDS_DINNER_WEATHER_HR) {
        return part.from + KIDS_DINNER_WEATHER_HR;
    }
    return part.to;
}

KidsOutlook kidsPartOutlook(const KidsHour* hours, const KidsPart& part, const KidsLimits& l) {
    size_t to = kidsPartWeatherEnd(part);
    KidsOutlook o = kidsWindowOutlook(hours, part.from, to, l);
    if (!o.valid) return o;
    float t = NAN;
    bool lowest = part.part == KIDS_PART_MORNING || part.part == KIDS_PART_NIGHT;
    for (size_t i = part.from; i < to; i++) {
        const KidsHour& h = hours[i];
        if (!h.valid || isnan(h.tempC)) continue;
        if (isnan(t)) {
            t = h.tempC;
            if (part.part == KIDS_PART_DINNER) {                 // dinner time: its temperature and light
                o.light = h.light;
                o.night = h.light == KIDS_LIGHT_DARK;
                break;
            }
            if (part.part == KIDS_PART_EVENING) break;           // its first hour; sun or moon for all of it
        } else if (lowest) {
            if (h.tempC < t) t = h.tempC;                       // the coldest of the morning or the night
        } else if (h.tempC > t) {
            t = h.tempC;                                        // the warmest of the afternoon
        }
    }
    if (isnan(t)) return o;
    if (part.part == KIDS_PART_NIGHT) {
        o.night = true;
        o.light = KIDS_LIGHT_DARK;
    }
    o.tempC = (int)lroundf(t);
    kidsDress(o, t, l);
    return o;
}

int kidsHourPicture(const KidsHour& h, const KidsLimits& l) {
    int w = kidsHourWeather(h, l);
    if (wetRank(w) > 0 && !isWet(h, w)) return KIDS_WEATHER_CLOUDY;   // a trace of rain or snow: just clouds
    return w;
}

size_t kidsPartTimeline(const KidsHour* hours, const KidsPart& part, const KidsLimits& l, uint8_t* weather,
                        uint8_t* precip, size_t max, uint8_t* sky) {
    size_t n = 0, to = kidsPartWeatherEnd(part);
    for (size_t i = part.from; i < to && n < max; i++) {
        if (!hours[i].valid) continue;
        weather[n] = (uint8_t)kidsHourPicture(hours[i], l);
        if (sky) {
            KidsHour calm = hours[i];
            calm.gustKmh = NAN;                                        // the same hour without the wind
            sky[n] = weather[n] == KIDS_WEATHER_WIND ? (uint8_t)kidsHourPicture(calm, l) : weather[n];
        }
        precip[n] = (uint8_t)kidsPrecipLevel(hours[i].rainMm);
        n++;
    }
    return n;
}

KidsOutlook kidsNowOutlook(const KidsHour* hours, size_t count, const KidsLimits& l) {
    KidsOutlook o = kidsWindowOutlook(hours, 0, count < KIDS_NOW_HOURS ? count : KIDS_NOW_HOURS, l);
    if (count == 0 || !hours[0].valid || isnan(hours[0].tempC)) {
        o.valid = false;
        return o;
    }
    o.night = hours[0].night;
    o.light = hours[0].light;
    o.tempC = (int)lroundf(hours[0].tempC);
    kidsDress(o, hours[0].tempC, l);
    return o;
}

int kidsPrecipLevel(float mm) {
    if (!(mm >= 0.5f)) return KIDS_PRECIP_DRIZZLE;
    if (mm < 2.0f) return KIDS_PRECIP_RAIN;
    if (mm < 5.0f) return KIDS_PRECIP_HEAVY;
    return KIDS_PRECIP_DOWNPOUR;
}

int partOfDay(int localHour, int dinnerHour) {
    int evening = KIDS_PART_DINNER;
    if (dinnerHour == KIDS_SUNSET_EVENING) evening = KIDS_PART_EVENING;
    if (dinnerHour < KIDS_DINNER_MIN_HR || dinnerHour > KIDS_DINNER_MAX_HR) dinnerHour = KIDS_EVENING_FROM_HR;
    if (localHour >= KIDS_MORNING_FROM_HR && localHour < KIDS_AFTERNOON_FROM_HR) return KIDS_PART_MORNING;
    if (localHour >= KIDS_AFTERNOON_FROM_HR && localHour < dinnerHour) return KIDS_PART_AFTERNOON;
    if (localHour >= dinnerHour && localHour < KIDS_EVENING_UNTIL_HR) return evening;
    return KIDS_PART_NIGHT;
}

int kidsShownPart(int part, bool now, int localHourNow, int dinnerHour) {
    if (part != KIDS_PART_DINNER || !now) return part;
    if (dinnerHour < KIDS_DINNER_MIN_HR || dinnerHour > KIDS_DINNER_MAX_HR) dinnerHour = KIDS_EVENING_FROM_HR;
    return localHourNow >= dinnerHour + KIDS_DINNER_LENGTH_HR ? KIDS_PART_EVENING : part;
}

int lightAt(long t, long sunrise, long sunset) {
    long days = (t >= sunrise) ? (t - sunrise) / 86400 : 0;
    long set = sunset + days * 86400;
    if (t >= set - 3600 && t <= set + 1800) return KIDS_LIGHT_DUSK;
    return isNightAt(t, sunrise, sunset) ? KIDS_LIGHT_DARK : KIDS_LIGHT_DAY;
}

size_t kidsDayParts(const int* localHours, size_t count, KidsPart* out, size_t maxParts, int dinnerHour,
                    bool nightColumn) {
    size_t n = 0;
    bool night = false;
    for (size_t i = 0; i < count && n < maxParts;) {
        int part = partOfDay(localHours[i], dinnerHour);
        if (part == KIDS_PART_NIGHT && !(nightColumn && n + 1 < maxParts)) {
            night = true;        // a night hour: whatever comes next is after sleeping
            i++;
            continue;
        }
        size_t from = i;
        while (i < count && partOfDay(localHours[i], dinnerHour) == part) i++;
        out[n++] = KidsPart{ part, from, i, night, from == 0 };
        night = false;
    }
    return n;
}

int mapWeatherCode(int code, float windKmh, float warnWindKmh) {
    int condition = WEATHER_CLEAR;
    if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82) || code >= 95) {
        condition = WEATHER_RAIN;      // drizzle, rain, showers, thunderstorm
    } else if ((code >= 71 && code <= 77) || code == 85 || code == 86) {
        condition = WEATHER_SNOW;      // snow, snow grains, snow showers
    }
    // Clear, cloudy (1-3) and fog (45, 48): show wind if it is strong
    if (condition == WEATHER_CLEAR && windKmh > warnWindKmh) {
        condition = WEATHER_WIND;
    }
    return condition;
}

int hourWeatherCode(int atStart, int atEnd) {
    if (atEnd < 0) return atStart >= 51 ? -1 : atStart;     // the rain at its start fell before it
    return atEnd >= 51 || atStart >= 51 || atStart < 0 ? atEnd : atStart;
}

float rainPerHour(float mm, int intervalSeconds) {
    return intervalSeconds > 0 && intervalSeconds < 3600 ? mm * 3600.0f / intervalSeconds : mm;
}

char temperatureTrend(float now, float later) {
    if (isnan(now) || isnan(later)) return 'f';
    if (later - now >= 1.0f) return 'u';
    if (now - later >= 1.0f) return 'd';
    return 'f';
}

bool kidsLimitsValid(const KidsLimits& l) {
    if (isnan(l.hotFromC) || isnan(l.shortsFromC) || isnan(l.sweaterBelowC) || isnan(l.coatBelowC) ||
        isnan(l.freezeBelowC) || isnan(l.windyGustKmh)) return false;
    return l.freezeBelowC <= l.coatBelowC && l.coatBelowC <= l.sweaterBelowC &&
           l.sweaterBelowC <= l.shortsFromC && l.shortsFromC <= l.hotFromC && l.windyGustKmh > 0;
}

// ---- Weather report ----

static bool reportStorm(int code) { return code >= 95; }
static bool reportSnow(int code) { return (code >= 71 && code <= 77) || code == 85 || code == 86; }
static bool reportDrizzle(int code) { return code >= 51 && code <= 57; }

// Precipitation that counts, as on the kids screens: at least 0.2 mm of rain or snow, or a storm
static bool reportWet(const ReportHour& h) {
    return reportStorm(h.code) || (h.rainMm >= 0.2f && (h.code < 0 || h.code >= 51));
}

enum { SKY_CLEAR, SKY_PARTLY, SKY_CLOUDY, SKY_FOG };
static int reportSky(int code) {
    if (code <= 1) return SKY_CLEAR;   // unknown counts as clear, as on the kids screens
    if (code == 2) return SKY_PARTLY;
    if (code == 45 || code == 48) return SKY_FOG;
    return SKY_CLOUDY;
}

struct ReportSummary {
    int   n, wet, storm, snow, drizzle, probMax, firstWet, lastWet, lastHour;
    int   sky[4];
    float tmin, tmax, rainSum, gustMax, morningMin, afternoonMax;
};

// Summary of the valid hours [from, to)
static ReportSummary summarizeReport(const ReportHour* hours, size_t from, size_t to) {
    ReportSummary s = { 0, 0, 0, 0, 0, 0, -1, -1, -1, { 0, 0, 0, 0 }, 1000, -1000, 0, 0, 1000, -1000 };
    for (size_t i = from; i < to; i++) {
        const ReportHour& h = hours[i];
        if (!h.valid || isnan(h.tempC)) continue;
        s.n++;
        s.lastHour = h.hour;
        if (h.tempC < s.tmin) s.tmin = h.tempC;
        if (h.tempC > s.tmax) s.tmax = h.tempC;
        if (h.hour >= KIDS_MORNING_FROM_HR && h.hour < KIDS_AFTERNOON_FROM_HR && h.tempC < s.morningMin) s.morningMin = h.tempC;
        if (h.hour >= KIDS_AFTERNOON_FROM_HR && h.hour < KIDS_EVENING_FROM_HR && h.tempC > s.afternoonMax) s.afternoonMax = h.tempC;
        if (!isnan(h.rainMm)) s.rainSum += h.rainMm;
        if (!isnan(h.gustKmh) && h.gustKmh > s.gustMax) s.gustMax = h.gustKmh;
        if (h.prob > s.probMax) s.probMax = h.prob;
        if (reportWet(h)) {
            s.wet++;
            if (s.firstWet < 0) s.firstWet = h.hour;
            s.lastWet = h.hour;
            if (reportStorm(h.code)) s.storm++;
            if (reportSnow(h.code)) s.snow++;
            if (reportDrizzle(h.code)) s.drizzle++;
        } else {
            s.sky[reportSky(h.code)]++;
        }
    }
    return s;
}

// The words, English and Dutch
enum { W_TODAY, W_TOMORROW, W_SUNNY, W_SUN_CLOUDS, W_CLOUDY, W_FOGGY,
       W_DRY, W_MOSTLY_DRY, W_STORM, W_STORM_CHANCE, W_SNOW, W_SNOW_SOME, W_DRIZZLE_SOME, W_SHOWER_SOME,
       W_SHOWERS, W_DRIZZLE, W_RAIN, W_HEAVY_RAIN, W_COLD, W_CHILLY, W_COOL, W_COUNT };
static const char* const REPORT_WORDS[2][W_COUNT] = {
    { "Today", "Tomorrow", "sunny", "sun and clouds", "cloudy", "foggy",
      "dry", "mostly dry", "thunderstorms", "chance of thunder", "snow", "snow at times", "drizzle at times",
      "a shower at times", "showers", "drizzle", "rain", "heavy rain", "Cold", "Chilly", "Cool" },
    { "Vandaag", "Morgen", "zonnig", "zon en wolken", "bewolkt", "mistig",
      "droog", "overwegend droog", "onweer", "kans op onweer", "sneeuw", "soms sneeuw", "soms motregen",
      "soms een bui", "buien", "motregen", "regen", "veel regen", "Koude", "Frisse", "Koele" },
};

static int skyWord(const ReportSummary& s) {
    int best = SKY_CLEAR;
    for (int k = 1; k < 4; k++) if (s.sky[k] > s.sky[best]) best = k;
    if (s.sky[best] == 0) return W_CLOUDY;   // wet all day
    // Sun and clouds when both are a real part of the day (a third of the dry hours each, or more)
    int sunny = s.sky[SKY_CLEAR] + s.sky[SKY_PARTLY], grey = s.sky[SKY_CLOUDY] + s.sky[SKY_FOG];
    if (sunny * 3 >= sunny + grey && grey * 3 >= sunny + grey) return W_SUN_CLOUDS;
    // Sun and clouds when the clear hours do not outnumber the cloudy ones
    if (best == SKY_CLEAR && s.sky[SKY_CLOUDY] + s.sky[SKY_PARTLY] > s.sky[SKY_CLEAR]) return W_SUN_CLOUDS;
    static const int words[4] = { W_SUNNY, W_SUN_CLOUDS, W_CLOUDY, W_FOGGY };
    return words[best];
}

static int precipWord(const ReportSummary& s) {
    if (s.wet == 0) return s.probMax >= 30 ? W_MOSTLY_DRY : W_DRY;
    bool most = s.wet * 2 >= s.n;
    if (s.storm) return most ? W_STORM : W_STORM_CHANCE;
    if (s.snow) return most ? W_SNOW : W_SNOW_SOME;
    if (s.wet <= 2) return s.drizzle == s.wet ? W_DRIZZLE_SOME : W_SHOWER_SOME;
    if (!most) return W_SHOWERS;
    if (s.drizzle * 2 >= s.wet) return W_DRIZZLE;
    return s.rainSum >= 5 ? W_HEAVY_RAIN : W_RAIN;
}

// A change of sky during [from, to): at least SKY_CHANGE_MIN_HR sunny hours and then as many grey ones (or the
// other way round), each part at least 3/4 its own kind; wet hours count as grey. Returns the index where the
// second part starts (-1: no such change), and in `sunnyFirst` which way round it goes.
#define SKY_CHANGE_MIN_HR 3
static size_t skyChange(const ReportHour* hours, size_t from, size_t to, bool& sunnyFirst, bool& found) {
    found = false;
    int sunny[48];
    size_t idx[48], k = 0;
    for (size_t i = from; i < to && k < 48; i++) {
        const ReportHour& h = hours[i];
        if (!h.valid || isnan(h.tempC)) continue;
        int sky = reportSky(h.code);
        sunny[k] = !reportWet(h) && (sky == SKY_CLEAR || sky == SKY_PARTLY);
        idx[k++] = i;
    }
    size_t best = 0;
    int bestScore = -1;
    for (int dir = 0; dir < 2; dir++) {                  // dir 0: sunny first
        for (size_t j = SKY_CHANGE_MIN_HR; j + SKY_CHANGE_MIN_HR <= k; j++) {
            int before = 0, after = 0;
            for (size_t i = 0; i < j; i++) before += dir == 0 ? sunny[i] : !sunny[i];
            for (size_t i = j; i < k; i++) after += dir == 0 ? !sunny[i] : sunny[i];
            if (before * 4 < (int)j * 3 || after * 4 < (int)(k - j) * 3) continue;
            if (before + after > bestScore) {
                bestScore = before + after;
                best = j;
                sunnyFirst = dir == 0;
                found = true;
            }
        }
    }
    return found ? idx[best] : 0;
}

// Precipitation words that describe the whole day on their own (no sky word in front)
static bool precipAlone(int word) {
    return word == W_STORM || word == W_SNOW || word == W_DRIZZLE || word == W_RAIN || word == W_HEAVY_RAIN;
}

static int roundTemp(float t) { return (int)lroundf(t); }

void weatherReport(const ReportHour* hours, size_t count, int lang, WeatherReport& out) {
    out.count = 0;
    if (count == 0) return;
    bool nl = lang == REPORT_LANG_NL;
    const char* const* w = REPORT_WORDS[nl ? 1 : 0];
    const char deg = REPORT_DEGREE;

    // The stretch the report is about: from now (or the next 07:00) until 22:00. From 18:00 that is tomorrow.
    // The evening and night hours before it get a sentence of their own.
    int now = hours[0].hour;
    bool tomorrow = now >= KIDS_EVENING_FROM_HR;
    size_t dayFrom = 0;
    if (tomorrow || now < KIDS_MORNING_FROM_HR) {
        while (dayFrom < count && hours[dayFrom].hour != KIDS_MORNING_FROM_HR) dayFrom++;
    }
    size_t dayTo = dayFrom;
    while (dayTo < count && hours[dayTo].hour >= KIDS_MORNING_FROM_HR && hours[dayTo].hour < KIDS_EVENING_UNTIL_HR) {
        dayTo++;
    }
    ReportSummary s = summarizeReport(hours, dayFrom, dayTo);
    if (s.n == 0) return;
    ReportSummary night = summarizeReport(hours, 0, dayFrom);   // the evening and the night together
    size_t eveningTo = 0;
    while (eveningTo < dayFrom && hours[eveningTo].hour >= KIDS_EVENING_FROM_HR && hours[eveningTo].hour < KIDS_EVENING_UNTIL_HR) {
        eveningTo++;
    }
    ReportSummary evening = summarizeReport(hours, 0, eveningTo);
    ReportSummary late = summarizeReport(hours, eveningTo, dayFrom);   // 22:00 to 07:00
    char (*line)[REPORT_SENTENCE_LEN] = out.sentences;
    auto add = [&](int priority) { out.priority[out.count++] = (uint8_t)priority; };

    // 0. This evening and tonight: the rain, and the lowest temperature
    if (night.n) {
        int lowest = roundTemp(night.tmin);
        const char* ev = evening.n ? w[precipWord(evening)] : nullptr;
        const char* ng = late.n ? w[precipWord(late)] : nullptr;
        char* t = line[out.count];
        if (ev && ng && strcmp(ev, ng) == 0) {
            if (nl) snprintf(t, REPORT_SENTENCE_LEN, "Vanavond en vannacht %s, minimaal %d%c.", ev, lowest, deg);
            else snprintf(t, REPORT_SENTENCE_LEN, "%s this evening and tonight, low %d%c.", ev, lowest, deg);
        } else if (ev && ng) {
            if (nl) snprintf(t, REPORT_SENTENCE_LEN, "Vanavond %s, vannacht %s, minimaal %d%c.", ev, ng, lowest, deg);
            else snprintf(t, REPORT_SENTENCE_LEN, "%s this evening, %s tonight, low %d%c.", ev, ng, lowest, deg);
        } else {
            const char* what = ev ? ev : ng;
            if (nl) snprintf(t, REPORT_SENTENCE_LEN, "%s %s, minimaal %d%c.", ev ? "Vanavond" : "Vannacht", what, lowest, deg);
            else snprintf(t, REPORT_SENTENCE_LEN, "%s %s, low %d%c.", what, ev ? "this evening" : "tonight", lowest, deg);
        }
        if (t[0] >= 'a' && t[0] <= 'z') t[0] -= 'a' - 'A';
        add(3);
    }

    // A change during the day (rain that starts later, or stops): then the first sentence names only the sky
    char change[REPORT_SENTENCE_LEN] = "";
    if (s.wet > 0 && s.wet < s.n) {
        const ReportHour* first = nullptr;
        for (size_t i = dayFrom; i < dayTo && !first; i++) if (hours[i].valid && !isnan(hours[i].tempC)) first = &hours[i];
        bool wetNow = first && reportWet(*first);
        bool mostlyDrizzle = s.drizzle * 2 >= s.wet;
        if (!wetNow && s.wet <= 2) {
            if (nl) {
                const char* what = s.storm ? "kans op onweer" : s.snow ? "wat sneeuw" : mostlyDrizzle ? "wat motregen" : "een bui";
                snprintf(change, sizeof(change), "Rond %d uur %s.", s.firstWet, what);
            } else {
                const char* what = s.storm ? "Chance of thunder" : s.snow ? "Some snow" : mostlyDrizzle ? "Some drizzle" : "A shower";
                snprintf(change, sizeof(change), "%s around %d:00.", what, s.firstWet);
            }
        } else {
            const char* what = nl ? (s.storm ? "onweer" : s.snow ? "sneeuw" : mostlyDrizzle ? "motregen" : "regen")
                                  : (s.storm ? "Thunderstorms" : s.snow ? "Snow" : mostlyDrizzle ? "Drizzle" : "Rain");
            if (!wetNow) {
                if (nl) snprintf(change, sizeof(change), "Vanaf %d uur %s.", s.firstWet, what);
                else snprintf(change, sizeof(change), "%s from %d:00.", what, s.firstWet);
            } else if (s.lastWet + 1 < s.lastHour) {   // at least two dry hours at the end
                if (nl) snprintf(change, sizeof(change), "Tot %d uur %s, daarna droog.", s.lastWet + 1, what);
                else snprintf(change, sizeof(change), "%s until %d:00, then dry.", what, s.lastWet + 1);
            }
        }
    }

    // No rain that starts or stops, but the sky changes (sunny this morning, cloudy from 14:00): the day names the
    // sky it starts with, the change the other one
    int sky = skyWord(s), pre = precipWord(s);
    bool rainChange = change[0] != '\0';
    if (!rainChange) {
        bool sunnyFirst = false, found = false;
        size_t at = skyChange(hours, dayFrom, dayTo, sunnyFirst, found);
        if (found) {
            sky = skyWord(summarizeReport(hours, dayFrom, at));
            int later = skyWord(summarizeReport(hours, at, dayTo));
            if (sunnyFirst && later == W_SUN_CLOUDS) later = W_CLOUDY;      // mostly grey: say so
            if (!sunnyFirst && later == W_SUN_CLOUDS) later = W_SUNNY;
            if (!sunnyFirst && sky == W_SUN_CLOUDS) sky = W_CLOUDY;
            if (sunnyFirst && sky == W_SUN_CLOUDS) sky = W_SUNNY;
            if (nl) snprintf(change, sizeof(change), "Vanaf %d uur %s.", hours[at].hour, w[later]);
            else {
                snprintf(change, sizeof(change), "%s from %d:00.", w[later], hours[at].hour);
                if (change[0] >= 'a' && change[0] <= 'z') change[0] -= 'a' - 'A';
            }
        }
    }

    // 1. The day: the weather and the temperature
    char weather[40];
    if (rainChange) snprintf(weather, sizeof(weather), "%s", w[sky]);
    else if (precipAlone(pre)) snprintf(weather, sizeof(weather), "%s", w[pre]);
    else snprintf(weather, sizeof(weather), "%s, %s", w[sky], w[pre]);
    const char* when = w[tomorrow ? W_TOMORROW : W_TODAY];
    int lo = roundTemp(s.tmin), hi = roundTemp(s.tmax);
    bool freshMorning = s.morningMin < 999 && s.afternoonMax > -999 && s.afternoonMax - s.morningMin >= 5;
    if (freshMorning) {
        int am = roundTemp(s.morningMin), pm = roundTemp(s.afternoonMax);
        const char* morning = w[am <= 0 ? W_COLD : am < 12 ? W_CHILLY : W_COOL];
        snprintf(line[out.count], REPORT_SENTENCE_LEN, "%s %s.", when, weather);
        add(4);
        if (nl) snprintf(line[out.count], REPORT_SENTENCE_LEN, "%s ochtend (%d%c), 's middags %d%c.", morning, am, deg, pm, deg);
        else snprintf(line[out.count], REPORT_SENTENCE_LEN, "%s morning (%d%c), %d%c in the afternoon.", morning, am, deg, pm, deg);
        add(1);
    } else if (hi - lo <= 2) {
        snprintf(line[out.count], REPORT_SENTENCE_LEN, nl ? "%s %s, rond %d%c." : "%s %s, around %d%c.", when, weather, hi, deg);
        add(4);
    } else {
        snprintf(line[out.count], REPORT_SENTENCE_LEN, nl ? "%s %s, %d tot %d%c." : "%s %s, %d to %d%c.", when, weather, lo, hi, deg);
        add(4);
    }

    // 2. The change
    if (change[0]) {
        snprintf(line[out.count], REPORT_SENTENCE_LEN, "%s", change);
        add(1);
    }

    // 3. One thing to watch out for
    char* watch = line[out.count];
    // (frost tonight: the first sentence already gives the temperature below zero)
    if (s.tmin <= 0 || (night.n && night.tmin <= 0)) snprintf(watch, REPORT_SENTENCE_LEN, nl ? "Kans op gladheid." : "Roads may be icy.");
    else if (s.gustMax >= 60) snprintf(watch, REPORT_SENTENCE_LEN, nl ? "Harde windvlagen tot %d km/u." : "Strong gusts up to %d km/h.", roundTemp(s.gustMax));
    else if (s.rainSum >= 10 && pre == W_HEAVY_RAIN && !change[0])   // the first sentence already says it
        snprintf(watch, REPORT_SENTENCE_LEN, nl ? "In totaal %d mm." : "%d mm in total.", roundTemp(s.rainSum));
    else if (s.rainSum >= 10) snprintf(watch, REPORT_SENTENCE_LEN, nl ? "Veel regen: %d mm." : "Lots of rain: %d mm.", roundTemp(s.rainSum));
    else if (s.gustMax >= 45) snprintf(watch, REPORT_SENTENCE_LEN, nl ? "Stevige wind." : "Quite windy.");
    else watch = nullptr;
    if (watch) add(2);
}

size_t wrapReport(const WeatherReport& r, unsigned keep, char (*lines)[REPORT_COLS + 1], size_t maxLines) {
    size_t n = 0, len = 0;
    char line[REPORT_COLS + 1];
    auto flush = [&]() {
        line[len] = '\0';
        if (n < maxLines) memcpy(lines[n], line, len + 1);
        n++;
        len = 0;
    };
    for (size_t k = 0; k < r.count; k++) {
        if (!(keep & (1u << k))) continue;
        const char* p = r.sentences[k];
        while (*p) {
            while (*p == ' ') p++;
            size_t wl = 0;
            while (p[wl] && p[wl] != ' ') wl++;
            if (wl == 0) break;
            while (wl > 0) {
                if (len > 0 && len + 1 + wl > REPORT_COLS) flush();
                if (len > 0) line[len++] = ' ';
                size_t take = wl > REPORT_COLS - len ? REPORT_COLS - len : wl;   // a word longer than a line is split
                memcpy(line + len, p, take);
                len += take;
                p += take;
                wl -= take;
                if (wl > 0) flush();
            }
        }
        if (len > 0) flush();   // every sentence starts on a new line
    }
    return n;
}

size_t fitReport(const WeatherReport& r, char (*lines)[REPORT_COLS + 1], size_t maxLines) {
    unsigned keep = (1u << r.count) - 1;
    size_t used;
    while ((used = wrapReport(r, keep, lines, maxLines)) > maxLines) {
        int drop = -1;
        for (size_t k = 0; k < r.count; k++) {
            if ((keep & (1u << k)) && (drop < 0 || r.priority[k] <= r.priority[drop])) drop = (int)k;
        }
        if (drop < 0 || (keep & (keep - 1)) == 0) break;   // one sentence left: show what fits
        keep &= ~(1u << drop);
    }
    return used < maxLines ? used : maxLines;
}

static const char* const SCREEN_NAMES[SCREEN_COUNT] = {
    "ride", "rideOther", "week", "hours", "clock", "weather", "clothes", "countdown", "report", "village",
    "rideHours", "cat", "heatpump", "solar", "energy", "spanClock", "spanWeather", "spanBoth",
    "moon", "sun", "rain", "flower", "aquarium", "spanTrain"
};

uint8_t spanClockTileKind(uint8_t slot, uint8_t count) {
    if (count <= 1 || count > MULTI_MAX_DEVICES || slot >= count) return SPAN_TILE_FULL_CLOCK;
    static const uint8_t LAYOUTS[5][MULTI_MAX_DEVICES] = {
        { SPAN_TILE_HH_DATE, SPAN_TILE_MM_DATE },
        { SPAN_TILE_HH, SPAN_TILE_MM_COLON, SPAN_TILE_DATE },
        { SPAN_TILE_H1, SPAN_TILE_H2_COLON, SPAN_TILE_M1, SPAN_TILE_M2 },
        { SPAN_TILE_H1, SPAN_TILE_H2, SPAN_TILE_COLON_DATE, SPAN_TILE_M1, SPAN_TILE_M2 },
        { SPAN_TILE_H1, SPAN_TILE_H2_COLON, SPAN_TILE_M1, SPAN_TILE_M2_COLON, SPAN_TILE_S1, SPAN_TILE_S2 },
    };
    return LAYOUTS[count - 2][slot];
}

uint8_t spanBothClockCount(uint8_t count) {
    if (count <= 1) return 0;
    return count <= 3 ? 1 : 2;
}

const char* screenName(int id) {
    return (id >= 0 && id < SCREEN_COUNT) ? SCREEN_NAMES[id] : "";
}

int screenFromName(const char* name) {
    if (!name) return -1;
    for (int i = 0; i < SCREEN_COUNT; i++) {
        if (strcmp(name, SCREEN_NAMES[i]) == 0) return i;
    }
    return -1;
}

bool screenAlwaysAvailable(int id) {
    return id >= 0 && id < SCREEN_COUNT && id != SCREEN_CLOCK && id != SCREEN_COUNTDOWN;
}

bool screenListsValid(const ScreenList& tap, const ScreenList& hold) {
    if (tap.count < 1 || tap.count > MAX_SCREEN_SLOTS || hold.count > MAX_SCREEN_SLOTS) return false;
    if (!screenAlwaysAvailable(tap.ids[0])) return false;
    for (int i = 0; i < tap.count; i++) if (tap.ids[i] >= SCREEN_COUNT) return false;
    for (int i = 0; i < hold.count; i++) if (hold.ids[i] >= SCREEN_COUNT) return false;
    return true;
}

int screenAt(ScreenNav nav, const ScreenList& tap, const ScreenList& hold) {
    const ScreenList& l = nav.list ? hold : tap;
    if (nav.slot < l.count) return l.ids[nav.slot];
    return tap.count ? tap.ids[0] : SCREEN_RIDE;
}

ScreenNav screenNextTap(ScreenNav nav, const ScreenList& tap, uint32_t available) {
    ScreenNav home = { 0, 0 };
    if (nav.list != 0 || tap.count == 0) return home;      // from the hold list a tap goes home
    for (int k = 1; k <= tap.count; k++) {
        int i = (nav.slot + k) % tap.count;
        if (i == 0 || (available & ((uint32_t)1 << tap.ids[i]))) return ScreenNav{ 0, (uint8_t)i };
    }
    return home;
}

ScreenNav screenNextHold(ScreenNav nav, const ScreenList& tap, const ScreenList& hold, uint32_t available) {
    if (hold.count == 0) return screenNextTap(nav, tap, available);   // no hold list: a long press is a tap
    int start = nav.list == 0 ? 0 : nav.slot + 1;
    for (int i = start; i < hold.count; i++) {
        if (available & ((uint32_t)1 << hold.ids[i])) return ScreenNav{ 1, (uint8_t)i };
    }
    return ScreenNav{ 0, 0 };                              // past the last one: home
}

bool isAutumn(int month, bool southern) {
    return southern ? (month >= 3 && month <= 5) : (month >= 9 && month <= 11);
}

bool leavesBlowing(bool autumn, int condition, float windKmh) {
    if (!autumn || isnan(windKmh)) return false;
    if (condition != WEATHER_CLEAR && condition != WEATHER_WIND) return false;
    return windKmh >= LEAF_MIN_WIND_KMH;
}

bool kidsLeavesBlowing(bool autumn, int kidsWeather, float windKmh) {
    if (!autumn || isnan(windKmh)) return false;
    bool dry = kidsWeather == KIDS_WEATHER_CLEAR || kidsWeather == KIDS_WEATHER_PARTLY ||
               kidsWeather == KIDS_WEATHER_CLOUDY || kidsWeather == KIDS_WEATHER_FOG ||
               kidsWeather == KIDS_WEATHER_WIND;
    return dry && windKmh >= LEAF_MIN_WIND_KMH;
}

char kidsInitial(const char* text) {
    if (text == nullptr) return 0;
    char c = text[0];
    if (c >= 'a' && c <= 'z') return (char)(c - 'a' + 'A');
    return (c >= 'A' && c <= 'Z') ? c : 0;
}

long daysFromCivil(int year, int month, int day) {
    // Howard Hinnant's days_from_civil
    year -= month <= 2;
    long era = (year >= 0 ? year : year - 399) / 400;
    long yoe = year - era * 400;
    long doy = (153L * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

static bool isLeapYear(int year) {
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

static int daysInMonth(int year, int month) {
    static const uint8_t DAYS[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return (month == 2 && isLeapYear(year)) ? 29 : DAYS[month - 1];
}

bool parseIsoDate(const char* text, int& year, int& month, int& day) {
    if (text == nullptr) return false;
    for (int i = 0; i < 10; i++) {
        bool dash = (i == 4 || i == 7);
        if (dash ? text[i] != '-' : (text[i] < '0' || text[i] > '9')) return false;
    }
    if (text[10] != '\0') return false;
    int y = (text[0] - '0') * 1000 + (text[1] - '0') * 100 + (text[2] - '0') * 10 + (text[3] - '0');
    int m = (text[5] - '0') * 10 + (text[6] - '0');
    int d = (text[8] - '0') * 10 + (text[9] - '0');
    if (y < 1900 || y > 2100 || m < 1 || m > 12 || d < 1 || d > daysInMonth(y, m)) return false;
    year = y;
    month = m;
    day = d;
    return true;
}

int daysUntilNext(int year, int month, int day, int onMonth, int onDay, int& occurrenceYear) {
    long today = daysFromCivil(year, month, day);
    for (int y = year; ; y++) {
        int d = (onMonth == 2 && onDay == 29 && !isLeapYear(y)) ? 28 : onDay;
        long when = daysFromCivil(y, onMonth, d);
        if (when >= today) {
            occurrenceYear = y;
            return (int)(when - today);
        }
    }
}

int sinterklaasArrivalDay(int year) {
    int dow = (int)((daysFromCivil(year, 11, 12) % 7 + 7 + 4) % 7);   // of 12 November; 1970-01-01 was a Thursday
    return 12 + (6 - dow + 7) % 7;                                    // the Saturday from there
}

KidsCountdown nextKidsCountdown(int year, int month, int day, const KidsBirthday* birthdays, size_t count,
                                unsigned holidays, int withinDays, KidsDate journaal) {
    KidsCountdown best = { false, 0, 0, 0, 0 };
    for (size_t i = 0; i < count; i++) {
        const KidsBirthday& b = birthdays[i];
        if (b.month < 1 || b.month > 12 || b.day < 1) continue;
        if (daysFromCivil(b.year, b.month, b.day) > daysFromCivil(year, month, day)) continue;   // not born yet
        int when = 0;
        int sleeps = daysUntilNext(year, month, day, b.month, b.day, when);
        if (sleeps <= withinDays && (!best.active || sleeps < best.sleeps)) {
            best = { true, KIDS_EVENT_BIRTHDAY, sleeps, when - b.year, b.initial };
        }
    }
    static const int8_t HOLIDAYS[][3] = {   // kind, month, day
        { KIDS_EVENT_HALLOWEEN, 10, 31 }, { KIDS_EVENT_SINTERKLAAS, 12, 5 }, { KIDS_EVENT_CHRISTMAS, 12, 25 },
    };
    for (const auto& h : HOLIDAYS) {
        if (!(holidays & KIDS_HOLIDAY(h[0]))) continue;
        int when = 0;
        int sleeps = daysUntilNext(year, month, day, h[1], h[2], when);
        if (sleeps <= withinDays && (!best.active || sleeps < best.sleeps)) {
            best = { true, h[0], sleeps, 0, 0 };
        }
    }
    if (journaal.month >= 1 && journaal.month <= 12 && journaal.day >= 1) {   // a one-off date
        long sleeps = daysFromCivil(journaal.year, journaal.month, journaal.day) - daysFromCivil(year, month, day);
        if (sleeps >= 0 && sleeps <= withinDays && (!best.active || sleeps < best.sleeps)) {
            best = { true, KIDS_EVENT_JOURNAAL, (int)sleeps, 0, 0 };
        }
    }
    if (holidays & KIDS_HOLIDAY(KIDS_EVENT_INTOCHT)) {                 // a different date every year
        long today = daysFromCivil(year, month, day);
        long arrival = daysFromCivil(year, 11, sinterklaasArrivalDay(year));
        if (arrival < today) arrival = daysFromCivil(year + 1, 11, sinterklaasArrivalDay(year + 1));
        int sleeps = (int)(arrival - today);
        if (sleeps <= withinDays && (!best.active || sleeps < best.sleeps)) {
            best = { true, KIDS_EVENT_INTOCHT, sleeps, 0, 0 };
        }
    }
    return best;
}

bool isNightAt(long now, long sunrise, long sunset) {
    long days = (now >= sunrise) ? (now - sunrise) / 86400 : 0;
    long rise = sunrise + days * 86400;
    long set = sunset + days * 86400;
    return now < rise || now > set;
}

uint8_t dayOfWeek(long localMidnightUtc, long utcOffsetSeconds) {
    // 1970-01-01 was a Thursday (4)
    return (uint8_t)((((localMidnightUtc + utcOffsetSeconds) / 86400) + 4) % 7);
}

bool intervalElapsed(uint32_t now, uint32_t last, uint32_t interval) {
    return (now - last) >= interval;   // unsigned subtraction is correct across the 49 day rollover
}

bool hostnameValid(const char* name) {
    if (!name) return false;
    size_t len = strlen(name);
    if (len == 0 || len > HOSTNAME_MAX_LEN || name[0] == '-' || name[len - 1] == '-') return false;
    for (size_t i = 0; i < len; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

bool parseVersion(const char* text, uint16_t out[3]) {
    if (text == nullptr) return false;
    if (*text == 'v') text++;
    for (int part = 0; part < 3; part++) {
        if (*text < '0' || *text > '9') return false;
        uint32_t value = 0;
        while (*text >= '0' && *text <= '9') {
            value = value * 10 + (uint32_t)(*text - '0');
            if (value > 65535) return false;
            text++;
        }
        out[part] = (uint16_t)value;
        if (part < 2 && *text++ != '.') return false;
    }
    return *text == '\0';
}

bool isNewerVersion(const char* candidate, const char* current) {
    uint16_t a[3], b[3];
    if (!parseVersion(candidate, a) || !parseVersion(current, b)) return false;
    for (int i = 0; i < 3; i++) {
        if (a[i] != b[i]) return a[i] > b[i];
    }
    return false;
}

bool parseDecimal(const char* text, float& out) {
    if (text == nullptr) return false;
    bool negative = *text == '-';
    if (*text == '-' || *text == '+') text++;
    int32_t digits = 0, divisor = 1;
    bool any = false, point = false;
    for (; *text; text++) {
        if (*text == '.' && !point) {
            point = true;
            continue;
        }
        if (*text < '0' || *text > '9') return false;
        any = true;
        if (digits >= 100000000) {           // nine digits: more than a float holds
            if (!point) return false;
            continue;
        }
        digits = digits * 10 + (*text - '0');
        if (point) divisor *= 10;
    }
    if (!any) return false;
    out = (float)((negative ? -(double)digits : (double)digits) / divisor);
    return true;
}

static int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

bool hexToBytes(const char* hex, uint8_t* out, size_t len) {
    if (hex == nullptr) return false;
    for (size_t i = 0; i < len; i++) {
        int hi = hexDigit(hex[2 * i]);
        if (hi < 0) return false;
        int lo = hexDigit(hex[2 * i + 1]);
        if (lo < 0) return false;
        out[i] = (uint8_t)(hi << 4 | lo);
    }
    return hex[2 * len] == '\0';
}

// ---- The lively scenes ----

static const uint32_t MOON_CYCLE_S = 2551443;        // 29.53 days

float moonPhase(uint32_t unixTime) {
    const uint32_t NEW_MOON = 947168400;              // 6 January 2000, 14:20 UTC: where the average cycle starts
    if (unixTime < NEW_MOON) return 0;
    return (float)((unixTime - NEW_MOON) % MOON_CYCLE_S) / MOON_CYCLE_S;
}

int nightsUntilPhase(float phase, float target) {
    float part = target - phase;
    if (part < 0) part += 1;
    float nights = part * 29.53f;
    return nights > 29.03f ? 0 : (int)lroundf(nights);   // less than half a night ago: still tonight
}

int villageWindows(bool night, int minutesSinceSunset, int localMinute) {
    if (!night) return 0;
    int lit = VILLAGE_WINDOWS;
    if (localMinute >= 6 * 60 && localMinute < 12 * 60) {
        lit = 1 + (localMinute - 6 * 60) / 8;
    } else {
        if (minutesSinceSunset >= 0) lit = 1 + minutesSinceSunset / 5;
        if (lit > VILLAGE_WINDOWS) lit = VILLAGE_WINDOWS;
        int late = localMinute >= 22 * 60 ? localMinute - 22 * 60 : localMinute < 6 * 60 ? localMinute + 120 : 0;
        int left = VILLAGE_WINDOWS - late / 12;
        if (left < lit) lit = left;
    }
    return lit < 1 ? 1 : lit > VILLAGE_WINDOWS ? VILLAGE_WINDOWS : lit;
}

SunPath sunPath(long now, long sunrise, long sunset, long utcOffsetSeconds) {
    SunPath p = { false, false, 0, 0, 0, 0 };
    if (sunrise <= 0 || sunset <= sunrise || now <= 0) return p;
    long days = now >= sunrise ? (now - sunrise) / 86400 : -1 - (sunrise - 1 - now) / 86400;
    long from = sunrise + days * 86400, to = sunset + days * 86400;
    if (now > to) {                                   // after sunset: to the next sunrise
        p.night = true;
        from = to;
        to = sunrise + (days + 1) * 86400;
    }
    if (to <= from) return p;                         // the sun does not set
    p.valid = true;
    p.progress = (float)(now - from) / (float)(to - from);
    p.minutesLeft = (int)((to - now + 59) / 60);
    p.fromMinute = (int)((from + utcOffsetSeconds) % 86400 / 60);
    p.toMinute = (int)((to + utcOffsetSeconds) % 86400 / 60);
    return p;
}

RainOutlook rainOutlook(const uint8_t quarters[RAIN_QUARTERS], int minutesIntoFirst) {
    RainOutlook o = { quarters[0] >= RAIN_WET, -1 };
    for (int i = 1; i < RAIN_QUARTERS; i++) {
        if ((quarters[i] >= RAIN_WET) == o.wetNow) continue;
        int minutes = (i * 15 - minutesIntoFirst + 2) / 5 * 5;
        o.changeInMin = minutes < 5 ? 5 : minutes;
        break;
    }
    return o;
}

void solarRecordUpdate(SolarRecord& r, int32_t day, int32_t wh) {
    if (day != r.day) {
        if (r.today > r.best) r.best = r.today;
        r.today = 0;
        r.day = day;
    }
    if (wh > r.today) r.today = wh;
}

float solarGrowth(const SolarRecord& r, int32_t wh) {
    int32_t full = r.best > 0 ? r.best : 10000;
    float g = wh > 0 ? (float)wh / full : 0;
    return g > 1 ? 1 : g;
}

bool solarIsRecord(const SolarRecord& r, int32_t wh) { return r.best > 0 && wh > r.best; }

int trainFront(unsigned long elapsedMs, uint8_t count) {
    if (count < 1) count = 1;
    // From just out of sight on the left until its last carriage is gone, at 6 px a frame, and a pause of 4 s
    int way = count * TRAIN_TILE_PX + 170;
    int round = way / 6 + 60;
    int frame = (int)(elapsedMs / 66 % (unsigned long)round);
    return -48 + frame * 6;
}

// ---- Energy monitor ----

void energyClear(EnergyData& e) {
    e.mode = ENERGY_MODE_NONE;
    e.modeText[0] = '\0';
    e.hpPowerW = e.hpCop10 = e.flowC10 = e.returnC10 = e.outsideC10 = e.hotWaterC10 = ENERGY_NONE;
    e.pvPowerW = e.pvTodayWh = e.gridW = e.houseW = ENERGY_NONE;
    e.hasHours = false;
    for (int i = 0; i < 24; i++) e.pvHourWh[i] = 0;
}

static const char* const ENERGY_MODES[] = { "heating", "hotwater", "cooling", "defrost", "standby", "off" };

int energyModeFromName(const char* name) {
    if (!name || !name[0]) return ENERGY_MODE_NONE;
    for (int i = 0; i < 6; i++) {
        if (strcmp(name, ENERGY_MODES[i]) == 0) return ENERGY_MODE_HEATING + i;
    }
    return ENERGY_MODE_OTHER;
}

const char* energyModeLabel(const EnergyData& e, bool nl) {
    static const char* const LABELS[2][6] = {
        { "Heating", "Hot water", "Cooling", "Defrost", "Standby", "Off" },
        { "Verwarmen", "Warm water", "Koelen", "Ontdooien", "Stand-by", "Uit" },
    };
    if (e.mode >= ENERGY_MODE_HEATING && e.mode <= ENERGY_MODE_OFF) return LABELS[nl ? 1 : 0][e.mode - 1];
    return e.mode == ENERGY_MODE_OTHER ? e.modeText : "";
}

bool energyRunning(const EnergyData& e) {
    if (e.mode == ENERGY_MODE_STANDBY || e.mode == ENERGY_MODE_OFF) return false;
    if (e.mode != ENERGY_MODE_NONE) return true;
    return e.hpPowerW != ENERGY_NONE && e.hpPowerW > 0;
}

int32_t energyHouseW(const EnergyData& e) {
    if (e.houseW != ENERGY_NONE) return e.houseW;
    if (e.pvPowerW != ENERGY_NONE && e.gridW != ENERGY_NONE) return e.pvPowerW + e.gridW;
    return ENERGY_NONE;
}

void formatWatts(char* out, size_t size, int32_t w, bool compact) {
    if (w == ENERGY_NONE) {
        snprintf(out, size, "-");
        return;
    }
    long a = w < 0 ? -(long)w : (long)w;
    if (a < 1000) snprintf(out, size, "%ldW", a);
    else if (compact || a >= 100000) {
        long tenths = (a + 50) / 100;                  // 1.6kW, 12.3kW
        snprintf(out, size, "%ld.%ldkW", tenths / 10, tenths % 10);
    } else {
        long hundredths = (a + 5) / 10;                // 1.62kW
        snprintf(out, size, "%ld.%02ldkW", hundredths / 100, hundredths % 100);
    }
}

int32_t energyTenths(float v) {
    if (isnan(v)) return ENERGY_NONE;
    return (int32_t)lroundf(v * 10.0f);
}
