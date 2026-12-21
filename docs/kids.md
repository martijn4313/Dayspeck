---
description: "What do I wear today? Picture screens for children on an ESP8266 OLED weather display: outfits, weather pictures with rain and snow, a time-lapse of the day and birthday countdowns."
---

# Picture screens: what do I wear today?

Four screens without words: what to wear and what the weather is like, with pictures and numbers, and the
sleeps to birthdays and holidays. They are made for children of about 4-5 who are learning to read, and they
are just as handy on a hallway wall for anyone who wants the day at a glance.

With the *Kids* preset (see [Your own display](screens.md)) the village is the home screen; a tap shows the
weather, the next tap the clothes, and another tap (or 30 s) goes back home. When a birthday or holiday is
near, the countdown comes after the clothes.

## Village

On the left what to wear **right now**, big; on the right the animated village of the [ride screen](rider.md)
with the temperature, the sun or the moon, rain, snow, gusts and autumn leaves. The outfit goes by the
temperature the village shows, so the picture and the number always match, and by the weather of this hour and
the next two: rain on its way already gives the rain coat. On the street a small picture says which part of the
day it is.

From 22:00 (bedtime) until 07:00 there is nothing to wear: the left side shows a moon and a sleeping Z, with a
bed on the street. Tomorrow morning's outfit is on the clothes screen. That screen plans ahead per part of the
day, so in the afternoon its first column can differ from the village (the warmest of the afternoon, not now).

![Village screens: an autumn morning with a sweater; a hot afternoon with a sun cap, t-shirt and shorts; a cold night with a moon and a sleeping Z](images/kids-village.png){ .center }

## The day in three parts

