---
description: "The moon, the path of the sun, rain in the next two hours, a solar flower, an aquarium and a train across several displays, on an ESP8266 OLED."
---

# Moon, sun, rain, flower, aquarium and train

Six more screens, and a village that lives with the weather and the clock. Add the screens to a
[screen list](screens.md) by name. Their words follow *Language* under *Display*.

## The living village

The village on the [ride screens](rider.md) and the [kids home screen](kids.md#village) follows the day:

- **Windows** light up one by one after sunset and go out again from 22:00. One always stays on. In the morning they
  light up from 6:00 until the sun is up.
- **Chimneys** smoke when it is colder than 15 °C. The smoke bends with the wind.
- **The moon** has its real phase of tonight.
- **Lightning** flashes about every 8 seconds in a thunderstorm: the sky goes white for a moment, and the village
  shows as a silhouette with its windows lit.

![The village at dusk: the windows light up, the chimneys smoke; then a thunderstorm](images/village-anim.gif){ .center }

![By day with smoke, in the evening with half the windows lit and a thin moon, later with all of them lit under a full moon](images/village-evening.png){ .center }

## The moon (`moon`)

Tonight's moon, and the nights until it is full or new. It is worked out from the average length of the
moon's cycle, so the day of a full moon can be one off. South of the equator the moon is the other way round.

![Growing, full in 11 nights; half moon in Dutch; full moon tonight; shrinking, in Dutch](images/moon.png){ .center }

## The path of the sun (`sun`)

Where the sun is between sunrise and sunset, and how much daylight is left. At night the moon goes the same way to the
next sunrise.

![In the morning, in the afternoon in Dutch, and at night](images/sun-path.png){ .center }

## Rain in the next two hours (`rain`)

Every column is a quarter of an hour: the more drops, the harder it rains. Underneath, when it gets dry or when the
rain starts. It comes from the same forecast as the other screens, so it is as fresh as *Updated ... ago* in the web
UI says. In some places the forecast only knows the hour, and then four columns look the same. It is a
forecast, not a rain radar.

![A shower that gets heavier and stops, dry in 55 minutes, and more rain after that](images/rain-anim.gif){ .center }

## The solar flower (`flower`)

A flower that grows with what the solar panels made today. It is fully grown when today equals the best day so
far, smiles from 80% on, and sparkles on a new record. It needs `solar.todayWh` from the
[energy monitor](energy.md). Until there is a best day, 10 kWh counts as fully grown.

The display learns the best day by itself and keeps it through a restart. For that it reads the energy monitor every
15 minutes while the flower is in a screen list, also when another screen is shown.

![A bud, a flower in Dutch, and a record day](images/flower.png){ .center }

![The flower growing through the day](images/flower-anim.gif){ .center }

## The aquarium (`aquarium`)

Fish, bubbles and plants. The warmer it is outside, the more big fish: two when it freezes, five from 24 °C. At night they
sleep just above the sand.

![The aquarium](images/aquarium-anim.gif){ .center }

![By day, and at night with the fish asleep](images/aquarium.png){ .center }

## The train (`spanTrain`)

A steam train that crosses a [multi-device row](multi-device.md), from the leftmost display to the last one. The
landscape goes on behind the gaps between the displays, so the train is out of sight there for a moment. It
works on a single display too. All devices in the row need this firmware.

![A train crossing three displays](images/train-anim.gif){ .center }
