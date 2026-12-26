#ifndef BLE_MANAGER_H
#define BLE_MANAGER_H

#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEHIDDevice.h>
#include <BleKeyboard.h>
#include "config.h"

class BLEManager {
public:
  BLEManager();
  ~BLEManager();

  bool begin(const char* deviceName, const char* manufacturer = "Espressif", uint8_t battery = 100);
  void update(); // Tracks connection state changes non-blockingly

  bool isConnected() const;
  BleConnState getState() const { return _state; }
  bool consumeStateChanged();
  const char* getDeviceName() const { return _deviceName; }
  const char* getStateText() const;
  uint32_t getConnectedSeconds() const;
  uint32_t getDisconnectCount() const { return _disconnectCount; }

  // Safe keyboard operations (no-ops when disconnected)
  bool sendChar(char c);
  bool pressKey(uint8_t key);
  bool releaseKey(uint8_t key);
  void releaseAll();
  bool sendCombo(uint8_t modifiers, uint8_t key);
  bool sendMediaKey(const char* mediaName);

  // Pairing / advertising management
  void restartAdvertising();
  int clearBonds();
  void setBatteryLevel(uint8_t level);

  // Key name resolution for SD card macros
  static uint8_t resolveKeyCode(const char* name);

private:
  BleKeyboard* _kbd;
  char _deviceName[24];
  char _manufacturer[24];
  BleConnState _state;
  bool _stateChanged;
  uint32_t _connectedAtMs;
  uint32_t _disconnectCount;
  bool _active;
};

#endif // BLE_MANAGER_H
