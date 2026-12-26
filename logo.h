#ifndef LOGO_H
#define LOGO_H

#include <Arduino.h>
#include <Adafruit_GFX.h>
#include "config.h"

// Creepy 20x18 pixel-art skull bitmask for matrixxboy boot flag
// (cracked brow, slanted menacing sockets, gaunt cheeks, wide jagged grin)
static const uint16_t SKULL_W = 20;
static const uint16_t SKULL_H = 18;
static const uint32_t SKULL_ROWS[SKULL_H] PROGMEM = {
  0b00000111111111000000, // 0: broad crown
  0b00011110111111110000, // 1: forehead crack starts
  0b00111111011111111000, // 2: crack zigzags
  0b01111110111111111100, // 3: crack continues
  0b01111111111111111110, // 4: heavy brow ridge
  0b11111111111111111111, // 5: full temple width
  0b11000111111111100011, // 6: sharp angled upper sockets
  0b10000001111110000001, // 7: deep wide sockets
  0b10000000111100000001, // 8: menacing inner slant
  0b11000001100110000011, // 9: nasal tip opens between eyes
  0b01100011000011000110, // 10: gaunt cheekbones + hollow nose
  0b00111110011001111100, // 11: nose bridge septum
  0b00011111111111111000, // 12: upper jaw
  0b00010101010101011000, // 13: eerie wide grin top
  0b00010101010101011000, // 14: sharp tooth gaps
  0b00001101010101100000, // 15: lower teeth interlock
  0b00000111111111000000, // 16: chin
  0b00000011111110000000  // 17: jaw base
};

// Draws a waving dark-violet pixel-art flag with the creepy matrixxboy skull
inline void drawWavingSkullFlag(Adafruit_GFX& tft, int16_t baseX, int16_t baseY, float phase) {
  const int16_t flagCols = 42;  // 42 * 3 = 126px wide
  const int16_t flagRows = 26;  // 26 * 3 = 78px tall
  const int16_t cell     = 3;

  // Clear animation band around flag (keeps pole fixed)
  tft.fillRect(baseX + 6, baseY - 10, flagCols * cell + 8, flagRows * cell + 20, CLR_BG);

  // Flagpole on the left (fixed, metallic lavender)
  tft.fillRect(baseX, baseY - 10, 5, flagRows * cell + 36, CLR_BORDER);
  tft.fillRect(baseX + 1, baseY - 10, 2, flagRows * cell + 36, CLR_TEXT_MUTED);
  tft.fillCircle(baseX + 2, baseY - 12, 4, CLR_DANGER);

  const int16_t skullStartCol = (flagCols - (int16_t)SKULL_W) / 2;
  const int16_t skullStartRow = (flagRows - (int16_t)SKULL_H) / 2;

  for (int16_t col = 0; col < flagCols; col++) {
    // Amplitude ramps up away from the flagpole (fixed edge -> flowing tail)
    float dist = (float)col / (float)(flagCols - 1);
    float wave = sinf(dist * 5.2f - phase) * (1.2f + dist * 4.4f);
    int16_t px = baseX + 6 + col * cell;
    int16_t yOff = (int16_t)roundf(wave);

    // Darker eerie cloth shading along wave crests and troughs
    uint16_t clothClr = (wave > 1.8f) ? 0x2086 :
                        (wave < -1.5f) ? 0x0000 : 0x0822;

    for (int16_t row = 0; row < flagRows; row++) {
      int16_t py = baseY + row * cell + yOff;
      // Slightly tattered right edge for a haunted flag look
      if (col == flagCols - 1 && ((row >= 4 && row <= 6) || (row >= 18 && row <= 20))) {
        continue;
      }

      bool isBorder  = (row == 0 || row == flagRows - 1 || col == flagCols - 1);
      bool isSkull   = false;
      bool isEyeGlow = false;

      if (col >= skullStartCol && col < skullStartCol + (int16_t)SKULL_W &&
          row >= skullStartRow && row < skullStartRow + (int16_t)SKULL_H) {
        int16_t sr = row - skullStartRow;
        int16_t sc = col - skullStartCol;
        uint32_t bits = pgm_read_dword(&SKULL_ROWS[sr]);
        int16_t bitIdx = (SKULL_W - 1) - sc;
        isSkull = (bits >> bitIdx) & 0x01;

        // Piercing glowing red-magenta eyes inside deep black sockets
        if (sr == 8 && (sc == 4 || sc == 15)) {
          isEyeGlow = true;
        }
      }

      uint16_t clr = clothClr;
      if (isBorder) {
        clr = (wave > 0.4f) ? CLR_ACCENT : CLR_PRIMARY_DARK;
      } else if (isEyeGlow) {
        clr = (wave > 0.0f) ? CLR_DANGER : 0xF815; // Crimson-magenta pulse
      } else if (isSkull) {
        clr = (wave > 0.8f) ? CLR_TEXT : 0xB596; // Cold bone gray in shadows
      }
      tft.fillRect(px, py, cell, cell, clr);
    }
  }
}

#endif // LOGO_H
