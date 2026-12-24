// Dayspeck Bedside Display — Weather Data Implementation
// Open-Meteo API fetch (single request, filtered stream parse), ride decision logic

#include "weather.h"
#include "config.h"
#include <math.h>
#include <ESP8266WiFi.h>
#include <WiFiClient.h>
#include <ESP8266HTTPClient.h>
#include <ArduinoJson.h>
#include "json_io.h"
#include "log_ring.h"

#define FORECAST_DAYS        7
#define FORECAST_HOURS       (FORECAST_DAYS * 24)
#define MAX_WINDOW_HOURS     24
#define MIN_FREE_HEAP_BYTES  20000
#define DEFAULT_FETCH_MS     900000UL
#define WIND_SYMBOL_KMH      25     // sustained wind from which the wind symbol replaces clear weather (matches the display effect)

// Weekly state arrays
char weekAM[7] = { RIDE_UNKNOWN, RIDE_UNKNOWN, RIDE_UNKNOWN, RIDE_UNKNOWN, RIDE_UNKNOWN, RIDE_UNKNOWN, RIDE_UNKNOWN };
char weekPM[7] = { RIDE_UNKNOWN, RIDE_UNKNOWN, RIDE_UNKNOWN, RIDE_UNKNOWN, RIDE_UNKNOWN, RIDE_UNKNOWN, RIDE_UNKNOWN };
uint8_t weekStartDow = 0;
int16_t weekScore[7] = { -1, -1, -1, -1, -1, -1, -1 };
int8_t  weekBestDay = -1;

// Compact copy of the next hours (from the hour of the last fetch), for the hourly view, the leave advice, the
// kids screens, the multi-device weather row (up to 6 parts) and the weather report
#define HOURLY_KEEP 56
static HourSlice hourSlices[HOURLY_KEEP];
static size_t hourlyCount = 0;
static time_t hourlyStartEpoch = 0;     // start of hourly[0]

time_t lastUpdateEpoch = 0;
static time_t apiEpochAtFetch = 0;      // the API's clock at the last fetch (valid without NTP)
static unsigned long fetchMillis = 0;

// Rain by the quarter of an hour (hundredths of a mm), from the quarter of the last fetch, for the rain screen
#define RAIN_KEEP 24
static uint8_t rainSlices[RAIN_KEEP];
static size_t rainCount = 0;
static time_t rainStartEpoch = 0;

// Current weather data
static WeatherData currentWeather = { 0, 0, 0, 0, WEATHER_CLEAR, 'f', 0 };

// Unix time (UTC) of local midnight of the first forecast day; 0 = no forecast yet
static time_t forecastDay0 = 0;

// Logging system - circular buffer of 16 entries
static char logBuffer[MAX_LOG_ENTRIES][128];
static uint8_t logHead = 0;
static uint8_t logCount = 0;

// Ride decision thresholds (overridden by config.json)
float maxRainMm = DEFAULT_MAX_RAIN_MM;
float maxWindKmh = DEFAULT_MAX_WIND_KMH;
float minTempC = DEFAULT_MIN_TEMP_C;
float warnWindKmh = DEFAULT_WARN_WIND_KMH;
float rainProbPct = DEFAULT_RAIN_PROB_PCT;
KidsLimits kidsLimits = { KIDS_HOT_FROM_C, KIDS_SHORTS_FROM_C, KIDS_SWEATER_BELOW_C,
                          KIDS_COAT_BELOW_C, KIDS_FREEZE_BELOW_C, KIDS_WINDY_GUST_KMH };
int kidsDinnerHour = KIDS_DINNER_HOUR;
bool kidsSunsetColumn = KIDS_SUNSET_COLUMN;
bool kidsNightColumn = KIDS_NIGHT_COLUMN;
bool kidsUmbrella = KIDS_UMBRELLA;
KidsBirthday kidsBirthdays[KIDS_MAX_BIRTHDAYS] = {};
unsigned kidsHolidays = KIDS_ALL_HOLIDAYS;
int kidsCountdownDays = KIDS_COUNTDOWN_DAYS;
KidsDate kidsJournaal = {};   // the first Sinterklaasjournaal; month 0 = not set

// Ride windows (start hour, length in hours); overridden by config.json
RideWindow weekdayAM = { 7, 2 };
RideWindow weekdayPM = { 17, 2 };
RideWindow weekendAM = { 10, 3 };
RideWindow weekendPM = { 13, 4 };

