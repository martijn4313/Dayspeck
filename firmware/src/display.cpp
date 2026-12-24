// Dayspeck Bedside Display — Display Rendering Implementation
// Composite rendering engine for SSD1306 128x64 OLED

#include "display.h"
#include "bitmaps.h"
#include "weather.h"
#include "scenes.h"

// Rain animation state
static RainDrop rainDrops[MAX_RAIN_DROPS];
static Splash splashes[MAX_SPLASHES];
static float currentRainIntensity = 5.0f;  // Track current rain intensity
static int currentWindSpeed = 0;  // Track current wind speed
static Gust gusts[MAX_GUSTS];
static Leaf leaves[MAX_LEAVES];



// Helper: draw vertical line
static void drawVLine(Adafruit_SSD1306 &display, int x, int y, int h) {
    for (int i = 0; i < h; i++) {
        display.drawPixel(x, y + i, SSD1306_WHITE);
    }
}

// Helper: draw filled circle using Bresenham
static void drawFilledCircle(Adafruit_SSD1306 &display, int cx, int cy, int r) {
    for (int y = -r; y <= r; y++) {
        for (int x = -r; x <= r; x++) {
            if (x*x + y*y <= r*r) {
                display.drawPixel(cx + x, cy + y, SSD1306_WHITE);
            }
        }
    }
}

void showFrame(Adafruit_SSD1306 &display) {
    static uint32_t shown = 0;                       // fingerprint of the frame on the panel (0: none yet)
    const uint8_t *buf = display.getBuffer();
    uint32_t h = 2166136261u;                        // FNV-1a over the 1 KB buffer
    for (int i = 0; i < 128 * 64 / 8; i++) {
        h ^= buf[i];
        h *= 16777619u;
    }
    if (h == 0) h = 1;
    if (h == shown) return;
    display.display();
    shown = h;
}

#ifdef DISPLAY_STATUS_DEBUG
void drawDebugStatus(Adafruit_SSD1306 &display, const char* message) {
    display.fillRect(0, 20, 128, 24, SSD1306_BLACK);
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setTextWrap(false);
    
    int16_t x1, y1;
    uint16_t w, h;
    display.getTextBounds(message, 0, 0, &x1, &y1, &w, &h);
    
    display.setCursor((128 - w) / 2, 26);
    display.print(message);
    showFrame(display);
}
#endif

// Giant badge — triple-ring border with check/warn/X
void drawGiantBadge(Adafruit_SSD1306 &display, char type) {
    int cx = 32, cy = 32;
    
    // Three concentric circles for a thick border ring
    for (int r = 28; r >= 26; r--) {
        display.drawCircle(cx, cy, r, SSD1306_WHITE);
    }
    
    // Draw the badge symbol inside based on type
    if (type == BADGE_CHECK) {
        // Thick checkmark: a short stroke down-right and a long stroke up-right, 3 px thick
        for (int o = -1; o <= 1; o++) {
            display.drawLine(cx - 14, cy + o, cx - 5, cy + 10 + o, SSD1306_WHITE);
            display.drawLine(cx - 5, cy + 10 + o, cx + 14, cy - 12 + o, SSD1306_WHITE);
        }
    } else if (type == BADGE_WARN) {
        // Thick exclamation: vertical bar + bottom dot
        // Vertical bar (center)
        drawVLine(display, cx - 1, cy - 14, 20);
        drawVLine(display, cx, cy - 14, 20);
        drawVLine(display, cx + 1, cy - 14, 20);
        // Bottom dot
        drawFilledCircle(display, cx, cy + 10, 3);
    } else if (type == BADGE_X) {
        // Two diagonal lines crossing at centre
        // Top-left to bottom-right
        for (int i = -12; i <= 12; i++) {
            display.drawPixel(cx + i, cy + i, SSD1306_WHITE);
            display.drawPixel(cx + i + 1, cy + i, SSD1306_WHITE);
            display.drawPixel(cx + i, cy + i + 1, SSD1306_WHITE);
        }
        // Top-right to bottom-left
        for (int i = -12; i <= 12; i++) {
            display.drawPixel(cx + i, cy - i, SSD1306_WHITE);
            display.drawPixel(cx + i - 1, cy - i, SSD1306_WHITE);
            display.drawPixel(cx + i, cy - i + 1, SSD1306_WHITE);
        }
    }
}

// Night overlay — four stars in the strip above the scene (the lit street lamp is part of the night scene)
// Using seed for deterministic but random-looking stars
void applyNightOverlay(Adafruit_SSD1306 &display) {
    // Seed-based pseudo-random using simple hash
    unsigned int seed = 12345; // Fixed seed for deterministic stars
    
    // Draw single white pixels randomly in the sky strip (x: 64-127, y: 0-9)
    for (int i = 0; i < 5; i++) {
        seed = seed * 1103515245 + 12345; // LCG
        int starX = 64 + (seed % 64);
        seed = seed * 1103515245 + 12345;
        int starY = seed % 10;
        if (i < 4) { // Only 4 stars
            display.drawPixel(starX, starY, SSD1306_WHITE);
        }
    }
}

// Procedural rain — diagonal line loop
void drawProceduralRain(Adafruit_SSD1306 &display, int intensity) {
    int numLines;
    if (intensity == 1) numLines = 3;
    else if (intensity == 2) numLines = 6;
    else numLines = 10;
    
    // Draw diagonal lines spread across x: 64-127, y: 0-27
    for (int i = 0; i < numLines; i++) {
        int startX = 64 + (i * 127 / numLines);
        int startY = (i * 27 / numLines);
        display.drawLine(startX, startY, startX - 2, startY + 4, SSD1306_WHITE);
    }
}

// Procedural snow — scattered pixels + a line of snow on the street
void drawProceduralSnow(Adafruit_SSD1306 &display, int intensity) {
    // Scatter intensity*4 white pixels randomly in x: 64-127, y: 0-31
    unsigned int seed = 54321;
    for (int i = 0; i < intensity * 4; i++) {
        seed = seed * 1103515245 + 12345;
        int x = 64 + (seed % 64);
        seed = seed * 1103515245 + 12345;
        int y = seed % 32;
        display.drawPixel(x, y, SSD1306_WHITE);
    }
    
    // At intensity >= 2: draw a horizontal white line at the pavement edge
    if (intensity >= 2) {
        for (int x = 64; x < 127; x++) {
            display.drawPixel(x, HORIZON_Y, SSD1306_WHITE);
        }
    }
}

static int computeWindDrift(int windSpeed);

// Reset a single rain drop to a new random position above the scene
void resetRainDrop(RainDrop &drop) {
    // Wind blows the drops left while they fall (up to about 15 frames): spawn them that much further right, off
    // screen if need be, so the right edge of the scene gets as much rain as the rest
    int xSpawnExtend = -computeWindDrift(currentWindSpeed) * 15;

    drop.x = RAIN_AREA_X_START + random(RAIN_AREA_X_END - RAIN_AREA_X_START + 1 + xSpawnExtend);
    drop.y = random(-8, -1);  // Start just above top edge
    drop.targetY = HORIZON_Y - random(4);  // Ground level varies by 3 px, always above the text
    drop.speed = 3 + random(4);  // Speed: 3-6 pixels per frame (matching Python)
    drop.spriteIdx = random(4);  // 0-3 sprite variants
    drop.active = true;
}

// Initialize rain animation
void initRainAnimation() {
    randomSeed(analogRead(0));
    for (int i = 0; i < MAX_RAIN_DROPS; i++) {
        // Reset first to initialize all fields
        rainDrops[i].x = RAIN_AREA_X_START + random(64);
        rainDrops[i].y = random(-30, HORIZON_Y);  // Spread across screen vertically
        rainDrops[i].targetY = HORIZON_Y - random(4);
        rainDrops[i].speed = 3 + random(4);  // 3-6 px/frame
        rainDrops[i].spriteIdx = random(4);
        rainDrops[i].active = true;
    }
    // Initialize splashes as inactive
    for (int i = 0; i < MAX_SPLASHES; i++) {
        splashes[i].active = false;
        splashes[i].frameCounter = 0;
        splashes[i].spriteIdx = 0;
    }
}

// Calculate wind drift based on wind speed (matching Python logic)
// Wind 0-10 km/h: straight down (no drift)
// Wind 10-80 km/h: progressively more drift
// Wind >80 km/h: max drift
static int computeWindDrift(int windSpeed) {
    if (windSpeed <= 10) return 0;
    // Scale: 10 km/h = 0 drift, 80 km/h = max drift (-1 to -3)
    float driftScaled = (windSpeed - 10) / 70.0;
    int drift = -int(1 + driftScaled * 2);
    if (drift < -3) drift = -3;
    if (drift > -1) drift = -1;
    return drift;
}

// Calculate target active drops based on rain intensity (mm/h)
// Matching Python: 0 mm/h = 0 drops, 10 mm/h = MAX_RAIN_DROPS
static int computeTargetDrops(float rainIntensityMMH) {
    int baseTarget = int(rainIntensityMMH * (MAX_RAIN_DROPS / 10.0));
    return min(MAX_RAIN_DROPS, baseTarget);
}

// Update rain animation — move drops, check collision, create splashes
// windSpeed: 0-60 km/h
// rainIntensity: 0-20 mm/h (controls how many drops are active)
void updateRainAnimation(int windSpeed, float rainIntensity) {
    // Store current values for drawRainAnimation to use
    currentWindSpeed = windSpeed;
    currentRainIntensity = rainIntensity;
    
    int windDrift = computeWindDrift(windSpeed);
    int targetDrops = computeTargetDrops(rainIntensity);
    
    // Count active drops
    int activeCount = 0;
    for (int i = 0; i < MAX_RAIN_DROPS; i++) {
        if (rainDrops[i].active) activeCount++;
    }
    
    // Activate or deactivate drops to match target
    if (activeCount < targetDrops) {
        for (int i = 0; i < MAX_RAIN_DROPS; i++) {
            if (!rainDrops[i].active) {
                resetRainDrop(rainDrops[i]);
                activeCount++;
                if (activeCount >= targetDrops) break;
            }
        }
    } else if (activeCount > targetDrops) {
        for (int i = 0; i < MAX_RAIN_DROPS; i++) {
            if (rainDrops[i].active) {
                rainDrops[i].active = false;
                activeCount--;
                if (activeCount <= targetDrops) break;
            }
        }
    }
    
    // Move rain drops
    for (int i = 0; i < MAX_RAIN_DROPS; i++) {
        if (!rainDrops[i].active) continue;
        
        // Move drop: vertical fall + horizontal wind drift
        rainDrops[i].x += windDrift;
        rainDrops[i].y += rainDrops[i].speed;
        
        // Check if drop hit the ground (targetY)
        if (rainDrops[i].y >= rainDrops[i].targetY) {
            // Create a splash
            for (int j = 0; j < MAX_SPLASHES; j++) {
                if (!splashes[j].active) {
                    splashes[j].x = rainDrops[i].x;
                    splashes[j].y = rainDrops[i].targetY;
                    splashes[j].frameCounter = 3;  // 3 frames (matching Python SPLASH_FRAMES)
                    splashes[j].spriteIdx = random(4);  // Random splash variant
                    splashes[j].active = true;
                    break;
                }
            }
            // Reset the drop
            resetRainDrop(rainDrops[i]);
            continue;
        }
        
        // Reset if off left edge or below canvas
        if (rainDrops[i].x < RAIN_AREA_X_START || rainDrops[i].y >= 64) {
            resetRainDrop(rainDrops[i]);
        }
    }
    
    // Update splash animations
    for (int i = 0; i < MAX_SPLASHES; i++) {
        if (splashes[i].active) {
            splashes[i].frameCounter--;
            if (splashes[i].frameCounter <= 0) {
                splashes[i].active = false;
            }
        }
    }
}

// A rain pixel, only right of the scene's left border (the border line itself stays clean)
static void drawPixelInScene(Adafruit_SSD1306 &display, int x, int y) {
    if (x > RAIN_AREA_X_START) display.drawPixel(x, y, SSD1306_WHITE);
}

// drawBitmap, cut off at the scene's left border
static void drawBitmapInScene(Adafruit_SSD1306 &display, int x, int y, const uint8_t *bitmap, int w, int h) {
    int byteWidth = (w + 7) / 8;
    for (int row = 0; row < h; row++) {
        for (int col = 0; col < w; col++) {
            if (pgm_read_byte(&bitmap[row * byteWidth + col / 8]) & (0x80 >> (col & 7))) {
                drawPixelInScene(display, x + col, y + row);
            }
        }
    }
}

// Draw rain animation — render active drops and splashes with sprite support
void drawRainAnimation(Adafruit_SSD1306 &display) {
    // Draw rain drops (sprite-based if bitmaps available, else fallback to procedural)
    for (int i = 0; i < MAX_RAIN_DROPS; i++) {
        if (!rainDrops[i].active) continue;
        
        // Check if sprite bitmaps are available
        #ifdef RAIN_DROP_1_BMP_W
        // Use sprite-based rendering - select sprite based on variant
        const uint8_t* sprite = nullptr;
        int spriteW = 0, spriteH = 0;
        
        switch (rainDrops[i].spriteIdx % 4) {
            case 0: sprite = rain_drop_1_bmp; spriteW = RAIN_DROP_1_BMP_W; spriteH = RAIN_DROP_1_BMP_H; break;
            case 1: sprite = rain_drop_2_bmp; spriteW = RAIN_DROP_2_BMP_W; spriteH = RAIN_DROP_2_BMP_H; break;
            case 2: sprite = rain_drop_3_bmp; spriteW = RAIN_DROP_3_BMP_W; spriteH = RAIN_DROP_3_BMP_H; break;
            case 3: sprite = rain_drop_4_bmp; spriteW = RAIN_DROP_4_BMP_W; spriteH = RAIN_DROP_4_BMP_H; break;
        }
        
        if (sprite) {
            display.drawBitmap(rainDrops[i].x, rainDrops[i].y, sprite, spriteW, spriteH, SSD1306_WHITE);
        } else
        #endif
        {
            // Fallback: procedural 2x4 elongated pixel drop
            display.drawPixel(rainDrops[i].x, rainDrops[i].y, SSD1306_WHITE);
            display.drawPixel(rainDrops[i].x, rainDrops[i].y + 1, SSD1306_WHITE);
            display.drawPixel(rainDrops[i].x, rainDrops[i].y + 2, SSD1306_WHITE);
            drawPixelInScene(display, rainDrops[i].x - 1, rainDrops[i].y + 1);
        }
    }
    
    // Draw splashes (sprite-based if bitmaps available, else procedural)
    for (int i = 0; i < MAX_SPLASHES; i++) {
        if (!splashes[i].active) continue;
        
        #ifdef SPLASH_1_BMP_W
        // Use splash sprite
        const uint8_t* splashSprite = nullptr;
        int splashW = 0, splashH = 0;
        
        switch (splashes[i].spriteIdx % 4) {
            case 0: splashSprite = splash_1_bmp; splashW = SPLASH_1_BMP_W; splashH = SPLASH_1_BMP_H; break;
            case 1: splashSprite = splash_2_bmp; splashW = SPLASH_2_BMP_W; splashH = SPLASH_2_BMP_H; break;
            case 2: splashSprite = splash_3_bmp; splashW = SPLASH_3_BMP_W; splashH = SPLASH_3_BMP_H; break;
            case 3: splashSprite = splash_4_bmp; splashW = SPLASH_4_BMP_W; splashH = SPLASH_4_BMP_H; break;
        }
        
        if (splashSprite) {
            // Center splash on impact point; the part left of the scene's border is cut off
            drawBitmapInScene(display, splashes[i].x - splashW/2, splashes[i].y - splashH, splashSprite, splashW, splashH);
        } else
        #endif
        {
            // Fallback: procedural splash (width based on frame counter)
            int fx = splashes[i].frameCounter;  // 3 = wide, 1 = narrow
            drawPixelInScene(display, splashes[i].x - fx, splashes[i].y);
            drawPixelInScene(display, splashes[i].x + fx, splashes[i].y);
            if (splashes[i].frameCounter >= 2) {
                drawPixelInScene(display, splashes[i].x - fx + 1, splashes[i].y - 1);
                drawPixelInScene(display, splashes[i].x + fx - 1, splashes[i].y - 1);
            }
        }
    }
}

// ── Wind animation ───────────────────────────────────────────────────────────
// Curled gusts and, in autumn, tumbling leaves blow from the left edge of the scene to the right.
// Mirrors tools/bitmaptool/wind.py; keep the two in step.

const WindArea WIND_AREA_RIDE = { 65, 127, 11, 33, 65, 12, 24, 38, false };
const WindArea WIND_AREA_KIDS = { 0, 127, 11, 33, -4, 3, 13, 34, true };   // leaves end above y = 42
static const WindArea *windArea = &WIND_AREA_RIDE;

// Vertical wobble of a tumbling leaf over 16 frames (a rough sine, +-3 px)
static const int8_t LEAF_WOBBLE[16] = { 0, 1, 2, 3, 3, 3, 2, 1, 0, -1, -2, -3, -3, -3, -2, -1 };

void initWindAnimation(const WindArea &area) {
    windArea = &area;
    // All slots idle, with staggered start delays so the first frames are not a burst
    for (int i = 0; i < MAX_GUSTS; i++) {
        gusts[i].active = false;
        gusts[i].delay = i * 6;
    }
    for (int i = 0; i < MAX_LEAVES; i++) {
        leaves[i].active = false;
        leaves[i].delay = i * 5;
    }
}

