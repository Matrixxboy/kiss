#include "touch_manager.h"

TouchManager::TouchManager()
  : _ts(TOUCH_CS_PIN), // Poll mode over SPI (works even when T_IRQ is unconnected)
    _wasDown(false),
    _longFired(false),
    _downX(0),
    _downY(0),
    _downAtMs(0),
    _lastReleaseMs(0),
    _lastSampleMs(0) {
  _cal.minX = 300;
  _cal.maxX = 3800;
  _cal.minY = 250;
  _cal.maxY = 3800;
  _cal.swapXY = false;
  _cal.invertX = false;
  _cal.invertY = false;
  memset(&_event, 0, sizeof(_event));
}

void TouchManager::deselectOtherSpi() {
  if (TFT_CS_PIN >= 0) digitalWrite(TFT_CS_PIN, HIGH);
  if (SD_CS_PIN >= 0)  digitalWrite(SD_CS_PIN, HIGH);
}

bool TouchManager::begin(int8_t csPin, int8_t irqPin) {
  (void)irqPin;
  pinMode(csPin, OUTPUT);
  digitalWrite(csPin, HIGH);
  deselectOtherSpi();
  return _ts.begin(SPI);
}

void TouchManager::setCalibration(const TouchCalibration& cal) {
  _cal = cal;
}

void TouchManager::mapRawToScreen(int16_t rx, int16_t ry, int16_t& sx, int16_t& sy) const {
  int16_t tx = _cal.swapXY ? ry : rx;
  int16_t ty = _cal.swapXY ? rx : ry;

  int32_t mx = map(tx, _cal.minX, _cal.maxX, 0, SCREEN_W - 1);
  int32_t my = map(ty, _cal.minY, _cal.maxY, 0, SCREEN_H - 1);

  if (_cal.invertX) mx = (SCREEN_W - 1) - mx;
  if (_cal.invertY) my = (SCREEN_H - 1) - my;

  sx = (int16_t)constrain(mx, 0, SCREEN_W - 1);
  sy = (int16_t)constrain(my, 0, SCREEN_H - 1);
}

const TouchEvent& TouchManager::update() {
  // Clear one-shot flags
  _event.justPressed  = false;
  _event.justReleased = false;
  _event.longPressed  = false;
  _event.swipeDir     = 0;

  uint32_t now = millis();
  if (now - _lastSampleMs < SAMPLE_MS) {
    return _event;
  }
  _lastSampleMs = now;

  deselectOtherSpi();
  bool down = _ts.touched();

  if (down) {
    // Take 5 samples and average to eliminate resistive touch jitter
    int32_t sumX = 0, sumY = 0, sumZ = 0;
    uint8_t valid = 0;
    for (uint8_t i = 0; i < 5; i++) {
      TS_Point p = _ts.getPoint();
      if (p.z >= 60 && p.x > 20 && p.y > 20 && p.x < 4080 && p.y < 4080) {
        sumX += p.x;
        sumY += p.y;
        sumZ += p.z;
        valid++;
      }
    }

    if (valid < 2) {
      down = false;
    } else {
      int16_t avgX = (int16_t)(sumX / valid);
      int16_t avgY = (int16_t)(sumY / valid);
      int16_t avgZ = (int16_t)(sumZ / valid);
      int16_t sx, sy;
      mapRawToScreen(avgX, avgY, sx, sy);
      _event.rawX = avgX;
      _event.rawY = avgY;
      _event.x = sx;
      _event.y = sy;
      _event.pressed = true;

      if (!_wasDown && (now - _lastReleaseMs > 90)) {
        _wasDown = true;
        _longFired = false;
        _downX = sx;
        _downY = sy;
        _downAtMs = now;
        _event.justPressed = true;
        Serial.printf("[TOUCH] raw=(%d,%d,z=%d) screen=(%d,%d)\n", avgX, avgY, avgZ, sx, sy);
      } else if (_wasDown && !_longFired && (now - _downAtMs >= LONG_PRESS_MS)) {
        if (abs(sx - _downX) < 16 && abs(sy - _downY) < 16) {
          _longFired = true;
          _event.longPressed = true;
        }
      }
    }
  }

  if (!down && _wasDown) {
    _wasDown = false;
    _event.pressed = false;
    _event.justReleased = true;
    _lastReleaseMs = now;

    int16_t dy = _event.y - _downY;
    int16_t dx = _event.x - _downX;
    if (abs(dy) >= SWIPE_THRESH && abs(dy) > abs(dx)) {
      _event.swipeDir = (dy < 0) ? -1 : 1; // -1 = dragged up, +1 = dragged down
    }
  }

  return _event;
}

void TouchManager::printRawDiagnostic() {
  deselectOtherSpi();
  bool t = _ts.touched();
  TS_Point p = _ts.getPoint();
  Serial.printf("[TOUCH DIAG] touched=%d rawX=%d rawY=%d z=%d\n", t ? 1 : 0, p.x, p.y, p.z);
}

bool TouchManager::hitRect(int16_t tx, int16_t ty, int16_t x, int16_t y, int16_t w, int16_t h) {
  return (tx >= x && tx <= (x + w) && ty >= y && ty <= (y + h));
}