// Sunrise/sunset (unix time, UTC) for day/night detection, and the location's UTC offset
time_t sunriseTime = 0;
time_t sunsetTime = 0;
long   utcOffsetSeconds = 0;

// Thresholds as the pure logic wants them
static RideThresholds thresholds() {
    return RideThresholds{ maxRainMm, maxWindKmh, minTempC, warnWindKmh, rainProbPct };
}

// Read element i of a numeric JSON array, NAN when missing or null
static float valueAt(JsonArray arr, size_t i) {
    JsonVariant v = arr[i];
    return v.is<float>() ? v.as<float>() : NAN;
}

static bool isWeekend(uint8_t dow) {
    return dow == 0 || dow == 6;
}

struct WindowResult {
    char rating;
    int  score;     // -1 when the window cannot be ridden or has no data
};

// Open-Meteo gives the temperature at an hour, but the rain (sum), the rain chance and the gusts (maximum) of the
// hour before it: what falls between 14:00 and 15:00 is in the element of 15:00. This is element `hour` of such an
// array, for the hour that starts there.
static float hourAhead(JsonArray arr, size_t hour) {
    return valueAt(arr, hour + 1);
}

// Rate one ride window: [startHour, startHour + hours) of forecast day `day`
static WindowResult rateJsonWindow(JsonArray temps, JsonArray precips, JsonArray gusts, JsonArray probs,
                                   int day, RideWindow w) {
    float t[MAX_WINDOW_HOURS], p[MAX_WINDOW_HOURS], g[MAX_WINDOW_HOURS], pr[MAX_WINDOW_HOURS];
    size_t n = w.hours > MAX_WINDOW_HOURS ? MAX_WINDOW_HOURS : w.hours;
    size_t first = (size_t)day * 24 + w.startHour;
    for (size_t i = 0; i < n; i++) {
        t[i] = valueAt(temps, first + i);
        p[i] = hourAhead(precips, first + i);
        g[i] = hourAhead(gusts, first + i);
        pr[i] = hourAhead(probs, first + i);
    }
    WindowResult r;
    r.rating = rateWindow(thresholds(), t, p, g, pr, n);
    r.score = (r.rating == RIDE_DONT || r.rating == RIDE_UNKNOWN) ? -1 : scoreWindowHours(t, p, g, n);
    return r;
}

