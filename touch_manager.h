#ifndef TOUCH_MANAGER_H
#define TOUCH_MANAGER_H

#include <Arduino.h>
#include <XPT2046_Touchscreen.h>
#include <SPI.h>
#include "config.h"

struct TouchEvent {
  int16_t x;
  int16_t y;
  int16_t rawX;
  int16_t rawY;
  bool pressed;
  bool justPressed;
  bool justReleased;
  bool longPressed;
  int8_t swipeDir; // -1 = swipe up (scroll down), +1 = swipe down (scroll up), 0 = none
};

class TouchManager {
public:
  TouchManager();

  bool begin(int8_t csPin = TOUCH_CS_PIN, int8_t irqPin = TOUCH_IRQ_PIN);
  void setCalibration(const TouchCalibration& cal);
  const TouchCalibration& getCalibration() const { return _cal; }

  // Non-blocking poll; call once per loop()
  const TouchEvent& update();
  const TouchEvent& lastEvent() const { return _event; }

  // Utility hit-test helper
  static bool hitRect(int16_t tx, int16_t ty, int16_t x, int16_t y, int16_t w, int16_t h);
  void printRawDiagnostic();

private:
  void deselectOtherSpi();
  void mapRawToScreen(int16_t rx, int16_t ry, int16_t& sx, int16_t& sy) const;

  XPT2046_Touchscreen _ts;
  TouchCalibration _cal;
  TouchEvent _event;

  bool _wasDown;
  bool _longFired;
  int16_t _downX;
  int16_t _downY;
  uint32_t _downAtMs;
  uint32_t _lastReleaseMs;
  uint32_t _lastSampleMs;

  static const uint16_t DEBOUNCE_MS   = 55;
  static const uint16_t SAMPLE_MS     = 16;
  static const uint16_t LONG_PRESS_MS = 650;
  static const int16_t  SWIPE_THRESH  = 38;
};

#endif // TOUCH_MANAGER_H