// windKmh: gust speed; leavesOn implies windKmh >= LEAF_MIN_WIND_KMH. A slot beyond the target count
// finishes its run and is not reused.
void updateWindAnimation(int windKmh, bool gustsOn, bool leavesOn) {
    int wantGusts = !gustsOn ? 0 : windKmh >= 65 ? 3 : windKmh >= 50 ? 2 : 1;
    for (int i = 0; i < MAX_GUSTS; i++) {
        Gust &g = gusts[i];
        if (g.active) {
            g.x += g.speed;
            if (g.x > windArea->xEnd) {
                g.active = false;
                g.delay = random(13);
            }
        } else if (i < wantGusts) {
            if (g.delay > 0) {
                g.delay--;
            } else {
                g.length = 8 + random(9);                              // 8-16
                g.x = windArea->xStart - g.length;                     // starts just off the left edge
                g.y = windArea->gustYTop + random(windArea->gustYSpan);
                g.curl = 1 + random(2);
                g.speed = 2 + windKmh / 25 + random(2);
                g.active = true;
            }
        }
    }

    int wantLeaves = leavesOn ? min(MAX_LEAVES, 2 + (windKmh - LEAF_MIN_WIND_KMH) / 15) : 0;
    for (int i = 0; i < MAX_LEAVES; i++) {
        Leaf &f = leaves[i];
        if (f.active) {
            f.age++;
            f.x += f.speed;
            if (f.age % 3 == 0 && f.yBase < windArea->leafMaxY) f.yBase++;   // sinks slowly, down to leafMaxY
            if (f.x > windArea->xEnd) {                                // and always blows off the right edge
                f.active = false;
                f.delay = random(21);
            }
        } else if (i < wantLeaves) {
            if (f.delay > 0) {
                f.delay--;
            } else {
                f.x = windArea->leafX0;
                f.yBase = windArea->leafY0 + random(windArea->leafYSpan);
                f.age = 0;
                f.speed = 1 + windKmh / 30 + random(2);
                f.phase = random(16);
                f.active = true;
            }
        }
    }
}

bool windAnimationBusy() {
    for (int i = 0; i < MAX_GUSTS; i++) if (gusts[i].active) return true;
    for (int i = 0; i < MAX_LEAVES; i++) if (leaves[i].active) return true;
    return false;
}

void drawWindAnimation(Adafruit_SSD1306 &display) {
    for (int i = 0; i < MAX_GUSTS; i++) {
        const Gust &g = gusts[i];
        if (!g.active) continue;
        int start = max(g.x, (int)windArea->xStart);
        int end = g.x + g.length;
        if (end >= start) display.drawFastHLine(start, g.y, end - start + 1, SSD1306_WHITE);
        if (end >= windArea->xStart) display.drawCircleHelper(end, g.y - g.curl, g.curl, 2 | 4, SSD1306_WHITE);
    }

    // The leaf is lying flat, tip up-right, ... as it tumbles
    static const uint8_t* const sprites[4] = { leaf_1_bmp, leaf_2_bmp, leaf_3_bmp, leaf_4_bmp };
    for (int i = 0; i < MAX_LEAVES; i++) {
        const Leaf &f = leaves[i];
        if (!f.active) continue;
        int y = f.yBase + LEAF_WOBBLE[(f.age + f.phase) & 15];
        const uint8_t* sprite = sprites[((f.age >> 1) + f.phase) & 3];
        if (windArea->inverseLeaves) {
            // Inverted: visible on the dark background and on the filled pictures, and the digits are not erased
            display.drawBitmap(f.x, y, sprite, LEAF_1_BMP_W, LEAF_1_BMP_H, SSD1306_INVERSE);
            continue;
        }
        // A thin black outline that follows the leaf's shape (no box), so the village's line art stays
        // whole around it; never over the divider
        for (int dx = -1; dx <= 1; dx++) {
            for (int dy = -1; dy <= 1; dy++) {
                if (dx == 0 && dy == 0) continue;
                for (int r = 0; r < LEAF_1_BMP_H; r++) {
                    uint8_t bits = pgm_read_byte(sprite + r);          // one byte per row, leftmost dot = bit 7
                    for (int c = 0; c < LEAF_1_BMP_W; c++) {
                        if ((bits & (0x80 >> c)) && f.x + c + dx >= windArea->xStart) {
                            display.drawPixel(f.x + c + dx, y + r + dy, SSD1306_BLACK);
                        }
                    }
                }
            }
        }
        display.drawBitmap(f.x, y, sprite, LEAF_1_BMP_W, LEAF_1_BMP_H, SSD1306_WHITE);
    }
}

// Render the scene card — composite render of the right half above the text
void renderSkylineCard(Adafruit_SSD1306 &display, bool isNight, int weatherCondition, int intensity, int windSpeed, const char *tempStr, char trendArrow) {
    // Layer 1: blit the village at (SCENE_X, SCENE_Y): the night version has the street lamp lit
    display.drawBitmap(SCENE_X, SCENE_Y, isNight ? scene_night_bmp : scene_day_bmp, SCENE_DAY_BMP_W, SCENE_DAY_BMP_H, SSD1306_WHITE);
    
    // Layer 2: if night → applyNightOverlay + blit moon; else → blit sun
    if (isNight) {
        applyNightOverlay(display);
        display.drawBitmap(MOON_X, MOON_Y, moon_bmp, MOON_BMP_W, MOON_BMP_H, SSD1306_WHITE);
    } else {
        display.drawBitmap(SUN_X, SUN_Y, sun_bmp, SUN_BMP_W, SUN_BMP_H, SSD1306_WHITE);
    }
    
    // The windows, the chimneys and their smoke, the moon's phase, lightning
    drawVillageLife(display, isNight, windSpeed);

    // Layer 3: draw weather effect based on weatherCondition
    if (weatherCondition == WEATHER_RAIN) {
        // Use animated sprite rain if intensity > 0, else procedural
        if (intensity > 0) {
            drawRainAnimation(display);
        } else {
            drawProceduralRain(display, 1);
        }
    } else if (weatherCondition == WEATHER_SNOW) {
        drawProceduralSnow(display, intensity);
    } else {
        drawWindAnimation(display);   // gusts and leaves, whatever is active (nothing when it is calm)
    }
    
    // Layer 4: draw tempStr text at (TEMP_X, TEMP_Y) with black background box
    // First draw black box behind text for readability
    display.fillRect(TEMP_X - 1, TEMP_Y - 1, 26, 10, SSD1306_BLACK);
    
    // Draw temperature text
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(TEMP_X, TEMP_Y);
    display.print(tempStr);
    
    // Blit trend arrow at (ARROW_X, ARROW_Y) based on trend character
    // 'u' = up-right (rising), 'd' = down-right (falling), 'f' = right (flat)
    const uint8_t* arrowSprite = nullptr;
    int arrowW = 0, arrowH = 0;
    
    if (trendArrow == 'u') {
        arrowSprite = arrow_ur_bmp;
        arrowW = ARROW_UR_BMP_W;
        arrowH = ARROW_UR_BMP_H;
    } else if (trendArrow == 'd') {
        arrowSprite = arrow_dr_bmp;
        arrowW = ARROW_DR_BMP_W;
        arrowH = ARROW_DR_BMP_H;
    } else {
        // 'f' or default = flat/right arrow
        arrowSprite = arrow_r_bmp;
        arrowW = ARROW_R_BMP_W;
        arrowH = ARROW_R_BMP_H;
    }
    
    if (arrowSprite) {
        display.drawBitmap(ARROW_X, ARROW_Y, arrowSprite, arrowW, arrowH, SSD1306_WHITE);
    }
}

// Render the street band — wind and precipitation text on the empty street at the bottom of the scene
// (the weather itself is shown by the sun or moon, the rain, the snow and the wind animation)
void renderBottomCard(Adafruit_SSD1306 &display, int weatherCondition, int windSpeed, float precipMm, bool isNight) {
    (void)weatherCondition;
    (void)isNight;
    char buf[24];
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    snprintf(buf, sizeof(buf), "%dkm/h", windSpeed);
    display.setCursor(WIND_TEXT_X, WIND_TEXT_Y);
    display.print(buf);
    int tenths = (int)lroundf(precipMm * 10.0f);   // no %f: the build leaves float printf out
    snprintf(buf, sizeof(buf), "%d.%dmm", tenths / 10, tenths % 10);
    display.setCursor(WIND_TEXT_X, PRECIP_TEXT_Y);
    display.print(buf);
}

// Draw a ride rating glyph centred on (cx, cy), about 14px square
static void drawRatingGlyph(Adafruit_SSD1306 &display, int cx, int cy, char rating) {
    if (rating == RIDE_GOOD) {
        for (int o = 0; o <= 1; o++) {
            display.drawLine(cx - 6, cy + o, cx - 2, cy + 4 + o, SSD1306_WHITE);
            display.drawLine(cx - 2, cy + 4 + o, cx + 6, cy - 5 + o, SSD1306_WHITE);
        }
    } else if (rating == RIDE_CAUTION) {
        display.fillRect(cx - 1, cy - 7, 3, 9, SSD1306_WHITE);
        display.fillRect(cx - 1, cy + 4, 3, 3, SSD1306_WHITE);
    } else if (rating == RIDE_DONT) {
        for (int o = 0; o <= 1; o++) {
            display.drawLine(cx - 6 + o, cy - 6, cx + 6 + o, cy + 6, SSD1306_WHITE);
            display.drawLine(cx - 6 + o, cy + 6, cx + 6 + o, cy - 6, SSD1306_WHITE);
        }
    } else {
        display.drawFastHLine(cx - 4, cy, 9, SSD1306_WHITE);   // unknown
    }
}

// Ride rating of the next hours: up to 8 columns, each an hour with its rating glyph; a bar under the best
// 2 hour ride (bestStart, -1 = none) and below it in large type when to go (leave: LEAVE_*)
void renderRideHoursView(Adafruit_SSD1306 &display, const char* ratings, size_t count, int firstHour, int bestStart,
                         int leave, int leaveHour, bool nl) {
    const int colW = 16;
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextSize(1);
    if (count > 8) count = 8;
    if (count == 0) {
        display.setCursor(nl ? 22 : 16, 28);
        display.print(nl ? "Geen verwachting" : "No hourly data");
        return;
    }
    char buf[16];
    for (size_t i = 0; i < count; i++) {
        int x = (int)i * colW;
        snprintf(buf, sizeof(buf), "%d", (firstHour + (int)i) % 24);
        display.setCursor(x + (colW - ((int)strlen(buf) * 6 - 1)) / 2, 1);
        display.print(buf);
        drawRatingGlyph(display, x + colW / 2, 23, ratings[i]);
    }
    display.drawFastHLine(2, 10, colW - 4, SSD1306_WHITE);              // underline: now
    if (bestStart >= 0 && bestStart + 1 < (int)count) {
        display.fillRect(bestStart * colW + 2, 34, 2 * colW - 4, 3, SSD1306_WHITE);   // the best 2 hour ride
    }
    display.drawFastHLine(0, 40, 128, SSD1306_WHITE);

    const char* text = nullptr;
    if (leave == LEAVE_NOW) {
        text = nl ? "Ga nu" : "Go now";
    } else if (leave == LEAVE_AT) {
        snprintf(buf, sizeof(buf), nl ? "Ga %02d:00" : "Go %02d:00", leaveHour % 24);
        text = buf;
    } else if (leave == LEAVE_NO_RIDE) {
        text = nl ? "Geen rit" : "No ride";
    }
    if (text) {
        display.setTextSize(2);
        int w = (int)strlen(text) * 12 - 2;
        if (w > 128) {                                                   // too long for large type
            display.setTextSize(1);
            w = (int)strlen(text) * 6 - 1;
            display.setCursor((128 - w) / 2, 49);
        } else {
            display.setCursor((128 - w) / 2, 45);
        }
        display.print(text);
    }
}

// ---- The lucky cat (maneki-neko) -------------------------------------------------------------------

// A thick, rounded stroke from (x0, y0) to (x1, y1): discs of radius r along the line
static void drawThickLine(Adafruit_SSD1306 &d, int x0, int y0, int x1, int y1, int r, uint16_t color) {
    int steps = max(abs(x1 - x0), abs(y1 - y0));
    for (int i = 0; i <= steps; i++) {
        int x = x0 + (steps ? (x1 - x0) * i / steps : 0), y = y0 + (steps ? (y1 - y0) * i / steps : 0);
        d.fillCircle(x, y, r, color);
    }
}

// The beckoning cat: sitting, eyes closed in a smile, a coin in one paw and the other paw beckoning; the
// temperature on the right. frame: 15 per second; the paw beckons about once a second.
void renderLuckyCatView(Adafruit_SSD1306 &d, unsigned long frame, int temp, bool hasTemp) {
    d.clearDisplay();
    const int cx = 52;

    // Body and collar with its bell
    d.fillRoundRect(cx - 18, 32, 36, 32, 10, SSD1306_WHITE);
    d.fillRect(cx - 15, 36, 30, 3, SSD1306_BLACK);
    d.fillCircle(cx, 41, 3, SSD1306_WHITE);
    d.drawCircle(cx, 41, 3, SSD1306_BLACK);
    d.drawPixel(cx, 42, SSD1306_BLACK);

    // Head with ears
    d.fillTriangle(cx - 14, 12, cx - 15, 1, cx - 4, 8, SSD1306_WHITE);
    d.fillTriangle(cx + 14, 12, cx + 15, 1, cx + 4, 8, SSD1306_WHITE);
    d.fillTriangle(cx - 12, 9, cx - 13, 4, cx - 8, 8, SSD1306_BLACK);    // inside of the ears
    d.fillTriangle(cx + 12, 9, cx + 13, 4, cx + 8, 8, SSD1306_BLACK);
    d.fillCircle(cx, 20, 15, SSD1306_WHITE);
    d.drawFastHLine(cx - 13, 35, 27, SSD1306_BLACK);                    // chin over the collar

    // Face: eyes closed in a smile, nose, mouth and whiskers (black on the face, white beside it)
    d.drawCircleHelper(cx - 6, 21, 3, 1 | 2, SSD1306_BLACK);
    d.drawCircleHelper(cx + 6, 21, 3, 1 | 2, SSD1306_BLACK);
    d.fillTriangle(cx - 2, 24, cx + 2, 24, cx, 26, SSD1306_BLACK);
    d.drawPixel(cx - 2, 28, SSD1306_BLACK);
    d.drawPixel(cx - 1, 29, SSD1306_BLACK);
    d.drawPixel(cx, 28, SSD1306_BLACK);
    d.drawPixel(cx + 1, 29, SSD1306_BLACK);
    d.drawPixel(cx + 2, 28, SSD1306_BLACK);
    for (int s = -1; s <= 1; s += 2) {
        for (int k = 0; k < 2; k++) {
            int y0 = 25 + k * 3, y1 = 23 + k * 6;
            d.drawLine(cx + s * 9, y0, cx + s * 21, y1, SSD1306_INVERSE);
        }
    }

    // The coin (koban) in the lower paw
    d.fillRoundRect(cx + 5, 44, 11, 17, 5, SSD1306_BLACK);
    d.drawRoundRect(cx + 6, 45, 9, 15, 4, SSD1306_WHITE);
    for (int y = 49; y <= 55; y += 3) d.drawFastHLine(cx + 8, y, 5, SSD1306_WHITE);
    d.fillCircle(cx + 7, 56, 4, SSD1306_WHITE);
    d.drawCircle(cx + 7, 56, 4, SSD1306_BLACK);

    // The raised paw beckons: it tips towards you and back up, and sways a little towards the face as it
    // comes. Seen from the front the forearm then looks shorter and the paw comes down and a little larger
    // (nearer), turning its pads to you.
    static const uint8_t TIP[16] = { 0, 4, 14, 28, 42, 54, 62, 66, 64, 56, 44, 30, 18, 8, 2, 0 };   // degrees
    float tip = (float)TIP[frame % 16] * 0.0174533f;
    float sway = sinf(tip) * 0.17f;                                       // up to ~10 degrees sideways
    const int ex = cx - 23, ey = 42, len = 23;                            // the elbow, beside the body
    float reach = cosf(tip) * len;                                        // the forearm as seen from the front
    int px = ex + (int)lroundf(sinf(sway) * reach), py = ey - (int)lroundf(cosf(sway) * reach);
    int pr = 6 + (int)lroundf(sinf(tip) * 2);                             // nearer: larger
    drawThickLine(d, cx - 18, 46, ex, ey, 3, SSD1306_WHITE);              // upper arm against the body
    drawThickLine(d, ex, ey, px, py, 5, SSD1306_BLACK);                   // a black edge where it crosses the head
    drawThickLine(d, ex, ey, px, py, 4, SSD1306_WHITE);
    d.fillCircle(px, py, pr + 1, SSD1306_BLACK);
    d.fillCircle(px, py, pr, SSD1306_WHITE);
    // The paw turns gradually: the toe lines on its back shrink away as the pads come into view and grow
    float turn = sinf(tip);                                               // 0 upright .. ~0.9 tipped forward
    int back = (int)lroundf(3.0f * (1.0f - turn / 0.45f));                // toe lines: 3 px .. gone
    for (int t = -1; t <= 1 && back > 0; t += 2) d.drawFastVLine(px + t * 2, py - pr + 1, back, SSD1306_BLACK);
    if (turn > 0.3f) {
        int bean = turn > 0.75f ? 2 : (turn > 0.55f ? 1 : 0);             // the big pad grows...
        if (bean == 2) d.fillCircle(px, py + 2, 2, SSD1306_BLACK);
        else if (bean == 1) d.fillRect(px - 1, py + 1, 3, 2, SSD1306_BLACK);
        else d.drawPixel(px, py + 2, SSD1306_BLACK);
        if (bean == 2) d.drawFastHLine(px - 3, py + 3, 7, SSD1306_BLACK);
        int toe = turn > 0.6f ? 2 : 1;                                    // ...and the toe beans with it
        for (int t = -1; t <= 1; t++) {
            int tx = px + t * 3, ty = py - 2 - (t == 0 ? 1 : 0);
            d.fillRect(tx, ty, toe, toe, SSD1306_BLACK);
        }
    }

    // Sparkles beside the paw, twinkling
    static const int8_t SPARK[3][2] = { { -40, 6 }, { -46, 22 }, { -38, 36 } };   // from cx
    for (int i = 0; i < 3; i++) {
        if (((frame / 4) + i) % 3 == 0) continue;
        int sx = cx + SPARK[i][0], sy = SPARK[i][1], r = ((frame / 4) + i) % 3 == 1 ? 2 : 3;
        d.drawFastHLine(sx - r, sy, 2 * r + 1, SSD1306_WHITE);
        d.drawFastVLine(sx, sy - r, 2 * r + 1, SSD1306_WHITE);
    }

    // The temperature, large, in the free right part (x 78-127)
    if (hasTemp) {
        char buf[8];
        snprintf(buf, sizeof(buf), "%d", temp);
        int size = strlen(buf) <= 2 ? 3 : 2;                              // -12 or 100 need the smaller type
        int w = (int)strlen(buf) * 6 * size - size + 2 + 2 * size;        // digits, a gap and the degree sign
        int x = 78 + (50 - w) / 2, y = 32 - 4 * size;
        d.setTextColor(SSD1306_WHITE);
        d.setTextSize(size);
        d.setCursor(x, y);
        d.print(buf);
        int dx = x + (int)strlen(buf) * 6 * size - size + 2 + size;       // the degree sign: a small ring
        d.drawCircle(dx, y + size, size, SSD1306_WHITE);
        if (size == 3) d.drawCircle(dx, y + size, size - 1, SSD1306_WHITE);
    }
}