// Parse the combined response. Commits to the globals only when the data is usable.
static bool parseForecast(JsonDocument& doc) {
    JsonObject current = doc["current"];
    JsonObject daily = doc["daily"];
    JsonObject hourlyJson = doc["hourly"];
    if (current.isNull() || !daily["time"][0].is<long>()) {
        return false;
    }

    // --- Current conditions ---
    WeatherData w = currentWeather;
    if (current["temperature_2m"].is<float>())   w.tempC = current["temperature_2m"].as<float>();
    if (current["precipitation"].is<float>()) {
        w.precipMm = rainPerHour(current["precipitation"].as<float>(), current["interval"] | 900);
    }
    if (current["wind_speed_10m"].is<float>())   w.windKmh = current["wind_speed_10m"].as<float>();
    if (current["wind_gusts_10m"].is<float>())   w.gustKmh = current["wind_gusts_10m"].as<float>();
    if (current["weather_code"].is<int>()) {
        w.code = current["weather_code"].as<int>();
        w.condition = mapWeatherCode(w.code, w.windKmh, WIND_SYMBOL_KMH);
    } else {
        logMessage("Weather API: weather_code missing, keeping previous condition");
    }

    // --- Time base ---
    long offset = doc["utc_offset_seconds"] | utcOffsetSeconds;
    time_t day0 = daily["time"][0].as<long>();     // local midnight of day 0 (unix time)

    if (daily["sunrise"][0].is<long>() && daily["sunset"][0].is<long>()) {
        sunriseTime = daily["sunrise"][0].as<long>();
        sunsetTime = daily["sunset"][0].as<long>();
    }

    // --- Hourly forecast: trend and ride windows ---
    JsonArray temps = hourlyJson["temperature_2m"];
    JsonArray precips = hourlyJson["precipitation"];
    JsonArray gusts = hourlyJson["wind_gusts_10m"];
    JsonArray probs = hourlyJson["precipitation_probability"];
    JsonArray codes = hourlyJson["weather_code"];
    w.trend = 'f';

    if (temps.size() >= FORECAST_HOURS && precips.size() >= FORECAST_HOURS && gusts.size() >= FORECAST_HOURS) {
        // Hourly index 0 is local midnight of day 0
        time_t nowEpoch = state.timeSynced ? time(nullptr) : (time_t)(current["time"] | 0L);
        long nowIdx = nowEpoch > day0 ? (long)((nowEpoch - day0) / 3600) : 0;
        if (nowIdx + 3 < (long)temps.size()) {
            w.trend = temperatureTrend(valueAt(temps, nowIdx), valueAt(temps, nowIdx + 3));
        }

        uint8_t dow0 = dayOfWeek((long)day0, offset);
        int scores[FORECAST_DAYS];
        for (int d = 0; d < FORECAST_DAYS; d++) {
            bool weekend = isWeekend((dow0 + d) % 7);
            WindowResult am = rateJsonWindow(temps, precips, gusts, probs, d, weekend ? weekendAM : weekdayAM);
            WindowResult pm = rateJsonWindow(temps, precips, gusts, probs, d, weekend ? weekendPM : weekdayPM);
            weekAM[d] = am.rating;
            weekPM[d] = pm.rating;
            scores[d] = scoreDay(am.score, pm.score, weekend);
            weekScore[d] = scores[d];
        }
        weekBestDay = bestDay(scores, FORECAST_DAYS);
        weekStartDow = dow0;

        // Keep the next hours in compact form (HOURLY_KEEP)
        long startIdx = nowIdx < 0 ? 0 : nowIdx;
        size_t keep = 0;
        for (; keep < HOURLY_KEEP && (size_t)(startIdx + keep) < temps.size(); keep++) {
            float t = valueAt(temps, startIdx + keep);
            float p = hourAhead(precips, startIdx + keep);
            float g = hourAhead(gusts, startIdx + keep);
            float pr = hourAhead(probs, startIdx + keep);
            int code = hourWeatherCode(codes[startIdx + keep] | -1, codes[startIdx + keep + 1] | -1);
            HourSlice& h = hourSlices[keep];
            h.valid = !isnan(t) || !isnan(g);
            h.tempC = isnan(t) ? 0 : (int8_t)constrain((int)lroundf(t), -127, 127);
            h.rainTenthMm = isnan(p) ? 0 : (uint8_t)constrain((int)lroundf(p * 10.0f), 0, 255);
            h.gustKmh = isnan(g) ? 0 : (uint8_t)constrain((int)lroundf(g), 0, 254);
            h.rainProb = isnan(pr) ? 255 : (uint8_t)constrain((int)lroundf(pr), 0, 100);
            h.code = code >= 0 ? (uint8_t)constrain(code, 0, 254) : 255;
        }
        hourlyCount = keep;
        hourlyStartEpoch = day0 + (time_t)startIdx * 3600;
        apiEpochAtFetch = nowEpoch;
        fetchMillis = millis();
        lastUpdateEpoch = nowEpoch;
    } else {
        logMessage("Weather API: hourly forecast incomplete, weekly ratings not updated");
    }

    // --- Rain by the quarter (optional: another forecast server may not have it) ---
    JsonArray rain = doc["minutely_15"]["precipitation"];
    rainStartEpoch = doc["minutely_15"]["time"][0] | 0L;
    rainCount = 0;
    if (rainStartEpoch > 0) {
        for (JsonVariant v : rain) {
            if (rainCount >= RAIN_KEEP) break;
            float mm = v.is<float>() ? v.as<float>() : 0;
            rainSlices[rainCount++] = (uint8_t)constrain((int)lroundf(mm * 100.0f), 0, 255);
        }
    }

    currentWeather = w;
    utcOffsetSeconds = offset;
    forecastDay0 = day0;
    return true;
}