The weather and clothes screens show **the next three parts of the day**, read from left to right: morning
(7-12), afternoon (12 to dinner time) and dinner (dinner time to 22). Dinner time is 18:00 unless you set
another hour (15-21, see [Settings](#settings)). The columns start with the current part, so they never show
what is past:

| Time | Columns |
|------|---------|
| 10:00 | the rest of this morning, this afternoon, dinner |
| 14:00 | the rest of this afternoon, dinner, tomorrow morning |
| 19:00 | the rest of the evening (dinner is over), tomorrow morning, tomorrow afternoon |
| at night | tomorrow morning, afternoon and dinner |

With the **night column** switched on, the night (22-07) gets a column of its own once dinner has started,
and tomorrow morning stays in view. The afternoon is unchanged:

| Time | Columns with the night column |
|------|-------------------------------|
| 14:00 | the rest of this afternoon, dinner, tomorrow morning |
| 19:00 | the rest of the evening, the night, tomorrow morning |
| at night | the rest of the night, tomorrow morning and afternoon |

The current part has **three dots** underneath. Where a night lies between two columns there is a dotted line
with a **bed** at the top: that part comes after sleeping. The symbol at the top of a column says which part
it is:

| Symbol | Meaning |
|--------|---------|
| half sun on the horizon, arrow up | morning (the sun comes up) |
| small sun | afternoon (the sun is high) |
| plate with a fork and a knife | dinner (an hour after dinner time the current column shows the setting sun: dinner is over) |
| half sun on the horizon, arrow down | the sunset evening, if chosen instead of dinner |
| bed | the night (night column only) |

**Clothes screen:** one outfit per part of the day. The outfits, from warm to cold (the limits are the
defaults, see [Settings](#settings)):

![Clothes screens. A summer afternoon: sun cap, t-shirt and shorts now, a rain coat for dinner, sun cap again tomorrow morning. An autumn morning: a sweater now, a t-shirt this afternoon, a rain coat for dinner. An autumn evening: a t-shirt now, a rain coat tomorrow morning, a t-shirt tomorrow afternoon](images/kids-clothes.png){ .center }

| When | Picture |
|------|---------|
| 25 °C and up, sunny, daytime | sun cap, t-shirt and shorts |
| 20 °C and up | t-shirt and shorts |
| 15 to under 20 °C | t-shirt |
| 5 to under 15 °C | sweater |
| rain or thunderstorm for most of the part (70% of its hours or more), 5 °C and up | hooded rain coat and boots |
| a shower: rain or thunderstorm in fewer of its hours | the outfit for the temperature (with an umbrella, if switched on) |
| 0 to under 5 °C | winter coat and scarf |
| below 0 °C, or snow | winter coat, scarf, hat and mittens |

**Weather screen:** the same three parts, each with a weather picture (sun or moon, partly cloudy, cloud,
fog, rain, thunderstorm, snow, wind) and its temperature: a number to read, without a unit.

![Weather screens: 10:00 sun 12, partly cloudy 19, rain 16; a winter day with snow -3, cloud 1, moon -2; a summer afternoon sun 28, thunderstorm 22, sun 28 tomorrow; the evening (dinner is over) at sunset 15, rain 9 and wind 17 tomorrow](images/kids-weather.png){ .center }

Fog is a cloud with bands of mist under it. In the time-lapse the mist glides along with its cloud. Under a
cloud that stays, the bands sink out of the cloud when the fog comes up and rise into it when the fog lifts, one
after the other, the way rain leaves its cloud; when fog turns partly cloudy they rise while the cloud slides
off the sun or moon, which comes back little by little:

![A foggy morning of 6 that clears up: sun and a cloud 13 this afternoon, the setting sun 9 at dinner](images/kids-fog.png){ .center }

**A time-lapse of every part.** The weather screen plays the hours of each column one after the other, in the
time the screen is shown: with the screens cycling every 12 s, a 6-hour afternoon gives each hour 2 s, so a
shower at 15:00 rains for 2 s between sun before and after, and a wet afternoon rains for most of the 12 s. When
the weather changes a cloud glides in from the right (it clouds over) or out to the left (it clears up), taking
its rain or snow along, while the sun or moon stays at the back at full size (in a partly cloudy hour a small
cloud passes in front of it); also from the last hour back to the first, so the
loop has no seam. In windy hours gusts blow across the sky of that hour (sun or clouds), and the wind picks up
and dies down instead of switching. All columns play at once, each through its own hours;
every hour gets at least 1.5 s. A screen you tap to plays in the time until it goes back home, and one that stays
loops in 12 s. Steady weather simply stays.

![The time-lapse at 15:00, in 8 s: a shower this afternoon, rain at dinner that clears up, and tomorrow morning clouding over into rain](images/kids-timelapse.gif){ .center }

**Rain and snow fall.** On the weather screen the rain falls from its cloud and splashes on the top of the
number, and snow drifts down and melts into it. How many drops or flakes there are, and how fast they fall, shows
how hard it rains or snows in that hour:

| Rain or snow per hour | Drops | Flakes |
|-----------------------|-------|--------|
| under 0.5 mm (drizzle) | 2, slow | 2, slow |
| 0.5 to under 2 mm | 3 | 3, slow |
| 2 to under 5 mm | 5, faster | 4 |
| 5 mm and up (a downpour) | 7, fast | 6 |

A thunderstorm has the same rain beside its lightning bolt. The clothes screen does not move: the rain coat says
enough there.

![A wet day on the weather screen: drizzle this morning, heavy rain this afternoon, a thunderstorm with a downpour at dinner](images/kids-rain.gif){ .center }

![A snowy day: light snow this morning, heavy snow this afternoon, snowing hard at dinner](images/kids-snow.gif){ .center }

**One number per part.** Each part of the day has one temperature that the weather screen shows and the
outfit goes by, so the number and the picture always match:

| Part | Its temperature | Why |
|------|-----------------|-----|
| morning | the **lowest** | that is the walk to school, usually right at the start |
| afternoon | the **highest** | how people talk about the day: "this afternoon it gets 17" |
| dinner | the temperature at **dinner time** | when everyone is home, and the kids may still play outside; 22:00 is bedtime |
| night | the **lowest** | how cold it gets while they sleep |

For the current part only the hours still to come count, and for the current hour the current conditions
(Open-Meteo's estimate of the weather right now, not a thermometer reading). A morning of 10° at 7:30 and 17°
from 11:00 shows **10 and a sweater**, not the 16 of late morning; at 19:00 the dinner column shows the
temperature of now.

**Sun, sunset or moon at dinner.** A clear dinner column shows the light at dinner time, from today's sunrise
and sunset: the **sun** while it is still light, the **setting sun** from an hour before sunset until half an
hour after it, and the **moon** once it is dark. With dinner at 18:00 that is the sun in summer, the setting
sun around the start of October and the moon in winter. The night column always has the moon.

![Dinner at 18:00, seen at noon: a summer day with the sun before a thunderstorm at dinner; an autumn day with rain at dinner; a winter day with the moon at dinner](images/kids-dinner.png){ .center }

**Sunset evening instead of dinner.** Under *Clothing* the evening column can also be the **sunset evening**,
as in earlier versions: always 18-22, a setting sun with an arrow down as its symbol, the temperature at 18:00,
and the moon when most of 18-22 is dark (otherwise the sun). In early autumn that can show the moon next to the
temperature of a still light 18:00; the dinner column avoids that by judging the light at dinner time itself.
The night column works with both.

![The sunset evening instead of dinner: a summer afternoon with a thunderstorm in the evening; a winter day with the moon in the evening](images/kids-sunset.png){ .center }

![The night column at 19:00, dinner is over: the evening with the setting sun, a cloudy night of 10 and rain tomorrow morning; on the clothes screen the night has the moon and a sleeping Z instead of an outfit](images/kids-night.png){ .center }

The weather picture goes by the wettest weather of the part: one hour with 0.2 mm of rain or more (or a
thunderstorm) makes it rain. The clothes go by how much of the part is wet: rain in 70% of its hours or more
gives the rain coat, a shower the usual outfit. When it is cold enough for the winter coat, the winter coat stays;
snow gives the full winter outfit. The dinner column only looks at dinner time and the hour after it, like its
temperature and its light: with dinner at 18:00, rain from 21:00 does not make dinner rainy (the night column
shows it, if switched on). The sunset evening still goes by all of 18-22.

With **Umbrella for showers** switched on (see [Settings](#settings)), a shower adds a small umbrella beside the
part-of-day symbol, and in the village above the outfit; the winter coat gets it whenever it rains.

![The clothes screen at 15:00 with an umbrella: a t-shirt and an umbrella for a shower this afternoon, a t-shirt and an umbrella for dinner (rain at 18:00, dry at 19:00), a sweater and an umbrella for tomorrow morning (rain at 11:00)](images/kids-umbrella.png){ .center }

**Autumn leaves** blow across the weather and clothes screens when the wind is up (gusts from 20 km/h on,
and not while it rains, storms or snows). They stay in the upper part of the screen, above the numbers, and
show as inverted dots so the pictures stay readable. Autumn is September to November, and March to May in the
southern hemisphere; it needs the network time, so the leaves appear once the clock is synced.

![An animation of the weather screen with autumn leaves blowing across it](images/kids-wind.gif){ .center }

## Countdown

From 14 sleeps before a birthday or holiday (adjustable), the countdown screen shows the picture of the day on
the left and the number of sleeps (nights) still to go on the right. With ten sleeps or fewer there is also a
row of beds to count, one for every night, so one goes away each morning. On the day itself the picture stands
in the middle with confetti falling around it.

![Countdown screens: a birthday cake with five candles and the letter E, six sleeps to go; a pumpkin, twelve sleeps to Halloween; a television with the mitre, four sleeps to the Sinterklaasjournaal; Sinterklaas' steamboat, nine sleeps to his arrival; his mitre and staff, three sleeps; Christmas day, a tree with confetti](images/kids-countdown.png){ .center }

| Day | Picture |
|-----|---------|
| birthday (two can be set) | a cake with a candle for every year it turns (10 and older: the age as a number) and the child's letter on it |
| Halloween, 31 October | a pumpkin |
| the first Sinterklaasjournaal, on the date you enter (it changes every year) | a television with the mitre on it |
| Sinterklaas arrives (the intocht), the Saturday of 12-18 November | his steamboat |
| Sinterklaas (pakjesavond), 5 December | the mitre and staff |
| Christmas, 25 December | a Christmas tree |

When two are in range, the nearest one is shown (a birthday wins a tie). The screen only exists while a
countdown is running; for the rest of the year a tap skips it. It needs the network time, like the autumn
leaves. A birthday on 29 February counts down to 28 February in other years.

## Settings

Under *Clothing* in the [web UI](web-ui.md) you can change the temperature limits of the outfits (and
the gust speed for the wind picture), for a child who feels the cold sooner or later than the defaults. The
limits must go from warm to cold; an equal pair skips that outfit, for example a sweater limit equal to the
shorts limit has no t-shirt step. They are saved in `config.json` (the `kids` keys, see the
[configuration reference](configuration.md)) and are always in °C. The same card chooses the **evening column**
(dinner, the default, or the sunset evening), sets the **dinner time** (an hour, 15-21, default 18) and switches
the **night column** and the **umbrella for showers** on (both off by default).

Under *Countdowns* you enter the two birthdays (the date of birth, for the number of candles, and a
letter for the cake), enter the date of the first Sinterklaasjournaal (it counts down once, to that date), switch Halloween, Sinterklaas' arrival, Sinterklaas and Christmas on or off, and set from how many sleeps
before the day the countdown starts.

The other hours of the parts of the day (morning 7, afternoon 12, bedtime 22) are compile-time settings
(`KIDS_*_HR` in `firmware/lib/motologic/motologic.h`). The weather and clothes screens have no rain animation and no `OLD` or
`UPD` mark; the village has the animations of the ride screen, and no marks.
