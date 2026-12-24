// Dayspeck Bedside Display — the lively scenes: what moves in the village, and the moon, sun, rain, flower,
// aquarium and train screens. The calculations are in motologic; these functions only draw.
// frame: 15 per second; nl: Dutch words.
#ifndef SCENES_H
#define SCENES_H

#include <Adafruit_SSD1306.h>
#include "motologic.h"

// What is going on in the village of the ride and kids home screens (drawn by renderSkylineCard)
struct VillageLife {
    bool          active;      // false: the plain picture
    uint8_t       windows;     // how many of the VILLAGE_WINDOWS windows are lit
    bool          smoke;       // the chimneys smoke
    bool          thunder;     // lightning now and then
    float         moonPhase;   // see moonPhase(); negative: the plain crescent
    bool          south;       // southern hemisphere: the moon the other way round
    unsigned long frame;
};
extern VillageLife villageLife;

void drawVillageLife(Adafruit_SSD1306 &d, bool night, int windKmh);

// The moon: 0 new, 0.25 first quarter, 0.5 full, 0.75 last quarter. Its dark side has a dotted edge (r > 6).
void drawMoonPhase(Adafruit_SSD1306 &d, int cx, int cy, int r, float phase, bool south, bool craters);

void renderMoonView(Adafruit_SSD1306 &d, float phase, bool south, bool nl);
// The sun (night: the moon) on its way from one time (minutes after midnight) to the other
void renderSunView(Adafruit_SSD1306 &d, const SunPath &p, float phase, bool south, bool nl);
// Eight quarters of an hour of rain (hundredths of a mm each), the first one the current; nullptr: no data
void renderRainView(Adafruit_SSD1306 &d, const uint8_t* quarters, int minutesIntoFirst,
                    unsigned long frame, bool nl);
// The flower grows with today's solar yield; growth 0..1 of the best day, record: today is the best day
void renderFlowerView(Adafruit_SSD1306 &d, int32_t todayWh, float growth, bool record, unsigned long frame, bool nl);
// count: how many big fish swim (2-5); at night they sleep at the bottom
void renderAquariumView(Adafruit_SSD1306 &d, int count, bool night, unsigned long frame);
// One display of the train's row; elapsedMs counts from when the screen was opened
void renderTrainTile(Adafruit_SSD1306 &d, uint8_t slot, uint8_t count, unsigned long elapsedMs);

#endif // SCENES_H