// One request for everything: current conditions, 7 days of hourly data, sunrise/sunset.
// The response is stream-parsed through an ArduinoJson filter (no String payload).
unsigned long fetchWeather(float lat, float lon) {
    // Plain HTTP only: the ESP8266 is too slow and too short on RAM for TLS, and the public
    // Open-Meteo data is not secret. An https:// URL from the config is downgraded.
    String url = weatherApiUrl;
    if (url.startsWith("https://")) {
        url = "http://" + url.substring(8);
    }

    if (ESP.getFreeHeap() < MIN_FREE_HEAP_BYTES) {
        char buf[64];
        snprintf(buf, sizeof(buf), "Weather fetch skipped, low heap: %u (max block %u)", ESP.getFreeHeap(), ESP.getMaxFreeBlockSize());
        logMessage(buf);
        return 0;
    }

    WiFiClient client;
    HTTPClient http;

    url += "?latitude=";
    url += String(lat, 6);
    url += "&longitude=";
    url += String(lon, 6);
    url += "&current=temperature_2m,precipitation,wind_speed_10m,wind_gusts_10m,weather_code";
    url += "&hourly=temperature_2m,precipitation,precipitation_probability,wind_gusts_10m,weather_code";
    url += "&daily=sunrise,sunset";
    url += "&minutely_15=precipitation&forecast_minutely_15=";
    url += String(RAIN_KEEP);
    url += "&forecast_days=7&timezone=auto&timeformat=unixtime";
    if (weatherModel == "knmi_seamless") url += "&models=knmi_seamless";
    // Data is always requested in metric units (thresholds are metric); the display converts

    if (weatherDebug) {
        logMessage("Starting weather fetch...");
    }

    // HTTP/1.0 avoids chunked transfer encoding so the body can be parsed straight off the stream
    http.useHTTP10(true);
    http.setTimeout(8000);
    const char* headerKeys[] = { "Cache-Control" };
    http.collectHeaders(headerKeys, 1);

    if (!http.begin(client, url)) {
        logMessage("Weather API: begin() failed");
        return 0;
    }

    int httpCode = http.GET();
    unsigned long nextFetchMs = DEFAULT_FETCH_MS;
    bool ok = false;

    if (httpCode == HTTP_CODE_OK) {
        // Server-driven refresh interval, e.g. "public, max-age=900"
        String cacheControl = http.header("Cache-Control");
        int pos = cacheControl.indexOf("max-age=");
        if (pos >= 0) {
            long maxAgeSeconds = cacheControl.substring(pos + 8).toInt();
            if (maxAgeSeconds > 60) {
                nextFetchMs = maxAgeSeconds * 1000UL;
            }
        }

        // Keep only the fields we use
        JsonDocument filter;
        filter["utc_offset_seconds"] = true;
        filter["current"] = true;
        filter["daily"]["time"][0] = true;
        filter["daily"]["sunrise"][0] = true;
        filter["daily"]["sunset"][0] = true;
        filter["hourly"]["temperature_2m"][0] = true;
        filter["hourly"]["precipitation"][0] = true;
        filter["hourly"]["wind_gusts_10m"][0] = true;
        filter["hourly"]["precipitation_probability"][0] = true;
        filter["hourly"]["weather_code"][0] = true;   // the kids screens' pictures

        filter["minutely_15"]["time"][0] = true;
        filter["minutely_15"]["precipitation"][0] = true;

        JsonDocument doc;
        DeserializationError error = parseJsonStream(doc, http.getStream(), &filter);
        if (error) {
            char buf[96];
            snprintf(buf, sizeof(buf), "Weather API: JSON error %s", error.c_str());
            logMessage(buf);
        } else if (!parseForecast(doc)) {
            logMessage("Weather API: response missing required fields");
        } else {
            ok = true;
            if (weatherDebug) {
                char buf[64];
                snprintf(buf, sizeof(buf), "Weather OK, free heap %u (max block %u)", ESP.getFreeHeap(), ESP.getMaxFreeBlockSize());
                logMessage(buf);
            }
        }
    } else {
        char buf[128];
        snprintf(buf, sizeof(buf), "Weather API FAILED: HTTP %d - %s", httpCode, http.errorToString(httpCode).c_str());
        logMessage(buf);
    }

    http.end();
    return ok ? nextFetchMs : 0;
}

// Hour of day (0-23) at the configured location; only meaningful when NTP has synced
int localHour() {
    time_t t = time(nullptr) + utcOffsetSeconds;
    return (int)((t / 3600) % 24);
}

bool forecastIsFromPastDay() {
    return state.timeSynced && forecastDay0 > 0 && time(nullptr) >= forecastDay0 + 86400;
}

bool timezoneKnown() {
    return forecastDay0 > 0;
}

int localHourOf(time_t t) {
    return (int)(((t + utcOffsetSeconds) / 3600) % 24);
}

