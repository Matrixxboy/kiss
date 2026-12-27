#ifndef CONFIG_H
#define CONFIG_H

#include <Arduino.h>

// =============================================================================
// Firmware Metadata
// =============================================================================
#define FW_NAME     "KISS"
#define FW_AUTHOR   "matrixxboy"
#define FW_VERSION  "1.0.0"

// =============================================================================
// Hardware Pin Configuration (ESP32 VSPI + ILI9341 240x320 + XPT2046 + SD)
// =============================================================================
// Adjust these pins if your display module or board uses a different wiring
// (for example, ESP32-2432S028 "CYD" uses separate HSPI/VSPI pins).
#define SPI_MOSI_PIN   23
#define SPI_MISO_PIN   19
#define SPI_SCK_PIN    18

// TFT Display (ILI9341 240x320) - tuned for ESP-WROOM-32 safe GPIOs
#define TFT_CS_PIN      5
#define TFT_DC_PIN     16   // Avoids GPIO2 strapping/onboard LED pin on ESP-WROOM-32
#define TFT_RST_PIN     4
#define TFT_BL_PIN     32   // Backlight PWM pin (set -1 if tied to 3.3V)

// Touch Controller (XPT2046)
#define TOUCH_CS_PIN   21
#define TOUCH_IRQ_PIN  22   // Optional; polled fallback works even if unconnected

// Display Module SD Card Slot
#define SD_CS_PIN      17   // Safe non-strapping GPIO on ESP-WROOM-32

// =============================================================================
// Display Geometry & Layout (240x320 Portrait)
// =============================================================================
#define SCREEN_W        240
#define SCREEN_H        320
#define STATUS_BAR_H     26
#define NAV_BAR_H        40
#define CONTENT_TOP      STATUS_BAR_H
#define CONTENT_BOTTOM   (SCREEN_H - NAV_BAR_H)
#define CONTENT_H        (CONTENT_BOTTOM - CONTENT_TOP)

// =============================================================================
// Capacity Limits (tuned for ESP32 SRAM reliability)
// =============================================================================
#define MAX_COMMANDS         20
#define MAX_STEPS_PER_CMD    20
#define MAX_SCRIPT_LINES     32
#define MAX_CATEGORIES        8
#define MAX_FILE_ENTRIES     24
#define MAX_NAME_LEN         28
#define MAX_DESC_LEN         64
#define MAX_CATEGORY_LEN     16
#define MAX_STEP_VALUE_LEN   96
#define MAX_PATH_LEN         64
#define MAX_PROFILE_FILE_SZ  16384

// =============================================================================
// Default SD Card Paths
// =============================================================================
#define DIR_PROFILES         "/profiles"
#define DIR_SCRIPTS          "/scripts"
#define DIR_CONFIG           "/config"
#define DIR_LOGS             "/logs"
#define DEFAULT_PROFILE_PATH "/profiles/default.json"
#define SETTINGS_PATH        "/config/settings.json"
#define LOG_FILE_PATH        "/logs/history.log"
#define LOG_BAK_PATH         "/logs/history.bak"
#define MAX_LOG_FILE_SZ      65536UL

// =============================================================================
// Color Palette (RGB565 - matrixxboy Dark Purple Theme)
// =============================================================================
#define CLR_BG            0x0822  // Deep obsidian violet
#define CLR_SURFACE       0x1865  // Dark plum card background
#define CLR_SURFACE_ALT   0x28A8  // Elevated / pressed violet
#define CLR_BORDER        0x412D  // Subtle purple border
#define CLR_PRIMARY       0x99DF  // Vivid royal purple
#define CLR_PRIMARY_DARK  0x4891  // Deep indigo purple
#define CLR_ACCENT        0xD39F  // Electric lavender accent
#define CLR_SUCCESS       0x0668  // Emerald green
#define CLR_WARNING       0xFD20  // Amber orange
#define CLR_DANGER        0xF1C6  // Coral red
#define CLR_TEXT          0xFFFF  // Pure white
#define CLR_TEXT_MUTED    0xC5DF  // Soft lavender gray
#define CLR_TEXT_DIM      0x7B50  // Dim muted purple gray
#define CLR_BLACK         0x0000

// =============================================================================
// Modifier Bitmask for Keyboard Combos
// =============================================================================
#define MOD_NONE   0x00
#define MOD_CTRL   0x01
#define MOD_SHIFT  0x02
#define MOD_ALT    0x04
#define MOD_GUI    0x08

// =============================================================================
// Enumerations
// =============================================================================
enum ScreenId : uint8_t {
  SCR_HOME = 0,
  SCR_COMMANDS,
  SCR_CMD_DETAIL,
  SCR_SCRIPTS,
  SCR_SCRIPT_EDIT,
  SCR_FILES,
  SCR_SETTINGS,
  SCR_BT_STATUS,
  SCR_CONFIRM,
  SCR_EXECUTING,
  SCR_KEYBOARD,
  SCR_CALIBRATE
};

enum BleConnState : uint8_t {
  BLE_STATE_OFF = 0,
  BLE_STATE_ADVERTISING,
  BLE_STATE_CONNECTED
};

enum StepType : uint8_t {
  STEP_TEXT = 0,
  STEP_KEY,
  STEP_COMBO,
  STEP_DELAY,
  STEP_RETURN,
  STEP_MEDIA
};

enum ExecState : uint8_t {
  EXEC_IDLE = 0,
  EXEC_AWAITING_CONFIRM,
  EXEC_RUNNING,
  EXEC_COMPLETED,
  EXEC_CANCELLED,
  EXEC_FAILED,
  EXEC_TIMEOUT
};

enum ToastType : uint8_t {
  TOAST_INFO = 0,
  TOAST_OK,
  TOAST_WARN,
  TOAST_ERR
};

// =============================================================================
// Shared Data Structures
// =============================================================================
struct TouchCalibration {
  int16_t minX;
  int16_t maxX;
  int16_t minY;
  int16_t maxY;
  bool swapXY;
  bool invertX;
  bool invertY;
};

struct DeviceSettings {
  char deviceName[24];
  char manufacturer[24];
  char activeProfile[MAX_PATH_LEN];
  uint16_t typingDelayMs;
  uint16_t stepTimeoutMs;
  uint32_t commandTimeoutMs;
  uint8_t brightness;
  uint8_t rotation;
  uint16_t screenTimeoutSec;
  bool requireConfirmAll;
  bool autoReconnect;
  bool enableHistoryLog;
  TouchCalibration touchCal;
};

struct CommandStep {
  StepType type;
  uint8_t modifiers;
  uint16_t delayMs;
  char value[MAX_STEP_VALUE_LEN];
};

struct Command {
  char id[20];
  char name[MAX_NAME_LEN];
  char description[MAX_DESC_LEN];
  char category[MAX_CATEGORY_LEN];
  bool enabled;
  bool sensitive;
  bool requiresConfirm;
  bool valid;
  char validationError[48];
  uint8_t stepCount;
  CommandStep steps[MAX_STEPS_PER_CMD];
};

struct FileEntry {
  char name[36];
  char path[MAX_PATH_LEN];
  uint32_t size;
  bool isDir;
};

struct ToastMessage {
  char text[52];
  ToastType type;
  uint32_t expiresAt;
  bool active;
};

#endif // CONFIG_H
