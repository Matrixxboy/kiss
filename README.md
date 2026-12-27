<div align="center">

![KISS Logo](assets/kiss-logo.svg)

# KISS — Touchscreen BLE HID Command Controller

**made by matrixxboy • v1.0.0**

A standalone, portable 240×320 purple-themed touchscreen controller powered by an **ESP-WROOM-32**.  
Store, browse, edit, validate, and execute approved BLE HID keyboard macros and scripts directly from a microSD card—no computer or mobile app required for daily operation.

</div>

---

## Table of Contents

1. [Features](#1-features)
2. [Hardware Requirements & Pinout](#2-hardware-requirements--pinout)
3. [Project Architecture](#3-project-architecture)
4. [Arduino IDE Setup & Flashing](#4-arduino-ide-setup--flashing)
5. [SD Card Setup & Convert to MBR + FAT32 (All Commands)](#5-sd-card-setup--convert-to-mbr--fat32-all-commands)
6. [First Boot, Touch Calibration & BLE Pairing](#6-first-boot-touch-calibration--ble-pairing)
7. [Touchscreen User Guide](#7-touchscreen-user-guide)
8. [Custom Profiles (JSON) & Script Directives](#8-custom-profiles-json--script-directives)
9. [Serial Monitor Shortcuts](#9-serial-monitor-shortcuts)
10. [Safety Caution & Guardrails](#10-safety-caution--guardrails)
11. [Troubleshooting](#11-troubleshooting)
12. [License](#12-license)

---

## 1. Features

- **Purple Theme + Waving Skull Flag Boot Screen**: Animated 20×18 pixel-art skull flag with glowing crimson/magenta eyes, tattered dark-violet edge, live progress bar, and **`KISS — made by matrixxboy v1.0.0`** branding.
- **5-Tab 240×320 Touchscreen UI**: **`Home`**, **`Cmds`**, **`Scr`**, **`Files`**, and **`Set`** (plus dedicated **Bluetooth Status**, **Command Detail**, **Script Editor**, **Confirmation**, **Execution Progress**, and **Info 3/3** screens).
- **Compact Single-Screen Script Editor**: Browse nested folders and **`.txt`**, **`.scr`**, **`.md`**, and **`.json`** files inside `/scripts/`. Explicit **`Edit`**, **`RUN` / `LOAD`**, and **`Del`** buttons on each row. Displays **12 compact lines at once** with a **zero-flicker blinking cursor**, tap-to-place cursor, `<` / `>` / `UP` / `DN` navigation, full-screen touch keyboard editing, `+Ln`, `Del`, and `Save`.
- **Flash-Stored Touch Calibration**: 4-point auto-axis calibration is saved in **ESP32 internal flash (NVS)** so touch stays accurate across reboots and SD card swaps.
- **Editable BLE Device Name**: Rename the advertised Bluetooth device directly from **Settings → Page 2 → Edit** (defaults to **`KISS`**).
- **Windows 10/11 + iOS + Android Compatible BLE**: Overrides `ESP32_BLE_Keyboard`'s default `SC_MITM_BOND` with standard Just Works bonding (`ESP_LE_AUTH_BOND`) to fix Windows connect-disconnect loops.
- **Non-Blocking Macro Engine**: Uses `millis()` state machines for smooth UI responsiveness, live progress bar, per-step and global timeouts, and instant **`STOP / CANCEL`** with `releaseAll()`.
- **Offline Safe Mode**: Works even without an SD card or active BLE connection using built-in safe fallback commands.

---

## 2. Hardware Requirements & Pinout

### Parts Needed

- **ESP-WROOM-32** DevKit (classic ESP32 with full BLE support)
- **2.8" SPI TFT Display (`TPM408-2.8` / `ILI9341` 240×320)** with:
  - **XPT2046** resistive touch controller
  - **Built-in microSD card slot** (no separate SD card module required)
- **microSD Card** (4 GB – 32 GB recommended, formatted **MBR + FAT32**)
- Dupont jumper wires & USB data cable (or 5V power bank)

### Complete ESP-WROOM-32 Wiring Table (`config.h`)

TFT, Touch, and the TFT's **built-in SD card slot** share the same VSPI bus with separate Chip Select (`CS`) pins:

| Display Module Pin | ESP-WROOM-32 Label / GPIO                            | Purpose             | Notes                                                 |
| ------------------ | ---------------------------------------------------- | ------------------- | ----------------------------------------------------- |
| `VCC`              | **`VIN` (5V)** _(if board has `U1` / `AMS1117-3.3`)_ | Power               | Use `3.3V` only if board has **no** onboard regulator |
| `GND`              | **`GND`**                                            | Ground              | Common ground                                         |
| `SDI (MOSI)`       | **`D23` (`GPIO 23`)**                                | Shared SPI MOSI     | Share with `T_DIN` & `SD_MOSI`                        |
| `SDO (MISO)`       | **`D19` (`GPIO 19`)**                                | Shared SPI MISO     | Share with `T_DO` & `SD_MISO`                         |
| `SCK`              | **`D18` (`GPIO 18`)**                                | Shared SPI Clock    | Share with `T_CLK` & `SD_SCK`                         |
| `CS` (TFT)         | **`D5` (`GPIO 5`)**                                  | TFT Chip Select     | Dedicated                                             |
| `DC` / `RS`        | **`RX2` (`GPIO 16`)**                                | TFT Data/Command    | Avoids `GPIO 2` strapping/LED pin                     |
| `RESET`            | **`D4` (`GPIO 4`)**                                  | TFT Reset           | Dedicated                                             |
| `LED` / `BL`       | **`D32` (`GPIO 32`)**                                | Backlight PWM       | Can also wire straight to `3.3V`                      |
| `T_CS`             | **`D21` (`GPIO 21`)**                                | Touch Chip Select   | Dedicated                                             |
| `T_IRQ`            | **`D22` (`GPIO 22`)**                                | Touch Interrupt     | Optional (SPI polling mode enabled)                   |
| `SD_CS`            | **`TX2` (`GPIO 17`)**                                | SD Card Chip Select | Dedicated non-strapping GPIO                          |

### Built-In TFT SD Slot Wiring (No Separate Module)

On the **TPM408-2.8**, the 4 SD header pins are **separate** from the main TFT pins (power is already supplied internally from TFT `VCC`/`GND`):

- `SD_CS` → **`TX2` (`GPIO 17`)**
- `SD_MOSI` → **`D23` (`GPIO 23`)**
- `SD_MISO` → **`D19` (`GPIO 19`)**
- `SD_SCK` → **`D18` (`GPIO 18`)**

> **ESP-WROOM-32 pin tips:** Avoid wiring extra peripherals to boot-strapping pins (`GPIO 0`, `GPIO 2`, `GPIO 12`, `GPIO 15`). `GPIO 34–39` are input-only.

---

## 3. Project Architecture

| File                      | Responsibility                                                                                              |
| ------------------------- | ----------------------------------------------------------------------------------------------------------- |
| `kiss.ino`                | Main sketch entry point; boots loading screen, initializes all modules, runs non-blocking `loop()`          |
| `config.h`                | Branding (`KISS`, `matrixxboy`, `v1.0.0`), pinout, purple RGB565 palette, limits, shared types              |
| `logo.h`                  | `PROGMEM` 20×18 creepy pixel-art skull bitmask and animated waving flag renderer                            |
| `display_manager.h/.cpp`  | 240×320 UI, boot screen, navigation, compact script editor w/ blinking cursor, keyboard, modals             |
| `touch_manager.h/.cpp`    | XPT2046 SPI polling, 5-sample averaging, debouncing, swipe detection, raw diagnostics                       |
| `ble_manager.h/.cpp`      | `BleKeyboard` wrapper, Windows-compatible Just Works bonding, `clearBonds()`, key mapping                   |
| `sd_manager.h/.cpp`       | SD mounting w/ idle clock reset, retry, path validation, folder/file CRUD, MISO release                     |
| `command_manager.h/.cpp`  | JSON profile & `.txt`/`.scr` script loader (with DuckyScript-style aliases), validator, non-blocking runner |
| `settings_manager.h/.cpp` | SD settings (`/config/settings.json`) + **ESP32 NVS flash touch calibration** (`hid_cal`)                   |
| `SAFETY.md`               | Full reference of all 12 safety guardrails, blocked patterns, and validation logic                          |
| `LICENSE`                 | MIT License (`matrixxboy`, 2026)                                                                            |
| `assets/kiss-logo.svg`    | Pixel-accurate SVG render of the boot skull flag logo                                                       |

---

## 4. Arduino IDE Setup & Flashing

### 1. Install ESP32 Core **`2.0.17`** (Important!)

> **Do NOT use ESP32 Core `4.0.0`!** Core `4.0.0` replaced `BLEDevice.h` / `BLEHIDDevice.h`, which breaks `ESP32_BLE_Keyboard`.

1. Open **File → Preferences → Additional Boards Manager URLs** and add:
   ```text
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```
2. Open **Tools → Board → Boards Manager...**, search **`esp32`**, select **`esp32` by Espressif Systems**, choose version **`2.0.17`**, and click **Install**.

### 2. Configure Board Settings for ESP-WROOM-32

- **Board:** `ESP32 Dev Module`
- **Partition Scheme:** `Huge APP (3MB No OTA/1MB SPIFFS)`
- **Flash Frequency:** `80MHz`
- **Upload Speed:** `921600` _(drop to `115200` if upload fails)_
- **Port:** Select your ESP32 COM port
- **Serial Monitor:** `115200` baud

### 3. Install Required Libraries

Via **Sketch → Include Library → Manage Libraries**:

1. **Adafruit GFX Library**
2. **Adafruit ILI9341**
3. **XPT2046_Touchscreen** (by Paul Stoffregen)
4. **ArduinoJson** (v6 or v7 supported)
5. **ESP32 BLE Keyboard** (`https://github.com/T-vK/ESP32-BLE-Keyboard` — install via **Add .ZIP Library**)

Built-in ESP32 libraries (`SD`, `SPI`, `Preferences`, `BLE`) are included with the core.

### 4. Sketch Folder Name

Ensure the folder name matches the main `.ino` file (`kiss/kiss.ino`), then click **Upload**.

---

## 5. SD Card Setup & Convert to MBR + FAT32 (All Commands)

ESP32 `SD.h` requires an **MBR partition table + FAT32** filesystem. Windows' normal Format window does **not** convert a GPT card to MBR.

### Method A: Windows `diskpart` (Convert to MBR + Format FAT32)

> **WARNING:** `clean` **completely erases** the selected disk. Double-check the disk number and size before running!

1. Open **Start**, search **`cmd`**, right-click **Command Prompt → Run as administrator**.
2. Run these commands **one by one**:

```bat
diskpart
list disk
```

Find your microSD card by size (e.g. `29 GB` for a 32 GB card), then replace **`X`** with its disk number:

```bat
select disk X
clean
convert mbr
create partition primary
select partition 1
active
format fs=fat32 quick label="KISS"
assign
exit
```

#### Verify It Worked

- Run `list disk` inside `diskpart` — there must be **no `*`** in the `Gpt` column next to your SD card.
- In File Explorer, right-click the card → **Properties** → File system must show **`FAT32`**.

### Method B: Linux / macOS (Optional)

- **Linux** (replace `/dev/sdX` carefully):
  ```bash
  sudo parted /dev/sdX --script mklabel msdos mkpart primary fat32 1MiB 100%
  sudo mkfs.vfat -F 32 -n KISS /dev/sdX1
  ```
- **macOS** (replace `diskN` carefully):
  ```bash
  diskutil eraseDisk FAT32 KISS MBRFormat /dev/diskN
  ```

### Copy Files to SD Card Root

Copy the **contents** of `sd_card/` directly to the **root** of the card (do **not** nest inside an `sd_card/` folder):

```text
/
├── config/
│   └── settings.json
├── profiles/
│   ├── default.json       (15 ready-to-use commands)
│   ├── fun_pranks.json    (6 harmless joke macros)
│   └── work.json          (Work shortcut macros)
├── scripts/
│   ├── hello.txt
│   ├── media_demo.txt
│   ├── rickroll_prank.txt
│   ├── ghost_typer.txt
│   ├── fake_scan_joke.txt
│   ├── ascii_skull.txt
│   └── volume_bounce.txt
└── logs/                  (auto-created when Execution Log is ON)
    └── history.log
```

---

## 6. First Boot, Touch Calibration & BLE Pairing

### Touch Calibration (Saved to ESP32 Flash)

1. Go to **Set → Next > (Page 2/3) → Calibrate Touchscreen** _(or send **`c`** in Serial Monitor at `115200` baud)_.
2. Tap all 4 corner crosshairs accurately (top-left, top-right, bottom-right, bottom-left).
3. Calibration auto-detects swapped/inverted axes, extrapolates the 24 px margin to true edges, and saves directly to **ESP32 NVS flash** (`hid_cal`).

### Pairing with Windows 10/11, Android, or iOS

1. On boot, the top-right status pill displays **`PAIRING`** (amber).
2. If switching between devices (e.g. phone → laptop), tap the **`BLE`** pill and tap **`Clear Bonds`** _(or send **`b`** in Serial Monitor)_.
3. On your phone/laptop Bluetooth settings, **Forget/Remove** any old `KISS` / `matrixxboy` / `ESP32-HID-Ctrl` / `Logi` entry.
4. _(On Windows if it still loops: `Win+X` → **Device Manager** → **View → Show hidden devices** → Uninstall any faded old entries under Bluetooth/HID, then toggle Bluetooth OFF/ON.)_
5. Pair **`KISS`** fresh — the pill turns green (**`BLE ON`**).

---

## 7. Touchscreen User Guide

| Tab         | Features                                                                                                                                                                                                                                                                                                                                                                                      |
| ----------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **`Home`**  | BLE status hero card (tap for BT Status), SD status card, command count, selected command card with quick **`RUN`** button, active profile path                                                                                                                                                                                                                                               |
| **`Cmds`**  | Category filter chip, **`+ New`** command wizard, swipe/paging, tap command to edit name/text, toggle enable/disable, cycle category, delete, or run                                                                                                                                                                                                                                          |
| **`Scr`**   | Nested folder browser for `/scripts/` supporting **`.txt`, `.scr`, `.md`, `.json`**. Buttons: **`Up`**, **`+ New`**, **`Refresh`**, **`Root`**. Each file row has explicit **`Edit`**, **`RUN`/`LOAD`**, and **`Del`** buttons. Opens a **single-screen 12-line compact editor** with blinking cursor (`<`, `>`, `UP`, `DN`, tap-to-place cursor, `Edit`, `+Ln`, `Del`, `Save`, `RUN`/`LOAD`) |
| **`Files`** | Browse SD card folders, switch active `.json` profile, create new profiles, delete unused files, **`Retry Mount SD`**                                                                                                                                                                                                                                                                         |
| **`Set`**   | **Pg 1/3:** Typing Delay, Step Timeout, Cmd Timeout, Brightness, Execution Log • **Pg 2/3:** Device Name (`Edit`), Screen Sleep, Calibrate Touchscreen, Save • **Info 3/3:** `KISS`, `v1.0.0`, `made by matrixxboy`, Board, Display, Touch, Storage, BLE Name, Profile, Free Heap, Uptime                                                                                                     |

---

## 8. Custom Profiles (JSON) & Script Directives

### JSON Profile Example (`/profiles/*.json`)

```json
{
  "profileName": "My Macros",
  "version": 1,
  "commands": [
    {
      "id": "hi",
      "name": "Hello",
      "description": "Types a greeting",
      "category": "Text",
      "enabled": true,
      "sensitive": false,
      "steps": [
        { "type": "text", "value": "Hello from KISS!" },
        { "type": "return" }
      ]
    }
  ]
}
```

### Supported `.txt` / `.scr` Script Directives

```text
# Comment line (also supports // and REM)
STRING Hello world!        # Types text (alias: TYPE)
STRINGLN Hello + Enter     # Types text and presses Enter
ENTER                      # Presses Enter (alias: RETURN)
DELAY 300                  # Non-blocking pause (0–10000 ms)
DEFAULT_DELAY 100          # Optional default pause after each step (0–2000 ms)
REPEAT 2                   # Repeat previous step N times (capped at MAX_STEPS_PER_CMD)
KEY TAB                    # Single key (ESC, TAB, UP, DOWN, LEFT, RIGHT, F1-F12...)
COMBO CTRL+SHIFT s         # Modifier combo (CTRL, SHIFT, ALT, GUI + key)
GUI l                      # Direct DuckyScript-style combo (GUI, CTRL, ALT, SHIFT)
MEDIA PLAY_PAUSE           # PLAY_PAUSE, NEXT, PREV, STOP, MUTE, VOL_UP, VOL_DOWN, CALC
```

Windows UTF-8 BOM and `\r\n` CRLF endings are handled automatically.

---

## 9. Serial Monitor Shortcuts (`115200` baud)

| Key / Command     | Action                                                              |
| ----------------- | ------------------------------------------------------------------- |
| **`c`**           | Launch 4-point touchscreen calibration wizard immediately           |
| **`t`**           | Print raw XPT2046 touch diagnostic (`touched`, `rawX`, `rawY`, `z`) |
| **`s`**           | Retry mounting the SD card and reload settings/profiles             |
| **`b`**           | Clear all stored BLE bonding keys and restart advertising           |
| **`status`**      | Print BLE, SD, profile, command count, heap, and uptime             |
| **`heap`**        | Print free and minimum free ESP32 heap memory                       |
| **`list`**        | List all commands in the active profile                             |
| **`log`**         | Print the last 12 entries from `/logs/history.log`                  |
| **`clearlog`**    | Delete `/logs/history.log` and `/logs/history.bak`                  |
| **`profile <p>`** | Switch active JSON profile (e.g. `profile /profiles/work.json`)     |
| **`reboot`**      | Restart the ESP32 cleanly                                           |
| **`help`**        | List available serial commands                                      |

---

## 10. Safety Caution & Guardrails

- **Always use KISS only on devices you own or have explicit permission to control.**
- Every command and script requires **explicit touchscreen `CONFIRM`** before executing—nothing runs automatically on boot, SD insert, or BLE connect.
- Remote payload downloads, encoded/arbitrary script execution, and privilege-escalation patterns are blocked by `command_manager.cpp`.
- Sensitive shortcuts (`GUI+R`, `GUI+L`, `ALT+F4`, `CTRL+ALT+DEL`) trigger an amber **`SENSITIVE ACTION`** warning before running.
- Tap **`STOP / CANCEL`** anytime during execution to abort immediately and release all held keys (`releaseAll()`).
- See **[SAFETY.md](SAFETY.md)** for the full list of all **12 safety guardrails**, exact file locations, blocked pattern list, and validation logic.

---

## 11. Troubleshooting

| Issue                                                     | Fix                                                                                                                                                                                          |
| --------------------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **`fatal error: BLEDevice.h: No such file or directory`** | Downgrade **Boards Manager → `esp32` by Espressif Systems** from `4.0.0` to **`2.0.17`**, and select **ESP32 Dev Module**.                                                                   |
| **SD card not detected / `CMD0=0x01` but `begin=0`**      | Convert the card to **MBR + FAT32** using the `diskpart` commands in Section 5. Verify `SD_CS → TX2 (17)`, `MOSI → 23`, `MISO → 19`, `SCK → 18`, and power TFT `VCC` from `VIN (5V)`.        |
| **Touch inverted or shifted**                             | Send **`c`** in Serial Monitor (`115200`) and tap all 4 crosshairs. Calibration saves permanently to ESP32 NVS flash.                                                                        |
| **Windows connects/disconnects in a loop**                | Re-upload with the `ESP_LE_AUTH_BOND` fix, tap **`Clear Bonds`**, remove old hidden entries in **Device Manager**, and turn off Bluetooth on nearby paired phones before pairing **`KISS`**. |
| **Script says `Script blocked/invalid`**                  | Check the toast message or Serial Monitor `[SCR]` line for the exact reason (blocked pattern, empty script, or unknown key name).                                                            |
| **Screen goes black or flickers**                         | Check TFT `VCC` (`VIN`/`5V`), `GND`, and backlight (`D32` or tie `LED` directly to `3.3V`).                                                                                                  |
| **Sketch too large to upload**                            | Set **Tools → Partition Scheme → `Huge APP (3MB No OTA/1MB SPIFFS)`**.                                                                                                                       |

---

## 12. License

Released under the **[MIT License](LICENSE)** — Copyright (c) 2026 **matrixxboy**.
