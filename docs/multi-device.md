---
description: "Span the clock and parts-of-day weather across 2 to 6 Dayspeck ESP8266 OLED displays on the same WiFi network."
---

# Multi-device row

Place **2 to 6 Dayspeck displays** side by side on the same WiFi network and let the clock or the
weather in symbols span across all of them. One device acts as the **Leader** (it fetches the forecast
and coordinates the row); the others are **Followers** kept in lockstep over local UDP.

![Four Dayspeck displays showing 08:45 with date on the left two displays and Morning and Afternoon weather on the right two displays](images/multi-both.png){ .center }

## The spanned screens

Four [screens](screens.md) support multi-device rows:

- **`spanBoth` (*Span: Clock + Weather*):** puts the clock on the left (`1` display for 2–3 devices,
  `2` displays for 4–6 devices) and the next parts of the day on the right.
- **`spanClock` (*Span: Clock*):** stretches the time (and date, or seconds on 6 displays) across every
  device in the row.
- **`spanWeather` (*Span: Weather*):** expands the [picture weather strip](kids.md) to one large
  animated symbol, part-of-day icon and temperature per display, including the hourly time-lapse when a
  part is changeable.
- **`spanTrain` (*Span: Train*):** a [steam train](lively-screens.md#the-train-spantrain) crossing the row.

![Four Dayspeck displays showing a spanned 08:45 clock, one digit per display](images/multi-clock.png){ .center }

![Three Dayspeck displays showing Morning, Afternoon and Dinner weather with large symbols and temperatures](images/multi-weather.png){ .center }

Each tile fits cleanly inside a single OLED so digits and icons are never cut across the enclosure
bezels between devices:

| Devices | `spanClock` tiles | `spanBoth` split |
|---------|-------------------|------------------|
| 1 (or ungrouped) | standard clock + date | 64 px clock \| 64 px weather |
| 2 | `HH` + `:` + date \| `MM` + date | 1 clock \| 1 weather (standard split) |
| 3 | `HH` \| `:` + `MM` \| date | 1 clock \| 2 weather |
| 4 | `H1` \| `H2` + `:` \| `M1` \| `M2` | 2 clock \| 2 weather |
| 5 | `H1` \| `H2` \| `:` + date \| `M1` \| `M2` | 2 clock \| 3 weather |
| 6 | `H1` \| `H2` + `:` \| `M1` \| `M2` + `:` \| `S1` \| `S2` | 2 clock \| 4 weather |

The weather tiles follow the evening and night-column choices (*Dinner*, *Sunset evening*, *Night
column*) from the **Clothing** card in the [web UI](web-ui.md) and the global *Metric* / *Imperial* unit
setting.

## Setting it up

All devices must share the same subnet on a WiFi network that allows device-to-device traffic (guest
networks and networks with client isolation block peer UDP).

1. **Name each device** under *Device → Rename this device* (for instance `dayspeck-1`,
   `dayspeck-2`, …) so it is easy to tell them apart.
2. Open **Display → Multi-device row** on each device:
   - Set one device's **Role** to **Leader (fetches weather)**.
   - Set all other devices to **Follower (receives from leader)**.
   - Enter the exact same **Group key** (4–32 printable characters) on every device and click
     **Save multi-device**.
3. On the Leader, press **Refresh devices** to list every Dayspeck discovered on the WiFi.
4. Click **Flash** next to a device to light up its OLED with its `#1`–`#6` slot overlay and hostname,
   then use **+**, **↑**, **↓** and **✕** to arrange the row in physical left-to-right order and press
   **Save multi-device**.

![Two Dayspeck displays flashing the #1 and #2 identify overlay with their hostnames](images/multi-identify.png){ .center }

5. On the Leader, choose the **Multi-device** preset under **Screens** (or add `spanBoth`,
   `spanClock` and `spanWeather` to your Tap or Long press list) and save.

## Touch, power and fallback

- **Shared controls:** tapping or long-pressing any Follower forwards the gesture to the Leader, so
  switching screens or waking from sleep works from any unit in the row.
- **Synced power & brightness:** Followers match the Leader's night dimming, quiet hours, night sleep
  timer, language and temperature units, as well as *Play demo*.
- **Non-spanned screens:** while the Leader shows a single-device screen (such as the ride rating or the
  weather report), Followers stay synchronized on a clean clock + date view.
- **Automatic fallback:** connected Followers do not poll Open-Meteo on their own. If a Follower does
  not hear from its Leader for **15 seconds**, it falls back to its own local screen list and fetches
  weather independently until the Leader returns.

## Sync protocol and security

- Devices advertise themselves with compact UDP beacons on port `41327` (chip ID, hostname, role and a
  4-byte SHA-256 fingerprint of the Group key—never the raw key).
- State, Identify and touch-forwarding packets are exchanged unicast over UDP on port `41327` and are
  only sent or accepted when a valid Group key is set.
- Each of those packets carries an 8-byte truncated SHA-256 authentication tag, so tampered packets or devices with
  another key are ignored. State and touch packets are numbered, and old numbers are refused, so a recorded touch
  cannot be sent again. Two limits: once a Leader has been silent for 15 seconds (it may have restarted), a
  recorded state packet is accepted until the Leader is back; and a recorded Identify packet can flash the
  number again.
- Beacons are not signed. Pick a long Group key: a short one can be guessed from the fingerprint.
- Update all devices in a row together: touches on a Follower only reach a Leader with the same firmware.
