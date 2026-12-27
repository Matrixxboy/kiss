#include "ble_manager.h"
#include <esp_gap_ble_api.h>

BLEManager::BLEManager()
  : _kbd(nullptr),
    _state(BLE_STATE_OFF),
    _stateChanged(false),
    _connectedAtMs(0),
    _disconnectCount(0),
    _active(false) {
  strncpy(_deviceName, "KISS", sizeof(_deviceName) - 1);
  _deviceName[sizeof(_deviceName) - 1] = '\0';
  strncpy(_manufacturer, "matrixxboy", sizeof(_manufacturer) - 1);
  _manufacturer[sizeof(_manufacturer) - 1] = '\0';
}

BLEManager::~BLEManager() {
  if (_kbd) {
    _kbd->releaseAll();
    delete _kbd;
    _kbd = nullptr;
  }
}

bool BLEManager::begin(const char* deviceName, const char* manufacturer, uint8_t battery) {
  if (deviceName && deviceName[0] != '\0') {
    strncpy(_deviceName, deviceName, sizeof(_deviceName) - 1);
    _deviceName[sizeof(_deviceName) - 1] = '\0';
  }
  if (manufacturer && manufacturer[0] != '\0') {
    strncpy(_manufacturer, manufacturer, sizeof(_manufacturer) - 1);
    _manufacturer[sizeof(_manufacturer) - 1] = '\0';
  }

  if (_kbd) {
    // Do NOT delete/re-new BleKeyboard on a live Bluedroid stack — update GAP name & restart advertising.
    strncpy(_deviceName, deviceName ? deviceName : _deviceName, sizeof(_deviceName) - 1);
    _deviceName[sizeof(_deviceName) - 1] = '\0';
    esp_ble_gap_set_device_name(_deviceName);
    restartAdvertising();
    return true;
  }

  _kbd = new BleKeyboard(_deviceName, _manufacturer, battery);
  _kbd->begin();

  // Fix Windows 10/11 connect-disconnect loop:
  // BleKeyboard 0.3.2 sets ESP_LE_AUTH_REQ_SC_MITM_BOND without IO capabilities,
  // which iOS accepts but Windows 10/11 drops. Use standard Just Works bonding.
  uint8_t auth_req = ESP_LE_AUTH_BOND;
  uint8_t iocap    = ESP_IO_CAP_NONE;
  uint8_t init_key = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK;
  uint8_t rsp_key  = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK;
  esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE, &auth_req, sizeof(uint8_t));
  esp_ble_gap_set_security_param(ESP_BLE_SM_IOCAP_MODE,      &iocap,    sizeof(uint8_t));
  esp_ble_gap_set_security_param(ESP_BLE_SM_SET_INIT_KEY,    &init_key, sizeof(uint8_t));
  esp_ble_gap_set_security_param(ESP_BLE_SM_SET_RSP_KEY,     &rsp_key,  sizeof(uint8_t));

  // Log stored BLE bonds at boot so stale bonding loops are obvious immediately
  int bondCount = esp_ble_get_bond_device_num();
  Serial.printf("[BLE] Started '%s' (stored bonds: %d, auth=JUST_WORKS_BOND)\n", _deviceName, bondCount);

  _active = true;
  _state = BLE_STATE_ADVERTISING;
  _stateChanged = true;
  return true;
}

void BLEManager::update() {
  if (!_active || !_kbd) {
    if (_state != BLE_STATE_OFF) {
      _state = BLE_STATE_OFF;
      _stateChanged = true;
    }
    return;
  }

  // Throttle BLE status polling to 250 ms to avoid unnecessary load / UI thrash
  static uint32_t lastPollMs = 0;
  uint32_t now = millis();
  if (now - lastPollMs < 250UL) return;
  lastPollMs = now;

  BleConnState next = _kbd->isConnected() ? BLE_STATE_CONNECTED : BLE_STATE_ADVERTISING;
  if (next != _state) {
    if (_state == BLE_STATE_CONNECTED && next == BLE_STATE_ADVERTISING) {
      _disconnectCount++;
      _connectedAtMs = 0;
      Serial.println("[BLE] Disconnected");
    } else if (next == BLE_STATE_CONNECTED) {
      _connectedAtMs = now;
      Serial.println("[BLE] Connected");
    }
    _state = next;
    _stateChanged = true;
  }
}

