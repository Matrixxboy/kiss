// =============================================================================
// ESP32 Touchscreen BLE HID Command Controller
// Modular architecture:
//   - config.h           : Pin definitions, limits, palette, shared types
//   - sd_manager         : SD card mounting, browsing, file CRUD, logging
//   - settings_manager   : Device settings persistence (/config/settings.json)
//   - ble_manager        : BLE HID keyboard operations & connection state
//   - command_manager    : JSON profile loading, validation, non-blocking runner
//   - touch_manager      : XPT2046 touch polling, calibration, swipe detection
//   - display_manager    : 240x320 ILI9341 UI, navigation, modals, keyboard
// =============================================================================

#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <Preferences.h>
#include <BLEDevice.h>
#include <BLEHIDDevice.h>
#include <BleKeyboard.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <XPT2046_Touchscreen.h>
#include <ArduinoJson.h>

#include "config.h"
#include "sd_manager.h"
#include "settings_manager.h"
#include "ble_manager.h"
#include "command_manager.h"
#include "touch_manager.h"
#include "display_manager.h"

// Instantiate modular subsystems
SDManager       sdManager;
SettingsManager settingsManager(sdManager);
BLEManager      bleManager;
CommandManager  commandManager(sdManager, bleManager, settingsManager);
TouchManager    touchManager;
DisplayManager  displayManager(sdManager, settingsManager, bleManager, commandManager, touchManager);

void setup() {
  Serial.begin(115200);
  Serial.println();
  Serial.println("[" FW_NAME " v" FW_VERSION "] Booting...");

  // Ensure all SPI chip-select pins start deselected (HIGH)
  if (TFT_CS_PIN >= 0)   { pinMode(TFT_CS_PIN, OUTPUT);   digitalWrite(TFT_CS_PIN, HIGH); }
  if (TOUCH_CS_PIN >= 0) { pinMode(TOUCH_CS_PIN, OUTPUT); digitalWrite(TOUCH_CS_PIN, HIGH); }
  if (SD_CS_PIN >= 0)    { pinMode(SD_CS_PIN, OUTPUT);    digitalWrite(SD_CS_PIN, HIGH); }

  // Initialize shared SPI bus
  SPI.begin(SPI_SCK_PIN, SPI_MISO_PIN, SPI_MOSI_PIN);

  // 1. Initialize display first and show matrixxboy purple boot loading screen
  settingsManager.loadDefaults();
  settingsManager.loadTouchCalFromFlash();
  displayManager.begin();
  displayManager.showBootScreen("Initializing display...", 15);

  // 2. Initialize touch controller with flash-stored calibration
  displayManager.showBootScreen("Loading touch calibration...", 35);
  touchManager.begin(TOUCH_CS_PIN, TOUCH_IRQ_PIN);
  touchManager.setCalibration(settingsManager.data().touchCal);

  // 3. Mount SD card (graceful fallback if missing)
  displayManager.showBootScreen("Mounting SD card...", 55);
  bool sdOk = sdManager.begin(SD_CS_PIN);
  if (sdOk) {
    Serial.println("[SD] Mounted successfully");
  } else {
    Serial.printf("[SD] Unavailable: %s (using built-in safe commands)\n", sdManager.getLastError());
  }

  // 4. Load device settings from SD card (calibration stays from flash)
  displayManager.showBootScreen("Loading settings...", 72);
  settingsManager.load();
  displayManager.setBrightness(settingsManager.data().brightness);
  touchManager.setCalibration(settingsManager.data().touchCal);

  // 5. Load active command profile from SD card (or built-in safe set)
  displayManager.showBootScreen("Loading command profiles...", 86);
  if (sdOk) {
    if (commandManager.loadProfile(settingsManager.data().activeProfile)) {
      Serial.printf("[CMD] Loaded profile: %s (%d commands)\n",
                    commandManager.getProfileName(), commandManager.getCount());
    } else {
      Serial.printf("[CMD] Profile load error: %s\n", commandManager.getLastLoadError());
    }
  } else {
    commandManager.loadFallbackCommands();
  }

  // 6. Start BLE HID keyboard advertising (UI remains usable even when unpaired)
  displayManager.showBootScreen("Starting Bluetooth HID...", 96);
  bleManager.begin(settingsManager.data().deviceName,
                   settingsManager.data().manufacturer,
                   100);
  Serial.printf("[BLE] Advertising as '%s'\n", bleManager.getDeviceName());

  // Play a short smooth flag-wave finale once everything is ready
  for (uint8_t f = 0; f < 10; f++) {
    displayManager.showBootScreen("Ready!", 100 + f * 3);
    delay(45);
  }
  displayManager.requestFullRedraw();
}

void loop() {
  // Serial shortcuts (115200 baud): 'c' = calibrate, 't' = touch diag, 's' = retry SD, 'b' = clear BLE bonds
  if (Serial.available()) {
    char ch = Serial.read();
    if (ch == 'c' || ch == 'C') {
      displayManager.navigateTo(SCR_CALIBRATE);
    } else if (ch == 't' || ch == 'T') {
      touchManager.printRawDiagnostic();
    } else if (ch == 'b' || ch == 'B') {
      bleManager.clearBonds();
      displayManager.requestFullRedraw();
    } else if (ch == 's' || ch == 'S') {
      if (sdManager.retryMount()) {
        settingsManager.load();
        displayManager.setBrightness(settingsManager.data().brightness);
        touchManager.setCalibration(settingsManager.data().touchCal);
        commandManager.loadProfile(settingsManager.data().activeProfile);
        Serial.printf("[CMD] Loaded profile: %s (%d commands)\n",
                      commandManager.getProfileName(), commandManager.getCount());
        displayManager.requestFullRedraw();
      }
    }
  }

  // Non-blocking subsystem updates
  sdManager.update();
  bleManager.update();
  commandManager.update();

  // Touch input polling & routing
  const TouchEvent& ev = touchManager.update();
  if (ev.justPressed || ev.swipeDir != 0) {
    displayManager.handleTouch(ev);
  }

  // UI rendering, progress bar ticks, toast expiry, screen sleep
  displayManager.update();

  // Yield briefly for BLE/RTOS housekeeping without stalling touch responsiveness
  delay(2);
}
