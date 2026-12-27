#include "display_manager.h"
#include "logo.h"

static const char* const KB_LOWER[3] = {
  "qwertyuiop",
  "asdfghjkl",
  "zxcvbnm"
};
static const char* const KB_UPPER[3] = {
  "QWERTYUIOP",
  "ASDFGHJKL",
  "ZXCVBNM"
};
static const char* const KB_SYMS[3] = {
  "1234567890",
  "-/:;()$&@",
  ".,?!'\"_+"
};

DisplayManager::DisplayManager(SDManager& sd,
                               SettingsManager& settings,
                               BLEManager& ble,
                               CommandManager& cmds,
                               TouchManager& touch)
  : _sd(sd),
    _settings(settings),
    _ble(ble),
    _cmds(cmds),
    _touch(touch),
    _tft(TFT_CS_PIN, TFT_DC_PIN, TFT_RST_PIN),
    _screen(SCR_HOME),
    _prevScreen(SCR_HOME),
    _needsRedraw(true),
    _screenSleeping(false),
    _lastActivityMs(0),
    _lastExecDrawMs(0),
    _lastBtDrawMs(0),
    _lastExecPct(255),
    _lastRenderedExecState(EXEC_IDLE),
    _activeCatFilter(-1),
    _cmdPage(0),
    _fileCount(0),
    _filePage(0),
    _selectedFileIdx(-1),
    _scriptCount(0),
    _scriptPage(0),
    _scriptLineCount(0),
    _scriptSelLine(0),
    _scriptCursorCol(0),
    _scriptScrollTop(0),
    _scriptDirty(false),
    _cursorVisible(true),
    _lastCursorBlinkMs(0),
    _settingsPage(0),
    _kbTarget(KB_NONE),
    _kbMaxLen(32),
    _kbUpper(false),
    _kbSymbols(false),
    _calStep(0) {
  strncpy(_currentDir, DIR_PROFILES, sizeof(_currentDir) - 1);
  _currentDir[sizeof(_currentDir) - 1] = '\0';
  strncpy(_scriptDir, DIR_SCRIPTS, sizeof(_scriptDir) - 1);
  _scriptDir[sizeof(_scriptDir) - 1] = '\0';
  _editScriptPath[0] = '\0';
  _editScriptName[0] = '\0';
  memset(_scriptLines, 0, sizeof(_scriptLines));
  _kbTitle[0] = '\0';
  _kbBuffer[0] = '\0';
  _pendingNewCmdName[0] = '\0';
  memset(&_toast, 0, sizeof(_toast));
  memset(_calRawX, 0, sizeof(_calRawX));
  memset(_calRawY, 0, sizeof(_calRawY));
}

void DisplayManager::deselectOtherSpi() {
  if (TOUCH_CS_PIN >= 0) digitalWrite(TOUCH_CS_PIN, HIGH);
  if (SD_CS_PIN >= 0)    digitalWrite(SD_CS_PIN, HIGH);
}

bool DisplayManager::begin() {
  pinMode(TFT_CS_PIN, OUTPUT);
  digitalWrite(TFT_CS_PIN, HIGH);
  deselectOtherSpi();

  _tft.begin();
  applyRotation(_settings.data().rotation);

  if (TFT_BL_PIN >= 0) {
    pinMode(TFT_BL_PIN, OUTPUT);
    setBrightness(_settings.data().brightness);
  }

  _tft.fillScreen(CLR_BG);
  _lastActivityMs = millis();
  _needsRedraw = true;
  return true;
}

void DisplayManager::setBrightness(uint8_t level) {
  if (TFT_BL_PIN < 0) return;
  analogWrite(TFT_BL_PIN, level);
}

void DisplayManager::showBootScreen(const char* stage, uint8_t percent) {
  deselectOtherSpi();
  // Draw static frame once on first call
  static bool frameDrawn = false;
  if (!frameDrawn || percent <= 15) {
    frameDrawn = true;
    _tft.fillScreen(CLR_BG);

    // Brand wordmark below the waving flag
    const char* brand = FW_NAME;
    _tft.setTextSize(3);
    _tft.setTextColor(CLR_ACCENT);
    int16_t bw = strlen(brand) * 18;
    _tft.setCursor((SCREEN_W - bw) / 2, 166);
    _tft.print(brand);

    // Subtitle
    const char* sub = "made by " FW_AUTHOR "  v" FW_VERSION;
    _tft.setTextSize(1);
    _tft.setTextColor(CLR_TEXT_MUTED);
    int16_t sw = strlen(sub) * 6;
    _tft.setCursor((SCREEN_W - sw) / 2, 198);
    _tft.print(sub);
  }

  // Animate the waving purple pixel-art skull flag
  float phase = (float)percent * 0.14f;
  drawWavingSkullFlag(_tft, 48, 44, phase);

  // Update progress bar & stage text without flicker
  drawProgressBar(24, 224, 192, 16, percent, CLR_PRIMARY);
  _tft.fillRect(16, 250, 208, 30, CLR_BG);
  if (stage) {
    _tft.setTextSize(1);
    _tft.setTextColor(CLR_TEXT_MUTED);
    int16_t tw = strlen(stage) * 6;
    int16_t tx = (SCREEN_W - tw) / 2;
    _tft.setCursor(tx < 12 ? 12 : tx, 254);
    _tft.print(stage);
  }

  char pct[8];
  snprintf(pct, sizeof(pct), "%u%%", (unsigned)constrain(percent, 0, 100));
  _tft.setTextColor(CLR_ACCENT);
  int16_t pw = strlen(pct) * 6;
  _tft.setCursor((SCREEN_W - pw) / 2, 268);
  _tft.print(pct);
}

void DisplayManager::applyRotation(uint8_t rot) {
  deselectOtherSpi();
  _tft.setRotation(rot & 0x03);
}

void DisplayManager::wakeScreen() {
  _lastActivityMs = millis();
  if (_screenSleeping) {
    _screenSleeping = false;
    setBrightness(_settings.data().brightness);
    _needsRedraw = true;
  }
}

void DisplayManager::navigateTo(ScreenId screen) {
  if (screen != _screen) {
    if (_screen != SCR_CONFIRM && _screen != SCR_EXECUTING &&
        _screen != SCR_KEYBOARD && _screen != SCR_CALIBRATE) {
      _prevScreen = _screen;
    }
    _screen = screen;
    _needsRedraw = true;
    if (screen == SCR_FILES) {
      refreshFileList();
    } else if (screen == SCR_SCRIPTS) {
      refreshScriptList();
    } else if (screen == SCR_CALIBRATE) {
      _calStep = 0;
    }
  }
}

void DisplayManager::showToast(const char* text, ToastType type, uint16_t durationMs) {
  if (!text) return;
  strncpy(_toast.text, text, sizeof(_toast.text) - 1);
  _toast.text[sizeof(_toast.text) - 1] = '\0';
  _toast.type = type;
  _toast.expiresAt = millis() + durationMs;
  _toast.active = true;
  drawToast();
}

void DisplayManager::refreshFileList() {
  _fileCount = 0;
  _filePage = 0;
  _selectedFileIdx = -1;
  if (!_sd.isMounted()) return;
  int n = _sd.listDir(_currentDir, _fileEntries, MAX_FILE_ENTRIES);
  if (n > 0) _fileCount = n;
}

void DisplayManager::refreshScriptList() {
  _scriptCount = 0;
  _scriptPage = 0;
  if (!_sd.isMounted()) return;
  _sd.ensureDir(DIR_SCRIPTS);
  // Reuse _fileEntries as scratch buffer to avoid 2.6 KB stack spike on ESP32 loop task
  int n = _sd.listDir(_scriptDir, _fileEntries, MAX_FILE_ENTRIES);
  for (int i = 0; i < n && _scriptCount < MAX_FILE_ENTRIES; i++) {
    // Show folders AND .txt / .scr / .md / .json files
    if (_fileEntries[i].isDir || SDManager::isEditableFile(_fileEntries[i].name)) {
      _scriptEntries[_scriptCount++] = _fileEntries[i];
    }
  }
}

uint16_t DisplayManager::categoryColor(const char* cat) const {
  if (!cat) return CLR_PRIMARY;
  if (strcasecmp(cat, "Text") == 0)     return CLR_PRIMARY;
  if (strcasecmp(cat, "Media") == 0)    return CLR_ACCENT;
  if (strcasecmp(cat, "Shortcut") == 0) return CLR_SUCCESS;
  if (strcasecmp(cat, "System") == 0)   return CLR_WARNING;
  if (strcasecmp(cat, "Work") == 0)     return 0xA2DF;
  if (strcasecmp(cat, "Fun") == 0)      return 0xF99F;
  if (strcasecmp(cat, "Script") == 0)   return CLR_ACCENT;
  return CLR_TEXT_MUTED;
}

// =============================================================================
// Drawing Primitives
// =============================================================================
void DisplayManager::drawCard(int16_t x, int16_t y, int16_t w, int16_t h,
                              uint16_t fill, uint16_t border) {
  _tft.fillRoundRect(x, y, w, h, 6, fill);
  _tft.drawRoundRect(x, y, w, h, 6, border);
}

void DisplayManager::drawButton(int16_t x, int16_t y, int16_t w, int16_t h,
                                const char* label, uint16_t fill, uint16_t border,
                                uint16_t textClr, uint8_t textSize) {
  _tft.fillRoundRect(x, y, w, h, 5, fill);
  _tft.drawRoundRect(x, y, w, h, 5, border);
  _tft.setTextSize(textSize);
  _tft.setTextColor(textClr);
  int16_t tw = strlen(label) * 6 * textSize;
  int16_t th = 8 * textSize;
  int16_t tx = x + (w - tw) / 2;
  int16_t ty = y + (h - th) / 2;
  _tft.setCursor(tx < x + 2 ? x + 2 : tx, ty);
  _tft.print(label);
}

void DisplayManager::drawClippedText(int16_t x, int16_t y, const char* text, uint8_t maxChars,
                                     uint16_t color, uint8_t size) {
  if (!text) return;
  char buf[64];
  size_t len = strlen(text);
  uint8_t limit = maxChars < sizeof(buf) - 1 ? maxChars : sizeof(buf) - 1;
  if (len <= limit) {
    strncpy(buf, text, limit);
    buf[limit] = '\0';
  } else {
    if (limit > 2) {
      strncpy(buf, text, limit - 2);
      buf[limit - 2] = '.';
      buf[limit - 1] = '.';
      buf[limit] = '\0';
    } else {
      strncpy(buf, text, limit);
      buf[limit] = '\0';
    }
  }
  _tft.setTextSize(size);
  _tft.setTextColor(color);
  _tft.setCursor(x, y);
  _tft.print(buf);
}

void DisplayManager::drawProgressBar(int16_t x, int16_t y, int16_t w, int16_t h,
                                     uint8_t percent, uint16_t fillClr) {
  percent = constrain(percent, 0, 100);
  _tft.fillRoundRect(x, y, w, h, 4, CLR_SURFACE_ALT);
  _tft.drawRoundRect(x, y, w, h, 4, CLR_BORDER);
  int16_t fw = (int16_t)((int32_t)(w - 2) * percent / 100);
  if (fw > 2) {
    _tft.fillRoundRect(x + 1, y + 1, fw, h - 2, 3, fillClr);
  }
}

void DisplayManager::drawStatusBar() {
  _tft.fillRect(0, 0, SCREEN_W, STATUS_BAR_H, CLR_SURFACE);
  _tft.drawFastHLine(0, STATUS_BAR_H - 1, SCREEN_W, CLR_BORDER);

  const char* title = FW_NAME;
  switch (_screen) {
    case SCR_HOME:       title = FW_NAME; break;
    case SCR_COMMANDS:   title = "Commands"; break;
    case SCR_CMD_DETAIL: title = "Command Info"; break;
    case SCR_SCRIPTS:    title = "SD Scripts"; break;
    case SCR_SCRIPT_EDIT: title = "Edit Script"; break;
    case SCR_FILES:      title = "File Manager"; break;
    case SCR_SETTINGS:   title = "Settings"; break;
    case SCR_BT_STATUS:  title = "Bluetooth"; break;
    case SCR_CONFIRM:    title = "Confirm Run"; break;
    case SCR_EXECUTING:  title = "Executing"; break;
    case SCR_KEYBOARD:   title = _kbTitle[0] ? _kbTitle : "Input"; break;
    case SCR_CALIBRATE:  title = "Calibrate"; break;
  }
  drawClippedText(8, 9, title, 16, CLR_TEXT, 1);

  // SD badge
  uint16_t sdClr = _sd.isMounted() ? CLR_SUCCESS : CLR_DANGER;
  _tft.fillRoundRect(142, 6, 26, 14, 3, CLR_SURFACE_ALT);
  _tft.drawRoundRect(142, 6, 26, 14, 3, sdClr);
  _tft.setTextSize(1);
  _tft.setTextColor(sdClr);
  _tft.setCursor(149, 9);
  _tft.print("SD");

  // BLE status pill (tap to open BT Status)
  BleConnState bs = _ble.getState();
  uint16_t bClr = (bs == BLE_STATE_CONNECTED) ? CLR_SUCCESS :
                  (bs == BLE_STATE_ADVERTISING) ? CLR_WARNING : CLR_DANGER;
  const char* bTxt = (bs == BLE_STATE_CONNECTED) ? "BLE ON" :
                     (bs == BLE_STATE_ADVERTISING) ? "PAIRING" : "BLE OFF";
  _tft.fillRoundRect(172, 6, 62, 14, 3, CLR_SURFACE_ALT);
  _tft.drawRoundRect(172, 6, 62, 14, 3, bClr);
  _tft.setTextColor(bClr);
  int16_t tx = 172 + (62 - (int16_t)strlen(bTxt) * 6) / 2;
  _tft.setCursor(tx, 9);
  _tft.print(bTxt);
}