// Best estimate of the current unix time: NTP when synced, else the API's clock plus elapsed time
static time_t nowEstimate() {
    if (state.timeSynced) return time(nullptr);
    return apiEpochAtFetch + (time_t)((millis() - fetchMillis) / 1000UL);
}

static const WeatherDemo* weatherDemo = nullptr;

void setWeatherDemo(const WeatherDemo* demo) {
    weatherDemo = demo;
}

size_t getUpcomingHours(const HourSlice*& first, time_t& firstEpoch) {
    if (weatherDemo) {
        first = weatherDemo->hours;
        firstEpoch = weatherDemo->firstEpoch;
        return weatherDemo->count;
    }
    long offset = 0;
    if (hourlyCount > 0) {
        time_t now = nowEstimate();
        offset = now > hourlyStartEpoch ? (long)((now - hourlyStartEpoch) / 3600) : 0;
        if (offset > (long)hourlyCount) offset = hourlyCount;
    }
    first = hourSlices + offset;
    firstEpoch = hourlyStartEpoch + (time_t)offset * 3600;
    return hourlyCount - offset;
}

bool getRainQuarters(uint8_t out[RAIN_QUARTERS], int& minutesIntoFirst) {
    long since = (long)(nowEstimate() - rainStartEpoch);
    if (rainCount == 0 || since < 0) return false;
    size_t first = (size_t)(since / 900) + 1;   // a value is the sum of the 15 minutes before its time
    if (first + RAIN_QUARTERS > rainCount) return false;   // too old
    memcpy(out, rainSlices + first, RAIN_QUARTERS);
    minutesIntoFirst = (int)(since % 900 / 60);
    return true;
}

int getBestLeave(int& hourLocal) {
    const HourSlice* first;
    time_t firstEpoch;
    size_t n = getUpcomingHours(first, firstEpoch);
    const size_t rideHours = 2;
    if (n < rideHours) return LEAVE_NONE;

    // Only daytime starts (06:00-20:00 local): hide the hours outside by marking them invalid
    HourSlice local[HOURLY_KEEP];
    for (size_t i = 0; i < n; i++) {
        local[i] = first[i];
        int h = localHourOf(firstEpoch + (time_t)i * 3600);
        if (h < 6 || h + (int)rideHours > 22) local[i].valid = false;
    }
    size_t to = n < 12 ? n : 12;
    RideThresholds t = thresholds();
    int best = bestStartHour(local, n, rideHours, 0, to, &t);
    if (best < 0) return bestStartHour(local, n, rideHours, 0, to) >= 0 ? LEAVE_NO_RIDE : LEAVE_NONE;
    hourLocal = localHourOf(firstEpoch + (time_t)best * 3600);
    return best == 0 ? LEAVE_NOW : LEAVE_AT;
}

char getHourRating(const HourSlice& h) {
    if (!h.valid) return RIDE_UNKNOWN;
    return rateRide(thresholds(), h.rainTenthMm / 10.0f, h.gustKmh, h.tempC, h.rainProb == 255 ? NAN : h.rainProb);
}

// Get current weather accessor
WeatherData getCurrentWeather() {
    if (weatherDemo) return weatherDemo->current;
    return currentWeather;
}

// Rating of the next ride window today: morning until it is over, then evening
char getTodayRating() {
    if (weatherDemo) return weatherDemo->rating;
    if (state.timeSynced) {
        RideWindow am = isWeekend(weekStartDow) ? weekendAM : weekdayAM;
        if (localHour() >= am.startHour + am.hours) {
            return weekPM[0];
        }
    }
    return weekAM[0];
}

// Tomorrow's morning ride
char getTomorrowRating() {
    if (weatherDemo) return weatherDemo->rating;
    return weekAM[1];
}

// Logging system implementation
void logMessage(const char* message) {
    size_t idx = logWriteSlot(logHead, logCount, MAX_LOG_ENTRIES);
    snprintf(logBuffer[idx], 128, "[%lu] %s", millis(), message);

    if (logCount < MAX_LOG_ENTRIES) {
        logCount++;
    } else {
        logHead = (logHead + 1) % MAX_LOG_ENTRIES;
    }
}

size_t getLogCount() {
    return logCount;
}

// i = 0 is the oldest entry
const char* getLogEntry(size_t i) {
    return logBuffer[logReadSlot(logHead, i, MAX_LOG_ENTRIES)];
}