bool BLEManager::isConnected() const {
  return (_kbd && _active && _kbd->isConnected());
}

bool BLEManager::consumeStateChanged() {
  bool c = _stateChanged;
  _stateChanged = false;
  return c;
}

const char* BLEManager::getStateText() const {
  switch (_state) {
    case BLE_STATE_CONNECTED:   return "Connected";
    case BLE_STATE_ADVERTISING: return "Advertising";
    default:                    return "Off";
  }
}

uint32_t BLEManager::getConnectedSeconds() const {
  if (_state != BLE_STATE_CONNECTED || _connectedAtMs == 0) return 0;
  return (millis() - _connectedAtMs) / 1000UL;
}

bool BLEManager::sendChar(char c) {
  if (!isConnected()) return false;
  _kbd->print(c);
  return true;
}

bool BLEManager::pressKey(uint8_t key) {
  if (!isConnected() || key == 0) return false;
  _kbd->press(key);
  return true;
}

bool BLEManager::releaseKey(uint8_t key) {
  if (!isConnected() || key == 0) return false;
  _kbd->release(key);
  return true;
}

void BLEManager::releaseAll() {
  if (_kbd) {
    _kbd->releaseAll();
  }
}

bool BLEManager::sendCombo(uint8_t modifiers, uint8_t key) {
  if (!isConnected()) return false;
  if (modifiers & MOD_CTRL)  _kbd->press(KEY_LEFT_CTRL);
  if (modifiers & MOD_SHIFT) _kbd->press(KEY_LEFT_SHIFT);
  if (modifiers & MOD_ALT)   _kbd->press(KEY_LEFT_ALT);
  if (modifiers & MOD_GUI)   _kbd->press(KEY_LEFT_GUI);
  if (key != 0)              _kbd->press(key);
  return true;
}

bool BLEManager::sendMediaKey(const char* mediaName) {
  if (!isConnected() || !mediaName) return false;
  if (strcasecmp(mediaName, "PLAY_PAUSE") == 0) {
    _kbd->write(KEY_MEDIA_PLAY_PAUSE);
    return true;
  }
  if (strcasecmp(mediaName, "NEXT") == 0) {
    _kbd->write(KEY_MEDIA_NEXT_TRACK);
    return true;
  }
  if (strcasecmp(mediaName, "PREV") == 0) {
    _kbd->write(KEY_MEDIA_PREVIOUS_TRACK);
    return true;
  }
  if (strcasecmp(mediaName, "STOP") == 0) {
    _kbd->write(KEY_MEDIA_STOP);
    return true;
  }
  if (strcasecmp(mediaName, "MUTE") == 0) {
    _kbd->write(KEY_MEDIA_MUTE);
    return true;
  }
  if (strcasecmp(mediaName, "VOL_UP") == 0) {
    _kbd->write(KEY_MEDIA_VOLUME_UP);
    return true;
  }
  if (strcasecmp(mediaName, "VOL_DOWN") == 0) {
    _kbd->write(KEY_MEDIA_VOLUME_DOWN);
    return true;
  }
  if (strcasecmp(mediaName, "CALC") == 0) {
    _kbd->write(KEY_MEDIA_CALCULATOR);
    return true;
  }
  if (strcasecmp(mediaName, "HOME") == 0) {
    _kbd->write(KEY_MEDIA_WWW_HOME);
    return true;
  }
  return false;
}

void BLEManager::restartAdvertising() {
  if (!_active || !_kbd) return;
  _kbd->releaseAll();
  BLEAdvertising* adv = BLEDevice::getAdvertising();
  if (adv) {
    adv->stop();
    delay(40);
    adv->setScanResponse(true);
    adv->setMinPreferred(0x06);
    adv->setMaxPreferred(0x12);
    BLEDevice::startAdvertising();
  }
  Serial.println("[BLE] Advertising restarted safely");
}

