#ifndef DISPLAY_MANAGER_H
#define DISPLAY_MANAGER_H

#include <Arduino.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <SPI.h>
#include "config.h"
#include "sd_manager.h"
#include "settings_manager.h"
#include "ble_manager.h"
#include "command_manager.h"
#include "touch_manager.h"

enum KeyboardTarget : uint8_t {
  KB_NONE = 0,
  KB_CMD_NAME,
  KB_CMD_TEXT,
  KB_NEW_CMD_NAME,
  KB_NEW_CMD_TEXT,
  KB_NEW_PROFILE,
  KB_DEVICE_NAME,
  KB_SCRIPT_LINE,
  KB_SCRIPT_NEW_LINE,
  KB_NEW_SCRIPT
};

class DisplayManager {
public:
  DisplayManager(SDManager& sd,
                 SettingsManager& settings,
                 BLEManager& ble,
                 CommandManager& cmds,
                 TouchManager& touch);

  bool begin();
  void showBootScreen(const char* stage, uint8_t percent);
  void setBrightness(uint8_t level);
  void applyRotation(uint8_t rot);

  void navigateTo(ScreenId screen);
  ScreenId getCurrentScreen() const { return _screen; }

  void requestFullRedraw() { _needsRedraw = true; }
  void showToast(const char* text, ToastType type = TOAST_INFO, uint16_t durationMs = 2600);

  void handleTouch(const TouchEvent& ev);
  void update(); // Non-blocking redraws, progress updates, toast expiry, screen sleep

private:
  void deselectOtherSpi();
  void wakeScreen();
  void refreshFileList();
  void refreshScriptList();

  // Chrome & common widgets
  void drawStatusBar();
  void drawNavBar();
  void drawToast();
  void drawButton(int16_t x, int16_t y, int16_t w, int16_t h,
                  const char* label, uint16_t fill, uint16_t border, uint16_t textClr,
                  uint8_t textSize = 1);
  void drawCard(int16_t x, int16_t y, int16_t w, int16_t h,
                uint16_t fill = CLR_SURFACE, uint16_t border = CLR_BORDER);
  void drawClippedText(int16_t x, int16_t y, const char* text, uint8_t maxChars,
                       uint16_t color, uint8_t size = 1);
  void drawProgressBar(int16_t x, int16_t y, int16_t w, int16_t h,
                       uint8_t percent, uint16_t fillClr);

  // Screen renderers
  void renderCurrentScreen();
  void renderHome();
  void renderCommands();
  void renderCmdDetail();
  void renderScripts();
  void renderScriptEdit();
  void redrawScriptCodeArea();
  void renderFiles();
  void renderSettings();
  void renderBtStatus();
  void renderConfirm();
  void renderExecuting(bool full);
  void renderKeyboard();
  void renderCalibrate();

  // Touch handlers per screen
  void touchHome(const TouchEvent& ev);
  void touchCommands(const TouchEvent& ev);
  void touchCmdDetail(const TouchEvent& ev);
  void touchScripts(const TouchEvent& ev);
  void touchScriptEdit(const TouchEvent& ev);
  void touchFiles(const TouchEvent& ev);
  void touchSettings(const TouchEvent& ev);
  void touchBtStatus(const TouchEvent& ev);
  void touchConfirm(const TouchEvent& ev);
  void touchExecuting(const TouchEvent& ev);
  void touchKeyboard(const TouchEvent& ev);
  void touchCalibrate(const TouchEvent& ev);

  // Helpers
  int buildFilteredCommands(int* outIndices, int maxOut);
  void openKeyboard(KeyboardTarget target, const char* title, const char* initial, uint8_t maxLen);
  void submitKeyboard();
  bool openScriptEditor(const char* path);
  bool saveScriptEditor();
  void ensureScriptSelectionVisible();
  uint16_t categoryColor(const char* cat) const;

  SDManager& _sd;
  SettingsManager& _settings;
  BLEManager& _ble;
  CommandManager& _cmds;
  TouchManager& _touch;

  Adafruit_ILI9341 _tft;

  ScreenId _screen;
  ScreenId _prevScreen;
  bool _needsRedraw;
  bool _screenSleeping;
  uint32_t _lastActivityMs;
  uint32_t _lastExecDrawMs;
  uint32_t _lastBtDrawMs;
  uint8_t _lastExecPct;
  ExecState _lastRenderedExecState;

  // Commands screen state
  int _activeCatFilter; // -1 = All
  int _cmdPage;

  // File manager state
  char _currentDir[MAX_PATH_LEN];
  FileEntry _fileEntries[MAX_FILE_ENTRIES];
  int _fileCount;
  int _filePage;
  int _selectedFileIdx;

  // Scripts screen state (supports subfolders + .txt/.scr/.md/.json)
  char _scriptDir[MAX_PATH_LEN];
  FileEntry _scriptEntries[MAX_FILE_ENTRIES];
  int _scriptCount;
  int _scriptPage;

  // Script line-by-line editor state
  char _editScriptPath[MAX_PATH_LEN];
  char _editScriptName[36];
  char _scriptLines[MAX_SCRIPT_LINES][MAX_STEP_VALUE_LEN];
  int _scriptLineCount;
  int _scriptSelLine;
  int _scriptCursorCol;
  int _scriptScrollTop;
  bool _scriptDirty;
  bool _cursorVisible;
  uint32_t _lastCursorBlinkMs;

  // Settings screen state
  int _settingsPage;

  // Keyboard overlay state
  KeyboardTarget _kbTarget;
  char _kbTitle[24];
  char _kbBuffer[MAX_STEP_VALUE_LEN];
  uint8_t _kbMaxLen;
  bool _kbUpper;
  bool _kbSymbols;
  char _pendingNewCmdName[MAX_NAME_LEN];

  // Calibration state
  uint8_t _calStep;
  int16_t _calRawX[4];
  int16_t _calRawY[4];

  // Toast state
  ToastMessage _toast;
};

#endif // DISPLAY_MANAGER_H