// Render weekly matrix — full-screen 7-column AM/PM grid, first column is today
void renderWeeklyMatrix(Adafruit_SSD1306 &display, const char weekAM[7], const char weekPM[7], uint8_t startDow, int bestDay,
                        bool nl) {
    static const char LETTERS_EN[7] = { 'S', 'M', 'T', 'W', 'T', 'F', 'S' };   // Sunday first
    static const char LETTERS_NL[7] = { 'Z', 'M', 'D', 'W', 'D', 'V', 'Z' };   // zondag, maandag, ...
    const char *dayLetters = nl ? LETTERS_NL : LETTERS_EN;
    const int labelW = 16, colW = 16;

    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    // Day headers (today underlined, best day in inverse video)
    for (int i = 0; i < 7; i++) {
        int x = labelW + i * colW + colW / 2 - 3;
        bool best = (i == bestDay);
        if (best) {
            display.fillRect(labelW + i * colW, 0, colW, 11, SSD1306_WHITE);
        }
        display.setTextColor(best ? SSD1306_BLACK : SSD1306_WHITE);
        display.setCursor(x, 1);
        display.print(dayLetters[(startDow + i) % 7]);
    }
    display.setTextColor(SSD1306_WHITE);
    display.drawFastHLine(labelW + 2, 10, colW - 4, bestDay == 0 ? SSD1306_BLACK : SSD1306_WHITE);   // underline today
    display.drawFastHLine(0, 12, 128, SSD1306_WHITE);

    // Row labels
    display.setCursor(1, 24);
    display.print("AM");
    display.setCursor(1, 49);
    display.print("PM");
    display.drawFastHLine(0, 38, 128, SSD1306_WHITE);

    // Ride badges
    for (int i = 0; i < 7; i++) {
        int cx = labelW + i * colW + colW / 2;
        drawRatingGlyph(display, cx, 26, weekAM[i]);
        drawRatingGlyph(display, cx, 51, weekPM[i]);
    }
}

// Render primary view — full composite display (caller flushes with showFrame())
void renderPrimaryView(Adafruit_SSD1306 &display, char badgeType, bool isNight, int weatherCondition, int intensity, int windSpeed, const char *tempStr, char trendArrow, float precipMm) {
    // Clear the display first
    display.clearDisplay();
    
    // Left half: drawGiantBadge(badgeType)
    drawGiantBadge(display, badgeType);
    
    // Draw divider line
    display.drawLine(64, 0, 64, 63, SSD1306_WHITE);
    
    // Right half: the scene with temperature, sun or moon and weather effects
    renderSkylineCard(display, isNight, weatherCondition, intensity, windSpeed, tempStr, trendArrow);
    
    // Wind and precipitation text on the street band of the scene
    renderBottomCard(display, weatherCondition, windSpeed, precipMm, isNight);
}

// Render loading view — rotating badge circle and status text
void renderLoadingView(Adafruit_SSD1306 &display, const char* line1, const char* line2, unsigned long timeMs,
                       const char* footer) {
    display.clearDisplay();

    // Draw rotating badge circle (smaller with a footer under it)
    int cx = 32, cy = footer ? 26 : 32, rOuter = footer ? 22 : 28;
    // 1 full rotation per second (360 degrees / 1000 ms)
    int startAngle = (timeMs % 1000) * 360 / 1000;
    int endAngle = startAngle + 270; // 270 degree arc

    // Sine/cosine table in 4 degree steps (x256), built once: float trig per pixel is slow
    static int16_t cosTable[90], sinTable[90];
    static bool tablesReady = false;
    if (!tablesReady) {
        for (int i = 0; i < 90; i++) {
            float rad = i * 4 * 3.14159f / 180.0f;
            cosTable[i] = (int16_t)(cos(rad) * 256);
            sinTable[i] = (int16_t)(sin(rad) * 256);
        }
        tablesReady = true;
    }

    for (int r = rOuter; r >= rOuter - 2; r--) {
        for (int angle = startAngle; angle < endAngle; angle += 4) {
            int i = (angle % 360) / 4;
            display.drawPixel(cx + ((r * cosTable[i]) >> 8), cy + ((r * sinTable[i]) >> 8), SSD1306_WHITE);
        }
    }

    // Draw divider line
    display.drawLine(64, 0, 64, footer ? 50 : 63, SSD1306_WHITE);

    // Draw status text on the right
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    if (line1) {
        display.setCursor(68, footer ? 18 : 24);
        display.print(line1);
    }
    if (line2) {
        display.setCursor(68, footer ? 30 : 36);
        display.print(line2);
    }

    // Footer across the bottom: the device's address, centred (cut to the screen width if it is very long)
    if (footer) {
        char buf[22];
        snprintf(buf, sizeof(buf), "%s", footer);
        int w = (int)strlen(buf) * 6 - 1;
        display.setCursor(w < 128 ? (128 - w) / 2 : 0, 55);
        display.print(buf);
    }
}

// Render setup AP instructions — full 128x64 text screen
void renderApInfoView(Adafruit_SSD1306 &display, const char* ssid, const char* password, const char* ip) {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setCursor(0, 0);
    display.print("Setup: join WiFi");
    display.setCursor(0, 14);
    display.print(ssid);
    display.setCursor(0, 26);
    display.print("pw ");
    display.print(password);
    display.setCursor(0, 40);
    display.print("then open");
    display.setCursor(0, 52);
    display.print(ip);
}

// Eight text rows: allow two for the address and three for a maximum-length password.
void renderConnectedInfoView(Adafruit_SSD1306 &display, const char* address, const char* password,
                             const char* location) {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);
    display.setTextWrap(true);
    display.setCursor(0, 0);
    display.print("WiFi connected");
    display.setCursor(0, 8);
    display.print(address);
    display.setCursor(0, 24);
    display.print("Setup / admin PW:");
    display.setCursor(0, 32);
    display.print(password);
    display.setCursor(0, 56);
    char line[22];
    snprintf(line, sizeof(line), "Loc: %s", location);
    if (strlen(location) > 16) memcpy(line + 18, "...", 3);
    display.print(line);
    display.setTextWrap(false);   // other views draw into fixed columns
}

// Centre a short number in a column of width w starting at x
static void printCentered(Adafruit_SSD1306 &display, int x, int w, int y, const char* text) {
    int textW = (int)strlen(text) * 6 - 1;
    display.setCursor(x + (w - textW) / 2, y);
    display.print(text);
}

// Render the next hours as a strip of columns. A label column on the left names the rows:
// h (hour), degree C, mm (rain amount, solid bar), % (chance of rain, dotted line), kmh (gusts).
void renderHourlyView(Adafruit_SSD1306 &display, const HourSlice* hours, size_t count, int firstHour,
                      int leave, int leaveHour, int updHour, int updMinute, bool nl) {
    display.clearDisplay();
    display.setTextSize(1);
    display.setTextColor(SSD1306_WHITE);

    if (count == 0) {
        display.setCursor(16, 28);
        display.print("No hourly data");
        return;
    }

    const int labelW = 20, colW = 18, barBottom = 44, barMax = 24;

    // Row labels
    display.setCursor(0, 0);
    display.print("h");
    display.drawRect(0, 10, 3, 3, SSD1306_WHITE);             // degree sign
    display.setCursor(5, 10);
    display.print("C");
    display.setCursor(0, 21);
    display.print("mm");
    display.fillRect(14, 22, 4, 6, SSD1306_WHITE);            // sample bar
    display.setCursor(0, 32);
    display.print("%");
    for (int dx = 8; dx <= 16; dx += 2) {
        display.drawPixel(dx, 35, SSD1306_WHITE);             // sample dotted line
    }
    display.setCursor(0, 47);
    display.print("kmh");

    size_t cols = count < 6 ? count : 6;
    char buf[20];
    for (size_t i = 0; i < cols; i++) {
        const HourSlice& h = hours[i];
        int x = labelW + (int)i * colW;

        snprintf(buf, sizeof(buf), "%02d", (firstHour + (int)i) % 24);
        printCentered(display, x, colW, 0, buf);

        if (!h.valid) {
            printCentered(display, x, colW, 22, "--");
            continue;
        }
        snprintf(buf, sizeof(buf), "%d", h.tempC);
        printCentered(display, x, colW, 10, buf);

        // Rain: bar for the amount, dotted line at the chance of rain
        if (h.rainTenthMm > 0) {
            int barH = 2 + (int)h.rainTenthMm * 6 / 10;
            if (barH > barMax) barH = barMax;
            display.fillRect(x + 5, barBottom - barH + 1, 8, barH, SSD1306_WHITE);
        }
        if (h.rainProb != 255 && h.rainProb > 0) {
            int y = barBottom - (int)h.rainProb * barMax / 100;
            for (int dx = 2; dx <= 16; dx += 2) {
                display.drawPixel(x + dx, y, SSD1306_WHITE);
            }
        }

        snprintf(buf, sizeof(buf), "%d", h.gustKmh);
        printCentered(display, x, colW, 47, buf);
    }
    display.drawFastHLine(0, barBottom + 1, 128, SSD1306_WHITE);

    // Footer: best time to leave, time of the last update
    display.setCursor(0, 57);
    if (leave == LEAVE_NOW) {
        display.print(nl ? "Vertrek nu" : "Leave now");
    } else if (leave == LEAVE_AT) {
        snprintf(buf, sizeof(buf), nl ? "Beste %02d:00" : "Best %02d:00", leaveHour % 24);
        display.print(buf);
    } else if (leave == LEAVE_NO_RIDE) {
        display.print(nl ? "Niet rijden" : "No good ride");   // every window ahead is "don't ride"
    }
    if (updHour >= 0) {
        snprintf(buf, sizeof(buf), "upd %02d:%02d", updHour % 24, updMinute % 60);
        display.setCursor(128 - (int)strlen(buf) * 6 + 1, 57);
        display.print(buf);
    }
}

// Status marks in the free corners of the primary view's left half
void renderStatusMarks(Adafruit_SSD1306 &display, bool showTomorrow, int wifiBars) {
    if (showTomorrow) {
        display.setTextSize(1);
        display.setTextColor(SSD1306_WHITE);
        display.setCursor(0, 57);
        display.print("TMR");
    }
    if (wifiBars < 0) {
        // Not connected: a small cross where the bars would be
        display.drawLine(55, 57, 61, 63, SSD1306_WHITE);
        display.drawLine(61, 57, 55, 63, SSD1306_WHITE);
        return;
    }
    for (int i = 0; i < 4; i++) {
        int x = 51 + i * 3;
        int h = 2 + i * 2;
        if (i < wifiBars) {
            display.fillRect(x, 64 - h, 2, h, SSD1306_WHITE);
        } else {
            display.drawPixel(x, 63, SSD1306_WHITE);
        }
    }
}

// ---- Kids variant: the day in three parts --------------------------------------------------------
// Two screens with the same layout: three columns of 42 px for the next three parts of the day (morning,
// afternoon, evening; the current one first). Each column has the time-of-day symbol at the top, then an
// outfit (clothes screen) or a weather picture with the part's temperature (weather screen). Dots under a
// column mark "now"; a dotted line with a bed marks the night between today and tomorrow.

#define KIDS_COL_W     42
#define KIDS_COL_STEP  43

// Draws artwork designed in its own coordinates scaled by k into the box at (ox, oy). Only the primitives
// the outfits use; thin details stay 1 px wide.
struct ScaledCanvas {
    Adafruit_SSD1306 &d;
    float k;
    int ox, oy;
    int X(int x) const { return k == 1.0f ? ox + x : ox + (int)lroundf(x * k); }
    int Y(int y) const { return k == 1.0f ? oy + y : oy + (int)lroundf(y * k); }
    int R(int r) const { if (k == 1.0f) return r; int rr = (int)lroundf(r * k); return rr < 1 ? 1 : rr; }
    bool getPixel(int x, int y) const { return d.getPixel(X(x), Y(y)); }
    void drawPixel(int x, int y, uint16_t c) { d.drawPixel(X(x), Y(y), c); }
    void fillRect(int x, int y, int w, int h, uint16_t c) {
        if (w <= 0 || h <= 0) return;
        int x0 = X(x), y0 = Y(y), x1 = X(x + w), y1 = Y(y + h);
        d.fillRect(x0, y0, x1 > x0 ? x1 - x0 : 1, y1 > y0 ? y1 - y0 : 1, c);
    }
    void drawFastHLine(int x, int y, int w, uint16_t c) { if (w <= 0) return; int x0 = X(x), x1 = X(x + w); d.drawFastHLine(x0, Y(y), x1 > x0 ? x1 - x0 : 1, c); }
    void drawFastVLine(int x, int y, int h, uint16_t c) { if (h <= 0) return; int y0 = Y(y), y1 = Y(y + h); d.drawFastVLine(X(x), y0, y1 > y0 ? y1 - y0 : 1, c); }
    void drawLine(int x0, int y0, int x1, int y1, uint16_t c) { d.drawLine(X(x0), Y(y0), X(x1), Y(y1), c); }
    void fillTriangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t c) {
        d.fillTriangle(X(x0), Y(y0), X(x1), Y(y1), X(x2), Y(y2), c);
    }
    void fillCircle(int x, int y, int r, uint16_t c) { d.fillCircle(X(x), Y(y), R(r), c); }
    void drawCircle(int x, int y, int r, uint16_t c) { d.drawCircle(X(x), Y(y), R(r), c); }
    void drawCircleHelper(int x, int y, int r, uint8_t corner, uint16_t c) {
        d.drawCircleHelper(X(x), Y(y), R(r), corner, c);
    }
};
static ScaledCanvas unscaled(Adafruit_SSD1306 &d) { return ScaledCanvas{ d, 1.0f, 0, 0 }; }

// Filled convex quadrilateral
static void fillQuad(ScaledCanvas &d, int x0, int y0, int x1, int y1, int x2, int y2, int x3, int y3) {
    d.fillTriangle(x0, y0, x1, y1, x2, y2, SSD1306_WHITE);
    d.fillTriangle(x0, y0, x2, y2, x3, y3, SSD1306_WHITE);
}

// T-shirt silhouette. Coordinates are given for a 48x30 box and scaled by num/den.
static void drawShirt(ScaledCanvas &d, int ox, int oy, int num, int den) {
    #define SX(v) (ox + (v) * num / den)
    #define SY(v) (oy + (v) * num / den)
    d.fillRect(SX(12), SY(1), SX(36) - SX(12), SY(30) - SY(1), SSD1306_WHITE);
    fillQuad(d, SX(13), SY(1), SX(0), SY(9), SX(5), SY(17), SX(13), SY(12));
    fillQuad(d, SX(35), SY(1), SX(48), SY(9), SX(43), SY(17), SX(35), SY(12));
    d.fillTriangle(SX(19), SY(0), SX(29), SY(0), SX(24), SY(8), SSD1306_BLACK);   // neck
    #undef SX
    #undef SY
}

// Shorts silhouette, 34 wide and `h` tall
static void drawShorts(ScaledCanvas &d, int ox, int oy, int h) {
    d.fillRect(ox, oy, 34, h, SSD1306_WHITE);
    d.fillTriangle(ox + 17, oy + h / 2 - 1, ox + 13, oy + h, ox + 21, oy + h, SSD1306_BLACK);   // between the legs
    d.drawFastHLine(ox, oy + 3, 34, SSD1306_BLACK);                                          // waistband
}

// Long-sleeved garment, 56 wide: body `len` tall, sleeves ending about 10 px above the hem
static void drawLongSleeved(ScaledCanvas &d, int ox, int oy, int len) {
    d.fillRect(ox + 14, oy + 1, 28, len, SSD1306_WHITE);
    fillQuad(d, ox + 15, oy + 1, ox + 6, oy + 6, ox + 1, oy + len - 10, ox + 9, oy + len - 8);
    fillQuad(d, ox + 41, oy + 1, ox + 50, oy + 6, ox + 55, oy + len - 10, ox + 47, oy + len - 8);
}

// Sweater: V neck, ribbed hem and cuffs, 56x52
static void drawSweater(ScaledCanvas &d, int ox, int oy) {
    drawLongSleeved(d, ox, oy, 50);
    d.fillTriangle(ox + 22, oy, ox + 34, oy, ox + 28, oy + 8, SSD1306_BLACK);     // neck
    d.drawFastHLine(ox + 14, oy + 45, 28, SSD1306_BLACK);                          // hem
    d.drawLine(ox + 1, oy + 36, ox + 8, oy + 38, SSD1306_BLACK);                   // cuffs
    d.drawLine(ox + 55, oy + 36, ox + 48, oy + 38, SSD1306_BLACK);
}

// Sun cap with the peak to the right, centred on cx, top at oy (about 22x9)
static void drawCap(ScaledCanvas &d, int cx, int oy) {
    d.fillCircle(cx, oy + 8, 8, SSD1306_WHITE);
    d.fillRect(cx - 9, oy + 9, 19, 8, SSD1306_BLACK);           // keep the top half: the crown
    d.fillRect(cx, oy + 7, 14, 2, SSD1306_WHITE);                // peak
    d.drawPixel(cx, oy, SSD1306_BLACK);                          // button on top
}

