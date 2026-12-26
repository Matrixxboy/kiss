#include "settings_manager.h"
#include <ArduinoJson.h>
#include <Preferences.h>

static const char* NVS_CAL_NS = "hid_cal";

SettingsManager::SettingsManager(SDManager& sd)
  : _sd(sd), _dirty(false) {
  loadDefaults();
}

void SettingsManager::loadDefaults() {
  strncpy(_settings.deviceName, "KISS", sizeof(_settings.deviceName) - 1);
  _settings.deviceName[sizeof(_settings.deviceName) - 1] = '\0';

  strncpy(_settings.manufacturer, "matrixxboy", sizeof(_settings.manufacturer) - 1);
  _settings.manufacturer[sizeof(_settings.manufacturer) - 1] = '\0';

  strncpy(_settings.activeProfile, DEFAULT_PROFILE_PATH, sizeof(_settings.activeProfile) - 1);
  _settings.activeProfile[sizeof(_settings.activeProfile) - 1] = '\0';

  _settings.typingDelayMs    = 25;
  _settings.stepTimeoutMs    = 10000;
  _settings.commandTimeoutMs = 30000;
  _settings.brightness       = 220;
  _settings.rotation         = 0;
  _settings.screenTimeoutSec = 0; // 0 = Always On
  _settings.requireConfirmAll = true;
  _settings.autoReconnect    = true;
  _settings.enableHistoryLog = true;

  // Typical XPT2046 raw calibration defaults for 2.4"/2.8" ILI9341 modules
  _settings.touchCal.minX    = 300;
  _settings.touchCal.maxX    = 3800;
  _settings.touchCal.minY    = 250;
  _settings.touchCal.maxY    = 3800;
  _settings.touchCal.swapXY  = false;
  _settings.touchCal.invertX = false;
  _settings.touchCal.invertY = false;

  _dirty = false;
}

bool SettingsManager::loadTouchCalFromFlash() {
  Preferences prefs;
  if (!prefs.begin(NVS_CAL_NS, true)) { // read-only
    return false;
  }
  bool hasCal = prefs.getBool("saved", false);
  if (hasCal) {
    _settings.touchCal.minX    = prefs.getShort("minX", _settings.touchCal.minX);
    _settings.touchCal.maxX    = prefs.getShort("maxX", _settings.touchCal.maxX);
    _settings.touchCal.minY    = prefs.getShort("minY", _settings.touchCal.minY);
    _settings.touchCal.maxY    = prefs.getShort("maxY", _settings.touchCal.maxY);
    _settings.touchCal.swapXY  = prefs.getBool("swapXY", _settings.touchCal.swapXY);
    _settings.touchCal.invertX = prefs.getBool("invertX", _settings.touchCal.invertX);
    _settings.touchCal.invertY = prefs.getBool("invertY", _settings.touchCal.invertY);
    Serial.printf("[CAL] Loaded from flash: swap=%d minX=%d maxX=%d invX=%d minY=%d maxY=%d invY=%d\n",
                  _settings.touchCal.swapXY, _settings.touchCal.minX, _settings.touchCal.maxX,
                  _settings.touchCal.invertX, _settings.touchCal.minY, _settings.touchCal.maxY,
                  _settings.touchCal.invertY);
  }
  prefs.end();
  return hasCal;
}

bool SettingsManager::saveTouchCalToFlash() {
  Preferences prefs;
  if (!prefs.begin(NVS_CAL_NS, false)) { // read-write
    return false;
  }
  prefs.putShort("minX", _settings.touchCal.minX);
  prefs.putShort("maxX", _settings.touchCal.maxX);
  prefs.putShort("minY", _settings.touchCal.minY);
  prefs.putShort("maxY", _settings.touchCal.maxY);
  prefs.putBool("swapXY", _settings.touchCal.swapXY);
  prefs.putBool("invertX", _settings.touchCal.invertX);
  prefs.putBool("invertY", _settings.touchCal.invertY);
  prefs.putBool("saved", true);
  prefs.end();
  Serial.println("[CAL] Saved to ESP32 flash (NVS)");
  return true;
}