void DisplayManager::drawNavBar() {
  if (_screen == SCR_KEYBOARD || _screen == SCR_CALIBRATE) return;

  int16_t y = CONTENT_BOTTOM;
  _tft.fillRect(0, y, SCREEN_W, NAV_BAR_H, CLR_SURFACE);
  _tft.drawFastHLine(0, y, SCREEN_W, CLR_BORDER);

  static const char* const labels[5] = { "Home", "Cmds", "Scr", "Files", "Set" };
  static const ScreenId targets[5]   = { SCR_HOME, SCR_COMMANDS, SCR_SCRIPTS, SCR_FILES, SCR_SETTINGS };

  for (int i = 0; i < 5; i++) {
    int16_t bx = i * 48;
    bool active = (_screen == targets[i]) ||
                  (_screen == SCR_CMD_DETAIL && targets[i] == SCR_COMMANDS) ||
                  (_screen == SCR_SCRIPT_EDIT && targets[i] == SCR_SCRIPTS);
    if (active) {
      _tft.fillRect(bx + 1, y + 2, 46, NAV_BAR_H - 4, CLR_PRIMARY_DARK);
      _tft.fillRect(bx + 8, y, 32, 3, CLR_PRIMARY);
    }
    uint16_t tc = active ? CLR_TEXT : CLR_TEXT_MUTED;
    int16_t tw = strlen(labels[i]) * 6;
    _tft.setTextSize(1);
    _tft.setTextColor(tc);
    _tft.setCursor(bx + (48 - tw) / 2, y + 16);
    _tft.print(labels[i]);
  }
}

void DisplayManager::drawToast() {
  if (!_toast.active) return;
  uint16_t bg = CLR_PRIMARY_DARK;
  uint16_t bd = CLR_PRIMARY;
  if (_toast.type == TOAST_OK)   { bg = 0x0324; bd = CLR_SUCCESS; }
  if (_toast.type == TOAST_WARN) { bg = 0x4200; bd = CLR_WARNING; }
  if (_toast.type == TOAST_ERR)  { bg = 0x4801; bd = CLR_DANGER; }

  int16_t ty = CONTENT_BOTTOM - 28;
  _tft.fillRoundRect(10, ty, SCREEN_W - 20, 24, 5, bg);
  _tft.drawRoundRect(10, ty, SCREEN_W - 20, 24, 5, bd);
  drawClippedText(18, ty + 8, _toast.text, 33, CLR_TEXT, 1);
}

// =============================================================================
// Screen Renderers
// =============================================================================
void DisplayManager::renderCurrentScreen() {
  deselectOtherSpi();

  if (_screen == SCR_CALIBRATE) {
    renderCalibrate();
    return;
  }

  _tft.fillScreen(CLR_BG);
  drawStatusBar();

  switch (_screen) {
    case SCR_HOME:       renderHome(); break;
    case SCR_COMMANDS:   renderCommands(); break;
    case SCR_CMD_DETAIL: renderCmdDetail(); break;
    case SCR_SCRIPTS:    renderScripts(); break;
    case SCR_SCRIPT_EDIT: renderScriptEdit(); break;
    case SCR_FILES:      renderFiles(); break;
    case SCR_SETTINGS:   renderSettings(); break;
    case SCR_BT_STATUS:  renderBtStatus(); break;
    case SCR_CONFIRM:    renderConfirm(); break;
    case SCR_EXECUTING:  renderExecuting(true); break;
    case SCR_KEYBOARD:   renderKeyboard(); break;
    default:             renderHome(); break;
  }

  drawNavBar();
  if (_toast.active) drawToast();
}

void DisplayManager::renderHome() {
  // BLE Connection Hero Card
  BleConnState bs = _ble.getState();
  uint16_t bClr = (bs == BLE_STATE_CONNECTED) ? CLR_SUCCESS :
                  (bs == BLE_STATE_ADVERTISING) ? CLR_WARNING : CLR_DANGER;
  drawCard(8, 34, 224, 54, CLR_SURFACE, bClr);
  _tft.fillCircle(26, 61, 8, bClr);
  drawClippedText(42, 43, _ble.getDeviceName(), 20, CLR_TEXT, 1);
  drawClippedText(42, 57, _ble.getStateText(), 18, bClr, 2);
  _tft.setTextSize(1);
  _tft.setTextColor(CLR_TEXT_MUTED);
  _tft.setCursor(192, 43);
  _tft.print("BT >");

  // SD Status Card
  uint16_t sdClr = _sd.isMounted() ? CLR_SUCCESS : CLR_DANGER;
  drawCard(8, 96, 108, 44, CLR_SURFACE, CLR_BORDER);
  drawClippedText(16, 103, "SD CARD", 12, CLR_TEXT_MUTED, 1);
  drawClippedText(16, 118, _sd.isMounted() ? "Ready" : "Missing", 12, sdClr, 1);
  if (_sd.isMounted()) {
    drawClippedText(66, 118, _cmds.isUsingFallback() ? "Safe" : "OK", 6,
                    _cmds.isUsingFallback() ? CLR_WARNING : CLR_SUCCESS, 1);
  }

  // Stats Card
  drawCard(124, 96, 108, 44, CLR_SURFACE, CLR_BORDER);
  drawClippedText(132, 103, "COMMANDS", 12, CLR_TEXT_MUTED, 1);
  char statBuf[24];
  snprintf(statBuf, sizeof(statBuf), "%d/%d Ready", _cmds.getEnabledCount(), _cmds.getCount());
  drawClippedText(132, 118, statBuf, 14, CLR_ACCENT, 1);

  // Selected Command Card
  const Command* sel = _cmds.getSelectedCommand();
  drawCard(8, 148, 224, 86, CLR_SURFACE, CLR_BORDER);
  drawClippedText(16, 156, "SELECTED COMMAND", 20, CLR_TEXT_MUTED, 1);
  if (sel) {
    drawClippedText(16, 172, sel->name, 20, CLR_TEXT, 1);
    drawClippedText(16, 186, sel->description, 32, CLR_TEXT_MUTED, 1);
    // Category tag
    uint16_t cc = categoryColor(sel->category);
    _tft.fillRoundRect(16, 204, 62, 18, 4, CLR_SURFACE_ALT);
    _tft.drawRoundRect(16, 204, 62, 18, 4, cc);
    drawClippedText(22, 209, sel->category, 8, cc, 1);
    if (sel->sensitive) {
      _tft.fillRoundRect(84, 204, 60, 18, 4, 0x4200);
      drawClippedText(90, 209, "CONFIRM", 8, CLR_WARNING, 1);
    }
    // Quick Run button
    uint16_t runFill = (_ble.isConnected() && sel->enabled && sel->valid) ? CLR_PRIMARY : CLR_SURFACE_ALT;
    uint16_t runBd   = (_ble.isConnected() && sel->enabled && sel->valid) ? CLR_ACCENT  : CLR_BORDER;
    drawButton(154, 198, 70, 28, "RUN", runFill, runBd, CLR_TEXT, 1);
  } else {
    drawClippedText(16, 182, "No command selected", 26, CLR_TEXT_DIM, 1);
  }

  // Active Profile & Quick Buttons
  drawCard(8, 240, 224, 34, CLR_SURFACE_ALT, CLR_BORDER);
  drawClippedText(16, 247, "Profile:", 9, CLR_TEXT_MUTED, 1);
  drawClippedText(70, 247, _cmds.getProfileName(), 16, CLR_TEXT, 1);
  if (_cmds.getLastLoadError()[0] != '\0') {
    drawClippedText(16, 259, _cmds.getLastLoadError(), 34, CLR_WARNING, 1);
  } else {
    drawClippedText(16, 259, _cmds.getActiveProfilePath(), 34, CLR_TEXT_DIM, 1);
  }
}

int DisplayManager::buildFilteredCommands(int* outIndices, int maxOut) {
  int n = 0;
  const char* filterCat = (_activeCatFilter >= 0) ? _cmds.getCategory(_activeCatFilter) : nullptr;
  for (int i = 0; i < _cmds.getCount() && n < maxOut; i++) {
    const Command* c = _cmds.getCommand(i);
    if (!c) continue;
    if (!filterCat || strcasecmp(c->category, filterCat) == 0) {
      outIndices[n++] = i;
    }
  }
  return n;
}