// Knitted hat with a pompom, centred on cx, top at oy (about 22x15)
static void drawBeanie(ScaledCanvas &d, int cx, int oy) {
    d.fillCircle(cx, oy + 13, 10, SSD1306_WHITE);
    d.fillRect(cx - 11, oy + 14, 23, 11, SSD1306_BLACK);        // keep the dome
    d.fillRect(cx - 11, oy + 10, 23, 5, SSD1306_WHITE);          // turned-up rim
    d.drawFastHLine(cx - 11, oy + 12, 23, SSD1306_BLACK);
    d.fillCircle(cx, oy + 2, 3, SSD1306_WHITE);                  // pompom
}

// Hooded rain coat with buttons, and rain boots, 56x64
static void drawRainOutfit(ScaledCanvas &d, int ox, int oy) {
    drawLongSleeved(d, ox, oy + 12, 40);
    d.fillCircle(ox + 28, oy + 8, 9, SSD1306_WHITE);             // hood
    d.fillCircle(ox + 28, oy + 10, 5, SSD1306_BLACK);            // face opening
    d.drawFastVLine(ox + 28, oy + 18, 35, SSD1306_BLACK);        // front opening
    for (int y = 22; y <= 44; y += 8) d.fillRect(ox + 31, oy + y, 2, 2, SSD1306_BLACK);   // buttons
    d.fillRect(ox + 15, oy + 55, 9, 9, SSD1306_WHITE);           // boots, toes outwards
    d.fillRect(ox + 10, oy + 60, 6, 4, SSD1306_WHITE);
    d.fillRect(ox + 32, oy + 55, 9, 9, SSD1306_WHITE);
    d.fillRect(ox + 40, oy + 60, 6, 4, SSD1306_WHITE);
    d.drawFastHLine(ox + 15, oy + 57, 9, SSD1306_BLACK);
    d.drawFastHLine(ox + 32, oy + 57, 9, SSD1306_BLACK);
}

// Padded winter coat with a zip and a scarf, 56x64; `freezing` adds a knitted hat and mittens
static void drawWinterOutfit(ScaledCanvas &d, int ox, int oy, bool freezing) {
    if (freezing) drawBeanie(d, ox + 28, oy);
    drawLongSleeved(d, ox, oy + 16, 47);
    for (int y = 27; y <= 54; y += 9) d.drawFastHLine(ox, oy + y, 56, SSD1306_BLACK);   // padding
    d.drawFastVLine(ox + 28, oy + 17, 47, SSD1306_BLACK);                               // zip
    d.fillRect(ox + 15, oy + 16, 26, 8, SSD1306_BLACK);          // scarf round the neck...
    d.fillRect(ox + 16, oy + 17, 24, 6, SSD1306_WHITE);
    d.fillRect(ox + 31, oy + 22, 8, 17, SSD1306_BLACK);          // ...and its hanging end
    d.fillRect(ox + 32, oy + 23, 6, 15, SSD1306_WHITE);
    d.drawFastHLine(ox + 32, oy + 30, 6, SSD1306_BLACK);
    d.drawFastHLine(ox + 32, oy + 34, 6, SSD1306_BLACK);
    if (!freezing) return;
    for (int side = 0; side < 2; side++) {                        // mittens at the cuffs
        int cx = side ? ox + 51 : ox + 5;
        d.fillCircle(cx, oy + 57, 5, SSD1306_BLACK);
        d.fillCircle(cx, oy + 57, 4, SSD1306_WHITE);
        d.fillRect(side ? cx - 6 : cx + 3, oy + 53, 3, 3, SSD1306_WHITE);   // thumb
    }
}

// One outfit, drawn in the artwork's own 56x64 coordinates
static __attribute__((noinline)) void drawOutfit(ScaledCanvas &d, int ox, int outfit) {
    switch (outfit) {
    case OUTFIT_HOT:
        drawCap(d, ox + 26, 0);
        drawShirt(d, ox + 4, 11, 1, 1);
        drawShorts(d, ox + 11, 43, 21);
        break;
    case OUTFIT_WARM:
        drawShirt(d, ox + 4, 2, 1, 1);
        drawShorts(d, ox + 11, 36, 24);
        break;
    case OUTFIT_COOL:
        drawSweater(d, ox, 6);
        break;
    case OUTFIT_RAIN:
        drawRainOutfit(d, ox, 0);
        break;
    case OUTFIT_COLD:
        drawWinterOutfit(d, ox, 0, false);
        break;
    case OUTFIT_FREEZING:
        drawWinterOutfit(d, ox, 0, true);
        break;
    default:   // OUTFIT_MILD
        drawShirt(d, ox, 14, 7, 6);
        break;
    }
}

// ---- Small weather pictures (about 28x26, in the band y 17..42) ---------------------------------------

// Cloud, about 28x17, centred on cx; `grow` fattens it (drawn in black first to cut it out of what is behind)
static void drawSmallCloud(ScaledCanvas &d, int cx, int oy, int grow, uint16_t color) {
    int ox = cx - 14;
    d.fillCircle(ox + 7, oy + 11, 5 + grow, color);
    d.fillCircle(ox + 14, oy + 7, 7 + grow, color);
    d.fillCircle(ox + 21, oy + 11, 5 + grow, color);
    d.fillRect(ox + 7 - grow, oy + 11, 15 + 2 * grow, 6 + grow, color);
}

static void drawSmallSun(ScaledCanvas &d, int cx, int cy, int r) {
    d.fillCircle(cx, cy, r, SSD1306_WHITE);
    static const int8_t dir[8][2] = { {1,0}, {1,1}, {0,1}, {-1,1}, {-1,0}, {-1,-1}, {0,-1}, {1,-1} };
    for (int i = 0; i < 8; i++) {
        int dx = dir[i][0], dy = dir[i][1];
        int a = r + 2, b = r + 5;
        if (dx && dy) { a = a * 7 / 10; b = b * 7 / 10; }
        d.drawLine(cx + dx * a, cy + dy * a, cx + dx * b, cy + dy * b, SSD1306_WHITE);
    }
}

static void drawSmallMoon(ScaledCanvas &d, int cx, int cy, int r) {
    d.fillCircle(cx, cy, r, SSD1306_WHITE);
    d.fillCircle(cx + r * 2 / 5, cy - r / 4, r * 5 / 6, SSD1306_BLACK);   // bite out of it: a crescent
}

// Sun half under the horizon, centred on cx with the horizon at hy: the sun setting
static void drawSettingSun(ScaledCanvas &d, int cx, int hy, int r, int horizonHalf) {
    d.fillCircle(cx, hy, r, SSD1306_WHITE);
    d.fillRect(cx - r - 1, hy + 1, 2 * r + 3, r + 1, SSD1306_BLACK);   // the part below the horizon
    static const int8_t dir[5][2] = { {1,0}, {1,-1}, {0,-1}, {-1,-1}, {-1,0} };
    for (int i = 0; i < 5; i++) {
        int dx = dir[i][0], dy = dir[i][1];
        int a = r + 2, b = r + 5;
        if (dx && dy) { a = a * 7 / 10; b = b * 7 / 10; }
        d.drawLine(cx + dx * a, hy + dy * a, cx + dx * b, hy + dy * b, SSD1306_WHITE);
    }
    d.drawFastHLine(cx - horizonHalf, hy + 2, 2 * horizonHalf + 1, SSD1306_WHITE);
}

// The sky light of a clear picture: sun, setting sun or moon
static void drawSmallSky(ScaledCanvas &d, int cx, int cy, int r, int light) {
    if (light == KIDS_LIGHT_DARK) drawSmallMoon(d, cx, cy, r + r / 2);
    else if (light == KIDS_LIGHT_DUSK) drawSettingSun(d, cx, cy + r, r + 1, r + 6);
    else drawSmallSun(d, cx, cy, r);
}

// Rain or snow falling from a small cloud onto the column's number, animated by `frame` (15 per second).
// `level` (KIDS_PRECIP_*) sets how many drops or flakes there are and how fast they fall. Drops splash on the
// top edge of the number (x numLeft..numRight) and vanish beside it; flakes melt into it. Rain that starts at
// frame startFrame only has the drops that left the cloud since then; rain that stopped at stopFrame only the
// ones still on their way down (-1: none of that).
static void drawSmallPrecip(ScaledCanvas &d, int cx, bool snow, int level, unsigned long frame, int numLeft,
                            int numRight, int xmin = 0, int xmax = 127, long startFrame = -1, long stopFrame = -1,
                            int ground = 44) {
    static const uint8_t DROPS[4] = { 2, 3, 5, 7 }, FLAKES[4] = { 2, 3, 4, 6 };
    static const uint8_t DROP_SPEED[4] = { 1, 2, 2, 3 };   // px per frame
    static const uint8_t DROP_LEN[4] = { 2, 2, 3, 3 };
    const int top = 34;                                    // under the cloud, just above the number (y 45)
    const unsigned fall = (unsigned)(ground - top + 1);
    if (level < 0 || level > 3) level = 0;
    unsigned n = snow ? FLAKES[level] : DROPS[level];
    auto stepsAt = [&](unsigned long f) -> unsigned long {
        return snow ? (level >= KIDS_PRECIP_HEAVY ? f : f / 2) : f * DROP_SPEED[level];
    };
    unsigned long steps = stepsAt(frame);
    // Against what is behind: white on the night sky, black over the moon or the sun
    auto dot = [&](int x, int y) { d.drawPixel(x, y, d.getPixel(x, y) ? SSD1306_BLACK : SSD1306_WHITE); };
    for (unsigned k = 0; k < n; k++) {
        unsigned long t = steps + k * fall * 7 / n;        // every drop on its own cycle
        unsigned cycle = (unsigned)(t / fall), pos = (unsigned)(t % fall);
        long left = (long)steps - (long)pos;               // when this drop left the cloud
        if (startFrame >= 0 && left < (long)stepsAt((unsigned long)startFrame)) continue;
        if (stopFrame >= 0 && left >= (long)stepsAt((unsigned long)stopFrame)) continue;
        int x = cx - 11 + (int)((k * 7 + cycle * 5 + k * cycle * 3) % 23);   // a new place every cycle
        int y = top + (int)pos;
        if (x - 2 < xmin || x + 2 > xmax) continue;        // under a cloud gliding past the column's edge
        if (snow) {
            if (y < top + 1 || y > ground - 1) continue;   // still in the cloud, or melted into the number
            int fx = x + (int)((cycle + pos / 3) % 2);     // drifting a little
            dot(fx - 1, y);
            dot(fx, y);
            dot(fx + 1, y);
            dot(fx, y - 1);
            dot(fx, y + 1);
            continue;
        }
        if (pos + DROP_SPEED[level] >= fall) {             // landing
            if (x >= numLeft && x <= numRight) {
                dot(x - 1, ground - 1);
                dot(x + 1, ground - 1);
                dot(x - 2, ground);
                dot(x + 2, ground);
            }
            continue;
        }
        for (int j = 0; j < DROP_LEN[level] && y - j >= top; j++) dot(x, y - j);
    }
}

// Fog: three bands of mist under the big cloud at cx, where the rain would fall, cut off outside xmin..xmax.
// The mist hides what is behind it (the lower edge of the sun or moon). `pct` is how much of it there is (100:
// all): as the fog lifts the bands rise into the cloud, the lowest last, and as it forms they sink out of it,
// the way rain leaves its cloud. The black behind the bands shrinks with them, so the sun or moon comes back
// little by little.
static void drawSmallFog(ScaledCanvas &d, int cx, int xmin = 0, int xmax = 127, int pct = 100) {
    const int base = 34, lowest = 42;                    // the cloud's lower edge; the lowest band at 100%
    int lift = (100 - pct) * 9 / 100;                    // 0..9 rows: the lowest band is gone at 9
    if (lowest - lift < base) return;
    int x0 = cx - 14, x1 = cx + 14;
    if (x0 < xmin) x0 = xmin;
    if (x1 > xmax) x1 = xmax;
    if (x1 >= x0) d.fillRect(x0, base, x1 - x0 + 1, lowest - lift - base + 2, SSD1306_BLACK);
    for (int i = 0; i < 3; i++) {
        int y = 36 + i * 3 - lift;
        if (y < base) continue;                          // up in the cloud: hidden by it
        int mid = cx + (i == 1 ? 3 : -2);
        int bx0 = mid - 10, bx1 = mid + 10;
        if (bx0 < xmin) bx0 = xmin;
        if (bx1 > xmax) bx1 = xmax;
        if (bx1 >= bx0) d.drawFastHLine(bx0, y, bx1 - bx0 + 1, SSD1306_WHITE);
    }
}

static __attribute__((noinline)) void drawSmallWeather(ScaledCanvas &d, int cx, int weather, int light, int precip, unsigned long frame,
                                                     int numLeft, int numRight, int xmin = 0, int xmax = 127, int ground = 44) {
    const int y = 17;
    switch (weather) {
    case KIDS_WEATHER_PARTLY:
        drawSmallSky(d, cx - 6, y + 7, 4, light);
        drawSmallCloud(d, cx + 3, y + 8, 1, SSD1306_BLACK);
        drawSmallCloud(d, cx + 3, y + 8, 0, SSD1306_WHITE);
        break;
    // Clouds, fog, rain, a storm and snow: all the same cloud, high enough for the rain and snow to fall
    case KIDS_WEATHER_CLOUDY:
        drawSmallCloud(d, cx, y - 1, 0, SSD1306_WHITE);
        break;
    case KIDS_WEATHER_FOG:
        drawSmallCloud(d, cx, y - 1, 0, SSD1306_WHITE);
        drawSmallFog(d, cx, xmin, xmax);
        break;
    case KIDS_WEATHER_RAIN:
        drawSmallCloud(d, cx, y - 1, 0, SSD1306_WHITE);
        drawSmallPrecip(d, cx, false, precip, frame, numLeft, numRight, xmin, xmax, -1, -1, ground);
        break;
    case KIDS_WEATHER_STORM:
        drawSmallCloud(d, cx, y - 1, 0, SSD1306_WHITE);
        d.fillTriangle(cx - 1, y + 15, cx + 5, y + 15, cx - 3, y + 21, SSD1306_WHITE);   // lightning bolt
        d.fillTriangle(cx - 4, y + 20, cx + 3, y + 20, cx - 4, y + 27, SSD1306_WHITE);
        drawSmallPrecip(d, cx, false, precip, frame, numLeft, numRight, xmin, xmax, -1, -1, ground);
        break;
    case KIDS_WEATHER_SNOW:
        drawSmallCloud(d, cx, y - 1, 0, SSD1306_WHITE);
        drawSmallPrecip(d, cx, true, precip, frame, numLeft, numRight, xmin, xmax, -1, -1, ground);
        break;
    case KIDS_WEATHER_WIND:
        for (int i = 0; i < 3; i++) {
            int yy = y + 5 + i * 7, x0 = cx - 13 + (i == 1 ? 0 : 3), x1 = cx + 7 - (i == 2 ? 5 : 0);
            d.drawFastHLine(x0, yy, x1 - x0, SSD1306_WHITE);
            d.drawCircleHelper(x1, yy - 3, 3, 2 | 4, SSD1306_WHITE);   // curl up and back
        }
        break;
    default:
        drawSmallSky(d, cx, y + 13, 7, light);
    }
}

// ---- The time-lapse of a column ---------------------------------------------------------------------

// A filled circle cut off outside x xmin..xmax
static void fillCircleClipped(ScaledCanvas &d, int cx, int cy, int r, uint16_t color, int xmin, int xmax) {
    for (int dy = -r; dy <= r; dy++) {
        int half = (int)sqrtf((float)(r * r - dy * dy) + 0.5f);
        int x0 = cx - half, x1 = cx + half;
        if (x0 < xmin) x0 = xmin;
        if (x1 > xmax) x1 = xmax;
        if (x1 >= x0) d.fillRect(x0, cy + dy, x1 - x0 + 1, 1, color);
    }
}

// drawSmallCloud cut off outside x xmin..xmax (a cloud gliding past the edge of its column)
static void drawSmallCloudClipped(ScaledCanvas &d, int cx, int oy, int grow, uint16_t color, int xmin, int xmax) {
    int ox = cx - 14;
    fillCircleClipped(d, ox + 7, oy + 11, 5 + grow, color, xmin, xmax);
    fillCircleClipped(d, ox + 14, oy + 7, 7 + grow, color, xmin, xmax);
    fillCircleClipped(d, ox + 21, oy + 11, 5 + grow, color, xmin, xmax);
    int x0 = ox + 7 - grow, x1 = ox + 7 - grow + 15 + 2 * grow - 1;
    if (x0 < xmin) x0 = xmin;
    if (x1 > xmax) x1 = xmax;
    if (x1 >= x0) d.fillRect(x0, oy + 11, x1 - x0 + 1, 6 + grow, color);
}

// Whether (px, py) lies inside drawSmallCloudClipped(cx, oy)'s cloud, at least a pixel in from its edge
static bool cloudCovers(int cx, int oy, int px, int py) {
    int ox = cx - 14;
    auto in = [&](int x, int y, int r) { return (px - x) * (px - x) + (py - y) * (py - y) <= (r - 1) * (r - 1); };
    return in(ox + 7, oy + 11, 5) || in(ox + 14, oy + 7, 7) || in(ox + 21, oy + 11, 5) ||
           (px >= ox + 7 && px <= ox + 21 && py >= oy + 11 && py <= oy + 15);
}

static bool isBigCloud(int weather) {
    return weather == KIDS_WEATHER_CLOUDY || weather == KIDS_WEATHER_FOG || weather == KIDS_WEATHER_RAIN ||
           weather == KIDS_WEATHER_STORM || weather == KIDS_WEATHER_SNOW;
}

