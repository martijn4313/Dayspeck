---
title: "ESP8266 OLED weather display (ESP-01, SSD1306)"
description: "Open-source ESP8266 / ESP-01 weather display with a 0.96-inch SSD1306 OLED: ride rating, what to wear for kids, a weather report in words and a clock, set up in a web page, with over-the-air updates."
---

# Dayspeck

A small weather display for a bedside table, a hallway or a kitchen wall: an ESP8266 with a 0.96" OLED
(128×64 pixels) and, if you like, a touch button.

![Four Dayspeck screens: the ride rating with its village, the picture screen with a sweater and the village, the weather of the day in pictures, and the weather report in words](images/hero.png)

![Dayspeck weather display in its clear acrylic enclosure](images/weather-station.png){ .center }

You put it together yourself, like building blocks. There are ten screens; you pick the ones you want,
put them in the order you like and choose what a tap and a long press show. It is all one firmware and it
is all set in the web page of the device, so changing your mind needs no new build.

## The blocks

| Screens | What they tell you |
|---------|--------------------|
| [Ride rating](rider.md) | *Can I ride today?* A big check mark, exclamation mark or cross next to an animated village, with the other day, a week grid, the next hours and when to go |
| [Picture screens](kids.md) | *What do I wear today?* Outfits, weather pictures and numbers for the morning, afternoon and dinner time, and a countdown in sleeps to birthdays and holidays. No words, so children who cannot read yet can use them |
| [Weather report](report.md) | The day in a few short sentences, in English or Dutch |
| [Heat pump and solar](energy.md) | What the heat pump is doing, what the solar panels made today, and the power flowing between sun, house and grid, read from a small JSON document on your network |
| [Multi-device row](multi-device.md) | Put 2–6 displays side by side on the same WiFi to span a big clock or parts-of-day weather symbols across the whole row |
| [Clock](clock-and-cat.md#the-clock-clock) | The time and the date |
| [Lucky cat](clock-and-cat.md#the-lucky-cat-cat) | A beckoning maneki-neko for good fortune, with the temperature |
| [Moon, sun, rain and more](lively-screens.md) | Tonight's moon, the daylight left, rain in the next two hours, a flower that grows with your solar yield, an aquarium, and a train across several displays |

A few combinations, to give you ideas (see [Your own display](screens.md) for how to set them up):

- **By the bed of a rider:** the ride rating as the home screen; a long press shows the week, the next
  hours and the clock.
- **In the hallway of a family:** the outfit for now as the home screen, a tap for the weather and the
  clothes of the day, and a long press for the weather report for the grown-ups.
- **On the wall, without a button:** the weather report, the next hours and the clock, each shown for 20
  seconds in turn.
- **Side by side on a shelf (2–6 devices):** pick the *Multi-device* preset on the leader to show the
  clock and parts-of-day weather spanned across every display (see [Multi-device row](multi-device.md)).

## Alive with the weather

The screens move with the weather outside: rain falls and splashes in the village, snow drifts, gusts sweep
across it and in autumn leaves tumble along. On a windy day the weather report blows away when you leave it.
Want to see it all without waiting for a storm? The **demo** in the web page plays every screen and
animation in a minute.

![An animation of the ride screen on a windy autumn day: gusts and leaves blow across the village](images/rider-wind.gif){ .center }

## Where to start

1. Pick your [hardware](hardware.md) (a bare ESP-01 or a ready-made weather clock kit) and wire it up.
2. [Build and flash](build.md) the firmware.
3. Follow the [first boot](first-boot.md) steps to connect it to your WiFi.
4. Pick your screens under [Your own display](screens.md) and tune the rest in the [web UI](web-ui.md).

The forecast comes from [Open-Meteo](https://open-meteo.com): free, without an account or a key, and the
only thing the device sends is the location you set. Updates come [over the air](ota.md).

*The pictures in this manual are renders of the firmware's own drawing code (see
[contributing](contributing.md#the-pictures-in-this-manual)), not photos of the device.*