bool SettingsManager::load() {
  loadDefaults();
  bool calInFlash = loadTouchCalFromFlash();
  if (!_sd.isMounted()) {
    return calInFlash;
  }

  String raw;
  if (!_sd.readFileToString(SETTINGS_PATH, raw, 4096)) {
    // Missing settings file is fine; create one with safe defaults
    return save();
  }

#if ARDUINOJSON_VERSION_MAJOR >= 7
  JsonDocument doc;
#else
  StaticJsonDocument<1024> doc;
#endif

  DeserializationError err = deserializeJson(doc, raw);
  if (err) {
    return false;
  }

  if (doc["deviceName"].is<const char*>()) {
    strncpy(_settings.deviceName, doc["deviceName"].as<const char*>(), sizeof(_settings.deviceName) - 1);
    _settings.deviceName[sizeof(_settings.deviceName) - 1] = '\0';
  }
  if (doc["manufacturer"].is<const char*>()) {
    strncpy(_settings.manufacturer, doc["manufacturer"].as<const char*>(), sizeof(_settings.manufacturer) - 1);
    _settings.manufacturer[sizeof(_settings.manufacturer) - 1] = '\0';
  }
  if (doc["activeProfile"].is<const char*>()) {
    const char* p = doc["activeProfile"].as<const char*>();
    if (SDManager::isValidPath(p)) {
      strncpy(_settings.activeProfile, p, sizeof(_settings.activeProfile) - 1);
      _settings.activeProfile[sizeof(_settings.activeProfile) - 1] = '\0';
    }
  }

  _settings.typingDelayMs    = constrain(doc["typingDelayMs"]    | _settings.typingDelayMs, 5, 200);
  _settings.stepTimeoutMs    = constrain(doc["stepTimeoutMs"]    | _settings.stepTimeoutMs, 1000, 60000);
  _settings.commandTimeoutMs = constrain(doc["commandTimeoutMs"] | _settings.commandTimeoutMs, 5000UL, 120000UL);
  _settings.brightness       = constrain(doc["brightness"]       | _settings.brightness, 25, 255);
  _settings.rotation         = constrain(doc["rotation"]         | _settings.rotation, 0, 3);
  _settings.screenTimeoutSec = doc["screenTimeoutSec"] | _settings.screenTimeoutSec;
  _settings.requireConfirmAll = doc["requireConfirmAll"] | true;
  _settings.autoReconnect    = doc["autoReconnect"] | true;
  _settings.enableHistoryLog = doc["enableHistoryLog"] | true;

  // Touch calibration is loaded exclusively from ESP32 flash (NVS), not SD card
  _dirty = false;
  return true;
}

bool SettingsManager::save() {
  if (!_sd.isMounted()) {
    return false;
  }
  _sd.ensureDir(DIR_CONFIG);

#if ARDUINOJSON_VERSION_MAJOR >= 7
  JsonDocument doc;
#else
  StaticJsonDocument<1024> doc;
#endif

  doc["deviceName"]       = _settings.deviceName;
  doc["manufacturer"]     = _settings.manufacturer;
  doc["activeProfile"]    = _settings.activeProfile;
  doc["typingDelayMs"]    = _settings.typingDelayMs;
  doc["stepTimeoutMs"]    = _settings.stepTimeoutMs;
  doc["commandTimeoutMs"] = _settings.commandTimeoutMs;
  doc["brightness"]       = _settings.brightness;
  doc["rotation"]         = _settings.rotation;
  doc["screenTimeoutSec"] = _settings.screenTimeoutSec;
  doc["requireConfirmAll"] = _settings.requireConfirmAll;
  doc["autoReconnect"]    = _settings.autoReconnect;
  doc["enableHistoryLog"] = _settings.enableHistoryLog;

  // Touch calibration is persisted in ESP32 internal flash (NVS), not on SD card
  String out;
  serializeJsonPretty(doc, out);
  if (_sd.writeStringToFile(SETTINGS_PATH, out)) {
    _dirty = false;
    return true;
  }
  return false;
}

void SettingsManager::setActiveProfile(const char* path) {
  if (!SDManager::isValidPath(path)) return;
  strncpy(_settings.activeProfile, path, sizeof(_settings.activeProfile) - 1);
  _settings.activeProfile[sizeof(_settings.activeProfile) - 1] = '\0';
  _dirty = true;
}

void SettingsManager::adjustTypingDelay(int16_t delta) {
  int32_t v = (int32_t)_settings.typingDelayMs + delta;
  _settings.typingDelayMs = (uint16_t)constrain(v, 5, 200);
  _dirty = true;
}

void SettingsManager::adjustStepTimeout(int16_t delta) {
  int32_t v = (int32_t)_settings.stepTimeoutMs + delta;
  _settings.stepTimeoutMs = (uint16_t)constrain(v, 1000, 60000);
  _dirty = true;
}

void SettingsManager::adjustCommandTimeout(int32_t delta) {
  int64_t v = (int64_t)_settings.commandTimeoutMs + delta;
  _settings.commandTimeoutMs = (uint32_t)constrain(v, 5000, 120000);
  _dirty = true;
}

void SettingsManager::adjustBrightness(int16_t delta) {
  int32_t v = (int32_t)_settings.brightness + delta;
  _settings.brightness = (uint8_t)constrain(v, 25, 255);
  _dirty = true;
}

void SettingsManager::cycleScreenTimeout() {
  switch (_settings.screenTimeoutSec) {
    case 0:   _settings.screenTimeoutSec = 30;  break;
    case 30:  _settings.screenTimeoutSec = 60;  break;
    case 60:  _settings.screenTimeoutSec = 120; break;
    case 120: _settings.screenTimeoutSec = 300; break;
    default:  _settings.screenTimeoutSec = 0;   break;
  }
  _dirty = true;
}