// One column of the weather screen at a moment of its time-lapse, drawn in layers so the weather can change
// smoothly: at the back the sun or moon (it stays while clouds pass in front of it), then the small cloud of
// "partly cloudy", then the big cloud with its rain, snow or lightning. In the last moments of an hour the clouds
// of the next hour glide in from the right, and clouds that are not in the next hour glide out to the left, each
// taking its rain along; from the last hour back to the first too, so the loop has no seam.
static __attribute__((noinline)) void drawTimelapse(ScaledCanvas &d, int cx, const KidsColumn &c, unsigned long elapsedMs,
                                                  unsigned long loopMs, int numLeft, int numRight,
                                                  int halfW = KIDS_COL_W / 2, int ground = 44) {
    const int y = 17;
    unsigned long frame = elapsedMs / RAIN_FRAME_INTERVAL;
    unsigned n = c.hours;
    unsigned long hourMs = loopMs / n;
    if (hourMs < KIDS_TIMELAPSE_MIN_HOUR_MS) hourMs = KIDS_TIMELAPSE_MIN_HOUR_MS;
    unsigned long phase = elapsedMs % (hourMs * n);
    unsigned idx = (unsigned)(phase / hourMs), nextIdx = (idx + 1) % n;
    unsigned long within = phase % hourMs;
    int cur = c.hourSky[idx], next = c.hourSky[nextIdx];   // windy hours: their sky, the gusts come on top
    unsigned long glideMs = hourMs / 2 < 900 ? hourMs / 2 : 900;
    int p = within + glideMs >= hourMs ? (int)((within + glideMs - hourMs) * 100 / glideMs) : -1;   // 0..100
    int xmin = cx - halfW, xmax = cx + halfW - 1;

    // The sun or moon, always the big one (unlike the still partly cloudy picture): clouds pass in front of it
    // and it never changes size. None when the column never clears up.
    bool body = false;
    for (unsigned i = 0; i < n; i++) {
        if (c.hourSky[i] == KIDS_WEATHER_CLEAR || c.hourSky[i] == KIDS_WEATHER_PARTLY) body = true;
    }
    // The small cloud of a partly cloudy sky: at the height of the big cloud, over the upper right of the sun or
    // moon, so every cloud moves only sideways
    const int partlyX = cx + 8, partlyTop = y - 1;
    int moonX = 0, moonY = 0, moonR = 0;                // the moon, when it is up
    // A cloud in front of the moon: the moon shines through it, as a dotted crescent in the cloud
    auto cloud = [&](int x, int top) {
        drawSmallCloudClipped(d, x, top, 1, SSD1306_BLACK, xmin, xmax);
        drawSmallCloudClipped(d, x, top, 0, SSD1306_WHITE, xmin, xmax);
        if (moonR == 0) return;
        int br = moonR * 5 / 6, bx = moonR * 2 / 5, by = -moonR / 4;
        for (int dy = -moonR; dy <= moonR; dy++) {
            for (int dx = -moonR; dx <= moonR; dx++) {
                if (dx * dx + dy * dy > moonR * moonR) continue;
                if ((dx - bx) * (dx - bx) + (dy - by) * (dy - by) <= br * br) continue;   // the bite (as drawSmallMoon)
                int px = moonX + dx, py = moonY + dy;
                if (px < xmin || px > xmax || ((px + py) & 1)) continue;
                if (d.getPixel(px, py) && cloudCovers(x, top, px, py)) d.drawPixel(px, py, SSD1306_BLACK);
            }
        }
    };
    if (body) {
        drawSmallSky(d, cx, y + 13, 7, c.light);
        if (c.light == KIDS_LIGHT_DARK) { moonX = cx; moonY = y + 13; moonR = 7 + 7 / 2; }
    }

    // Partly cloudy turning cloudy (or the other way round): its own cloud slides left over the sun (or back),
    // instead of a second cloud gliding in over it. Rain starts once it is there, and stops before it moves.
    bool coverUp = p >= 0 && cur == KIDS_WEATHER_PARTLY && isBigCloud(next);
    bool coverDown = p >= 0 && isBigCloud(cur) && next == KIDS_WEATHER_PARTLY;
    if (coverUp || coverDown) {
        int q = coverUp ? p : 100 - p;                  // 0: where partly cloudy has it, 100: over the sun
        int x = partlyX + (cx - partlyX) * q / 100, top = partlyTop;
        cloud(x, top);
        // Fog turning partly cloudy: the mist lifts while its cloud slides off the sun. (Partly cloudy turning
        // to fog brings no mist yet: it sinks out of the cloud from the hour on.)
        if (coverDown && cur == KIDS_WEATHER_FOG) drawSmallFog(d, x, xmin, xmax, q);
        return;
    }

    // The small cloud of a partly cloudy sky
    int smallX = partlyX;
    bool small = cur == KIDS_WEATHER_PARTLY;
    if (p >= 0 && cur != KIDS_WEATHER_PARTLY && next == KIDS_WEATHER_PARTLY && !isBigCloud(cur)) {
        small = true;                                   // gliding in
        smallX += (100 - p) * 42 / 100;
    } else if (p >= 0 && cur == KIDS_WEATHER_PARTLY && next == KIDS_WEATHER_CLEAR) {
        smallX -= p * 42 / 100;                         // gliding out
    }
    if (small) {
        cloud(smallX, partlyTop);
    }

    // The big cloud, with the rain, snow or lightning of the hour it belongs to
    int bigX = cx, owner = -1;
    if (isBigCloud(cur)) {
        owner = (int)idx;
        if (p >= 0 && !isBigCloud(next)) bigX -= p * 32 / 100;               // gliding out, still raining
    } else if (p >= 0 && isBigCloud(next)) {
        owner = (int)nextIdx;                                                 // gliding in, already raining
        bigX += (100 - p) * 32 / 100;
    }
    if (owner < 0) return;
    int w = c.hourSky[owner];
    cloud(bigX, y - 1);
    if (w == KIDS_WEATHER_STORM && bigX == cx) {
        d.fillTriangle(cx - 1, y + 15, cx + 5, y + 15, cx - 3, y + 21, SSD1306_WHITE);   // lightning bolt
        d.fillTriangle(cx - 4, y + 20, cx + 3, y + 20, cx - 4, y + 27, SSD1306_WHITE);
    }
    // Under a cloud that stays, rain or snow starts with the first drops leaving the cloud at the hour, and when
    // it stops the drops on their way still fall down
    long hourFrame = (long)((elapsedMs - within) / RAIN_FRAME_INTERVAL);
    unsigned prevIdx = (idx + n - 1) % n;
    int prev = c.hourSky[prevIdx];
    bool wet = w == KIDS_WEATHER_RAIN || w == KIDS_WEATHER_STORM || w == KIDS_WEATHER_SNOW;
    bool prevWet = prev == KIDS_WEATHER_RAIN || prev == KIDS_WEATHER_STORM || prev == KIDS_WEATHER_SNOW;
    bool stayed = owner == (int)idx && (isBigCloud(prev) || prev == KIDS_WEATHER_PARTLY);   // the cloud was here
    // Mist glides along with its cloud; under a cloud that stays it sinks out of it at the hour, or rises into it
    int spread = within >= glideMs ? 100 : (int)(within * 100 / glideMs);
    if (w == KIDS_WEATHER_FOG) {
        drawSmallFog(d, bigX, xmin, xmax, stayed && prev != KIDS_WEATHER_FOG ? spread : 100);
    } else if (stayed && prev == KIDS_WEATHER_FOG && spread < 100) {
        drawSmallFog(d, bigX, xmin, xmax, 100 - spread);
    }
    if (wet) {
        bool fresh = stayed && (!prevWet || (prev == KIDS_WEATHER_SNOW) != (w == KIDS_WEATHER_SNOW));
        drawSmallPrecip(d, bigX, w == KIDS_WEATHER_SNOW, c.hourPrecip[owner], frame, numLeft, numRight, xmin, xmax,
                        fresh ? hourFrame : -1, -1, ground);
    }
    if (stayed && prevWet && (!wet || (prev == KIDS_WEATHER_SNOW) != (w == KIDS_WEATHER_SNOW))) {
        drawSmallPrecip(d, bigX, prev == KIDS_WEATHER_SNOW, c.hourPrecip[prevIdx], frame, numLeft, numRight, xmin,
                        xmax, -1, hourFrame, ground);
    }
}

// The gusts of the windy hours in a column's time-lapse, blowing from left to right across its sky. A gust
// that set off in a windy hour blows on to the edge, so the wind comes in and dies down instead of switching.
static void drawTimelapseWind(ScaledCanvas &d, int cx, const KidsColumn &c, unsigned long elapsedMs,
                              unsigned long loopMs, int halfW = KIDS_COL_W / 2) {
    unsigned n = c.hours;
    unsigned long hourMs = loopMs / n;
    if (hourMs < KIDS_TIMELAPSE_MIN_HOUR_MS) hourMs = KIDS_TIMELAPSE_MIN_HOUR_MS;
    const long periodMs = 1600, travelMs = 1400;           // a gust per lane every 1.6 s, across in 1.4 s
    static const uint8_t LANE_Y[3] = { 22, 29, 36 }, LANE_LEN[3] = { 14, 18, 11 };
    static const uint16_t LANE_OFFSET[3] = { 0, 1050, 520 };
    static const int8_t CURL[6][2] = { {0, -4}, {1, -4}, {2, -3}, {2, -2}, {2, -1}, {1, 0} };   // up and back
    int xmin = cx - halfW, xmax = cx + halfW - 1;
    for (int k = 0; k < 3; k++) {
        long t = (long)elapsedMs - LANE_OFFSET[k];
        if (t < 0) continue;
        long launch = t - t % periodMs;                    // when this lane's latest gust set off
        if (t - launch >= travelMs) continue;              // between two gusts
        unsigned hourAtLaunch = (unsigned)(((unsigned long)(launch + LANE_OFFSET[k]) % (hourMs * n)) / hourMs);
        if (c.hourWeather[hourAtLaunch] != KIDS_WEATHER_WIND) continue;
        int len = LANE_LEN[k], y = LANE_Y[k];
        int end = xmin - 3 + (int)((t - launch) * (halfW * 2 + len + 6) / travelMs);   // the head, curl and all
        // A thin black edge first, so the gust shows over a cloud or the sun too
        for (int pass = 0; pass < 2; pass++) {
            uint16_t col = pass == 0 ? SSD1306_BLACK : SSD1306_WHITE;
            auto dot = [&](int x, int yy) {
                if (x < xmin || x > xmax) return;
                if (pass == 0) {
                    d.drawPixel(x, yy - 1, col);
                    d.drawPixel(x, yy + 1, col);
                    if (x - 1 >= xmin) d.drawPixel(x - 1, yy, col);
                    if (x + 1 <= xmax) d.drawPixel(x + 1, yy, col);
                } else {
                    d.drawPixel(x, yy, col);
                }
            };
            for (int x = end - len; x <= end; x++) dot(x, y);
            for (int i = 0; i < 6; i++) dot(end + CURL[i][0], y + CURL[i][1]);
        }
    }
}

bool kidsColumnAnimates(const KidsColumn &c) {
    if (!c.valid) return false;
    for (unsigned i = 0; i < c.hours; i++) {
        int w = c.hourWeather[i];
        if (w == KIDS_WEATHER_RAIN || w == KIDS_WEATHER_STORM || w == KIDS_WEATHER_SNOW || w == KIDS_WEATHER_WIND) {
            return true;                                   // falling, or blowing
        }
        if (w != c.hourWeather[0]) return true;
    }
    return false;
}

// Small open umbrella, about 9x10, its top centre at (x, y)
static void drawUmbrella(Adafruit_SSD1306 &d, int x, int y) {
    d.fillCircle(x, y + 4, 4, SSD1306_WHITE);
    d.fillRect(x - 4, y + 5, 9, 4, SSD1306_BLACK);              // the canopy: the top half
    d.drawPixel(x - 2, y + 4, SSD1306_BLACK);                    // scalloped edge
    d.drawPixel(x + 2, y + 4, SSD1306_BLACK);
    d.drawFastVLine(x, y + 4, 6, SSD1306_WHITE);                 // shaft...
    d.drawPixel(x - 1, y + 9, SSD1306_WHITE);                    // ...and the hooked handle
    d.drawPixel(x - 2, y + 8, SSD1306_WHITE);
}

// ---- Symbols and the strip ------------------------------------------------------------------------

static void drawBed(Adafruit_SSD1306 &d, int bx, int by);

// Plate between a fork and a knife, about 17x11, centred on cx
static void drawPlate(Adafruit_SSD1306 &d, int cx, int y) {
    d.drawCircle(cx, y + 1, 4, SSD1306_WHITE);
    d.drawCircle(cx, y + 1, 2, SSD1306_WHITE);
    d.drawFastVLine(cx - 7, y - 4, 11, SSD1306_WHITE);        // fork: handle...
    d.drawFastVLine(cx - 8, y - 4, 3, SSD1306_WHITE);         // ...and its tines
    d.drawFastVLine(cx - 6, y - 4, 3, SSD1306_WHITE);
    d.drawFastHLine(cx - 8, y - 1, 3, SSD1306_WHITE);
    d.drawFastVLine(cx + 7, y - 4, 11, SSD1306_WHITE);        // knife: handle...
    d.drawFastVLine(cx + 8, y - 4, 5, SSD1306_WHITE);         // ...and its blade
}

// Time-of-day symbol (about 14x13) at the top of a column: morning a rising half sun (arrow up), afternoon a
// small high sun, the sunset evening a setting half sun (arrow down), dinner a plate with a fork and a knife,
// the night a bed
static void drawPartSymbol(Adafruit_SSD1306 &d, int cx, int part, int y = 8) {
    if (part == KIDS_PART_DINNER) {
        drawPlate(d, cx, y - 1);
        return;
    }
    if (part == KIDS_PART_NIGHT) {
        drawBed(d, cx - 7, y - 2);
        return;
    }
    if (part == KIDS_PART_AFTERNOON) {
        d.fillCircle(cx, y, 3, SSD1306_WHITE);
        static const int8_t ray[8][2] = { {6,0}, {4,4}, {0,6}, {-4,4}, {-6,0}, {-4,-4}, {0,-6}, {4,-4} };
        for (int i = 0; i < 8; i++) d.drawPixel(cx + ray[i][0], y + ray[i][1], SSD1306_WHITE);
        return;
    }
    const int sx = cx - 3;
    d.fillCircle(sx, y + 4, 4, SSD1306_WHITE);
    d.fillRect(sx - 5, y + 5, 11, 5, SSD1306_BLACK);              // keep the top half
    d.drawFastHLine(cx - 7, y + 5, 14, SSD1306_WHITE);            // horizon
    d.drawPixel(sx - 6, y + 1, SSD1306_WHITE);
    d.drawPixel(sx + 5, y - 1, SSD1306_WHITE);
    d.drawPixel(sx - 4, y - 2, SSD1306_WHITE);
    d.drawPixel(sx, y - 3, SSD1306_WHITE);
    d.drawFastVLine(cx + 5, y - 5, 8, SSD1306_WHITE);
    if (part == KIDS_PART_MORNING) d.fillTriangle(cx + 5, y - 8, cx + 2, y - 5, cx + 8, y - 5, SSD1306_WHITE);
    else                           d.fillTriangle(cx + 2, y + 1, cx + 8, y + 1, cx + 5, y + 4, SSD1306_WHITE);
}

// A bed, 14x9, left edge at bx, top at by - 2
static void drawBed(Adafruit_SSD1306 &d, int bx, int by) {
    d.fillRect(bx, by - 2, 2, 9, SSD1306_WHITE);        // headboard
    d.fillRect(bx, by + 3, 14, 3, SSD1306_WHITE);       // mattress
    d.fillRect(bx + 12, by + 1, 2, 6, SSD1306_WHITE);   // foot end
    d.fillRect(bx + 3, by, 4, 3, SSD1306_WHITE);        // pillow
}

// The night: no outfit, the moon next to a sleeping "z Z" (the clothes screen's column, or big: the village)
static void drawSleeping(Adafruit_SSD1306 &d, int cx, bool big = false) {
    int k = big ? 2 : 1;
    ScaledCanvas sc = unscaled(d);
    drawSmallMoon(sc, big ? cx - 10 : cx - 4, big ? 32 : 30, 10 * k);
    d.setTextSize(k);
    d.setCursor(cx + 6 * k, big ? 8 : 22);
    d.print('z');
    d.setTextSize(k + 1);
    d.setCursor(cx + 9 * k - (big ? 6 : 0), big ? 36 : 36);
    d.print('Z');
}

// The night between two columns: a dotted line, with a bed at its top ("after sleeping")
static void drawNightDivider(Adafruit_SSD1306 &d, int column) {
    int x = column * KIDS_COL_STEP - 1;
    for (int y = 13; y < 64; y += 3) d.drawPixel(x, y, SSD1306_WHITE);
    drawBed(d, x - 7, 4);
}

void renderKidsDayStrip(Adafruit_SSD1306 &d, const KidsColumn* cols, size_t count, int nowColumn,
                        int nightBefore, bool weather, unsigned long elapsedMs, unsigned long loopMs) {
    unsigned long frame = elapsedMs / RAIN_FRAME_INTERVAL;
    d.clearDisplay();
    d.setTextColor(SSD1306_WHITE);
    d.setTextWrap(false);
    for (size_t i = 0; i < count && i < 3; i++) {
        const KidsColumn& c = cols[i];
        int cx = (int)i * KIDS_COL_STEP + KIDS_COL_W / 2;
        drawPartSymbol(d, cx, c.part);
        if (!c.valid) {
            d.setTextSize(2);
            d.setCursor(cx - 5, 26);
            d.print('?');
        } else if (weather) {
            char num[8];
            snprintf(num, sizeof(num), "%d", c.temp);
            int w = (int)strlen(num) * 12 - 2;
            ScaledCanvas sc = unscaled(d);
            if (c.hours > 0 && loopMs > 0) {
                drawTimelapse(sc, cx, c, elapsedMs, loopMs, cx - w / 2, cx - w / 2 + w - 1);
                drawTimelapseWind(sc, cx, c, elapsedMs, loopMs);
            }
            else drawSmallWeather(sc, cx, c.weather, c.light, c.precip, frame, cx - w / 2, cx - w / 2 + w - 1);
            d.setTextSize(2);
            d.setCursor(cx - w / 2, 45);
            d.print(num);
        } else if (c.part == KIDS_PART_NIGHT) {
            drawSleeping(d, cx);
        } else {
            ScaledCanvas art{ d, 0.66f, cx - 18, 17 };   // the 56x64 outfits at 37x42
            drawOutfit(art, 0, c.outfit);
            // Beside the part-of-day symbol, on the side away from the bed of a night divider
            if (c.umbrella) drawUmbrella(d, nightBefore == (int)i + 1 ? cx - 15 : cx + 15, 2);
        }
        if ((int)i == nowColumn) {
            for (int j = -1; j <= 1; j++) d.fillRect(cx + j * 5 - 1, 62, 2, 2, SSD1306_WHITE);   // "now"
        }
    }
    if (nightBefore > 0 && nightBefore < (int)count) drawNightDivider(d, nightBefore);
    drawWindAnimation(d);    // autumn leaves, when they blow
}