void DisplayManager::renderCommands() {
  // Top action row: Category filter chip + New button
  const char* catLabel = (_activeCatFilter < 0) ? "Cat: All" : _cmds.getCategory(_activeCatFilter);
  drawButton(8, 32, 134, 24, catLabel, CLR_SURFACE_ALT, CLR_PRIMARY, CLR_TEXT, 1);
  drawButton(148, 32, 84, 24, "+ New", CLR_PRIMARY_DARK, CLR_PRIMARY, CLR_TEXT, 1);

  int indices[MAX_COMMANDS];
  int total = buildFilteredCommands(indices, MAX_COMMANDS);
  const int perPage = 4;
  int maxPage = (total > 0) ? ((total - 1) / perPage) : 0;
  if (_cmdPage > maxPage) _cmdPage = maxPage;

  int start = _cmdPage * perPage;
  int16_t y = 62;

  if (total == 0) {
    drawCard(8, 84, 224, 60, CLR_SURFACE, CLR_BORDER);
    drawClippedText(24, 108, "No commands in category", 28, CLR_TEXT_MUTED, 1);
  }

  for (int slot = 0; slot < perPage && (start + slot) < total; slot++) {
    int ci = indices[start + slot];
    const Command* c = _cmds.getCommand(ci);
    if (!c) continue;
    bool selected = (ci == _cmds.getSelectedIndex());
    uint16_t bd = selected ? CLR_ACCENT : (c->valid ? CLR_BORDER : CLR_DANGER);
    drawCard(8, y, 224, 44, selected ? CLR_SURFACE_ALT : CLR_SURFACE, bd);

    // Enabled dot
    uint16_t dotClr = !c->valid ? CLR_DANGER : (c->enabled ? CLR_SUCCESS : CLR_TEXT_DIM);
    _tft.fillCircle(20, y + 15, 4, dotClr);

    drawClippedText(30, y + 9, c->name, 20, c->enabled ? CLR_TEXT : CLR_TEXT_MUTED, 1);
    drawClippedText(30, y + 23, c->valid ? c->description : c->validationError, 24,
                    c->valid ? CLR_TEXT_MUTED : CLR_DANGER, 1);

    // Category / sensitive badge
    uint16_t cc = categoryColor(c->category);
    drawClippedText(178, y + 9, c->category, 8, cc, 1);
    if (c->sensitive) {
      drawClippedText(186, y + 23, "LOCK", 6, CLR_WARNING, 1);
    } else if (!c->enabled) {
      drawClippedText(188, y + 23, "OFF", 5, CLR_TEXT_DIM, 1);
    }

    y += 48;
  }

  // Pagination footer
  char pg[20];
  snprintf(pg, sizeof(pg), "Pg %d/%d", _cmdPage + 1, maxPage + 1);
  drawButton(8, 254, 62, 22, "< Prev", CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawClippedText(96, 261, pg, 12, CLR_TEXT_MUTED, 1);
  drawButton(170, 254, 62, 22, "Next >", CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
}

void DisplayManager::renderCmdDetail() {
  const Command* c = _cmds.getSelectedCommand();
  if (!c) {
    navigateTo(SCR_COMMANDS);
    return;
  }

  drawCard(8, 32, 224, 108, CLR_SURFACE, c->valid ? CLR_BORDER : CLR_DANGER);
  drawClippedText(16, 40, c->name, 20, CLR_TEXT, 1);
  drawClippedText(16, 56, c->description, 32, CLR_TEXT_MUTED, 1);

  uint16_t cc = categoryColor(c->category);
  drawButton(16, 74, 84, 22, c->category, CLR_SURFACE_ALT, cc, cc, 1);
  drawButton(106, 74, 64, 22, c->enabled ? "Enabled" : "Disabled",
             c->enabled ? 0x0324 : CLR_SURFACE_ALT,
             c->enabled ? CLR_SUCCESS : CLR_BORDER, CLR_TEXT, 1);
  if (c->sensitive) {
    drawButton(174, 74, 52, 22, "SENS", 0x4200, CLR_WARNING, CLR_WARNING, 1);
  }

  if (c->valid) {
    char stBuf[36];
    snprintf(stBuf, sizeof(stBuf), "Steps: %u  |  Validated OK", c->stepCount);
    drawClippedText(16, 104, stBuf, 34, CLR_SUCCESS, 1);
    if (c->stepCount > 0 && c->steps[0].type == STEP_TEXT) {
      drawClippedText(16, 118, c->steps[0].value, 32, CLR_TEXT_DIM, 1);
    } else if (c->stepCount > 0 && c->steps[0].type == STEP_COMBO) {
      String combo = CommandManager::modifiersToString(c->steps[0].modifiers) + "+" + c->steps[0].value;
      drawClippedText(16, 118, combo.c_str(), 32, CLR_TEXT_DIM, 1);
    }
  } else {
    drawClippedText(16, 106, c->validationError, 32, CLR_DANGER, 1);
  }

  // Primary actions
  uint16_t runFill = (_ble.isConnected() && c->enabled && c->valid) ? CLR_PRIMARY : CLR_SURFACE_ALT;
  drawButton(8, 148, 224, 34, "RUN COMMAND", runFill, CLR_ACCENT, CLR_TEXT, 1);

  drawButton(8, 190, 108, 30, "Edit Name", CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawButton(124, 190, 108, 30, "Edit Text", CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);

  drawButton(8, 228, 108, 30, "Delete", 0x4801, CLR_DANGER, CLR_TEXT, 1);
  drawButton(124, 228, 108, 30, "Back", CLR_SURFACE_ALT, CLR_BORDER, CLR_TEXT, 1);
}

void DisplayManager::renderScripts() {
  drawClippedText(8, 30, _scriptDir, 36, CLR_ACCENT, 1);
  drawButton(8,   42, 46, 20, "Up",      CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawButton(58,  42, 58, 20, "+ New",   CLR_PRIMARY_DARK, CLR_PRIMARY, CLR_TEXT, 1);
  drawButton(120, 42, 62, 20, "Refresh", CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawButton(186, 42, 46, 20, "Root",    CLR_SURFACE_ALT, CLR_BORDER, CLR_TEXT_MUTED, 1);

  if (!_sd.isMounted()) {
    drawCard(8, 74, 224, 110, CLR_SURFACE, CLR_DANGER);
    drawClippedText(20, 90, "SD CARD ERROR", 20, CLR_DANGER, 1);
    drawClippedText(20, 108, _sd.getLastError(), 30, CLR_TEXT_MUTED, 1);
    drawClippedText(20, 126, "Put files in /scripts/", 30, CLR_TEXT_DIM, 1);
    drawButton(40, 150, 160, 26, "Retry Mount SD", CLR_PRIMARY_DARK, CLR_PRIMARY, CLR_TEXT, 1);
    return;
  }

  const int perPage = 4;
  int maxPage = (_scriptCount > 0) ? ((_scriptCount - 1) / perPage) : 0;
  if (_scriptPage > maxPage) _scriptPage = maxPage;

  if (_scriptCount == 0) {
    drawCard(8, 82, 224, 72, CLR_SURFACE, CLR_BORDER);
    drawClippedText(20, 98, "Folder is empty", 24, CLR_TEXT_MUTED, 1);
    drawClippedText(20, 116, "Tap + New or add .txt,", 28, CLR_TEXT_DIM, 1);
    drawClippedText(20, 130, ".scr, .md, .json files", 28, CLR_ACCENT, 1);
    return;
  }

  int start = _scriptPage * perPage;
  int16_t y = 68;
  for (int slot = 0; slot < perPage && (start + slot) < _scriptCount; slot++) {
    const FileEntry& fe = _scriptEntries[start + slot];
    const char* tag = "[TXT]";
    uint16_t tagClr = CLR_ACCENT;
    if (fe.isDir) {
      tag = "[DIR]";
      tagClr = CLR_WARNING;
    } else if (SDManager::isJsonFile(fe.name)) {
      tag = "[JSON]";
      tagClr = CLR_SUCCESS;
    } else if (SDManager::isMarkdownFile(fe.name)) {
      tag = "[MD]";
      tagClr = 0xF99F;
    }

    drawCard(8, y, 224, 42, CLR_SURFACE, fe.isDir ? CLR_WARNING : CLR_BORDER);
    drawClippedText(12, y + 6, tag, 6, tagClr, 1);
    drawClippedText(50, y + 6, fe.name, 26, CLR_TEXT, 1);

    if (fe.isDir) {
      drawClippedText(50, y + 22, "Folder | Tap to open", 24, CLR_TEXT_DIM, 1);
    } else {
      // Explicit buttons on every file row (do NOT auto-open on card tap!)
      drawButton(12,  y + 20, 56, 18, "Edit", CLR_PRIMARY_DARK, CLR_PRIMARY, CLR_TEXT, 1);
      if (SDManager::isScriptFile(fe.name)) {
        drawButton(72, y + 20, 56, 18, "RUN", _ble.isConnected() ? CLR_SUCCESS : CLR_SURFACE_ALT,
                   _ble.isConnected() ? CLR_SUCCESS : CLR_BORDER, CLR_TEXT, 1);
      } else if (SDManager::isJsonFile(fe.name)) {
        drawButton(72, y + 20, 56, 18, "LOAD", CLR_SURFACE_ALT, CLR_ACCENT, CLR_ACCENT, 1);
      }
      drawButton(180, y + 20, 44, 18, "Del", 0x4801, CLR_DANGER, CLR_TEXT, 1);
    }
    y += 45;
  }

  char pg[20];
  snprintf(pg, sizeof(pg), "Pg %d/%d", _scriptPage + 1, maxPage + 1);
  drawButton(8, 250, 62, 24, "< Prev", CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawClippedText(96, 258, pg, 12, CLR_TEXT_MUTED, 1);
  drawButton(170, 250, 62, 24, "Next >", CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
}

bool DisplayManager::openScriptEditor(const char* path) {
  if (!_sd.isMounted() || !path) return false;
  String raw;
  if (!_sd.readFileToString(path, raw, 8192)) {
    showToast(_sd.getLastError(), TOAST_ERR);
    return false;
  }

  strncpy(_editScriptPath, path, sizeof(_editScriptPath) - 1);
  _editScriptPath[sizeof(_editScriptPath) - 1] = '\0';
  const char* base = strrchr(path, '/');
  base = base ? (base + 1) : path;
  strncpy(_editScriptName, base, sizeof(_editScriptName) - 1);
  _editScriptName[sizeof(_editScriptName) - 1] = '\0';

  _scriptLineCount = 0;
  memset(_scriptLines, 0, sizeof(_scriptLines));

  int pos = 0;
  int len = raw.length();
  while (pos < len && _scriptLineCount < MAX_SCRIPT_LINES) {
    int nl = raw.indexOf('\n', pos);
    String line = (nl >= 0) ? raw.substring(pos, nl) : raw.substring(pos);
    pos = (nl >= 0) ? (nl + 1) : len;
    line.replace("\r", "");
    strncpy(_scriptLines[_scriptLineCount], line.c_str(), MAX_STEP_VALUE_LEN - 1);
    _scriptLines[_scriptLineCount][MAX_STEP_VALUE_LEN - 1] = '\0';
    _scriptLineCount++;
  }

  // Always keep at least one editable line
  if (_scriptLineCount == 0) {
    strncpy(_scriptLines[0], "STRING Hello!", MAX_STEP_VALUE_LEN - 1);
    _scriptLineCount = 1;
  }

  _scriptSelLine = 0;
  _scriptCursorCol = 0;
  _scriptScrollTop = 0;
  _scriptDirty = false;
  _cursorVisible = true;
  _lastCursorBlinkMs = millis();
  navigateTo(SCR_SCRIPT_EDIT);
  return true;
}

bool DisplayManager::saveScriptEditor() {
  if (!_sd.isMounted() || _editScriptPath[0] == '\0') return false;
  String out;
  out.reserve(512);
  for (int i = 0; i < _scriptLineCount; i++) {
    out += _scriptLines[i];
    out += '\n';
  }
  if (_sd.writeStringToFile(_editScriptPath, out)) {
    _scriptDirty = false;
    return true;
  }
  return false;
}

void DisplayManager::ensureScriptSelectionVisible() {
  const int visibleRows = 12;
  if (_scriptSelLine < _scriptScrollTop) {
    _scriptScrollTop = _scriptSelLine;
  } else if (_scriptSelLine >= _scriptScrollTop + visibleRows) {
    _scriptScrollTop = _scriptSelLine - visibleRows + 1;
  }
  if (_scriptScrollTop < 0) _scriptScrollTop = 0;
  int lineLen = strlen(_scriptLines[_scriptSelLine]);
  if (_scriptCursorCol > lineLen) _scriptCursorCol = lineLen;
  if (_scriptCursorCol < 0) _scriptCursorCol = 0;
}

void DisplayManager::redrawScriptCodeArea() {
  deselectOtherSpi();
  // Update only the L<line>:<col> cursor readout in the header (no full-screen clear!)
  _tft.fillRect(160, 28, 74, 12, CLR_BG);
  char info[24];
  snprintf(info, sizeof(info), "%sL%d:%d", _scriptDirty ? "*" : "",
           _scriptSelLine + 1, _scriptCursorCol + 1);
  drawClippedText(162, 30, info, 12, _scriptDirty ? CLR_WARNING : CLR_TEXT_MUTED, 1);

  // Redraw only the interior of the compact code viewer (leaves frame, buttons & bars untouched)
  const int16_t boxX = 6, boxY = 42, boxW = 228, boxH = 144;
  const int16_t rowH = 11;
  const int visibleRows = 12;
  const int maxVisibleChars = 32;

  _tft.fillRect(boxX + 2, boxY + 2, boxW - 4, boxH - 4, 0x0802);

  for (int slot = 0; slot < visibleRows; slot++) {
    int li = _scriptScrollTop + slot;
    if (li >= _scriptLineCount) break;
    int16_t ry = boxY + 5 + slot * rowH;
    bool sel = (li == _scriptSelLine);

    if (sel) {
      _tft.fillRect(boxX + 2, ry - 1, boxW - 4, rowH, CLR_SURFACE_ALT);
    }

    char ln[6];
    snprintf(ln, sizeof(ln), "%2d", li + 1);
    _tft.setTextSize(1);
    _tft.setTextColor(sel ? CLR_ACCENT : CLR_TEXT_DIM);
    _tft.setCursor(boxX + 5, ry);
    _tft.print(ln);

    const char* raw = _scriptLines[li];
    int rawLen = strlen(raw);
    int hScroll = 0;
    if (sel && _scriptCursorCol >= maxVisibleChars) {
      hScroll = _scriptCursorCol - maxVisibleChars + 1;
    }

    char view[40];
    int copyLen = rawLen - hScroll;
    if (copyLen < 0) copyLen = 0;
    if (copyLen > maxVisibleChars) copyLen = maxVisibleChars;
    if (copyLen > 0) memcpy(view, raw + hScroll, copyLen);
    view[copyLen] = '\0';

    _tft.setTextColor(sel ? CLR_TEXT : CLR_TEXT_MUTED);
    _tft.setCursor(boxX + 22, ry);
    _tft.print(view);

    if (sel && _cursorVisible) {
      int cx = boxX + 22 + (_scriptCursorCol - hScroll) * 6;
      if (cx >= boxX + 22 && cx <= boxX + boxW - 6) {
        _tft.fillRect(cx, ry - 1, 2, 9, CLR_ACCENT);
      }
    }
  }
}

void DisplayManager::renderScriptEdit() {
  // Static header filename
  drawClippedText(8, 30, _editScriptName, 20, CLR_ACCENT, 1);

  // Outer code frame + interior text/cursor
  drawCard(6, 42, 228, 144, 0x0802, CLR_PRIMARY_DARK);
  redrawScriptCodeArea();

  // Row 1 controls: Cursor Left/Right, Line Up/Down, Edit selected line
  drawButton(6,   192, 38, 26, "<",    CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawButton(48,  192, 38, 26, ">",    CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawButton(90,  192, 38, 26, "UP",   CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawButton(132, 192, 38, 26, "DN",   CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawButton(174, 192, 60, 26, "Edit", CLR_PRIMARY_DARK, CLR_PRIMARY, CLR_TEXT, 1);

  // Row 2 controls: + Line, Del line, Save, RUN/LOAD/MD
  drawButton(6,   222, 52, 26, "+Ln",  CLR_SURFACE_ALT, CLR_ACCENT, CLR_TEXT, 1);
  drawButton(62,  222, 48, 26, "Del",  0x4801, CLR_DANGER, CLR_TEXT, 1);
  drawButton(114, 222, 58, 26, _scriptDirty ? "Save*" : "Save",
             _scriptDirty ? CLR_PRIMARY : CLR_SURFACE_ALT,
             _scriptDirty ? CLR_ACCENT : CLR_BORDER, CLR_TEXT, 1);
  if (SDManager::isJsonFile(_editScriptName)) {
    drawButton(176, 222, 58, 26, "LOAD", CLR_PRIMARY_DARK, CLR_ACCENT, CLR_TEXT, 1);
  } else if (SDManager::isMarkdownFile(_editScriptName)) {
    drawButton(176, 222, 58, 26, "MD",   CLR_SURFACE_ALT, CLR_BORDER, CLR_TEXT_MUTED, 1);
  } else {
    uint16_t runFill = _ble.isConnected() ? CLR_SUCCESS : CLR_SURFACE_ALT;
    drawButton(176, 222, 58, 26, "RUN",  runFill, _ble.isConnected() ? CLR_SUCCESS : CLR_BORDER, CLR_TEXT, 1);
  }

  // Footer back button
  drawButton(6, 252, 228, 22, "< Back to Scripts", CLR_SURFACE, CLR_BORDER, CLR_TEXT_MUTED, 1);
}

void DisplayManager::renderFiles() {
  // Header bar with path and controls
  drawClippedText(10, 34, _currentDir, 22, CLR_ACCENT, 1);
  drawButton(8, 48, 52, 22, "Up", CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawButton(66, 48, 72, 22, "Refresh", CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawButton(144, 48, 88, 22, "+ Profile", CLR_PRIMARY_DARK, CLR_PRIMARY, CLR_TEXT, 1);

  if (!_sd.isMounted()) {
    drawCard(8, 82, 224, 110, CLR_SURFACE, CLR_DANGER);
    drawClippedText(20, 98, "SD CARD ERROR", 20, CLR_DANGER, 1);
    drawClippedText(20, 116, _sd.getLastError(), 30, CLR_TEXT_MUTED, 1);
    drawClippedText(20, 134, "Built-in safe mode active", 30, CLR_TEXT_DIM, 1);
    drawButton(40, 156, 160, 26, "Retry Mount SD", CLR_PRIMARY_DARK, CLR_PRIMARY, CLR_TEXT, 1);
    return;
  }

  const int perPage = 4;
  int maxPage = (_fileCount > 0) ? ((_fileCount - 1) / perPage) : 0;
  if (_filePage > maxPage) _filePage = maxPage;

  if (_fileCount == 0) {
    drawCard(8, 88, 224, 52, CLR_SURFACE, CLR_BORDER);
    drawClippedText(24, 110, "Folder is empty", 24, CLR_TEXT_MUTED, 1);
  }

  int start = _filePage * perPage;
  int16_t y = 76;
  for (int slot = 0; slot < perPage && (start + slot) < _fileCount; slot++) {
    int idx = start + slot;
    const FileEntry& fe = _fileEntries[idx];
    bool isActive = (!fe.isDir && strcmp(fe.path, _cmds.getActiveProfilePath()) == 0);
    bool isSel = (idx == _selectedFileIdx);
    uint16_t bd = isActive ? CLR_SUCCESS : (isSel ? CLR_PRIMARY : CLR_BORDER);

    drawCard(8, y, 224, 38, isSel ? CLR_SURFACE_ALT : CLR_SURFACE, bd);
    drawClippedText(16, y + 8, fe.isDir ? "[DIR]" : (isActive ? "[ACT]" : "[JSON]"), 6,
                    fe.isDir ? CLR_WARNING : (isActive ? CLR_SUCCESS : CLR_ACCENT), 1);
    drawClippedText(58, y + 8, fe.name, 22, CLR_TEXT, 1);
    if (!fe.isDir) {
      char szBuf[20];
      snprintf(szBuf, sizeof(szBuf), "%lu B", (unsigned long)fe.size);
      drawClippedText(58, y + 22, szBuf, 16, CLR_TEXT_DIM, 1);
      if (!isActive) {
        drawButton(180, y + 8, 44, 22, "Del", 0x4801, CLR_DANGER, CLR_TEXT, 1);
      }
    }
    y += 42;
  }

  char pg[20];
  snprintf(pg, sizeof(pg), "Pg %d/%d", _filePage + 1, maxPage + 1);
  drawButton(8, 250, 62, 24, "< Prev", CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawClippedText(96, 258, pg, 12, CLR_TEXT_MUTED, 1);
  drawButton(170, 250, 62, 24, "Next >", CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
}

void DisplayManager::renderSettings() {
  DeviceSettings& s = _settings.data();
  const int16_t rowH = 34;
  int16_t y = 32;

  if (_settingsPage == 0) {
    char buf[24];

    // Typing Delay
    drawCard(8, y, 224, rowH, CLR_SURFACE, CLR_BORDER);
    drawClippedText(16, y + 6, "Typing Delay", 16, CLR_TEXT_MUTED, 1);
    snprintf(buf, sizeof(buf), "%u ms", s.typingDelayMs);
    drawClippedText(16, y + 19, buf, 12, CLR_ACCENT, 1);
    drawButton(146, y + 5, 36, 24, "-", CLR_SURFACE_ALT, CLR_BORDER, CLR_TEXT, 1);
    drawButton(188, y + 5, 36, 24, "+", CLR_SURFACE_ALT, CLR_BORDER, CLR_TEXT, 1);
    y += 38;

    // Step Timeout
    drawCard(8, y, 224, rowH, CLR_SURFACE, CLR_BORDER);
    drawClippedText(16, y + 6, "Step Timeout", 16, CLR_TEXT_MUTED, 1);
    snprintf(buf, sizeof(buf), "%u s", s.stepTimeoutMs / 1000);
    drawClippedText(16, y + 19, buf, 12, CLR_ACCENT, 1);
    drawButton(146, y + 5, 36, 24, "-", CLR_SURFACE_ALT, CLR_BORDER, CLR_TEXT, 1);
    drawButton(188, y + 5, 36, 24, "+", CLR_SURFACE_ALT, CLR_BORDER, CLR_TEXT, 1);
    y += 38;

    // Command Timeout
    drawCard(8, y, 224, rowH, CLR_SURFACE, CLR_BORDER);
    drawClippedText(16, y + 6, "Cmd Timeout", 16, CLR_TEXT_MUTED, 1);
    snprintf(buf, sizeof(buf), "%lu s", (unsigned long)(s.commandTimeoutMs / 1000UL));
    drawClippedText(16, y + 19, buf, 12, CLR_ACCENT, 1);
    drawButton(146, y + 5, 36, 24, "-", CLR_SURFACE_ALT, CLR_BORDER, CLR_TEXT, 1);
    drawButton(188, y + 5, 36, 24, "+", CLR_SURFACE_ALT, CLR_BORDER, CLR_TEXT, 1);
    y += 38;

    // Brightness
    drawCard(8, y, 224, rowH, CLR_SURFACE, CLR_BORDER);
    drawClippedText(16, y + 6, "Brightness", 16, CLR_TEXT_MUTED, 1);
    snprintf(buf, sizeof(buf), "%d%%", (int)((s.brightness * 100) / 255));
    drawClippedText(16, y + 19, buf, 12, CLR_ACCENT, 1);
    drawButton(146, y + 5, 36, 24, "-", CLR_SURFACE_ALT, CLR_BORDER, CLR_TEXT, 1);
    drawButton(188, y + 5, 36, 24, "+", CLR_SURFACE_ALT, CLR_BORDER, CLR_TEXT, 1);
    y += 38;

    // History Log toggle
    drawCard(8, y, 224, rowH, CLR_SURFACE, CLR_BORDER);
    drawClippedText(16, y + 12, "Execution Log", 16, CLR_TEXT, 1);
    drawButton(156, y + 5, 68, 24, s.enableHistoryLog ? "ON" : "OFF",
               s.enableHistoryLog ? 0x0324 : CLR_SURFACE_ALT,
               s.enableHistoryLog ? CLR_SUCCESS : CLR_BORDER, CLR_TEXT, 1);
  } else if (_settingsPage == 1) {
    char buf[24];
    // Device Name (Bluetooth advertised name)
    drawCard(8, y, 224, rowH, CLR_SURFACE, CLR_BORDER);
    drawClippedText(16, y + 6, "Device Name", 16, CLR_TEXT_MUTED, 1);
    drawClippedText(16, y + 19, s.deviceName, 18, CLR_ACCENT, 1);
    drawButton(156, y + 5, 68, 24, "Edit", CLR_PRIMARY_DARK, CLR_PRIMARY, CLR_TEXT, 1);
    y += 40;

    // Screen timeout
    drawCard(8, y, 224, rowH, CLR_SURFACE, CLR_BORDER);
    drawClippedText(16, y + 12, "Screen Sleep", 16, CLR_TEXT, 1);
    if (s.screenTimeoutSec == 0) strncpy(buf, "Never", sizeof(buf));
    else snprintf(buf, sizeof(buf), "%u s", s.screenTimeoutSec);
    drawButton(146, y + 5, 78, 24, buf, CLR_SURFACE_ALT, CLR_PRIMARY, CLR_TEXT, 1);
    y += 40;

    // Touch calibration button
    drawButton(8, y, 224, 34, "Calibrate Touchscreen", CLR_PRIMARY_DARK, CLR_PRIMARY, CLR_TEXT, 1);
    y += 40;

    // Save settings button directly on page 2
    drawButton(8, y, 224, 32, _settings.isDirty() ? "Save Changes *" : "Settings Saved",
               _settings.isDirty() ? CLR_PRIMARY : CLR_SURFACE_ALT,
               _settings.isDirty() ? CLR_ACCENT : CLR_BORDER, CLR_TEXT, 1);
    y += 38;

    drawCard(8, y, 224, 28, CLR_SURFACE, CLR_WARNING);
    drawClippedText(16, y + 10, "Confirm Macros: ALWAYS ON", 30, CLR_WARNING, 1);
  } else if (_settingsPage == 2) {
    // Page 3: About / Info Page
    drawCard(8, 32, 224, 52, CLR_SURFACE, CLR_PRIMARY);
    _tft.setTextSize(2);
    _tft.setTextColor(CLR_ACCENT);
    _tft.setCursor(18, 40);
    _tft.print(FW_NAME);
    drawClippedText(142, 46, "v" FW_VERSION, 10, CLR_TEXT_MUTED, 1);
    drawClippedText(18, 64, "made by " FW_AUTHOR, 28, CLR_TEXT, 1);

    drawCard(8, 92, 224, 146, CLR_SURFACE, CLR_BORDER);
    char line[36];
    int16_t iy = 100;

    drawClippedText(16, iy, "Board:", 10, CLR_TEXT_MUTED, 1);
    drawClippedText(88, iy, "ESP-WROOM-32", 20, CLR_TEXT, 1);
    iy += 17;

    drawClippedText(16, iy, "Display:", 10, CLR_TEXT_MUTED, 1);
    drawClippedText(88, iy, "2.8\" 240x320 TFT", 20, CLR_TEXT, 1);
    iy += 17;

    drawClippedText(16, iy, "Touch:", 10, CLR_TEXT_MUTED, 1);
    drawClippedText(88, iy, "XPT2046 (NVS Cal)", 20, CLR_ACCENT, 1);
    iy += 17;

    drawClippedText(16, iy, "Storage:", 10, CLR_TEXT_MUTED, 1);
    drawClippedText(88, iy, _sd.isMounted() ? "SD Mounted + Flash" : "Flash Only (No SD)", 20,
                    _sd.isMounted() ? CLR_SUCCESS : CLR_WARNING, 1);
    iy += 17;

    drawClippedText(16, iy, "BLE Name:", 10, CLR_TEXT_MUTED, 1);
    drawClippedText(88, iy, s.deviceName, 18, CLR_ACCENT, 1);
    iy += 17;

    drawClippedText(16, iy, "Profile:", 10, CLR_TEXT_MUTED, 1);
    drawClippedText(88, iy, _cmds.getProfileName(), 18, CLR_TEXT, 1);
    iy += 17;

    snprintf(line, sizeof(line), "%lu KB free", (unsigned long)(ESP.getFreeHeap() / 1024UL));
    drawClippedText(16, iy, "Memory:", 10, CLR_TEXT_MUTED, 1);
    drawClippedText(88, iy, line, 18, CLR_TEXT, 1);
    iy += 17;

    uint32_t up = millis() / 1000UL;
    snprintf(line, sizeof(line), "%lum %lus", (unsigned long)(up / 60UL), (unsigned long)(up % 60UL));
    drawClippedText(16, iy, "Uptime:", 10, CLR_TEXT_MUTED, 1);
    drawClippedText(88, iy, line, 18, CLR_TEXT, 1);
  } else {
    // Page 4/4: On-device Execution History Log viewer
    drawCard(8, 32, 224, 174, CLR_SURFACE, CLR_BORDER);
    drawClippedText(16, 40, "HISTORY LOG (latest)", 24, CLR_ACCENT, 1);
    if (!_sd.isMounted()) {
      drawClippedText(16, 66, "SD card not mounted", 26, CLR_WARNING, 1);
    } else {
      String lines[10];
      int n = _sd.readLogTail(lines, 10);
      if (n <= 0) {
        drawClippedText(16, 66, "No log entries yet.", 26, CLR_TEXT_DIM, 1);
      } else {
        int16_t ly = 56;
        for (int i = 0; i < n; i++) {
          uint16_t lc = CLR_TEXT_MUTED;
          if (lines[i].indexOf(": OK") >= 0) lc = CLR_SUCCESS;
          else if (lines[i].indexOf(": CANCEL") >= 0) lc = CLR_WARNING;
          else if (lines[i].indexOf(": FAIL") >= 0 || lines[i].indexOf(": TIMEOUT") >= 0) lc = CLR_DANGER;
          drawClippedText(14, ly, lines[i].c_str(), 35, lc, 1);
          ly += 14;
        }
      }
    }
    drawButton(8, 212, 108, 26, "Refresh Log", CLR_SURFACE_ALT, CLR_PRIMARY, CLR_TEXT, 1);
    drawButton(124, 212, 108, 26, "Clear Log", 0x4801, CLR_DANGER, CLR_TEXT, 1);
  }

  // Footer navigation across 4 settings pages: [< Prev] [Pg X/4] [Next >]
  char pgLbl[16];
  if (_settingsPage == 2) strncpy(pgLbl, "Info 3/4", sizeof(pgLbl));
  else if (_settingsPage == 3) strncpy(pgLbl, "Log 4/4", sizeof(pgLbl));
  else snprintf(pgLbl, sizeof(pgLbl), "Pg %d/4", _settingsPage + 1);

  drawButton(8, 246, 68, 26, _settingsPage == 0 ? "Save" : "< Prev",
             (_settingsPage == 0 && _settings.isDirty()) ? CLR_PRIMARY : CLR_SURFACE,
             (_settingsPage == 0 && _settings.isDirty()) ? CLR_ACCENT : CLR_BORDER, CLR_TEXT, 1);
  drawClippedText(96, 255, pgLbl, 12, CLR_TEXT_MUTED, 1);
  drawButton(164, 246, 68, 26, _settingsPage < 3 ? "Next >" : "Home",
             CLR_SURFACE, CLR_PRIMARY, CLR_TEXT, 1);
}

void DisplayManager::renderBtStatus() {
  BleConnState bs = _ble.getState();
  uint16_t bClr = (bs == BLE_STATE_CONNECTED) ? CLR_SUCCESS :
                  (bs == BLE_STATE_ADVERTISING) ? CLR_WARNING : CLR_DANGER;

  drawCard(8, 34, 224, 76, CLR_SURFACE, bClr);
  _tft.fillCircle(30, 72, 12, bClr);
  drawClippedText(52, 46, "Status:", 10, CLR_TEXT_MUTED, 1);
  drawClippedText(52, 60, _ble.getStateText(), 14, bClr, 2);
  char nameBuf[32];
  snprintf(nameBuf, sizeof(nameBuf), "Name: %s", _ble.getDeviceName());
  drawClippedText(52, 86, nameBuf, 24, CLR_TEXT, 1);

  drawCard(8, 118, 224, 58, CLR_SURFACE, CLR_BORDER);
  char info[36];
  snprintf(info, sizeof(info), "Uptime: %lu s", (unsigned long)_ble.getConnectedSeconds());
  drawClippedText(16, 128, info, 26, CLR_TEXT, 1);
  snprintf(info, sizeof(info), "Disconnects: %lu", (unsigned long)_ble.getDisconnectCount());
  drawClippedText(16, 144, info, 26, CLR_TEXT_MUTED, 1);
  drawClippedText(16, 159, "UI works offline anytime", 28, CLR_ACCENT, 1);

  drawCard(8, 184, 224, 48, CLR_SURFACE_ALT, CLR_BORDER);
  drawClippedText(16, 193, "Pair on phone/PC Bluetooth:", 30, CLR_TEXT_MUTED, 1);
  drawClippedText(16, 208, _ble.getDeviceName(), 24, CLR_TEXT, 1);

  drawButton(8, 242, 108, 30, "Clear Bonds", 0x4200, CLR_WARNING, CLR_WARNING, 1);
  drawButton(124, 242, 108, 30, "Restart Adv", CLR_PRIMARY_DARK, CLR_PRIMARY, CLR_TEXT, 1);
}

void DisplayManager::renderConfirm() {
  const Command* c = _cmds.getCommand(_cmds.getExecCommandIndex());
  if (!c) {
    navigateTo(SCR_HOME);
    return;
  }

  uint16_t accent = c->sensitive ? CLR_WARNING : CLR_PRIMARY;
  drawCard(10, 38, 220, 178, CLR_SURFACE, accent);

  drawClippedText(22, 48, c->sensitive ? "SENSITIVE ACTION" : "CONFIRM EXECUTION", 24, accent, 1);
  drawClippedText(22, 68, c->name, 20, CLR_TEXT, 1);
  drawClippedText(22, 86, c->description, 28, CLR_TEXT_MUTED, 1);

  char stBuf[32];
  snprintf(stBuf, sizeof(stBuf), "Category: %s | %u step(s)", c->category, c->stepCount);
  drawClippedText(22, 108, stBuf, 30, CLR_ACCENT, 1);

  drawCard(20, 126, 200, 48, CLR_SURFACE_ALT, CLR_BORDER);
  if (c->stepCount > 0 && c->steps[0].type == STEP_TEXT) {
    drawClippedText(28, 136, "Types:", 8, CLR_TEXT_MUTED, 1);
    drawClippedText(28, 150, c->steps[0].value, 26, CLR_TEXT, 1);
  } else if (c->stepCount > 0) {
    drawClippedText(28, 136, "Action:", 8, CLR_TEXT_MUTED, 1);
    drawClippedText(28, 150, CommandManager::stepTypeToString(c->steps[0].type), 26, CLR_TEXT, 1);
  }

  drawClippedText(22, 184, "Send to connected BLE host?", 28, CLR_TEXT_MUTED, 1);
  drawClippedText(22, 198, "Tap Cancel if unintended.", 28, CLR_TEXT_DIM, 1);

  drawButton(10, 228, 104, 38, "CANCEL", CLR_SURFACE_ALT, CLR_BORDER, CLR_TEXT, 1);
  drawButton(126, 228, 104, 38, "CONFIRM", c->sensitive ? 0x6200 : CLR_PRIMARY,
             accent, CLR_TEXT, 1);
}

void DisplayManager::renderExecuting(bool full) {
  const Command* c = _cmds.getCommand(_cmds.getExecCommandIndex());
  ExecState st = _cmds.getExecState();

  uint16_t barClr = CLR_PRIMARY;
  const char* head = "EXECUTING MACRO";
  if (st == EXEC_COMPLETED) { barClr = CLR_SUCCESS; head = "COMPLETED"; }
  else if (st == EXEC_CANCELLED) { barClr = CLR_WARNING; head = "CANCELLED"; }
  else if (st == EXEC_TIMEOUT) { barClr = CLR_DANGER; head = "TIMED OUT"; }
  else if (st == EXEC_FAILED) { barClr = CLR_DANGER; head = "FAILED"; }

  if (full) {
    drawCard(10, 42, 220, 170, CLR_SURFACE, barClr);
  } else {
    _tft.fillRect(16, 48, 208, 156, CLR_SURFACE);
  }

  drawClippedText(22, 52, head, 24, barClr, 1);
  drawClippedText(22, 72, c ? c->name : "Command", 22, CLR_TEXT, 1);

  drawProgressBar(22, 98, 196, 18, _cmds.getExecPercent(), barClr);

  char pctBuf[24];
  snprintf(pctBuf, sizeof(pctBuf), "%u%%  |  Step %u/%u",
           _cmds.getExecPercent(),
           (unsigned)(_cmds.getExecCurrentStep() + (st == EXEC_RUNNING ? 1 : 0)),
           (unsigned)_cmds.getExecTotalSteps());
  drawClippedText(22, 124, pctBuf, 28, CLR_TEXT, 1);

  drawClippedText(22, 146, _cmds.getExecStatus(), 28, CLR_ACCENT, 1);
  if (_cmds.getExecError()[0] != '\0') {
    drawClippedText(22, 164, _cmds.getExecError(), 28, CLR_DANGER, 1);
  }

  char elapBuf[28];
  snprintf(elapBuf, sizeof(elapBuf), "Time: %lu.%lus / %lus",
           (unsigned long)(_cmds.getExecElapsedMs() / 1000UL),
           (unsigned long)((_cmds.getExecElapsedMs() % 1000UL) / 100UL),
           (unsigned long)(_settings.data().commandTimeoutMs / 1000UL));
  drawClippedText(22, 186, elapBuf, 28, CLR_TEXT_DIM, 1);

  if (full || st != _lastRenderedExecState) {
    if (_cmds.isExecFinished()) {
      drawButton(10, 226, 220, 40, "DONE", CLR_PRIMARY_DARK, barClr, CLR_TEXT, 1);
    } else {
      drawButton(10, 226, 220, 40, "STOP / CANCEL", 0x4801, CLR_DANGER, CLR_TEXT, 1);
    }
  }
  _lastRenderedExecState = st;
  _lastExecPct = _cmds.getExecPercent();
}

void DisplayManager::renderKeyboard() {
  // Input preview box
  drawCard(6, 32, 228, 38, CLR_SURFACE_ALT, CLR_PRIMARY);
  const char* disp = _kbBuffer;
  size_t len = strlen(disp);
  if (len > 30) disp += (len - 30);
  drawClippedText(12, 46, disp, 32, CLR_TEXT, 1);

  const char* const* rows = _kbSymbols ? KB_SYMS : (_kbUpper ? KB_UPPER : KB_LOWER);

  int16_t startY = 82;
  for (int r = 0; r < 3; r++) {
    int count = strlen(rows[r]);
    int16_t kw = (r == 0) ? 23 : 24;
    int16_t totalW = count * kw;
    int16_t startX = (SCREEN_W - totalW) / 2;
    int16_t ry = startY + r * 44;

    for (int i = 0; i < count; i++) {
      char lbl[2] = { rows[r][i], '\0' };
      drawButton(startX + i * kw + 1, ry, kw - 2, 38, lbl, CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
    }
  }

  // Function row 4: Shift, Sym, Space, Back
  int16_t r4y = 216;
  drawButton(4,   r4y, 44, 38, _kbUpper ? "CAP" : "abc", _kbUpper ? CLR_PRIMARY_DARK : CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawButton(52,  r4y, 44, 38, _kbSymbols ? "ABC" : "123", _kbSymbols ? CLR_PRIMARY_DARK : CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawButton(100, r4y, 82, 38, "SPACE", CLR_SURFACE, CLR_BORDER, CLR_TEXT, 1);
  drawButton(186, r4y, 50, 38, "DEL", 0x4801, CLR_DANGER, CLR_TEXT, 1);

  // Action row 5: Cancel / OK
  drawButton(6, 264, 110, 44, "CANCEL", CLR_SURFACE_ALT, CLR_BORDER, CLR_TEXT, 1);
  drawButton(124, 264, 110, 44, "OK", CLR_PRIMARY, CLR_ACCENT, CLR_TEXT, 1);
}

void DisplayManager::renderCalibrate() {
  static const int16_t tx[4] = { 24, SCREEN_W - 24, SCREEN_W - 24, 24 };
  static const int16_t ty[4] = { 24, 24, SCREEN_H - 24, SCREEN_H - 24 };

  _tft.fillScreen(CLR_BG);
  drawClippedText(30, 140, "Touch Calibration", 22, CLR_TEXT, 1);
  char msg[32];
  snprintf(msg, sizeof(msg), "Tap target %d of 4", _calStep + 1);
  drawClippedText(48, 160, msg, 24, CLR_ACCENT, 1);

  int16_t x = tx[_calStep];
  int16_t y = ty[_calStep];
  _tft.drawCircle(x, y, 12, CLR_WARNING);
  _tft.drawFastHLine(x - 16, y, 33, CLR_TEXT);
  _tft.drawFastVLine(x, y - 16, 33, CLR_TEXT);
}

// =============================================================================
// Touch Event Routing
// =============================================================================
void DisplayManager::handleTouch(const TouchEvent& ev) {
  if (!ev.justPressed && ev.swipeDir == 0) return;
  wakeScreen();

  if (_screen == SCR_CALIBRATE) {
    if (ev.justPressed) touchCalibrate(ev);
    return;
  }

  if (_screen == SCR_KEYBOARD) {
    if (ev.justPressed) touchKeyboard(ev);
    return;
  }

  if (ev.justPressed) {
    // Status bar BLE pill shortcut
    if (ev.y < STATUS_BAR_H && ev.x >= 168) {
      if (_screen != SCR_EXECUTING && _screen != SCR_CONFIRM) {
        navigateTo(SCR_BT_STATUS);
      }
      return;
    }

    // Bottom navigation bar (5 tabs x 48 px = 240 px)
    if (ev.y >= CONTENT_BOTTOM && _screen != SCR_EXECUTING && _screen != SCR_CONFIRM) {
      int tab = ev.x / 48;
      if (tab == 0) navigateTo(SCR_HOME);
      else if (tab == 1) navigateTo(SCR_COMMANDS);
      else if (tab == 2) navigateTo(SCR_SCRIPTS);
      else if (tab == 3) navigateTo(SCR_FILES);
      else navigateTo(SCR_SETTINGS);
      return;
    }
  }

  switch (_screen) {
    case SCR_HOME:       touchHome(ev); break;
    case SCR_COMMANDS:   touchCommands(ev); break;
    case SCR_CMD_DETAIL: touchCmdDetail(ev); break;
    case SCR_SCRIPTS:    touchScripts(ev); break;
    case SCR_SCRIPT_EDIT: touchScriptEdit(ev); break;
    case SCR_FILES:      touchFiles(ev); break;
    case SCR_SETTINGS:   touchSettings(ev); break;
    case SCR_BT_STATUS:  touchBtStatus(ev); break;
    case SCR_CONFIRM:    touchConfirm(ev); break;
    case SCR_EXECUTING:  touchExecuting(ev); break;
    default: break;
  }
}

void DisplayManager::touchHome(const TouchEvent& ev) {
  if (!ev.justPressed) return;
  // BLE Hero card -> BT Status
  if (TouchManager::hitRect(ev.x, ev.y, 8, 34, 224, 54)) {
    navigateTo(SCR_BT_STATUS);
    return;
  }
  // SD card -> File Manager
  if (TouchManager::hitRect(ev.x, ev.y, 8, 96, 108, 44)) {
    navigateTo(SCR_FILES);
    return;
  }
  // Stats -> Commands
  if (TouchManager::hitRect(ev.x, ev.y, 124, 96, 108, 44)) {
    navigateTo(SCR_COMMANDS);
    return;
  }
  // Quick RUN button
  if (TouchManager::hitRect(ev.x, ev.y, 154, 198, 70, 28)) {
    int idx = _cmds.getSelectedIndex();
    if (idx >= 0) {
      if (_cmds.requestExecution(idx)) {
        navigateTo(SCR_CONFIRM);
      } else {
        showToast(_cmds.getExecStatus(), TOAST_ERR);
      }
    }
    return;
  }
  // Selected command card -> detail
  if (TouchManager::hitRect(ev.x, ev.y, 8, 148, 224, 86)) {
    if (_cmds.getSelectedCommand()) navigateTo(SCR_CMD_DETAIL);
    return;
  }
}

void DisplayManager::touchCommands(const TouchEvent& ev) {
  int indices[MAX_COMMANDS];
  int total = buildFilteredCommands(indices, MAX_COMMANDS);
  int maxPage = (total > 0) ? ((total - 1) / 4) : 0;

  if (ev.swipeDir == -1 && _cmdPage < maxPage) {
    _cmdPage++;
    _needsRedraw = true;
    return;
  }
  if (ev.swipeDir == 1 && _cmdPage > 0) {
    _cmdPage--;
    _needsRedraw = true;
    return;
  }
  if (!ev.justPressed) return;

  // Cycle category filter
  if (TouchManager::hitRect(ev.x, ev.y, 8, 32, 134, 24)) {
    _activeCatFilter++;
    if (_activeCatFilter >= _cmds.getCategoryCount()) _activeCatFilter = -1;
    _cmdPage = 0;
    _needsRedraw = true;
    return;
  }
  // + New command
  if (TouchManager::hitRect(ev.x, ev.y, 148, 32, 84, 24)) {
    openKeyboard(KB_NEW_CMD_NAME, "New Cmd Name", "", MAX_NAME_LEN - 1);
    return;
  }
  // Prev / Next page
  if (TouchManager::hitRect(ev.x, ev.y, 8, 254, 62, 22)) {
    if (_cmdPage > 0) { _cmdPage--; _needsRedraw = true; }
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 170, 254, 62, 22)) {
    if (_cmdPage < maxPage) { _cmdPage++; _needsRedraw = true; }
    return;
  }

  // Command cards
  int start = _cmdPage * 4;
  int16_t y = 62;
  for (int slot = 0; slot < 4 && (start + slot) < total; slot++) {
    if (TouchManager::hitRect(ev.x, ev.y, 8, y, 224, 44)) {
      _cmds.setSelectedIndex(indices[start + slot]);
      navigateTo(SCR_CMD_DETAIL);
      return;
    }
    y += 48;
  }
}

void DisplayManager::touchCmdDetail(const TouchEvent& ev) {
  if (!ev.justPressed) return;
  int idx = _cmds.getSelectedIndex();
  const Command* c = _cmds.getSelectedCommand();
  if (!c) { navigateTo(SCR_COMMANDS); return; }

  // Cycle category
  if (TouchManager::hitRect(ev.x, ev.y, 16, 74, 84, 22)) {
    _cmds.cycleCommandCategory(idx);
    _cmds.saveActiveProfile();
    _needsRedraw = true;
    showToast("Category updated", TOAST_OK);
    return;
  }
  // Toggle enabled
  if (TouchManager::hitRect(ev.x, ev.y, 106, 74, 64, 22)) {
    _cmds.toggleEnabled(idx);
    _cmds.saveActiveProfile();
    _needsRedraw = true;
    showToast(c->enabled ? "Command enabled" : "Command disabled", TOAST_INFO);
    return;
  }
  // Run
  if (TouchManager::hitRect(ev.x, ev.y, 8, 148, 224, 34)) {
    if (_cmds.requestExecution(idx)) {
      navigateTo(SCR_CONFIRM);
    } else {
      showToast(_cmds.getExecStatus(), TOAST_ERR);
    }
    return;
  }
  // Edit name
  if (TouchManager::hitRect(ev.x, ev.y, 8, 190, 108, 30)) {
    openKeyboard(KB_CMD_NAME, "Edit Name", c->name, MAX_NAME_LEN - 1);
    return;
  }
  // Edit text
  if (TouchManager::hitRect(ev.x, ev.y, 124, 190, 108, 30)) {
    const char* cur = (c->stepCount > 0 && c->steps[0].type == STEP_TEXT) ? c->steps[0].value : "";
    openKeyboard(KB_CMD_TEXT, "Edit Macro Text", cur, MAX_STEP_VALUE_LEN - 1);
    return;
  }
  // Delete
  if (TouchManager::hitRect(ev.x, ev.y, 8, 228, 108, 30)) {
    if (_cmds.deleteCommand(idx)) {
      _cmds.saveActiveProfile();
      showToast("Command deleted", TOAST_WARN);
      navigateTo(SCR_COMMANDS);
    }
    return;
  }
  // Back
  if (TouchManager::hitRect(ev.x, ev.y, 124, 228, 108, 30)) {
    navigateTo(SCR_COMMANDS);
    return;
  }
}

void DisplayManager::touchScripts(const TouchEvent& ev) {
  if (!ev.justPressed && ev.swipeDir == 0) return;

  if (!_sd.isMounted()) {
    if (ev.justPressed && TouchManager::hitRect(ev.x, ev.y, 40, 146, 160, 26)) {
      if (_sd.retryMount()) {
        _settings.load();
        _cmds.loadProfile(_settings.data().activeProfile);
        refreshScriptList();
        showToast("SD card mounted!", TOAST_OK);
      } else {
        showToast(_sd.getLastError(), TOAST_ERR);
      }
      _needsRedraw = true;
    }
    return;
  }

  int maxPage = (_scriptCount > 0) ? ((_scriptCount - 1) / 4) : 0;
  if (ev.swipeDir == -1 && _scriptPage < maxPage) { _scriptPage++; _needsRedraw = true; return; }
  if (ev.swipeDir == 1 && _scriptPage > 0) { _scriptPage--; _needsRedraw = true; return; }
  if (!ev.justPressed) return;

  // Header controls: Up, + New, Refresh, Root
  if (TouchManager::hitRect(ev.x, ev.y, 8, 42, 46, 20)) {
    String p = SDManager::parentPath(_scriptDir);
    strncpy(_scriptDir, p.c_str(), sizeof(_scriptDir) - 1);
    _scriptDir[sizeof(_scriptDir) - 1] = '\0';
    refreshScriptList();
    _needsRedraw = true;
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 58, 42, 58, 20)) {
    openKeyboard(KB_NEW_SCRIPT, "New Script Name", "myscript", 18);
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 120, 42, 62, 20)) {
    refreshScriptList();
    _needsRedraw = true;
    showToast("Refreshed", TOAST_INFO);
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 186, 42, 46, 20)) {
    strncpy(_scriptDir, DIR_SCRIPTS, sizeof(_scriptDir) - 1);
    _scriptDir[sizeof(_scriptDir) - 1] = '\0';
    refreshScriptList();
    _needsRedraw = true;
    return;
  }
  // Prev / Next
  if (TouchManager::hitRect(ev.x, ev.y, 8, 250, 62, 24)) {
    if (_scriptPage > 0) { _scriptPage--; _needsRedraw = true; }
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 170, 250, 62, 24)) {
    if (_scriptPage < maxPage) { _scriptPage++; _needsRedraw = true; }
    return;
  }

  int start = _scriptPage * 4;
  int16_t y = 68;
  for (int slot = 0; slot < 4 && (start + slot) < _scriptCount; slot++) {
    FileEntry& fe = _scriptEntries[start + slot];
    if (fe.isDir) {
      // Folders open on tap
      if (TouchManager::hitRect(ev.x, ev.y, 8, y, 224, 42)) {
        strncpy(_scriptDir, fe.path, sizeof(_scriptDir) - 1);
        _scriptDir[sizeof(_scriptDir) - 1] = '\0';
        refreshScriptList();
        _needsRedraw = true;
        return;
      }
    } else {
      // Explicit Edit button
      if (TouchManager::hitRect(ev.x, ev.y, 12, y + 20, 56, 18)) {
        openScriptEditor(fe.path);
        return;
      }
      // Explicit RUN / LOAD button
      if (TouchManager::hitRect(ev.x, ev.y, 72, y + 20, 56, 18)) {
        if (SDManager::isScriptFile(fe.name)) {
          if (_cmds.requestScriptExecution(fe.path)) {
            navigateTo(SCR_CONFIRM);
          } else {
            const char* err = _cmds.getExecError();
            showToast((err && err[0]) ? err : _cmds.getExecStatus(), TOAST_ERR, 3500);
          }
          return;
        } else if (SDManager::isJsonFile(fe.name)) {
          if (_cmds.loadProfile(fe.path)) {
            _settings.save();
            showToast("Profile loaded!", TOAST_OK);
          } else {
            showToast(_cmds.getLastLoadError(), TOAST_ERR);
          }
          return;
        }
      }
      // Explicit Del button
      if (TouchManager::hitRect(ev.x, ev.y, 180, y + 20, 44, 18)) {
        if (_sd.deleteFile(fe.path)) {
          refreshScriptList();
          showToast("File deleted", TOAST_WARN);
        } else {
          showToast(_sd.getLastError(), TOAST_ERR);
        }
        _needsRedraw = true;
        return;
      }
    }
    y += 45;
  }
}

void DisplayManager::touchScriptEdit(const TouchEvent& ev) {
  if (!ev.justPressed && ev.swipeDir == 0) return;

  // Swipe scrolling moves line cursor up/down (partial redraw — zero flicker!)
  if (ev.swipeDir == -1 && _scriptSelLine < _scriptLineCount - 1) {
    _scriptSelLine++;
    ensureScriptSelectionVisible();
    _cursorVisible = true;
    _lastCursorBlinkMs = millis();
    redrawScriptCodeArea();
    return;
  }
  if (ev.swipeDir == 1 && _scriptSelLine > 0) {
    _scriptSelLine--;
    ensureScriptSelectionVisible();
    _cursorVisible = true;
    _lastCursorBlinkMs = millis();
    redrawScriptCodeArea();
    return;
  }
  if (!ev.justPressed) return;

  // Tap directly inside code box to place cursor on exact line & column
  if (TouchManager::hitRect(ev.x, ev.y, 6, 42, 228, 144)) {
    int slot = (ev.y - 47) / 11;
    if (slot >= 0 && slot < 12) {
      int li = _scriptScrollTop + slot;
      if (li < _scriptLineCount) {
        _scriptSelLine = li;
        int col = (ev.x - 28) / 6;
        int maxCol = strlen(_scriptLines[li]);
        _scriptCursorCol = constrain(col, 0, maxCol);
        ensureScriptSelectionVisible();
        _cursorVisible = true;
        _lastCursorBlinkMs = millis();
        redrawScriptCodeArea();
      }
    }
    return;
  }

  // Row 1: <, >, UP, DN, Edit (partial redraw — zero flicker!)
  if (TouchManager::hitRect(ev.x, ev.y, 6, 192, 38, 26)) {
    if (_scriptCursorCol > 0) _scriptCursorCol--;
    _cursorVisible = true;
    _lastCursorBlinkMs = millis();
    redrawScriptCodeArea();
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 48, 192, 38, 26)) {
    int maxCol = strlen(_scriptLines[_scriptSelLine]);
    if (_scriptCursorCol < maxCol) _scriptCursorCol++;
    _cursorVisible = true;
    _lastCursorBlinkMs = millis();
    redrawScriptCodeArea();
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 90, 192, 38, 26)) {
    if (_scriptSelLine > 0) {
      _scriptSelLine--;
      ensureScriptSelectionVisible();
      _cursorVisible = true;
      _lastCursorBlinkMs = millis();
      redrawScriptCodeArea();
    }
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 132, 192, 38, 26)) {
    if (_scriptSelLine < _scriptLineCount - 1) {
      _scriptSelLine++;
      ensureScriptSelectionVisible();
      _cursorVisible = true;
      _lastCursorBlinkMs = millis();
      redrawScriptCodeArea();
    }
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 174, 192, 60, 26)) {
    char title[24];
    snprintf(title, sizeof(title), "Edit Line %d", _scriptSelLine + 1);
    openKeyboard(KB_SCRIPT_LINE, title, _scriptLines[_scriptSelLine], MAX_STEP_VALUE_LEN - 1);
    return;
  }

  // Row 2: +Ln, Del, Save, RUN/LOAD/MD
  if (TouchManager::hitRect(ev.x, ev.y, 6, 222, 52, 26)) {
    if (_scriptLineCount >= MAX_SCRIPT_LINES) {
      showToast("Max script lines reached", TOAST_WARN);
      return;
    }
    char title[24];
    snprintf(title, sizeof(title), "New Line %d", _scriptSelLine + 2);
    openKeyboard(KB_SCRIPT_NEW_LINE, title, "", MAX_STEP_VALUE_LEN - 1);
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 62, 222, 48, 26)) {
    if (_scriptLineCount <= 1) {
      _scriptLines[0][0] = '\0';
      _scriptCursorCol = 0;
      _scriptDirty = true;
      showToast("Cleared last line", TOAST_INFO);
    } else {
      for (int i = _scriptSelLine; i < _scriptLineCount - 1; i++) {
        strncpy(_scriptLines[i], _scriptLines[i + 1], MAX_STEP_VALUE_LEN);
      }
      _scriptLineCount--;
      if (_scriptSelLine >= _scriptLineCount) _scriptSelLine = _scriptLineCount - 1;
      ensureScriptSelectionVisible();
      _scriptDirty = true;
      showToast("Line deleted", TOAST_WARN);
    }
    _needsRedraw = true;
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 114, 222, 58, 26)) {
    if (saveScriptEditor()) {
      showToast("Script saved to SD!", TOAST_OK);
    } else {
      showToast("Save failed", TOAST_ERR);
    }
    _needsRedraw = true;
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 176, 222, 58, 26)) {
    if (_scriptDirty) {
      if (!saveScriptEditor()) {
        showToast("Save failed before action", TOAST_ERR);
        return;
      }
    }
    if (SDManager::isJsonFile(_editScriptName)) {
      if (_cmds.loadProfile(_editScriptPath)) {
        _settings.save();
        showToast("Profile loaded!", TOAST_OK);
      } else {
        showToast(_cmds.getLastLoadError(), TOAST_ERR);
      }
    } else if (SDManager::isMarkdownFile(_editScriptName)) {
      showToast("Markdown is view/edit only", TOAST_INFO);
    } else {
      if (_cmds.requestScriptExecution(_editScriptPath)) {
        navigateTo(SCR_CONFIRM);
      } else {
        const char* err = _cmds.getExecError();
        showToast((err && err[0]) ? err : _cmds.getExecStatus(), TOAST_ERR, 3500);
      }
    }
    return;
  }

  // Back to Scripts list
  if (TouchManager::hitRect(ev.x, ev.y, 6, 252, 228, 22)) {
    navigateTo(SCR_SCRIPTS);
  }
}

void DisplayManager::touchFiles(const TouchEvent& ev) {
  if (!ev.justPressed && ev.swipeDir == 0) return;

  if (!_sd.isMounted()) {
    if (ev.justPressed && TouchManager::hitRect(ev.x, ev.y, 40, 156, 160, 26)) {
      if (_sd.retryMount()) {
        _settings.load();
        _cmds.loadProfile(_settings.data().activeProfile);
        refreshFileList();
        showToast("SD card mounted!", TOAST_OK);
      } else {
        showToast(_sd.getLastError(), TOAST_ERR);
      }
      _needsRedraw = true;
    }
    return;
  }

  int maxPage = (_fileCount > 0) ? ((_fileCount - 1) / 4) : 0;
  if (ev.swipeDir == -1 && _filePage < maxPage) { _filePage++; _needsRedraw = true; return; }
  if (ev.swipeDir == 1 && _filePage > 0) { _filePage--; _needsRedraw = true; return; }
  if (!ev.justPressed) return;

  // Up directory
  if (TouchManager::hitRect(ev.x, ev.y, 8, 48, 52, 22)) {
    String p = SDManager::parentPath(_currentDir);
    strncpy(_currentDir, p.c_str(), sizeof(_currentDir) - 1);
    refreshFileList();
    _needsRedraw = true;
    return;
  }
  // Refresh
  if (TouchManager::hitRect(ev.x, ev.y, 66, 48, 72, 22)) {
    refreshFileList();
    _needsRedraw = true;
    showToast("Refreshed", TOAST_INFO);
    return;
  }
  // + Profile
  if (TouchManager::hitRect(ev.x, ev.y, 144, 48, 88, 22)) {
    openKeyboard(KB_NEW_PROFILE, "Profile Filename", "work", 16);
    return;
  }
  // Prev / Next
  if (TouchManager::hitRect(ev.x, ev.y, 8, 250, 62, 24)) {
    if (_filePage > 0) { _filePage--; _needsRedraw = true; }
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 170, 250, 62, 24)) {
    if (_filePage < maxPage) { _filePage++; _needsRedraw = true; }
    return;
  }

  // Entries
  int start = _filePage * 4;
  int16_t y = 76;
  for (int slot = 0; slot < 4 && (start + slot) < _fileCount; slot++) {
    int idx = start + slot;
    FileEntry& fe = _fileEntries[idx];
    bool isActive = (!fe.isDir && strcmp(fe.path, _cmds.getActiveProfilePath()) == 0);

    // Delete button for non-active files
    if (!fe.isDir && !isActive && TouchManager::hitRect(ev.x, ev.y, 180, y + 8, 44, 22)) {
      if (_sd.deleteFile(fe.path)) {
        refreshFileList();
        showToast("File deleted", TOAST_WARN);
      } else {
        showToast(_sd.getLastError(), TOAST_ERR);
      }
      _needsRedraw = true;
      return;
    }

    if (TouchManager::hitRect(ev.x, ev.y, 8, y, 224, 38)) {
      _selectedFileIdx = idx;
      if (fe.isDir) {
        strncpy(_currentDir, fe.path, sizeof(_currentDir) - 1);
        refreshFileList();
        _needsRedraw = true;
      } else if (SDManager::isJsonFile(fe.name)) {
        if (_cmds.loadProfile(fe.path)) {
          _settings.save();
          showToast("Profile loaded!", TOAST_OK);
        } else {
          showToast(_cmds.getLastLoadError(), TOAST_ERR);
        }
        _needsRedraw = true;
      } else {
        showToast("Not a JSON profile", TOAST_WARN);
      }
      return;
    }
    y += 42;
  }
}

void DisplayManager::touchSettings(const TouchEvent& ev) {
  if (!ev.justPressed) return;
  int16_t y = 32;

  if (_settingsPage == 0) {
    // Typing Delay
    if (TouchManager::hitRect(ev.x, ev.y, 146, y + 5, 36, 24)) { _settings.adjustTypingDelay(-5); _needsRedraw = true; return; }
    if (TouchManager::hitRect(ev.x, ev.y, 188, y + 5, 36, 24)) { _settings.adjustTypingDelay(5); _needsRedraw = true; return; }
    y += 38;
    // Step Timeout
    if (TouchManager::hitRect(ev.x, ev.y, 146, y + 5, 36, 24)) { _settings.adjustStepTimeout(-1000); _needsRedraw = true; return; }
    if (TouchManager::hitRect(ev.x, ev.y, 188, y + 5, 36, 24)) { _settings.adjustStepTimeout(1000); _needsRedraw = true; return; }
    y += 38;
    // Cmd Timeout
    if (TouchManager::hitRect(ev.x, ev.y, 146, y + 5, 36, 24)) { _settings.adjustCommandTimeout(-5000); _needsRedraw = true; return; }
    if (TouchManager::hitRect(ev.x, ev.y, 188, y + 5, 36, 24)) { _settings.adjustCommandTimeout(5000); _needsRedraw = true; return; }
    y += 38;
    // Brightness
    if (TouchManager::hitRect(ev.x, ev.y, 146, y + 5, 36, 24)) {
      _settings.adjustBrightness(-25);
      setBrightness(_settings.data().brightness);
      _needsRedraw = true;
      return;
    }
    if (TouchManager::hitRect(ev.x, ev.y, 188, y + 5, 36, 24)) {
      _settings.adjustBrightness(25);
      setBrightness(_settings.data().brightness);
      _needsRedraw = true;
      return;
    }
    y += 38;
    // History Log toggle
    if (TouchManager::hitRect(ev.x, ev.y, 156, y + 5, 68, 24)) {
      _settings.data().enableHistoryLog = !_settings.data().enableHistoryLog;
      _settings.markDirty();
      _needsRedraw = true;
      return;
    }
  } else if (_settingsPage == 1) {
    // Device Name edit button
    if (TouchManager::hitRect(ev.x, ev.y, 156, y + 5, 68, 24)) {
      openKeyboard(KB_DEVICE_NAME, "BLE Device Name", _settings.data().deviceName,
                   sizeof(_settings.data().deviceName) - 1);
      return;
    }
    y += 40;
    // Screen timeout
    if (TouchManager::hitRect(ev.x, ev.y, 146, y + 5, 78, 24)) {
      _settings.cycleScreenTimeout();
      _needsRedraw = true;
      return;
    }
    y += 40;
    // Calibrate touchscreen
    if (TouchManager::hitRect(ev.x, ev.y, 8, y, 224, 34)) {
      _calStep = 0;
      navigateTo(SCR_CALIBRATE);
      return;
    }
    y += 40;
    // Save settings button on page 2
    if (TouchManager::hitRect(ev.x, ev.y, 8, y, 224, 32)) {
      if (_settings.save()) {
        showToast("Settings saved to SD", TOAST_OK);
      } else {
        showToast("SD unavailable; kept in RAM", TOAST_WARN);
      }
      _needsRedraw = true;
      return;
    }
  } else if (_settingsPage == 3) {
    // Refresh Log
    if (TouchManager::hitRect(ev.x, ev.y, 8, 212, 108, 26)) {
      _needsRedraw = true;
      showToast("Log refreshed", TOAST_INFO, 1200);
      return;
    }
    // Clear Log
    if (TouchManager::hitRect(ev.x, ev.y, 124, 212, 108, 26)) {
      if (_sd.clearLog()) {
        showToast("History log cleared", TOAST_WARN);
      } else {
        showToast("SD unavailable", TOAST_ERR);
      }
      _needsRedraw = true;
      return;
    }
  }

  // Footer paging: Left = Save (pg 0) or < Prev (pg 1..3), Right = Next > (pg 0..2) or Home (pg 3)
  if (TouchManager::hitRect(ev.x, ev.y, 8, 246, 68, 26)) {
    if (_settingsPage == 0) {
      if (_settings.save()) {
        showToast("Settings saved to SD", TOAST_OK);
      } else {
        showToast("SD unavailable; kept in RAM", TOAST_WARN);
      }
    } else {
      _settingsPage--;
    }
    _needsRedraw = true;
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 164, 246, 68, 26)) {
    if (_settingsPage < 3) {
      _settingsPage++;
      _needsRedraw = true;
    } else {
      navigateTo(SCR_HOME);
    }
  }
}

void DisplayManager::touchBtStatus(const TouchEvent& ev) {
  if (!ev.justPressed) return;
  if (TouchManager::hitRect(ev.x, ev.y, 8, 242, 108, 30)) {
    int n = _ble.clearBonds();
    char msg[40];
    snprintf(msg, sizeof(msg), "Cleared %d bond(s)", n < 0 ? 0 : n);
    showToast(msg, TOAST_OK);
    _needsRedraw = true;
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 124, 242, 108, 30)) {
    _ble.restartAdvertising();
    showToast("Advertising restarted", TOAST_INFO);
    _needsRedraw = true;
  }
}

void DisplayManager::touchConfirm(const TouchEvent& ev) {
  if (!ev.justPressed) return;
  if (TouchManager::hitRect(ev.x, ev.y, 10, 228, 104, 38)) {
    _cmds.cancelExecution("Cancelled");
    navigateTo(_prevScreen);
    showToast("Execution cancelled", TOAST_INFO);
    return;
  }
  if (TouchManager::hitRect(ev.x, ev.y, 126, 228, 104, 38)) {
    if (_cmds.confirmExecution()) {
      _lastRenderedExecState = EXEC_IDLE;
      _lastExecPct = 255;
      navigateTo(SCR_EXECUTING);
    } else {
      showToast(_cmds.getExecStatus(), TOAST_ERR);
      navigateTo(_prevScreen);
    }
  }
}

void DisplayManager::touchExecuting(const TouchEvent& ev) {
  if (!ev.justPressed) return;
  if (TouchManager::hitRect(ev.x, ev.y, 10, 226, 220, 40)) {
    if (_cmds.isExecFinished()) {
      _cmds.clearExecState();
      navigateTo(_prevScreen);
    } else {
      _cmds.cancelExecution("Stopped by user");
      _needsRedraw = true;
    }
  }
}

void DisplayManager::openKeyboard(KeyboardTarget target, const char* title,
                                  const char* initial, uint8_t maxLen) {
  _kbTarget = target;
  strncpy(_kbTitle, title ? title : "Input", sizeof(_kbTitle) - 1);
  _kbTitle[sizeof(_kbTitle) - 1] = '\0';
  strncpy(_kbBuffer, initial ? initial : "", sizeof(_kbBuffer) - 1);
  _kbBuffer[sizeof(_kbBuffer) - 1] = '\0';
  _kbMaxLen = maxLen < sizeof(_kbBuffer) - 1 ? maxLen : sizeof(_kbBuffer) - 1;
  _kbUpper = false;
  _kbSymbols = false;
  navigateTo(SCR_KEYBOARD);
}

void DisplayManager::submitKeyboard() {
  switch (_kbTarget) {
    case KB_CMD_NAME: {
      int idx = _cmds.getSelectedIndex();
      if (_cmds.updateCommandName(idx, _kbBuffer)) {
        _cmds.saveActiveProfile();
        showToast("Name updated", TOAST_OK);
      } else {
        showToast("Invalid name", TOAST_ERR);
      }
      navigateTo(SCR_CMD_DETAIL);
      break;
    }
    case KB_CMD_TEXT: {
      int idx = _cmds.getSelectedIndex();
      if (_cmds.updateCommandText(idx, _kbBuffer)) {
        _cmds.saveActiveProfile();
        showToast("Macro text updated", TOAST_OK);
      } else {
        Command* c = _cmds.getCommandMutable(idx);
        showToast(c ? c->validationError : "Blocked/invalid text", TOAST_ERR);
      }
      navigateTo(SCR_CMD_DETAIL);
      break;
    }
    case KB_NEW_CMD_NAME: {
      if (_kbBuffer[0] == '\0') {
        showToast("Name required", TOAST_WARN);
        navigateTo(SCR_COMMANDS);
        return;
      }
      strncpy(_pendingNewCmdName, _kbBuffer, sizeof(_pendingNewCmdName) - 1);
      _pendingNewCmdName[sizeof(_pendingNewCmdName) - 1] = '\0';
      openKeyboard(KB_NEW_CMD_TEXT, "New Cmd Text", "", MAX_STEP_VALUE_LEN - 1);
      break;
    }
    case KB_NEW_CMD_TEXT: {
      int added = _cmds.addCommand(_pendingNewCmdName, "User macro", "Text",
                                   _kbBuffer, true, false);
      if (added >= 0) {
        Command* c = _cmds.getCommandMutable(added);
        if (c && c->valid) {
          _cmds.saveActiveProfile();
          showToast("Command created!", TOAST_OK);
        } else {
          showToast(c ? c->validationError : "Blocked text", TOAST_ERR);
          _cmds.deleteCommand(added);
        }
      } else {
        showToast("Command list full", TOAST_ERR);
      }
      navigateTo(SCR_COMMANDS);
      break;
    }
    case KB_NEW_PROFILE: {
      if (_kbBuffer[0] == '\0') {
        navigateTo(SCR_FILES);
        return;
      }
      String fname(_kbBuffer);
      fname.trim();
      fname.replace(" ", "_");
      if (!fname.endsWith(".json")) fname += ".json";
      String full = SDManager::joinPath(_currentDir, fname.c_str());
      if (_cmds.createNewProfile(full.c_str(), _kbBuffer)) {
        refreshFileList();
        showToast("Profile created!", TOAST_OK);
      } else {
        showToast("Failed to create profile", TOAST_ERR);
      }
      navigateTo(SCR_FILES);
      break;
    }
    case KB_DEVICE_NAME: {
      String cleanName(_kbBuffer);
      cleanName.trim();
      if (cleanName.length() == 0) {
        showToast("Name cannot be empty", TOAST_WARN);
        navigateTo(SCR_SETTINGS);
      } else {
        strncpy(_settings.data().deviceName, cleanName.c_str(),
                sizeof(_settings.data().deviceName) - 1);
        _settings.data().deviceName[sizeof(_settings.data().deviceName) - 1] = '\0';
        _settings.markDirty();
        _settings.save();
        showToast("Saved! Restarting BLE...", TOAST_OK, 1200);
        delay(600);
        ESP.restart(); // Clean BLE stack restart with the new advertised name
      }
      break;
    }
    case KB_SCRIPT_LINE: {
      if (_scriptSelLine >= 0 && _scriptSelLine < _scriptLineCount) {
        strncpy(_scriptLines[_scriptSelLine], _kbBuffer, MAX_STEP_VALUE_LEN - 1);
        _scriptLines[_scriptSelLine][MAX_STEP_VALUE_LEN - 1] = '\0';
        _scriptDirty = true;
        showToast("Line updated (tap Save)", TOAST_OK);
      }
      navigateTo(SCR_SCRIPT_EDIT);
      break;
    }
    case KB_SCRIPT_NEW_LINE: {
      if (_scriptLineCount < MAX_SCRIPT_LINES) {
        int insertAt = _scriptSelLine + 1;
        for (int i = _scriptLineCount; i > insertAt; i--) {
          strncpy(_scriptLines[i], _scriptLines[i - 1], MAX_STEP_VALUE_LEN);
        }
        strncpy(_scriptLines[insertAt], _kbBuffer, MAX_STEP_VALUE_LEN - 1);
        _scriptLines[insertAt][MAX_STEP_VALUE_LEN - 1] = '\0';
        _scriptLineCount++;
        _scriptSelLine = insertAt;
        ensureScriptSelectionVisible();
        _scriptDirty = true;
        showToast("Line added (tap Save)", TOAST_OK);
      }
      navigateTo(SCR_SCRIPT_EDIT);
      break;
    }
    case KB_NEW_SCRIPT: {
      String fname(_kbBuffer);
      fname.trim();
      fname.replace(" ", "_");
      if (fname.length() == 0) {
        navigateTo(SCR_SCRIPTS);
        return;
      }
      if (!fname.endsWith(".txt") && !fname.endsWith(".scr") &&
          !fname.endsWith(".md") && !fname.endsWith(".json")) {
        fname += ".txt";
      }
      _sd.ensureDir(_scriptDir);
      String full = SDManager::joinPath(_scriptDir, fname.c_str());
      String starter = "# New KISS script\nSTRING Hello from KISS!\nENTER\n";
      if (_sd.writeStringToFile(full.c_str(), starter)) {
        refreshScriptList();
        openScriptEditor(full.c_str());
        showToast("Script created!", TOAST_OK);
      } else {
        showToast(_sd.getLastError(), TOAST_ERR);
        navigateTo(SCR_SCRIPTS);
      }
      break;
    }
    default:
      navigateTo(_prevScreen);
      break;
  }
}

void DisplayManager::touchKeyboard(const TouchEvent& ev) {
  const char* const* rows = _kbSymbols ? KB_SYMS : (_kbUpper ? KB_UPPER : KB_LOWER);
  size_t len = strlen(_kbBuffer);

  // Character keys rows 0..2
  int16_t startY = 82;
  for (int r = 0; r < 3; r++) {
    int count = strlen(rows[r]);
    int16_t kw = (r == 0) ? 23 : 24;
    int16_t totalW = count * kw;
    int16_t startX = (SCREEN_W - totalW) / 2;
    int16_t ry = startY + r * 44;

    if (ev.y >= ry && ev.y <= ry + 38) {
      int col = (ev.x - startX) / kw;
      if (col >= 0 && col < count && len < _kbMaxLen) {
        _kbBuffer[len] = rows[r][col];
        _kbBuffer[len + 1] = '\0';
        _needsRedraw = true;
      }
      return;
    }
  }

  // Row 4
  if (ev.y >= 216 && ev.y <= 254) {
    if (ev.x < 48) { _kbUpper = !_kbUpper; _needsRedraw = true; return; }
    if (ev.x >= 52 && ev.x < 96) { _kbSymbols = !_kbSymbols; _needsRedraw = true; return; }
    if (ev.x >= 100 && ev.x < 182 && len < _kbMaxLen) {
      _kbBuffer[len] = ' ';
      _kbBuffer[len + 1] = '\0';
      _needsRedraw = true;
      return;
    }
    if (ev.x >= 186 && len > 0) {
      _kbBuffer[len - 1] = '\0';
      _needsRedraw = true;
      return;
    }
  }

  // Cancel / OK
  if (ev.y >= 264) {
    if (ev.x < 120) {
      navigateTo(_prevScreen);
    } else {
      submitKeyboard();
    }
  }
}

void DisplayManager::touchCalibrate(const TouchEvent& ev) {
  _calRawX[_calStep] = ev.rawX;
  _calRawY[_calStep] = ev.rawY;
  Serial.printf("[CAL] point %d: raw=(%d,%d)\n", _calStep + 1, ev.rawX, ev.rawY);
  _calStep++;

  if (_calStep >= 4) {
    TouchCalibration cal = _settings.data().touchCal;

    // Auto-detect whether X and Y axes are swapped between top-left (0) and top-right (1)
    int16_t dx01 = abs(_calRawX[1] - _calRawX[0]);
    int16_t dy01 = abs(_calRawY[1] - _calRawY[0]);
    cal.swapXY = (dy01 > dx01);

    int16_t cX[4], cY[4];
    for (int i = 0; i < 4; i++) {
      cX[i] = cal.swapXY ? _calRawY[i] : _calRawX[i];
      cY[i] = cal.swapXY ? _calRawX[i] : _calRawY[i];
    }

    // Target crosshairs are inset 24px from screen edges; extrapolate raw range
    // to full [0..SCREEN_W-1] and [0..SCREEN_H-1] so corner/bottom tabs hit accurately.
    float leftRaw   = (cX[0] + cX[3]) * 0.5f;
    float rightRaw  = (cX[1] + cX[2]) * 0.5f;
    float topRaw    = (cY[0] + cY[1]) * 0.5f;
    float bottomRaw = (cY[2] + cY[3]) * 0.5f;

    float xSpan = rightRaw - leftRaw;
    float ySpan = bottomRaw - topRaw;
    float xMargin = xSpan * (24.0f / (float)(SCREEN_W - 48));
    float yMargin = ySpan * (24.0f / (float)(SCREEN_H - 48));

    int16_t edgeLeft   = (int16_t)roundf(leftRaw - xMargin);
    int16_t edgeRight  = (int16_t)roundf(rightRaw + xMargin);
    int16_t edgeTop    = (int16_t)roundf(topRaw - yMargin);
    int16_t edgeBottom = (int16_t)roundf(bottomRaw + yMargin);

    if (edgeLeft < edgeRight) {
      cal.minX = edgeLeft;
      cal.maxX = edgeRight;
      cal.invertX = false;
    } else {
      cal.minX = edgeRight;
      cal.maxX = edgeLeft;
      cal.invertX = true;
    }

    if (edgeTop < edgeBottom) {
      cal.minY = edgeTop;
      cal.maxY = edgeBottom;
      cal.invertY = false;
    } else {
      cal.minY = edgeBottom;
      cal.maxY = edgeTop;
      cal.invertY = true;
    }

    Serial.printf("[CAL] Saved: swap=%d minX=%d maxX=%d invX=%d minY=%d maxY=%d invY=%d\n",
                  cal.swapXY, cal.minX, cal.maxX, cal.invertX,
                  cal.minY, cal.maxY, cal.invertY);

    _settings.data().touchCal = cal;
    _touch.setCalibration(cal);
    bool savedFlash = _settings.saveTouchCalToFlash();
    _calStep = 0;
    navigateTo(SCR_SETTINGS);
    showToast(savedFlash ? "Saved to flash!" : "Calibration failed", savedFlash ? TOAST_OK : TOAST_ERR);
  } else {
    _needsRedraw = true;
  }
}

// =============================================================================
// Non-blocking Loop Update
// =============================================================================
void DisplayManager::update() {
  uint32_t now = millis();

  // Auto sleep screen backlight if configured
  uint16_t sleepSec = _settings.data().screenTimeoutSec;
  if (sleepSec > 0 && !_screenSleeping && _screen != SCR_EXECUTING) {
    if ((now - _lastActivityMs) >= (uint32_t)sleepSec * 1000UL) {
      _screenSleeping = true;
      setBrightness(0);
    }
  }

  // Toast expiration
  if (_toast.active && (int32_t)(now - _toast.expiresAt) >= 0) {
    _toast.active = false;
    _needsRedraw = true;
  }

  // Live refresh on BLE state changes (partial redraw — no full-screen flicker!)
  if (_ble.consumeStateChanged()) {
    if (_ble.getState() == BLE_STATE_CONNECTED) {
      showToast("BLE host connected", TOAST_OK);
    } else {
      showToast("BLE disconnected", TOAST_WARN);
    }
    if (!_screenSleeping) {
      drawStatusBar();
      if (_screen == SCR_HOME) {
        renderHome();
      } else if (_screen == SCR_BT_STATUS) {
        renderBtStatus();
      }
      if (_toast.active) drawToast();
    }
  }

  // Full redraw if dirty
  if (_needsRedraw && !_screenSleeping) {
    _needsRedraw = false;
    renderCurrentScreen();
    return;
  }

  // Partial live updates on Execution screen (zero flicker)
  if (_screen == SCR_EXECUTING && !_screenSleeping) {
    if (_cmds.getExecState() != _lastRenderedExecState ||
        _cmds.getExecPercent() != _lastExecPct ||
        (now - _lastExecDrawMs >= 250UL)) {
      _lastExecDrawMs = now;
      renderExecuting(false);
    }
  }

  // Blink cursor inside compact Script Editor every 500 ms (redraws only the 2x9 cursor bar!)
  if (_screen == SCR_SCRIPT_EDIT && !_screenSleeping &&
      (now - _lastCursorBlinkMs >= 500UL)) {
    _lastCursorBlinkMs = now;
    _cursorVisible = !_cursorVisible;
    int slot = _scriptSelLine - _scriptScrollTop;
    if (slot >= 0 && slot < 12) {
      int hScroll = (_scriptCursorCol >= 32) ? (_scriptCursorCol - 31) : 0;
      int cx = 28 + (_scriptCursorCol - hScroll) * 6;
      int ry = 47 + slot * 11;
      if (cx >= 28 && cx <= 228) {
        deselectOtherSpi();
        _tft.fillRect(cx, ry - 1, 2, 9, _cursorVisible ? CLR_ACCENT : CLR_SURFACE_ALT);
      }
    }
  }

  // Live uptime update on BT Status screen every 1 second
  if (_screen == SCR_BT_STATUS && !_screenSleeping &&
      _ble.getState() == BLE_STATE_CONNECTED &&
      (now - _lastBtDrawMs >= 1000UL)) {
    _lastBtDrawMs = now;
    _needsRedraw = true;
  }
}
