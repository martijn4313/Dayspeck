---
description: "The Dayspeck web UI: location, WiFi, screens, display, ride limits, clothing, countdowns and firmware updates of the ESP8266 weather display."
---

# Web UI

Everything about the device is set in its web page: location, WiFi, which screens it shows, the display
options, the limits behind the ride rating and the outfits, and firmware updates. Open
`http://dayspeck-xxxx.local` (the device's own name, see *WiFi connection* below) or its IP address in a browser
on the same network.

The page asks for a login: user **`admin`** and your admin password. Until you set your own, the
password is the default one shown on the display during WiFi setup (see [first boot](first-boot.md)).
After 10 failed attempts the page locks for a minute.

Use the sticky links to jump to **Overview**, **Display**, **Location & WiFi** or **Device**.
The overview shows the device address, connected network, location, weather freshness and firmware.
Display starts with the screen editor; location search and WiFi setup each share a card with their status.

Each form has its own named **Save** button and feedback beside it: *Unsaved changes*, *Saving...*, then
success or an error. Saving one form preserves edits in other forms. The settings are stored in
[`config.json`](configuration.md) on the device. An error keeps your edits so you can try again.

!!! note
    The screenshots below are renders of the real page with demo data, made with
    `tools/webui_screenshots.py`, not photos of a device.

![Overview with section navigation and device status](images/webui-overview.png){ .center }

## Location and the default-password banner

![Location status and place search with three results for Amsterdam](images/webui-location.png){ .center }

- **Location** shows the place, the coordinates the forecast uses and where they came from: *Manual
  Selection*, *SSID-based*, *Configuration file* or *Default Fallback*. *Show on the map* opens the
  spot on OpenStreetMap, so you can check it.
- **Change location**, in the *Location* card: type a town or village and press *Search*. Pick the right one from the list (it shows
  the municipality, province and country, to tell places with the same name apart); that fills in the
  name and coordinates and opens *Selected place / manual coordinates*. Press *Set Location* to use it. The device then ignores any
  [per-network location](#per-network-locations).
    - The search runs in your browser, against [Open-Meteo's geocoding](https://open-meteo.com/en/docs/geocoding-api)
      service (free, no account), and covers places worldwide down to villages. Only the place you pick
      is sent to the device.
    - Without internet, for example in the setup network, the search cannot work: type the latitude and
      longitude yourself, e.g. copied from a map app.
    - Coordinates are rounded to 2 decimals, about 1 km. That is finer than the forecast grid (a few km)
      and does not pinpoint your house.
- The yellow banner only shows while the device still has its default password. Set your own in the
  [Admin Password](#admin-password) card under *Device*. The banner links straight to it.

## WiFi

![WiFi status with a scanned network list, the WiFi configuration form and the SSID location settings](images/webui-wifi.png){ .center }

- **WiFi connection**, under *Location & WiFi*, shows whether the device is connected and the signal strength in dBm (closer to 0 is
  better; around -70 or lower is weak), and its address on your network, `http://<device name>.local`.
  Every device has its own name, so several can share one network: `dayspeck-` and four random characters
  (made once and kept), or a name of your own (*Rename*: 1-24 lower-case letters, digits or hyphens, such
  as `kitchen`; expand *Rename this device*, and the device restarts to announce it). The router's device list shows the same name.
  *Scan Networks* lists the networks in range. Pressing one fills in the network name below.
- The **WiFi connection** form: the network name (1-32 characters) and its password (8-63 characters, or empty
  for an open network). The saved password is never sent back to the browser, so the field shows
  `(unchanged)`; leave it empty to keep the current one. *Save WiFi Settings* makes the device connect
  to the network right away.

If the connection is lost the device keeps retrying, and opens its own setup network again after 5
minutes without a connection (see [first boot](first-boot.md)).

### Per-network locations

Expand *Per-network locations* under *Location & WiFi*. This ties a location to a WiFi network, so a device that moves between home and the
office shows the local forecast at each. Pick a scanned network (press *Scan Networks* first), enter its
latitude and longitude and press *Add Location*. Up to 10 can be stored; *Delete* removes one. A location
set with *Set Location* takes precedence.

## Ride thresholds, screens, display, clothing and countdowns

Every setting here is stored in `config.json`; the [configuration reference](configuration.md) lists the exact keys.

![The ride thresholds, screens, display, clothing and countdown cards](images/webui-settings.png){ .center }

**Ride Thresholds** are the limits behind the [ride rating](ride-rating.md). All values are metric. They
only matter when a ride screen is in use.

| Field | Meaning |
|-------|---------|
| Max Rain (mm) | more rain than this over a ride window gives *don't ride* (0-100) |
| Max Wind (km/h) | gusts above this give *don't ride* (0-200) |
| Min Temp (°C) | below this the rating is *caution* (-50 to 50) |
| Warn Wind (km/h) | gusts above this give *caution*; it cannot exceed the maximum wind |
| Caution rain chance (%) | a chance of rain from this value on gives *caution*; 101 switches it off |

**Screens**: which screens the device shows and in which order, see [Your own display](screens.md).

| Field | Meaning |
|-------|---------|
| Preset | fills in both lists below with a [ready-made combination](screens.md#ready-made-combinations), *Rider*, *Kids* or *Multi-device* (save afterwards) |
| Tap | the screens a tap steps through; the first is the home screen. *Add screen*, move with the arrows, remove with the cross; up to 6 |
| Long press | the screens a long press steps through, then home; empty = a long press works like a tap |
| Back to home after (s) | other screens go back to the home screen after this many seconds; 0 = never |
| Cycle screens every (s) | the device steps through the tap list by itself, this many seconds each; 0 = off (see [without a touch sensor](screens.md#without-a-touch-sensor)) |

**Display** (see also [screen power](#screen-power)):

| Field | Meaning |
|-------|---------|
| Tomorrow from (hour) | from this local hour the `ride` screen shows tomorrow; 24 = never |
| Dim at night | lower the brightness at night; a touch gives full brightness for 30 s |
| Night brightness (%) | the brightness when dimmed (1-100). Raise it if the screen looks blank at night |
| Sleep at night after (min) | switch the panel off after this many idle minutes at night; 0 = never |
| Always sleep | the screen stays off; a touch wakes it for 30 s (needs the touch sensor) |
| Touch sensor | the sensor on GPIO3 is read. Switch it off when none is connected; switching it on takes effect at once |
| Language | `en` or `nl`: the language of the [weather report](report.md), and the day and month names of the clock and the week grid |
| Screen off from / until (hour) | quiet hours, for example 23 and 6. Set both, or both to -1 for none |

Dimming and sleeping need the clock to be synced, which happens after the first weather update.

**Demo**: see [Demo](#demo) below.

**Clothing**: the limits of the outfits on the [picture screens](kids.md), in °C, and the wind limit
for the wind picture and the [weather report](report.md#blown-away). The card shows while the village,
weather, clothes, report, `spanWeather` or `spanBoth` screen is in one of the screen lists.

| Field | Meaning |
|-------|---------|
| Sun cap, t-shirt and shorts from | the sun cap on sunny days from this temperature on (default 25) |
| T-shirt and shorts from | shorts from here on (default 20) |
| Sweater below | a sweater below this, a t-shirt above (default 15) |
| Winter coat and scarf below | default 5 |
| Hat and mittens below | default 0 |
| Wind picture above (km/h) | gusts above this show the wind picture in dry weather, and blow the weather report away (default 50) |
| Evening column | *Dinner*: a plate, from dinner time, with the sun, setting sun or moon at dinner time (default). *Sunset*: the setting sun of earlier versions, 18-22, with the moon when most of it is dark |
| Dinner time (hour) | the start of the dinner column, 15-21: its temperature and its sun, setting sun or moon (default 18) |
| Night column | once dinner has started, show dinner, the night and tomorrow morning (default off) |
| Umbrella for showers | a small umbrella with the outfit when it rains in less than 70% of a part's hours (default off) |

**Countdowns**: the [countdown screen](kids.md) to birthdays and holidays. The card shows while the
countdown screen is in one of the screen lists.

| Field | Meaning |
|-------|---------|
| Birthday 1, Birthday 2 | the date of birth (the cake gets a candle for every year) and one letter for the cake; leave the date empty for none |
| Sinterklaasjournaal | the date of its first broadcast this year (announced every year); counts down once, empty = none |
| Halloween, Sinterklaas arrives, Sinterklaas, Christmas | count down to 31 October, Sinterklaas' arrival (the intocht, the Saturday of 12-18 November), 5 December (pakjesavond) and 25 December |
| Show from (sleeps before) | how many sleeps before the day the countdown starts, 1-60 (default 14) |

Each limit must be equal to or below the one above it; the page refuses an order that does not go from warm
to cold. A child who feels the cold sooner can get the winter coat from 8 °C instead of 5 °C, for example.

**Energy monitor**: the address of the JSON document that the [heat pump, solar and energy
screens](energy.md) read, for example `http://192.168.1.20/energy.json` on a Raspberry Pi. It must start with
`http://`; the IP address is the most reliable, a `.local` name should work too. Empty switches it off. *Last read* says how long ago the display read it, or what went wrong. The card
shows while one of those screens is in a screen list.

**Multi-device row**: pair 2 to 6 Dayspeck displays on the same WiFi network so the clock or parts-of-day
weather spans across all of them (see [Multi-device row](multi-device.md)). Choose the role (*Off*,
*Leader* or *Follower*) and a shared *Group key* (4–32 characters; never sent back by the device). On the
Leader, *Refresh devices* lists discovered displays on the LAN; use **Flash** to show `#1`–`#6` on a screen,
**+** to add a follower and **↑** / **↓** / **✕** to arrange devices from left to right.

**Advanced weather settings** (expand under *Device*): the forecast address (default Open-Meteo), the units (*Metric* or *Imperial*;
imperial only changes the temperature on the display), the forecast model (*Automatic*, or *Netherlands*: KNMI for the first 2.5 days, then ECMWF; use Automatic outside the Netherlands and surrounding region) and *Verbose Debug*, which logs extra detail.
The address must start with `http://`, as the device cannot do TLS.

## Screen power

The panel can be dimmed at night (to *Night brightness*, 10 % by default; a touch gives full brightness for
30 s), switched off after some idle minutes at night, and switched off during fixed quiet hours (for example
23 to 6). A touch wakes it: the first touch only wakes it, and it then stays on for 30 s, even in quiet
hours. *Always sleep* keeps it off until a touch. All of this is under *Display* in the web UI and needs the
clock to be synced, which happens after the first weather update.

## Demo

*Play demo* in the web UI (under *Display*) shows about a minute and a half of every screen and animation with
made-up weather: the ride screen in sun, rain, a windless downpour, driving rain in a gale, snow and a stormy
autumn night; the village in drizzle, in slanting rain and with leaves; the weather and clothes screens; a birthday countdown and Christmas day with confetti; the weather report blowing away;
then the next hours, the ride hours, the lucky cat, the week grid and the clock. With *Repeat* it starts over until you press *Stop demo*
or touch the sensor (any touch stops it).

The demo does not change your settings or the real forecast, and afterwards the device goes back to its home
screen. While it plays the screen stays on at full brightness, even during quiet hours. The week grid and the
clock show the real data.

## Admin password

The *Admin Password* card protects the page, firmware updates and the WiFi setup network. Enter the
current password and the new one twice (8-63 characters). **The device restarts** after a change, and
you sign in again with the new password.

## Debug info and firmware updates

![Firmware update settings and diagnostics with the verbose log open](images/webui-update.png){ .center }

- **Diagnostics and logs** (expand under *Device*) shows the firmware version, whether the weather data is valid, how old it is and
  whether mDNS (the `.local` name) started. *Show Verbose Logs* prints the device log in
  the page. The device has no serial output because the touch sensor uses the RX pin, so this is
  where to look when something does not work.
- **Firmware Update**: *Check now* asks the update server for the latest release. When a newer one is
  out, *Install X.Y.Z* appears; nothing installs by itself. The install takes about a minute and
  settings are kept. Expand *Update server settings* to change the server or daily checks, or
  *Manual firmware upload* to upload a signed image. The *Update server* address and *Check daily* are described under
  [over-the-air updates](ota.md), which also covers the *Manual upload* form.