// ---- Kids variant: the countdown screen ----------------------------------------------------------
// The picture of the event on the left, the number of sleeps on the right and, up to ten, that many beds to
// count (one goes away every night). On the day itself the picture stands in the middle with confetti.

// Pictures of the events, about 44x56, centred on cx, standing on y = 59

// Birthday cake: a candle for every year (up to 9; older shows the age as a number) and the initial
static void drawCake(Adafruit_SSD1306 &d, int cx, int age, char initial) {
    d.fillRect(cx - 21, 58, 43, 2, SSD1306_WHITE);                    // plate
    d.fillRect(cx - 17, 35, 35, 23, SSD1306_WHITE);
    d.drawFastHLine(cx - 17, 40, 35, SSD1306_BLACK);                  // icing, dripping down
    for (int x = cx - 14; x <= cx + 14; x += 7) d.fillCircle(x, 41, 2, SSD1306_WHITE);
    if (initial) {
        d.setTextSize(2);
        d.setTextColor(SSD1306_BLACK);
        d.setCursor(cx - 5, 44);
        d.print(initial);
        d.setTextColor(SSD1306_WHITE);
    }
    if (age > 9) {
        char num[12];
        snprintf(num, sizeof(num), "%d", age);
        d.setTextSize(2);
        d.setCursor(cx - ((int)strlen(num) * 12 - 2) / 2, 17);
        d.print(num);
        return;
    }
    int step = age <= 5 ? 6 : 4;
    int x0 = cx - ((age - 1) * step + 2) / 2;
    for (int i = 0; i < age; i++) {
        int x = x0 + i * step;
        d.fillRect(x, 27, 2, 8, SSD1306_WHITE);                       // candle
        d.drawPixel(x, 22, SSD1306_WHITE);                            // flame
        d.fillRect(x, 23, 2, 2, SSD1306_WHITE);
    }
}

// Halloween pumpkin with a carved face and a stem
static void drawPumpkin(Adafruit_SSD1306 &d, int cx) {
    d.fillCircle(cx - 9, 45, 13, SSD1306_WHITE);
    d.fillCircle(cx + 9, 45, 13, SSD1306_WHITE);
    d.fillCircle(cx, 44, 15, SSD1306_WHITE);
    d.drawCircleHelper(cx - 4, 44, 14, 1 | 8, SSD1306_BLACK);         // ribs
    d.drawCircleHelper(cx + 4, 44, 14, 2 | 4, SSD1306_BLACK);
    d.fillRect(cx - 7, 34, 15, 22, SSD1306_WHITE);                    // keep the face clear of the ribs
    d.fillTriangle(cx - 12, 44, cx - 4, 44, cx - 8, 37, SSD1306_BLACK);   // eyes
    d.fillTriangle(cx + 4, 44, cx + 12, 44, cx + 8, 37, SSD1306_BLACK);
    d.fillTriangle(cx - 2, 48, cx + 2, 48, cx, 45, SSD1306_BLACK);        // nose
    d.fillRect(cx - 11, 51, 23, 4, SSD1306_BLACK);                        // grin with two teeth
    d.fillTriangle(cx - 11, 51, cx - 15, 48, cx - 11, 54, SSD1306_BLACK);
    d.fillTriangle(cx + 11, 51, cx + 15, 48, cx + 11, 54, SSD1306_BLACK);
    d.fillRect(cx - 5, 51, 3, 2, SSD1306_WHITE);
    d.fillRect(cx + 3, 53, 3, 2, SSD1306_WHITE);
    ScaledCanvas sc = unscaled(d);
    fillQuad(sc, cx - 2, 30, cx + 2, 30, cx + 5, 22, cx + 2, 21);          // stem
    d.drawCircleHelper(cx + 9, 26, 4, 1 | 2, SSD1306_WHITE);              // curly tendril
}

// Sinterklaas: the mitre with its cross, and the staff with the curl
static void drawMitre(Adafruit_SSD1306 &d, int cx) {
    int mx = cx - 5;
    d.fillRect(mx - 13, 36, 27, 23, SSD1306_WHITE);
    d.fillTriangle(mx - 13, 37, mx + 13, 37, mx, 9, SSD1306_WHITE);
    d.fillCircle(mx - 5, 30, 8, SSD1306_WHITE);                      // rounded shoulders
    d.fillCircle(mx + 5, 30, 8, SSD1306_WHITE);
    d.fillRect(mx - 1, 22, 3, 21, SSD1306_BLACK);                    // cross
    d.fillRect(mx - 7, 28, 15, 3, SSD1306_BLACK);
    d.drawFastHLine(mx - 13, 48, 27, SSD1306_BLACK);                 // band at the rim
    d.drawFastHLine(mx - 13, 54, 27, SSD1306_BLACK);
    int sx = cx + 16;
    d.fillRect(sx, 18, 2, 42, SSD1306_WHITE);                        // staff
    d.drawCircleHelper(sx - 3, 15, 4, 1 | 2, SSD1306_WHITE);         // the curl at the top
    d.drawCircleHelper(sx - 3, 15, 5, 1 | 2, SSD1306_WHITE);
    d.drawCircleHelper(sx - 3, 15, 4, 4, SSD1306_WHITE);
}

// Sinterklaas' steamboat (pakjesboot) arriving: hull, cabin with portholes, a funnel with puffs of smoke, a
// mast with a pennant and waves under the bow
static void drawSteamboat(Adafruit_SSD1306 &d, int cx) {
    d.fillRect(cx - 18, 44, 37, 6, SSD1306_WHITE);                   // hull, its bow and stern sloping in
    d.fillTriangle(cx - 22, 44, cx - 18, 44, cx - 18, 52, SSD1306_WHITE);
    d.fillTriangle(cx + 18, 44, cx + 22, 44, cx + 18, 52, SSD1306_WHITE);
    d.fillRect(cx - 18, 50, 37, 3, SSD1306_WHITE);
    d.drawFastHLine(cx - 18, 47, 37, SSD1306_BLACK);                 // a stripe along the hull
    d.fillRect(cx - 11, 35, 20, 9, SSD1306_WHITE);                   // cabin
    for (int i = 0; i < 3; i++) d.fillRect(cx - 8 + i * 6, 38, 3, 3, SSD1306_BLACK);   // portholes
    d.fillRect(cx + 10, 22, 6, 22, SSD1306_WHITE);                   // funnel with a band
    d.fillRect(cx + 10, 26, 6, 2, SSD1306_BLACK);
    d.drawCircle(cx + 13, 16, 3, SSD1306_WHITE);                     // puffs of smoke
    d.drawCircle(cx + 8, 10, 4, SSD1306_WHITE);
    d.drawCircle(cx + 1, 5, 3, SSD1306_WHITE);
    d.drawFastVLine(cx - 17, 24, 20, SSD1306_WHITE);                 // mast and pennant
    d.fillTriangle(cx - 16, 24, cx - 16, 31, cx - 8, 27, SSD1306_WHITE);
    for (int x = cx - 22; x <= cx + 22; x += 6) {                    // waves
        d.drawCircleHelper(x, 58, 3, 1 | 2, SSD1306_WHITE);
    }
}

// A television with Sinterklaas' mitre on the screen, for the first Sinterklaasjournaal
static void drawTelevision(Adafruit_SSD1306 &d, int cx) {
    d.drawLine(cx - 2, 15, cx - 10, 5, SSD1306_WHITE);               // antenna
    d.drawLine(cx + 2, 15, cx + 10, 5, SSD1306_WHITE);
    d.fillCircle(cx, 16, 2, SSD1306_WHITE);
    d.fillRoundRect(cx - 21, 18, 43, 33, 4, SSD1306_WHITE);          // the set
    d.fillRoundRect(cx - 17, 21, 30, 27, 3, SSD1306_BLACK);          // the screen
    d.fillCircle(cx + 17, 26, 2, SSD1306_BLACK);                     // knobs
    d.fillCircle(cx + 17, 33, 2, SSD1306_BLACK);
    d.fillRect(cx + 15, 40, 5, 6, SSD1306_BLACK);                    // speaker
    for (int y = 41; y <= 45; y += 2) d.drawFastHLine(cx + 15, y, 5, SSD1306_WHITE);
    d.fillRect(cx - 15, 51, 4, 6, SSD1306_WHITE);                    // feet
    d.fillRect(cx + 12, 51, 4, 6, SSD1306_WHITE);
    int mx = cx - 2;                                                 // the mitre on the screen
    d.fillRect(mx - 7, 34, 15, 11, SSD1306_WHITE);
    d.fillTriangle(mx - 7, 35, mx + 7, 35, mx, 23, SSD1306_WHITE);
    d.fillRect(mx - 1, 29, 2, 10, SSD1306_BLACK);                    // cross
    d.fillRect(mx - 3, 31, 7, 2, SSD1306_BLACK);
    d.drawFastHLine(mx - 7, 41, 15, SSD1306_BLACK);                  // band
}

// Christmas tree with a star on top and baubles
static void drawTree(Adafruit_SSD1306 &d, int cx) {
    d.fillTriangle(cx, 11, cx - 11, 26, cx + 11, 26, SSD1306_WHITE);
    d.fillTriangle(cx, 19, cx - 16, 38, cx + 16, 38, SSD1306_WHITE);
    d.fillTriangle(cx, 29, cx - 21, 52, cx + 21, 52, SSD1306_WHITE);
    d.fillRect(cx - 3, 52, 7, 7, SSD1306_WHITE);                     // trunk
    d.drawFastHLine(cx - 3, 7, 7, SSD1306_WHITE);                    // star
    d.drawFastVLine(cx, 4, 7, SSD1306_WHITE);
    d.drawLine(cx - 2, 5, cx + 2, 9, SSD1306_WHITE);
    d.drawLine(cx + 2, 5, cx - 2, 9, SSD1306_WHITE);
    static const int8_t BAUBLES[][2] = { {-3, 22}, {5, 32}, {-7, 34}, {1, 41}, {-11, 47}, {10, 46}, {-2, 49} };
    for (const auto& b : BAUBLES) d.fillCircle(cx + b[0], b[1], 1, SSD1306_BLACK);
}

static void drawEvent(Adafruit_SSD1306 &d, int cx, const KidsCountdown &c) {
    switch (c.kind) {
    case KIDS_EVENT_HALLOWEEN:   drawPumpkin(d, cx); break;
    case KIDS_EVENT_SINTERKLAAS: drawMitre(d, cx); break;
    case KIDS_EVENT_CHRISTMAS:   drawTree(d, cx); break;
    case KIDS_EVENT_INTOCHT:     drawSteamboat(d, cx); break;
    case KIDS_EVENT_JOURNAAL:    drawTelevision(d, cx); break;
    default:                     drawCake(d, cx, c.age, c.initial); break;
    }
}

// Confetti for the day itself: pieces falling at their own speed, inverted so they show on the picture too
static void drawConfetti(Adafruit_SSD1306 &d, unsigned long timeMs) {
    unsigned long frame = timeMs / RAIN_FRAME_INTERVAL;
    for (int i = 0; i < 16; i++) {
        int speed = 1 + i % 3;
        int y = (int)((frame * speed + i * 23) % 72) - 4;
        int x = (i * 37 + 11) % 124 + (int)((frame / 6 + i) % 3) - 1;   // a little sway
        if (i % 2) d.fillRect(x, y, 2, 2, SSD1306_INVERSE);
        else       d.drawFastHLine(x, y, 3, SSD1306_INVERSE);
    }
}

void renderKidsCountdown(Adafruit_SSD1306 &d, const KidsCountdown &c, unsigned long timeMs) {
    d.clearDisplay();
    d.setTextColor(SSD1306_WHITE);
    d.setTextWrap(false);
    if (c.sleeps <= 0) {
        drawEvent(d, 64, c);
        drawConfetti(d, timeMs);
        return;
    }
    drawEvent(d, 23, c);

    const int cx = 88;                                  // middle of the right part
    char num[8];
    snprintf(num, sizeof(num), "%d", c.sleeps);
    bool beds = c.sleeps <= 10;
    int size = beds ? 3 : 4;                            // 6 px per character and size step
    d.setTextSize(size);
    d.setCursor(cx - ((int)strlen(num) * 6 * size - size) / 2, beds ? 3 : 18);
    d.print(num);
    if (!beds) return;
    for (int i = 0; i < c.sleeps; i++) {                // two rows of five, read like a line of text
        drawBed(d, 49 + (i % 5) * 16, i < 5 ? 34 : 50);
    }
}

