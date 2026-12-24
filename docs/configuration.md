---
description: "Reference of config.json, the settings file of the Dayspeck ESP8266 weather display."
---

# Configuration reference (`config.json`)

The web UI edits this file; you can also edit it before `uploadfs`. Unknown keys are kept.

| Key | Meaning |
|-----|---------|
| `version` | config layout version (written automatically) |
| `lat`, `lon` | location used for the forecast |
| `locationName` | name of the place chosen in the web UI (display only) |
| `manualLocation` | `true` once a location was set in the web UI (then network locations are ignored) |
| `wifi.ssid`, `wifi.password` | WiFi credentials (the password is never sent back to the browser) |
| `hostname` | the device's network name, `http://<hostname>.local` (1-24 lower-case letters, digits, hyphens); missing: a new `dayspeck-xxxx` |
| `auth.password` | admin and setup-network password, 8–63 characters (set it in the web UI) |
| `auth.defaultPassword` | the random password in force while `auth.password` is not set; made by the device on its first boot |
| `thresholds.maxRainMm` | rain over a ride window above which you should not ride |
| `thresholds.maxWindKmh` | gust speed above which you should not ride |
| `thresholds.minTempC` | below this the rating is "caution" |
| `thresholds.warnWindKmh` | gusts above this give "caution" |
| `thresholds.rainProbPct` | a chance of rain from this percentage on gives "caution"; 101 switches it off |
| `kids.hotFromC`, `kids.shortsFromC`, `kids.sweaterBelowC`, `kids.coatBelowC`, `kids.freezeBelowC` | picture screens: the outfit limits in °C, from warm to cold (defaults 25, 20, 15, 5, 0); each must be equal to or below the one before it, otherwise all of them fall back to the defaults |
| `kids.windyGustKmh` | gusts above this show the wind picture and blow the weather report away (default 50) |
| `kids.evening` | the evening column of the picture screens: `"dinner"` (default) or `"sunset"` (18-22 with a setting sun) |
| `kids.dinnerHour` | dinner time, the start of the dinner column on the picture screens, 15-21 (default 18) |
| `kids.umbrella` | an umbrella with the outfit on the picture screens for a shower, less than 70% of the hours wet (default false) |
| `kids.nightColumn` | after dinner the picture screens show dinner, the night and tomorrow morning (default false) |
| `kids.birthdays` | countdown: up to two `[{"date": "YYYY-MM-DD", "initial": "E"}]`, the date of birth and the letter on the cake (A-Z, may be empty) |
| `kids.journaal` | countdown: the date of the first Sinterklaasjournaal, `YYYY-MM-DD` (counts down once; `""` = none) |
| `kids.halloween`, `kids.intocht`, `kids.sinterklaas`, `kids.christmas` | countdown: count down to 31 October, Sinterklaas' arrival (the Saturday of 12-18 November), 5 December and 25 December (default `true`) |
| `kids.countdownDays` | countdown: shows from this many sleeps before the day, 1-60 (default 14) |
| `wd_am`, `wd_pm` | weekday morning / evening ride window: `[start hour, hours]` |
| `we_am`, `we_pm` | the same for Saturday and Sunday |
| `ssidLocations` | `[{"ssid", "lat", "lon"}]` — use this location when connected to that network |
| `weatherApiUrl` | forecast endpoint, `http://` only (default Open-Meteo) |
| `weatherUnits` | `metric` or `imperial`; imperial only changes the temperature shown on the display |
| `weatherModel` | Advanced weather settings dropdown: `best_match` (default, automatic) or `knmi_seamless` (KNMI for the first 2.5 days, then ECMWF for the rest of the week); use automatic outside the Netherlands and surrounding region; sent as `models=` to whatever `weatherApiUrl` points at |
| `weatherDebug` | log extra detail to the web UI log |
| `energyUrl` | the [energy monitor](energy.md)'s JSON document, `http://` only; empty = not set up |
| `previewHr` | from this local hour on, the `ride` screen shows tomorrow (and `rideOther` today); 24 = never |
| `display.dimAtNight` | dim the panel at night |
| `display.nightBrightness` | brightness at night in percent, 1-100 (default 10); raise it if the screen looks blank at night |
| `display.alwaysSleep` | the panel stays off; a touch wakes it for 30 s (ignored when the touch sensor is off) |
| `display.touchEnabled` | the touch sensor on GPIO3 is read (default `true`); set `false` when none is connected |
| `display.screens.tap` | the screens a tap steps through, by [name](screens.md#the-screens); the first is the home screen (not `clock` or `countdown`); 1-6 |
| `display.screens.hold` | the screens a long press steps through, 0-6 (empty: a long press is a tap) |
| `display.screens.returnSeconds` | back to the home screen after this many seconds, 0-3600; 0 = never (default 30) |
| `display.cycleSeconds` | step through the tap list by itself every this many seconds, 2-3600; 0 = off (default) |
| `display.language` | `en` (default) or `nl`: the language of the weather report, and the day and month names of the clock and the week grid |
| `display.sleepMinutes` | switch the panel off after this many idle minutes at night; 0 = never |
| `display.quietStart`, `display.quietEnd` | quiet hours: panel off from start (inclusive) to end (exclusive), local hours 0-23; -1 = off |
| `ota.url` | update server (the relay), `http://` only; default `OTA_DEFAULT_URL` in `config.h` |
| `ota.autoCheck` | check for a new release once a day (default `true`) |
| `multi.role` | [multi-device row](multi-device.md) role: `"off"` (default), `"leader"` or `"follower"` |
| `multi.key` | shared 4–32 printable ASCII group key authenticating local UDP control packets (never sent back by `/api/status`) |
| `multi.members` | leader's ordered left-to-right array of `[{"id": "hex", "name": "..."}]` (up to 6 devices including self) |

Thresholds are always metric (mm, km/h, °C).

## Screens

```json
"display": {
  "screens": {
    "tap": ["village", "weather", "clothes", "countdown"],
    "hold": ["report"],
    "returnSeconds": 30
  },
  "cycleSeconds": 0
}
```

Valid screen names include `spanClock`, `spanWeather` and `spanBoth` in addition to the single-device
screens (see [Your own display](screens.md#the-screens)). Without a `display.screens` block (or with an
invalid one) the device uses the Rider preset. A device that ran the earlier separate kids firmware (its
`config.json` has a `kids` block but no screens) starts with the weather, clothes and countdown screens on
a tap, as before, and the weather report on a long press.