int BLEManager::clearBonds() {
  int devNum = esp_ble_get_bond_device_num();
  if (devNum <= 0) {
    Serial.println("[BLE] No stored bonds to clear");
    restartAdvertising();
    return 0;
  }

  esp_ble_bond_dev_t* devList = (esp_ble_bond_dev_t*)malloc(sizeof(esp_ble_bond_dev_t) * devNum);
  if (!devList) return -1;

  int removed = 0;
  if (esp_ble_get_bond_device_list(&devNum, devList) == ESP_OK) {
    for (int i = 0; i < devNum; i++) {
      if (esp_ble_remove_bond_device(devList[i].bd_addr) == ESP_OK) {
        removed++;
      }
    }
  }
  free(devList);

  _disconnectCount = 0;
  _connectedAtMs = 0;
  Serial.printf("[BLE] Cleared %d stored bond(s), restarting advertising\n", removed);
  restartAdvertising();
  return removed;
}

void BLEManager::setBatteryLevel(uint8_t level) {
  if (_kbd) {
    _kbd->setBatteryLevel(level);
  }
}

uint8_t BLEManager::resolveKeyCode(const char* name) {
  if (!name || name[0] == '\0') return 0;

  // Single printable ASCII character
  if (strlen(name) == 1) {
    return (uint8_t)tolower(name[0]);
  }

  if (strcasecmp(name, "RETURN") == 0 || strcasecmp(name, "ENTER") == 0) return KEY_RETURN;
  if (strcasecmp(name, "ESC") == 0 || strcasecmp(name, "ESCAPE") == 0)   return KEY_ESC;
  if (strcasecmp(name, "TAB") == 0)                                       return KEY_TAB;
  if (strcasecmp(name, "BACKSPACE") == 0)                                 return KEY_BACKSPACE;
  if (strcasecmp(name, "DELETE") == 0 || strcasecmp(name, "DEL") == 0)    return KEY_DELETE;
  if (strcasecmp(name, "SPACE") == 0)                                     return ' ';
  if (strcasecmp(name, "UP") == 0)                                        return KEY_UP_ARROW;
  if (strcasecmp(name, "DOWN") == 0)                                      return KEY_DOWN_ARROW;
  if (strcasecmp(name, "LEFT") == 0)                                      return KEY_LEFT_ARROW;
  if (strcasecmp(name, "RIGHT") == 0)                                     return KEY_RIGHT_ARROW;
  if (strcasecmp(name, "HOME") == 0)                                      return KEY_HOME;
  if (strcasecmp(name, "END") == 0)                                       return KEY_END;
  if (strcasecmp(name, "PGUP") == 0 || strcasecmp(name, "PAGE_UP") == 0)  return KEY_PAGE_UP;
  if (strcasecmp(name, "PGDN") == 0 || strcasecmp(name, "PAGE_DOWN") == 0) return KEY_PAGE_DOWN;
  if (strcasecmp(name, "INSERT") == 0)                                    return KEY_INSERT;
  if (strcasecmp(name, "CAPS") == 0 || strcasecmp(name, "CAPSLOCK") == 0) return KEY_CAPS_LOCK;
  if (strcasecmp(name, "SHIFT") == 0)                                     return KEY_LEFT_SHIFT;
  if (strcasecmp(name, "CTRL") == 0)                                      return KEY_LEFT_CTRL;
  if (strcasecmp(name, "ALT") == 0)                                       return KEY_LEFT_ALT;
  if (strcasecmp(name, "GUI") == 0 || strcasecmp(name, "WIN") == 0)       return KEY_LEFT_GUI;
  if (strcasecmp(name, "PRTSCR") == 0)                                    return KEY_PRTSC;

  // Function keys F1..F12
  if ((name[0] == 'F' || name[0] == 'f') && strlen(name) >= 2) {
    int num = atoi(name + 1);
    if (num >= 1 && num <= 12) {
      return (uint8_t)(KEY_F1 + (num - 1));
    }
  }

  return 0;
}