static const char* const CLOCK_DAYS[2][7] = {
    { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" },
    { "zo", "ma", "di", "wo", "do", "vr", "za" }
};
static const char* const CLOCK_MONTHS[2][12] = {
    { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" },
    { "jan", "feb", "mrt", "apr", "mei", "jun", "jul", "aug", "sep", "okt", "nov", "dec" }
};

static void printAlignedText(Adafruit_SSD1306 &d, int cx, int y, int size, const char* text) {
    int w = (int)strlen(text) * 6 * size - size;
    d.setTextSize(size);
    d.setCursor(constrain(cx - w / 2, 0, 127), y);
    d.print(text);
}

// Clock screen: HH:MM in large type, weekday and date below, year at the bottom
void renderClockView(Adafruit_SSD1306 &display, bool timeValid, int hour, int minute, bool colon,
                     int weekday, int day, int month, int year, bool nl) {
    const char* const *DAYS = CLOCK_DAYS[nl ? 1 : 0];
    const char* const *MONTHS = CLOCK_MONTHS[nl ? 1 : 0];
    display.clearDisplay();
    display.setTextColor(SSD1306_WHITE);
    display.setTextWrap(false);

    if (!timeValid) {
        display.setTextSize(1);
        display.setCursor(nl ? 14 : 22, 22);
        display.print(nl ? "Tijd nog onbekend" : "Time not set yet");
        display.setCursor(nl ? 17 : 10, 36);
        display.print(nl ? "wacht op WiFi..." : "waiting for WiFi...");
        return;
    }

    char buf[24];
    display.setTextSize(3);                         // 18 px per character
    snprintf(buf, sizeof(buf), colon ? "%02d:%02d" : "%02d %02d", hour % 24, minute % 60);
    display.setCursor((128 - ((int)strlen(buf) * 18 - 3)) / 2, 6);
    display.print(buf);

    snprintf(buf, sizeof(buf), "%s %d %s", DAYS[((weekday % 7) + 7) % 7], day, MONTHS[(((month - 1) % 12) + 12) % 12]);
    printAlignedText(display, 64, 37, 2, buf);

    snprintf(buf, sizeof(buf), "%d", year);
    printAlignedText(display, 64, 56, 1, buf);
}

// Bold sans-serif clock numerals for spanned multi-device clocks, rendered in 2x subpixels with pure integer math
static int32_t intSqrt32(int32_t n) {
    if (n <= 0) return 0;
    uint32_t x = (uint32_t)n;
    uint32_t y = (x + 1u) >> 1;
    while (y < x) {
        x = y;
        y = (x + (uint32_t)n / x) >> 1;
    }
    return (int32_t)x;
}

static void circleTangent(int32_t cx, int32_t cy, int32_t rm, int32_t tx, int32_t ty, int32_t &ox, int32_t &oy) {
    int32_t dx = tx - cx, dy = ty - cy;
    int32_t d2 = dx * dx + dy * dy, r2 = rm * rm;
    if (rm <= 0 || d2 <= r2) { ox = cx - rm; oy = cy; return; }
    int32_t L = intSqrt32(d2 - r2);
    int32_t nx = r2 * dx + rm * L * dy;
    int32_t ny = r2 * dy - rm * L * dx;
    ox = cx + (nx + (nx >= 0 ? d2 / 2 : -d2 / 2)) / d2;
    oy = cy + (ny + (ny >= 0 ? d2 / 2 : -d2 / 2)) / d2;
}

static bool segContains(int32_t px, int32_t py, int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t r) {
    int32_t dx = x1 - x0, dy = y1 - y0;
    int32_t l2 = dx * dx + dy * dy;
    int32_t qx = x0, qy = y0;
    if (l2 > 0) {
        int32_t num = (px - x0) * dx + (py - y0) * dy;
        if (num >= l2) {
            qx = x1;
            qy = y1;
        } else if (num > 0) {
            int32_t prodX = num * dx, prodY = num * dy;
            qx = x0 + (prodX + (prodX >= 0 ? l2 / 2 : -l2 / 2)) / l2;
            qy = y0 + (prodY + (prodY >= 0 ? l2 / 2 : -l2 / 2)) / l2;
        }
    }
    int32_t ex = px - qx, ey = py - qy;
    return ex * ex + ey * ey <= r * r;
}

static bool stadiumRing(int32_t px, int32_t py, int32_t x0, int32_t y0, int32_t bw, int32_t bh, int32_t T) {
    int32_t rOut, ddx, ddy;
    if (bw <= bh) {
        rOut = bw / 2;
        int32_t cx = x0 + rOut;
        int32_t cy = constrain(py, y0 + rOut, y0 + bh - rOut);
        ddx = px - cx;
        ddy = py - cy;
    } else {
        rOut = bh / 2;
        int32_t cy = y0 + rOut;
        int32_t cx = constrain(px, x0 + rOut, x0 + bw - rOut);
        ddx = px - cx;
        ddy = py - cy;
    }
    int32_t d2 = ddx * ddx + ddy * ddy;
    if (d2 > rOut * rOut) return false;
    int32_t rIn = rOut - T;
    return rIn <= 0 || d2 >= rIn * rIn;
}

#if defined(__GNUC__)
__attribute__((noinline))
#endif
static void drawBigDigit(Adafruit_SSD1306 &d, int x, int y, int w, int h, int thick, int digit) {
    if (digit < 0 || digit > 9 || w <= 0 || h <= 0 || thick <= 0) return;
    const int32_t W = 2 * w, H = 2 * h, T = 2 * thick, HT = thick, CX = w;

    // 1: optically centered stem with angled top-left beak
    const int32_t sx1_0 = ((CX - (HT * 2) / 3) / 2) * 2, sx1_1 = sx1_0 + T;
    const int32_t bx0 = sx1_0 + (HT * 85) / 100, by0 = (HT * 65) / 100;
    const int32_t bx1 = sx1_0 - (T * 90) / 100, by1 = by0 + (T * 85) / 100;
    const int32_t br1 = (HT * 88) / 100;

    // 2: open upper arch + C1-tangent diagonal + flat base bar
    const int32_t tx2 = HT, ty2 = H - T;
    int32_t tan2X = 0, tan2Y = 0;
    if (digit == 2) circleTangent(CX, CX, CX - HT, tx2, ty2, tan2X, tan2Y);
    const int32_t d2x = tx2 - tan2X, d2y = ty2 - tan2Y;

    // 3: open upper and lower bowls meeting at an indented waist
    const int32_t mid3 = ((H * 47) / 200) * 2, inset3 = w >= 42 ? 2 : 0;
    const int32_t htop3 = mid3 + HT, ybot3 = mid3 - HT, hbot3 = H - ybot3;
    const int32_t waistX0 = (W * 38) / 100;
    const int32_t r3Top = min(W - inset3, htop3) / 2, c3Tx = inset3 + r3Top, c3Ty = r3Top;
    const int32_t r3Bot = min(W, hbot3) / 2, c3Bx = r3Bot, c3By = ybot3 + hbot3 - r3Bot;

    // 4: bold angled diagonal + projecting right crossbar
    const int32_t overhang4 = max<int32_t>(8, (W * 14) / 100);
    const int32_t sx4_1 = ((W - overhang4) / 2) * 2, sx4_0 = sx4_1 - T;
    const int32_t barY0 = ((H * 58) / 200) * 2, barY1 = barY0 + T;

    // 5: flat top bar + vertical stem + wide-open lower bowl
    const int32_t bowl5Top = ((H * 38) / 200) * 2, hbot5 = H - bowl5Top;
    const int32_t r5Bot = min(W, hbot5) / 2, c5Bx = r5Bot, c5By = bowl5Top + hbot5 - r5Bot;

    // 6 & 9: closed round bowl + C1-tangent diagonal stem (9 is 180-deg rotation of 6)
    const int32_t bowl6H = ((H * 58) / 200) * 2, bowl6Y0 = H - bowl6H;
    const int32_t rb6 = min(W, bowl6H) / 2;
    const int32_t top6X = (W * 68) / 100, top6Y = -(HT / 2);
    int32_t tan6X = 0, tan6Y = 0;
    if (digit == 6 || digit == 9) circleTangent(rb6, bowl6Y0 + rb6, rb6 - HT, top6X, top6Y, tan6X, tan6Y);

    // 8: stacked bowls with narrower upper bowl for a pinched hourglass waist
    const int32_t mid8 = ((H * 48) / 200) * 2, inset8 = w >= 42 ? 4 : 2;

    for (int row = 0; row < h; row++) {
        int32_t py = 2 * row + 1;
        for (int col = 0; col < w; col++) {
            int32_t px = 2 * col + 1;
            bool on = false;
            switch (digit) {
            case 0:
                on = stadiumRing(px, py, 0, 0, W, H, T);
                break;
            case 1:
                on = (px >= sx1_0 && px <= sx1_1) || segContains(px, py, bx0, by0, bx1, by1, br1);
                break;
            case 2:
                if (py >= H - T) {
                    on = true;
                } else {
                    bool beforeTan = (px < CX) || ((px - tan2X) * d2x + (py - tan2Y) * d2y <= 0);
                    bool inLeftLip = (py - CX) <= (px - CX) * 25 / 100;
                    if (beforeTan && (px >= CX || inLeftLip)) {
                        on = stadiumRing(px, py, 0, 0, W, 2 * CX, T);
                    }
                    if (!on && segContains(px, py, tan2X, tan2Y, tx2, ty2, HT)) {
                        on = true;
                    }
                }
                break;
            case 3:
                if (stadiumRing(px, py, inset3, 0, W - inset3, htop3, T)) {
                    if (px >= c3Tx || (py - c3Ty) <= (px - c3Tx) * 25 / 100 || (px >= waistX0 && py >= mid3 - HT)) {
                        on = true;
                    }
                }
                if (!on && stadiumRing(px, py, 0, ybot3, W, hbot3, T)) {
                    if (px >= c3Bx || (py - c3By) >= -(px - c3Bx) * 25 / 100 || (px >= waistX0 && py <= mid3 + HT)) {
                        on = true;
                    }
                }
                break;
            case 4:
                if ((px >= sx4_0 && px <= sx4_1) || (py >= barY0 && py <= barY1)) {
                    on = true;
                } else if (py <= barY1 && px <= sx4_1) {
                    on = segContains(px, py, sx4_0 + (HT * 65) / 100, -(HT / 2),
                                     (HT * 85) / 100, barY0 + (HT * 45) / 100, HT);
                }
                break;
            case 5:
                if (py <= T && px >= 2 && px <= W - 2) {
                    on = true;
                } else if (px >= 2 && px <= 2 + T && py <= bowl5Top + T) {
                    on = true;
                } else if (stadiumRing(px, py, 0, bowl5Top, W, hbot5, T)) {
                    if (px >= c5Bx || py <= bowl5Top + T || (py - c5By) >= -(px - c5Bx) * 25 / 100) {
                        on = true;
                    }
                }
                if (!on && px >= 2 && px <= c5Bx && py >= bowl5Top && py <= bowl5Top + T) {
                    on = true;
                }
                break;
            case 6:
            case 9: {
                int32_t qx = digit == 6 ? px : (W - px);
                int32_t qy = digit == 6 ? py : (H - py);
                if (stadiumRing(qx, qy, 0, bowl6Y0, W, bowl6H, T)) {
                    on = true;
                } else if (qy <= tan6Y + HT && segContains(qx, qy, tan6X, tan6Y, top6X, top6Y, HT)) {
                    on = true;
                }
                break;
            }
            case 7:
                on = (py <= T) || segContains(px, py, W - HT, (T * 75) / 100, (W * 28) / 100, H + HT / 2, HT);
                break;
            case 8:
                on = stadiumRing(px, py, inset8, 0, W - 2 * inset8, mid8 + HT, T) ||
                     stadiumRing(px, py, 0, mid8 - HT, W, H - (mid8 - HT), T);
                break;
            }
            if (on) d.drawPixel(x + col, y + row, SSD1306_WHITE);
        }
    }
}

static void digitInkSpan(int w, int thick, int digit, int &left, int &span) {
    if (digit != 1) { left = 0; span = w; return; }
    int sx0 = (w - (thick * 2) / 3) / 2;
    int right = sx0 + thick;
    left = max(0, sx0 - (thick * 134) / 100);
    span = right - left;
}

static void drawBigPair(Adafruit_SSD1306 &d, int cx, int y, int w, int h, int thick, int gap, int val) {
    int d0 = (val / 10) % 10, d1 = val % 10;
    int l0, s0, l1, s1;
    digitInkSpan(w, thick, d0, l0, s0);
    digitInkSpan(w, thick, d1, l1, s1);
    int start = cx - (s0 + gap + s1) / 2;
    drawBigDigit(d, start - l0, y, w, h, thick, d0);
    drawBigDigit(d, start + s0 + gap - l1, y, w, h, thick, d1);
}

static void drawColonDots(Adafruit_SSD1306 &d, int cx, int y1, int y2, int r) {
    d.fillCircle(cx, y1, r, SSD1306_WHITE);
    d.fillCircle(cx, y2, r, SSD1306_WHITE);
}

void renderSpanClockTile(Adafruit_SSD1306 &d, uint8_t slot, uint8_t count, bool timeValid,
                         int hour, int minute, int second, bool colon,
                         int weekday, int day, int month, int year, bool nl) {
    uint8_t kind = spanClockTileKind(slot, count);
    if (kind == SPAN_TILE_FULL_CLOCK) {
        renderClockView(d, timeValid, hour, minute, colon, weekday, day, month, year, nl);
        return;
    }
    d.clearDisplay();
    d.setTextColor(SSD1306_WHITE);
    d.setTextWrap(false);
    if (!timeValid) {
        if (slot == 0) renderClockView(d, false, hour, minute, colon, weekday, day, month, year, nl);
        else printAlignedText(d, 64, 21, 3, "--");
        return;
    }

    const char* const *DAYS = CLOCK_DAYS[nl ? 1 : 0];
    const char* const *MONTHS = CLOCK_MONTHS[nl ? 1 : 0];
    int wd = ((weekday % 7) + 7) % 7;
    int mo = (((month - 1) % 12) + 12) % 12;
    int hh = ((hour % 24) + 24) % 24;
    int mm = ((minute % 60) + 60) % 60;
    int ss = ((second % 60) + 60) % 60;
    char buf[24];

    switch (kind) {
    case SPAN_TILE_HH_DATE:
        drawBigPair(d, 56, 0, 38, 46, 7, 12, hh);
        if (colon) drawColonDots(d, 119, 13, 33, 4);
        snprintf(buf, sizeof(buf), "%s %d", DAYS[wd], day);
        printAlignedText(d, 64, 50, 2, buf);
        break;
    case SPAN_TILE_MM_DATE:
        drawBigPair(d, 64, 0, 38, 46, 7, 12, mm);
        snprintf(buf, sizeof(buf), "%s %d", MONTHS[mo], year);
        printAlignedText(d, 64, 50, 2, buf);
        break;
    case SPAN_TILE_HH:
        drawBigPair(d, 64, 0, 44, 64, 9, 12, hh);
        break;
    case SPAN_TILE_MM_COLON:
        if (colon) drawColonDots(d, 7, 19, 44, 4);
        drawBigPair(d, 72, 0, 44, 64, 9, 12, mm);
        break;
    case SPAN_TILE_DATE:
        printAlignedText(d, 64, 4, 2, DAYS[wd]);
        snprintf(buf, sizeof(buf), "%d %s", day, MONTHS[mo]);
        printAlignedText(d, 64, 25, 2, buf);
        snprintf(buf, sizeof(buf), "%d", year);
        printAlignedText(d, 64, 46, 2, buf);
        break;
    case SPAN_TILE_COLON_DATE:
        if (colon) drawColonDots(d, 64, 12, 33, 5);
        snprintf(buf, sizeof(buf), "%s %d %s", DAYS[wd], day, MONTHS[mo]);
        printAlignedText(d, 64, 50, strlen(buf) <= 10 ? 2 : 1, buf);
        break;
    case SPAN_TILE_H2_COLON:
        drawBigDigit(d, 30, 0, 48, 64, 11, hh % 10);
        if (colon) drawColonDots(d, 113, 19, 44, 5);
        break;
    case SPAN_TILE_M2_COLON:
        drawBigDigit(d, 30, 0, 48, 64, 11, mm % 10);
        if (colon) drawColonDots(d, 113, 19, 44, 5);
        break;
    default: {
        int dig = kind == SPAN_TILE_H1 ? hh / 10
                : kind == SPAN_TILE_H2 ? hh % 10
                : kind == SPAN_TILE_M1 ? mm / 10
                : kind == SPAN_TILE_M2 ? mm % 10
                : kind == SPAN_TILE_S1 ? ss / 10 : ss % 10;
        drawBigDigit(d, 40, 0, 48, 64, 11, dig);
        break;
    }
    }
}

void renderSpanWeatherTile(Adafruit_SSD1306 &d, const KidsColumn &col, bool isNow, bool afterSleep,
                           unsigned long elapsedMs, unsigned long loopMs) {
    d.clearDisplay();
    d.setTextColor(SSD1306_WHITE);
    d.setTextWrap(false);

    if (afterSleep) {
        for (int y = 13; y < 64; y += 3) d.drawPixel(1, y, SSD1306_WHITE);
        drawBed(d, 4, 4);
    }

    drawPartSymbol(d, 102, col.part, 9);
    if (!col.valid) {
        d.setTextSize(3);
        d.setCursor(32, 22);
        d.print('?');
    } else {
        ScaledCanvas sc{ d, 1.6f, 2, -17 };
        if (col.hours > 0 && loopMs > 0) {
            drawTimelapse(sc, 24, col, elapsedMs, loopMs, 10, 38, 22, 48);
            drawTimelapseWind(sc, 24, col, elapsedMs, loopMs, 22);
        } else {
            unsigned long frame = elapsedMs / RAIN_FRAME_INTERVAL;
            drawSmallWeather(sc, 24, col.weather, col.light, col.precip, frame, 10, 38, 2, 45, 48);
        }

        char num[8];
        snprintf(num, sizeof(num), "%d", col.temp);
        int len = (int)strlen(num);
        int size = len >= 3 ? 2 : 3;
        int tw = len * 6 * size - size;
        int tx = 102 - (tw + 6) / 2;
        int ty = size == 3 ? 25 : 29;
        d.setTextSize(size);
        d.setCursor(tx, ty);
        d.print(num);
        d.drawCircle(tx + tw + 3, ty + 3, 2, SSD1306_WHITE);
    }

    if (isNow) {
        for (int j = -1; j <= 1; j++) d.fillRect(102 + j * 6 - 1, 60, 2, 2, SSD1306_WHITE);
    }
}

void renderSpanBothTile(Adafruit_SSD1306 &d, uint8_t slot, uint8_t count, bool timeValid,
                        int hour, int minute, int second, bool colon,
                        int weekday, int day, int month, int year, bool nl,
                        const KidsColumn* cols, const bool* isNow, const bool* afterSleep, size_t colCount,
                        unsigned long elapsedMs, unsigned long loopMs) {
    uint8_t clkCount = spanBothClockCount(count);
    if (clkCount == 0) {
        const char* const *DAYS = CLOCK_DAYS[nl ? 1 : 0];
        const char* const *MONTHS = CLOCK_MONTHS[nl ? 1 : 0];
        d.clearDisplay();
        d.setTextColor(SSD1306_WHITE);
        d.setTextWrap(false);
        if (timeValid) {
            char buf[20];
            snprintf(buf, sizeof(buf), colon ? "%02d:%02d" : "%02d %02d", ((hour % 24) + 24) % 24, ((minute % 60) + 60) % 60);
            d.setTextSize(2);
            d.setCursor(2, 10);
            d.print(buf);
            snprintf(buf, sizeof(buf), "%s %d %s", DAYS[((weekday % 7) + 7) % 7], day, MONTHS[(((month - 1) % 12) + 12) % 12]);
            int lw = (int)strlen(buf) * 6 - 1;
            d.setTextSize(1);
            d.setCursor(max(0, 32 - lw / 2), 36);
            d.print(buf);
            snprintf(buf, sizeof(buf), "%d", year);
            lw = (int)strlen(buf) * 6 - 1;
            d.setCursor(max(0, 32 - lw / 2), 49);
            d.print(buf);
        } else {
            d.setTextSize(2);
            d.setCursor(2, 24);
            d.print("--:--");
        }
        d.drawFastVLine(64, 0, 64, SSD1306_WHITE);
        if (colCount > 0 && cols[0].valid) {
            const KidsColumn& c = cols[0];
            drawPartSymbol(d, 96, c.part, 7);
            char num[8];
            snprintf(num, sizeof(num), "%d", c.temp);
            int w = (int)strlen(num) * 12 - 2;
            int tx = 96 - (w + 6) / 2;
            ScaledCanvas sc = unscaled(d);
            if (c.hours > 0 && loopMs > 0) {
                drawTimelapse(sc, 96, c, elapsedMs, loopMs, tx, tx + w - 1);
                drawTimelapseWind(sc, 96, c, elapsedMs, loopMs);
            } else {
                drawSmallWeather(sc, 96, c.weather, c.light, c.precip, elapsedMs / RAIN_FRAME_INTERVAL,
                                 tx, tx + w - 1, 66, 127);
            }
            d.setTextSize(2);
            d.setCursor(tx, 46);
            d.print(num);
            d.drawCircle(tx + w + 3, 48, 2, SSD1306_WHITE);
        } else {
            d.setTextSize(2);
            d.setCursor(91, 26);
            d.print('?');
        }
        return;
    }

    if (slot < clkCount) {
        renderSpanClockTile(d, slot, clkCount, timeValid, hour, minute, second, colon,
                            weekday, day, month, year, nl);
        return;
    }
    uint8_t wIdx = slot - clkCount;
    if (wIdx < colCount) {
        renderSpanWeatherTile(d, cols[wIdx], isNow ? isNow[wIdx] : false, afterSleep ? afterSleep[wIdx] : false,
                              elapsedMs, loopMs);
    } else {
        KidsColumn empty = {};
        renderSpanWeatherTile(d, empty, false, false, elapsedMs, loopMs);
    }
}

void renderIdentifyView(Adafruit_SSD1306 &d, uint8_t slotNum, const char* name) {
    d.clearDisplay();
    d.setTextColor(SSD1306_WHITE);
    d.setTextWrap(false);
    d.drawRect(0, 0, 128, 64, SSD1306_WHITE);
    d.drawRect(2, 2, 124, 60, SSD1306_WHITE);
    char label[8];
    if (slotNum > 0 && slotNum <= MULTI_MAX_DEVICES) snprintf(label, sizeof(label), "#%u", slotNum);
    else snprintf(label, sizeof(label), "ID");
    printAlignedText(d, 64, 10, 4, label);
    if (name && name[0]) {
        char shortName[20];
        snprintf(shortName, sizeof(shortName), "%.19s", name);
        printAlignedText(d, 64, 48, 1, shortName);
    }
}


void renderReportView(Adafruit_SSD1306 &d, const char (*lines)[REPORT_COLS + 1], size_t count) {
    d.clearDisplay();
    d.setTextSize(1);
    d.setTextColor(SSD1306_WHITE);
    d.cp437(true);   // REPORT_DEGREE is the code page 437 degree sign
    const int lineHeight = 9;
    int y = (64 - (int)count * lineHeight + 1) / 2;
    if (y < 0) y = 0;
    for (size_t i = 0; i < count; i++) {
        d.setCursor(1, y);
        d.print(lines[i]);
        y += lineHeight;
    }
    d.cp437(false);
}

void renderKidsVillageView(Adafruit_SSD1306 &d, const KidsColumn &now, bool hasOutfit, bool isNight,
                           int weatherCondition, int intensity, int windSpeed, const char *tempStr, char trendArrow) {
    d.clearDisplay();
    if (hasOutfit && now.part == KIDS_PART_NIGHT) drawSleeping(d, 32, true);   // bedtime: nothing to wear
    else if (hasOutfit && now.valid) {
        ScaledCanvas sc = unscaled(d);
        drawOutfit(sc, 4, now.outfit);   // the outfits are 56x64: the whole left half
        if (now.umbrella) drawUmbrella(d, 55, 1);
    }
    d.drawLine(64, 0, 64, 63, SSD1306_WHITE);
    renderSkylineCard(d, isNight, weatherCondition, intensity, windSpeed, tempStr, trendArrow);
    // On the street, right of the lamp: the part of the day it is now (the night: a bed)
    if (!hasOutfit) return;
    drawPartSymbol(d, 104, now.part, 56);
}

bool renderReportBlowFrame(Adafruit_SSD1306 &d, const char (*lines)[REPORT_COLS + 1], size_t count, int frame,
                           float strength) {
    d.clearDisplay();
    d.setTextSize(1);
    d.setTextColor(SSD1306_WHITE);
    d.cp437(true);
    const int lineHeight = 9;
    int top = (64 - (int)count * lineHeight + 1) / 2;
    if (top < 0) top = 0;
    bool visible = false;
    for (size_t l = 0; l < count; l++) {
        for (int c = 0; lines[l][c]; c++) {
            if (lines[l][c] == ' ') continue;
            // The same small random numbers for a letter in every frame: when it lets go, and its wobble
            uint32_t h = (uint32_t)(l * 31 + c + 1) * 2654435761u;
            int delay = (int)((REPORT_COLS - 1 - c) * 0.55f / strength) + (int)l / 2 + (int)((h >> 24) & 3);
            int t = frame - delay;
            float x = 1 + c * 6, y = top + (int)l * lineHeight;
            if (t > 0) {
                x += strength * (1.2f * t + 0.45f * t * t);                              // speeds up to the right
                y += -0.35f * t + LEAF_WOBBLE[(t * 2 + (int)((h >> 16) & 15)) & 15] * 0.7f;   // lifts and wobbles
            }
            if (x >= 128) continue;
            visible = true;
            d.drawChar((int16_t)lroundf(x), (int16_t)lroundf(y), (unsigned char)lines[l][c], SSD1306_WHITE,
                       SSD1306_WHITE, 1);   // bg = colour: transparent, so letters can fly over each other
        }
    }
    // A few dashed gust streaks blowing through
    for (int g = 0; g < 3; g++) {
        int gx = -30 + (int)((frame - g * 6) * 14 * strength), gy = 12 + g * 17;
        for (int i = 0; i < 18; i++) {
            if (i % 5 != 4 && gx + i >= 0 && gx + i < 128) d.drawPixel(gx + i, gy, SSD1306_WHITE);
        }
    }
    d.cp437(false);
    return visible;
}

// ---- Energy monitor: the heat pump, the solar panels and the flow ---------------------------------------

static int energyTextWidth(const char* s, int size) { return (int)strlen(s) * 6 * size - size; }

// Text at (x, y) (align 0), right-aligned on x (align 1) or centred on x (align 2, kept on the panel)
static void energyText(Adafruit_SSD1306 &d, int x, int y, int size, const char* s, int align = 0) {
    int w = energyTextWidth(s, size);
    if (align == 1) x -= w;
    else if (align == 2) x = constrain(x - w / 2, 0, 127 - w);
    d.setTextSize(size);
    d.setCursor(x, y);
    d.print(s);
}

// Whole degrees from tenths, with the code page 437 degree sign; "-" when not sent
static void energyDegrees(char* out, size_t size, int32_t c10, bool fahrenheit) {
    if (c10 == ENERGY_NONE) { snprintf(out, size, "-"); return; }
    float c = c10 / 10.0f;
    snprintf(out, size, "%d\xF8", (int)lroundf(fahrenheit ? c * 9.0f / 5.0f + 32.0f : c));
}

// A fan of three blades turning around (cx, cy); angle in steps of 1/18 turn
static void energyFan(Adafruit_SSD1306 &d, int cx, int cy, int r, int step, bool filled) {
    for (int k = 0; k < 3; k++) {
        float a = (step % 18) * 0.349f + k * 2.094f;
        int x1 = cx + (int)lroundf(cosf(a) * r), y1 = cy + (int)lroundf(sinf(a) * r);
        if (filled) {
            int x2 = cx + (int)lroundf(cosf(a + 0.5f) * (r - 1)), y2 = cy + (int)lroundf(sinf(a + 0.5f) * (r - 1));
            d.fillTriangle(cx, cy, x1, y1, x2, y2, SSD1306_WHITE);
        } else {
            d.drawLine(cx, cy, x1, y1, SSD1306_WHITE);
        }
    }
}

// The outdoor unit, 36x29 from (x, y): a fan (turning while it runs), a grille, and ice while it defrosts
static void drawOutdoorUnit(Adafruit_SSD1306 &d, int x, int y, int step, bool frost) {
    d.drawRoundRect(x, y, 36, 28, 3, SSD1306_WHITE);
    d.drawFastHLine(x + 4, y + 28, 4, SSD1306_WHITE);            // feet
    d.drawFastHLine(x + 28, y + 28, 4, SSD1306_WHITE);
    d.drawCircle(x + 13, y + 14, 10, SSD1306_WHITE);
    d.fillCircle(x + 13, y + 14, 2, SSD1306_WHITE);
    energyFan(d, x + 13, y + 14, 8, step, true);
    for (int i = 0; i < 5; i++) d.drawFastHLine(x + 27, y + 5 + i * 4, 6, SSD1306_WHITE);
    if (frost) {                                                  // a snowflake over the grille
        int sx = x + 30, sy = y + 14;
        d.fillRect(sx - 5, sy - 5, 11, 11, SSD1306_BLACK);
        d.drawFastHLine(sx - 4, sy, 9, SSD1306_WHITE);
        d.drawFastVLine(sx, sy - 4, 9, SSD1306_WHITE);
        d.drawLine(sx - 3, sy - 3, sx + 3, sy + 3, SSD1306_WHITE);
        d.drawLine(sx - 3, sy + 3, sx + 3, sy - 3, SSD1306_WHITE);
    }
}

// The small outdoor unit of the flow screen, 20x17 from (x, y)
static void drawSmallOutdoorUnit(Adafruit_SSD1306 &d, int x, int y, int step) {
    d.drawRoundRect(x, y, 20, 17, 2, SSD1306_WHITE);
    d.drawCircle(x + 8, y + 8, 5, SSD1306_WHITE);
    energyFan(d, x + 8, y + 8, 4, step, false);
    for (int i = 0; i < 3; i++) d.drawFastHLine(x + 15, y + 3 + i * 4, 3, SSD1306_WHITE);
}

static void drawRadiator(Adafruit_SSD1306 &d, int cx, int y) {
    for (int i = 0; i < 4; i++) d.drawRoundRect(cx - 7 + i * 4, y, 3, 9, 1, SSD1306_WHITE);
    d.drawFastHLine(cx - 8, y + 2, 17, SSD1306_WHITE);
}

static void drawFir(Adafruit_SSD1306 &d, int cx, int y) {          // outside: a fir tree on the ground
    d.fillTriangle(cx, y, cx - 3, y + 4, cx + 3, y + 4, SSD1306_WHITE);
    d.fillTriangle(cx, y + 2, cx - 4, y + 7, cx + 4, y + 7, SSD1306_WHITE);
    d.drawFastVLine(cx, y + 7, 2, SSD1306_WHITE);
    d.drawFastHLine(cx - 6, y + 9, 13, SSD1306_WHITE);
}

static void drawTap(Adafruit_SSD1306 &d, int cx, int y) {          // the hot water: a tap with a drop
    d.fillRect(cx - 6, y + 1, 9, 3, SSD1306_WHITE);
    d.fillRect(cx - 3, y - 1, 3, 2, SSD1306_WHITE);
    d.fillRect(cx + 1, y + 1, 3, 5, SSD1306_WHITE);
    d.drawPixel(cx + 2, y + 8, SSD1306_WHITE);
    d.drawFastHLine(cx + 1, y + 9, 3, SSD1306_WHITE);
}

// The grid: a pylon, 10 high (big: 18, with its cross braces)
static void drawPylon(Adafruit_SSD1306 &d, int cx, int y, bool big) {
    int h = big ? 18 : 10, w = big ? 7 : 4;
    d.drawLine(cx, y, cx - w, y + h, SSD1306_WHITE);
    d.drawLine(cx, y, cx + w, y + h, SSD1306_WHITE);
    d.drawFastHLine(cx - w, y + (big ? 4 : 3), 2 * w + 1, SSD1306_WHITE);
    int inner = big ? 5 : 3;
    d.drawFastHLine(cx - inner, y + (big ? 9 : 6), 2 * inner + 1, SSD1306_WHITE);
    if (big) {
        d.drawLine(cx - 4, y + 9, cx + 6, y + 18, SSD1306_WHITE);
        d.drawLine(cx + 4, y + 9, cx - 6, y + 18, SSD1306_WHITE);
    }
}

static void drawHouse(Adafruit_SSD1306 &d, int cx, int y) {        // 23x18
    d.drawLine(cx - 11, y + 8, cx, y, SSD1306_WHITE);
    d.drawLine(cx, y, cx + 11, y + 8, SSD1306_WHITE);
    d.drawRect(cx - 8, y + 7, 17, 11, SSD1306_WHITE);
    d.fillRect(cx - 2, y + 11, 5, 7, SSD1306_WHITE);
}

void renderHeatpumpView(Adafruit_SSD1306 &d, const EnergyData &e, unsigned long frame, bool nl, bool fahrenheit) {
    d.clearDisplay();
    d.setTextWrap(false);
    d.setTextColor(SSD1306_WHITE);
    d.cp437(true);
    bool running = energyRunning(e);
    drawOutdoorUnit(d, 0, 2, running ? (int)(frame % 18) : 1, e.mode == ENERGY_MODE_DEFROST);
    char b[24];
    energyText(d, 127, 0, 1, energyModeLabel(e, nl), 1);
    formatWatts(b, sizeof(b), running ? e.hpPowerW : ENERGY_NONE, false);
    energyText(d, 127, 12, 2, b, 1);
    if (running && e.hpCop10 != ENERGY_NONE && e.hpCop10 > 0) {
        snprintf(b, sizeof(b), "COP %ld.%ld", (long)(e.hpCop10 / 10), (long)(e.hpCop10 % 10));
        energyText(d, 127, 30, 1, b, 1);
    }
    d.drawFastHLine(0, 40, 128, SSD1306_WHITE);
    char flow[8], ret[8];
    energyDegrees(flow, sizeof(flow), e.flowC10, fahrenheit);
    energyDegrees(ret, sizeof(ret), e.returnC10, fahrenheit);
    snprintf(b, sizeof(b), "%s>%s", flow, ret);
    drawRadiator(d, 21, 44);
    energyText(d, 21, 56, 1, b, 2);
    drawFir(d, 70, 44);
    energyDegrees(b, sizeof(b), e.outsideC10, fahrenheit);
    energyText(d, 70, 56, 1, b, 2);
    drawTap(d, 108, 44);
    energyDegrees(b, sizeof(b), e.hotWaterC10, fahrenheit);
    energyText(d, 108, 56, 1, b, 2);
    d.cp437(false);
    d.setTextSize(1);
}

void renderSolarView(Adafruit_SSD1306 &d, const EnergyData &e, int hourNow, bool night, bool nl) {
    d.clearDisplay();
    d.setTextWrap(false);
    d.setTextColor(SSD1306_WHITE);
    d.cp437(true);
    ScaledCanvas sc = unscaled(d);
    if (night) drawSmallMoon(sc, 9, 9, 6);
    else drawSmallSun(sc, 9, 9, 5);
    // Now: a big number, its unit small after it
    char b[24];
    int32_t w = e.pvPowerW;
    if (w == ENERGY_NONE) snprintf(b, sizeof(b), "-");
    else if (w >= 1000) snprintf(b, sizeof(b), "%ld.%02ld", (long)(w / 1000), (long)((w % 1000) / 10));
    else snprintf(b, sizeof(b), "%ld", (long)(w < 0 ? 0 : w));
    energyText(d, 24, 2, 2, b);
    if (w != ENERGY_NONE) energyText(d, 24 + energyTextWidth(b, 2) + 3, 9, 1, w >= 1000 ? "kW" : "W");
    // Today so far, and the grid: an arrow to the pylon (going out) or from it (coming in)
    if (e.pvTodayWh != ENERGY_NONE) {
        snprintf(b, sizeof(b), "%ld.%ld kWh", (long)(e.pvTodayWh / 1000), (long)((e.pvTodayWh % 1000) / 100));
        energyText(d, 24, 20, 1, b);
    }
    if (e.gridW != ENERGY_NONE) {
        drawPylon(d, 122, 17, false);
        if (e.gridW != 0) {
            char watts[12];
            formatWatts(watts, sizeof(watts), e.gridW, true);
            snprintf(b, sizeof(b), "%c%s", e.gridW < 0 ? 0x1A : 0x1B, watts);   // code page 437 -> and <-
            energyText(d, 115, 20, 1, b, 1);
        }
    }
    d.cp437(false);
    d.setTextSize(1);
    if (!e.hasHours) return;
    // Today per hour, 05:00 to 21:00: the hours past filled, the hour now open (still counting), to come a dot
    int peak = 1;
    for (int i = 0; i < 24; i++) if (e.pvHourWh[i] > peak) peak = e.pvHourWh[i];
    const int base = 63, height = 31;
    for (int hr = 5; hr <= 21; hr++) {
        int x = 4 + (hr - 5) * 7, bh = (int)((long)e.pvHourWh[hr] * height / peak);
        if (hr > hourNow) d.drawPixel(x + 2, base, SSD1306_WHITE);
        else if (bh <= 1) d.drawFastHLine(x, base, 5, SSD1306_WHITE);
        else if (hr == hourNow) d.drawRect(x, base - bh + 1, 5, bh, SSD1306_WHITE);
        else d.fillRect(x, base - bh + 1, 5, bh, SSD1306_WHITE);
    }
}

// Dots running from x0 to x1 (either way) at y: the way the power goes
static void energyFlowDots(Adafruit_SSD1306 &d, int x0, int x1, int y, unsigned long frame) {
    int dir = x1 > x0 ? 1 : -1, len = abs(x1 - x0);
    for (int p = (int)(frame * 2 % 6); p < len; p += 6) d.fillRect(x0 + dir * p, y - 1, 2, 2, SSD1306_WHITE);
}

void renderEnergyFlowView(Adafruit_SSD1306 &d, const EnergyData &e, unsigned long frame, bool nl) {
    d.clearDisplay();
    d.setTextWrap(false);
    d.setTextColor(SSD1306_WHITE);
    char b[24];
    ScaledCanvas sc = unscaled(d);
    drawSmallSun(sc, 14, 12, 6);
    drawHouse(d, 64, 2);
    drawPylon(d, 113, 2, true);
    if (e.pvPowerW != ENERGY_NONE && e.pvPowerW > 0) energyFlowDots(d, 28, 50, 12, frame);
    if (e.gridW != ENERGY_NONE && e.gridW < 0) energyFlowDots(d, 78, 103, 12, frame);
    else if (e.gridW != ENERGY_NONE && e.gridW > 0) energyFlowDots(d, 103, 78, 12, frame);
    formatWatts(b, sizeof(b), e.pvPowerW, true);
    energyText(d, 14, 27, 1, b, 2);
    formatWatts(b, sizeof(b), energyHouseW(e), true);
    energyText(d, 64, 27, 1, b, 2);
    formatWatts(b, sizeof(b), e.gridW, true);
    energyText(d, 113, 27, 1, b, 2);
    d.drawFastHLine(0, 37, 128, SSD1306_WHITE);
    if (e.mode != ENERGY_MODE_NONE || e.hpPowerW != ENERGY_NONE) {
        // The heat pump's share of the house
        bool running = energyRunning(e);
        drawSmallOutdoorUnit(d, 2, 44, running ? (int)(frame % 18) : 1);
        if (running) {
            formatWatts(b, sizeof(b), e.hpPowerW, true);
            energyText(d, 30, 46, 2, b);
        } else {
            energyText(d, 30, 49, 1, nl ? "warmtepomp uit" : "heat pump off");
        }
    } else if (e.pvTodayWh != ENERGY_NONE) {
        // No heat pump: what the panels made today
        drawSmallSun(sc, 11, 52, 4);
        snprintf(b, sizeof(b), "%ld.%ld", (long)(e.pvTodayWh / 1000), (long)((e.pvTodayWh % 1000) / 100));
        energyText(d, 30, 46, 2, b);
        energyText(d, 30 + energyTextWidth(b, 2) + 3, 53, 1, nl ? "kWh vandaag" : "kWh today");
    }
    d.setTextSize(1);
}

void renderEnergyMissingView(Adafruit_SSD1306 &d, int screen, const char* line1, const char* line2) {
    d.clearDisplay();
    d.setTextWrap(false);
    d.setTextColor(SSD1306_WHITE);
    if (screen == SCREEN_HEATPUMP) drawOutdoorUnit(d, 46, 2, 1, false);
    else if (screen == SCREEN_SOLAR || screen == SCREEN_FLOWER) { ScaledCanvas sc = unscaled(d); drawSmallSun(sc, 64, 14, 8); }
    else drawHouse(d, 64, 6);
    energyText(d, 64, 40, 1, line1, 2);
    energyText(d, 64, 52, 1, line2, 2);
}
