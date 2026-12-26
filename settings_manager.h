#ifndef SETTINGS_MANAGER_H
#define SETTINGS_MANAGER_H

#include <Arduino.h>
#include "config.h"
#include "sd_manager.h"

class SettingsManager {
public:
  SettingsManager(SDManager& sd);

  void loadDefaults();
  bool load();
  bool save();

  // Touch calibration is stored in ESP32 internal flash (NVS), independent of SD card
  bool loadTouchCalFromFlash();
  bool saveTouchCalToFlash();

  DeviceSettings& data() { return _settings; }
  const DeviceSettings& data() const { return _settings; }

  void markDirty() { _dirty = true; }
  bool isDirty() const { return _dirty; }

  void setActiveProfile(const char* path);
  void adjustTypingDelay(int16_t delta);
  void adjustStepTimeout(int16_t delta);
  void adjustCommandTimeout(int32_t delta);
  void adjustBrightness(int16_t delta);
  void cycleScreenTimeout();

private:
  SDManager& _sd;
  DeviceSettings _settings;
  bool _dirty;
};

#endif // SETTINGS_MANAGER_H
