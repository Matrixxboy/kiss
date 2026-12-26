# KISS — Safety Guardrails Reference (`SAFETY.md`)

Complete inventory of every safety check, validation rule, confirmation gate, timeout, cancellation safeguard, and filesystem protection currently implemented in the **KISS** (`v1.0.0`) firmware.

---

## Summary Table

| # | Guardrail | File | Function / Symbol | Purpose |
| --- | --- | --- | --- | --- |
| 1 | Blocked Text Patterns | `command_manager.cpp` | `BLOCKED_PATTERNS` / `containsBlockedPattern()` | Blocks remote downloads, encoded/arbitrary script execution, and privilege-escalation patterns in text steps |
| 2 | Sensitive Combo Detection | `command_manager.cpp` | `isSensitiveCombo()` | Flags high-impact key combos (`GUI+R`, `GUI+L`, `ALT+F4`, `CTRL+ALT+DEL`) for amber warning |
| 3 | Command & Script Validator | `command_manager.cpp` | `validateCommand()` | Validates name, step count, text, key codes, delay bounds, and forces confirmation |
| 4 | Script Directive Allowlist | `command_manager.cpp` | `requestScriptExecution()` | Accepts only known safe HID directives in `.txt` / `.scr` scripts; strips UTF-8 BOM & CRLF |
| 5 | Mandatory User Confirmation | `command_manager.cpp` & `display_manager.cpp` | `requestExecution()`, `confirmExecution()`, `renderConfirm()` | Every command/script requires an explicit touchscreen **`CONFIRM`** tap; never auto-runs |
| 6 | Non-Blocking Timeouts | `command_manager.cpp` & `settings_manager.cpp` | `CommandManager::update()` | Enforces per-step timeout (`stepTimeoutMs`) and global timeout (`commandTimeoutMs`) |
| 7 | Instant Cancel & Key Release | `command_manager.cpp` & `ble_manager.cpp` | `cancelExecution()`, `finishExecution()`, `releaseAll()` | Releases all held HID keys on cancel, timeout, disconnect, or completion |
| 8 | BLE Link Health Check | `command_manager.cpp` | `requestExecution()`, `confirmExecution()`, `update()` | Refuses to start or immediately aborts mid-macro if BLE disconnects |
| 9 | SD Path Traversal Protection | `sd_manager.cpp` | `SDManager::isValidPath()` | Rejects paths not starting with `/`, `>= MAX_PATH_LEN`, or containing `..` |
| 10 | Execution History Audit Log | `command_manager.cpp` & `sd_manager.cpp` | `logExecution()`, `appendLog()` | Logs timestamped `OK` / `CANCEL` / `TIMEOUT` / `FAIL` entries to `/logs/history.log` |
| 11 | Safe Built-In Fallback | `command_manager.cpp` | `loadFallbackCommands()` | Loads 4 benign built-in commands if SD card is missing or JSON is invalid |
| 12 | Flash-Only Touch Calibration | `settings_manager.cpp` | `loadTouchCalFromFlash()` / `saveTouchCalToFlash()` | Keeps touch calibration in ESP32 NVS flash so SD swaps can't break UI input |

---

## 1. Blocked Text Patterns

- **Location:** `command_manager.cpp` (`BLOCKED_PATTERNS`, lines 5–33)
- **Checker:** `CommandManager::containsBlockedPattern(const char* text, const char** matchedReason)` (lines 64–76)
- **Logic:**
  1. Converts input text to lowercase (`String lower(text); lower.toLowerCase();`).
  2. Runs substring matching (`lower.indexOf(BLOCKED_PATTERNS[i]) >= 0`).
  3. On match, sets `*matchedReason` to the matched token and returns `true`, causing `validateCommand()` to fail with `"Blocked: <pattern>"`.

### Full Pattern List (`BLOCKED_PATTERNS`)

**Remote download / execution:**
- `downloadstring`
- `downloadfile`
- `invoke-webrequest`
- `iwr `
- `curl `
- `wget `
- `certutil`
- `bitsadmin`
- `urlcache`
- `mshta`
- `rundll32`
- `regsvr32`

**Arbitrary / encoded script execution:**
- `invoke-expression`
- `iex `
- `iex(`
- `-encodedcommand`
- `-enc `
- `eval(`
- `exec(`
- `powersh`

**Privilege escalation / system modification:**
- `net localgroup`
- `whoami /priv`
- `secedit`
- `uac`
- `runas `
- `sudo `

---

## 2. Sensitive Shortcut Detection

- **Location:** `command_manager.cpp` (`CommandManager::isSensitiveCombo()`, lines 78–86)
- **Logic:** Checks `modifiers` bitmask + `keyName` (case-insensitive) and sets `cmd.sensitive = true` when matched:
  - `GUI + r` (Run dialog)
  - `ALT + F4` (Close window)
  - `CTRL + ALT + DELETE` / `DEL` (Security screen)
  - `GUI + l` (Lock screen)
- **Effect:** The Confirmation modal renders an amber **`SENSITIVE ACTION`** border and warning header before allowing execution.

---

## 3. Command & Script Validation (`validateCommand`)

- **Location:** `command_manager.cpp` (`CommandManager::validateCommand()`, lines 88–135)
- **Checks performed in order:**
  1. `cmd.name` must not be empty (`"Missing command name"`).
  2. `cmd.stepCount` must be in `1 .. MAX_STEPS_PER_CMD` (currently `20`, `"Invalid step count"`).
  3. For each step:
     - `STEP_TEXT`: fails if `containsBlockedPattern()` returns `true` or text is empty (`"Empty text step"`).
     - `STEP_KEY` / `STEP_COMBO`: fails if `BLEManager::resolveKeyCode()` returns `0` (`"Unknown key: ..."`). Marks `cmd.sensitive = true` for sensitive combos.
     - `STEP_DELAY`: fails if `delayMs > 10000` (`"Delay > 10s limit"`).
     - `STEP_MEDIA`: fails if `value` is empty (`"Empty media key"`).
  4. Forces `cmd.requiresConfirm = true` on every valid command.
  5. Sets `cmd.valid = true` and returns `true`.

---

## 4. Script File Parsing Allowlist (`requestScriptExecution`)

- **Location:** `command_manager.cpp` (`CommandManager::requestScriptExecution()`, lines 567–725)
- **Logic:**
  - Only parses lines into predefined `StepType` enum values (`STEP_TEXT`, `STEP_RETURN`, `STEP_DELAY`, `STEP_KEY`, `STEP_COMBO`, `STEP_MEDIA`).
  - Strips Windows UTF-8 BOM (`0xEF 0xBB 0xBF`) and `\r` characters.
  - Ignores blank lines, `#`, `//`, `REM`, `DEFAULT_DELAY`, `DEFAULTDELAY`, and blank `STRING` lines.
  - Accepts: `STRING` / `TYPE`, `STRINGLN`, `ENTER` / `RETURN`, `DELAY` (clamped `0..10000`), `KEY`, `MEDIA`, `COMBO <MODS> <key>`, direct modifier combos (`GUI r`, `CTRL c`, `ALT F4`, etc.), and standalone known keys (`TAB`, `ESC`, `UP`, `DOWN`, `F1`–`F12`).
  - Rejects unknown directives with `"Unknown script cmd"` and logs to Serial (`[SCR] Unknown directive ...`).
  - Runs `validateCommand()` on the parsed script before entering `EXEC_AWAITING_CONFIRM`.
  - Requires `MAX_PROFILE_FILE_SZ` / `8192 B` read cap for scripts.

---

## 5. Mandatory Confirmation Prompt

- **Execution state gate:** `CommandManager::requestExecution()` (line 730) and `confirmExecution()` (line 765) in `command_manager.cpp`.
- **UI modal:** `DisplayManager::renderConfirm()` / `touchConfirm()` in `display_manager.cpp`.
- **Logic:**
  - `requestExecution()` never starts typing directly — it only transitions `_execState` to `EXEC_AWAITING_CONFIRM`.
  - Only tapping **`CONFIRM`** calls `confirmExecution()`, which re-checks `c->valid`, `c->enabled`, and `_ble.isConnected()` before entering `EXEC_RUNNING`.
  - Commands/scripts **never** auto-execute on boot, SD insertion, or BLE connect.
  - In `settings_manager.cpp`, `requireConfirmAll` defaults to `true`, and `validateCommand()` always sets `cmd.requiresConfirm = true`.

---

## 6. Execution Timeouts & Bounds

- **Defaults** (`settings_manager.cpp`, lines 18–22):
  - `typingDelayMs`: default `25 ms` (clamped `5..200 ms`)
  - `stepTimeoutMs`: default `10000 ms` (clamped `1000..60000 ms`)
  - `commandTimeoutMs`: default `30000 ms` (clamped `5000..120000 ms`)
- **Enforcement** (`command_manager.cpp`, `CommandManager::update()`):
  - Global check: `(now - _execStartMs) >= _settings.data().commandTimeoutMs` → `EXEC_TIMEOUT`
  - Per-step check: `(now - _execStepStartMs) >= _settings.data().stepTimeoutMs` → `EXEC_TIMEOUT`

---

## 7. Instant Cancellation & Stuck-Key Prevention

- **Location:** `command_manager.cpp` (`cancelExecution()` lines 790–801, `finishExecution()` lines 803–816) and `ble_manager.cpp` (`releaseAll()`).
- **Logic:**
  - Tapping **`STOP / CANCEL`** on the progress overlay calls `cancelExecution("Stopped by user")`.
  - Both `cancelExecution()` and `finishExecution()` call `_ble.releaseAll()` so no modifier/key stays stuck down on the host PC or phone.
  - `BLEManager::~BLEManager()` and `BLEManager::restartAdvertising()` also call `releaseAll()`.

---

## 8. BLE Connection State Guards

- **Location:** `command_manager.cpp` (`requestExecution()`, `confirmExecution()`, `update()`).
- **Logic:**
  - Refuses to enter confirmation or start running if `!_ble.isConnected()`.
  - Checks `_ble.isConnected()` on every `update()` tick while running; if the link drops mid-macro, aborts immediately via `finishExecution(EXEC_FAILED, "BLE disconnected", "Link lost mid-macro")` and releases keys.

---

## 9. SD Card Filesystem Protections

- **Location:** `sd_manager.cpp` (`SDManager::isValidPath()`, lines 132–138)
- **Logic:**
  - Requires path to be non-null and start with `/`.
  - Enforces `strlen(path) < MAX_PATH_LEN` (`64`).
  - Blocks directory traversal by rejecting any path containing `..`.
  - All read/write/delete/rename/list helpers check `isMounted()` and `isValidPath()`.
  - `readFileToString()` enforces a `maxBytes` cap (`16 KB` for profiles, `8 KB` for scripts, `4 KB` for settings).
  - After every read/write, `SD_CS` is pulled `HIGH` and a dummy `0xFF` clock byte is sent to release `MISO` on the shared SPI bus.

---

## 10. Audit Logging

- **Location:** `command_manager.cpp` (`logExecution()`, lines 818–828) and `sd_manager.cpp` (`appendLog()`).
- **Log file:** `/logs/history.log` (controlled by `enableHistoryLog` setting in Settings page 1).
- **Format:** `[<uptime_s>s] <command_or_script_name> : <OK|CANCEL|TIMEOUT|FAIL> (<detail>)`

---

## 11. Safe Fallback & Input Limits

- **Fallback commands** (`command_manager.cpp`, `loadFallbackCommands()`): loads 4 benign commands (`Hello Greeting`, `Play / Pause`, `Copy (Ctrl+C)`, `Lock Screen`) when SD is missing or JSON parsing fails.
- **Hard capacity limits** (`config.h`):
  - `MAX_COMMANDS`: `20`
  - `MAX_STEPS_PER_CMD`: `20`
  - `MAX_SCRIPT_LINES`: `32`
  - `MAX_STEP_VALUE_LEN`: `96` bytes
  - `MAX_PROFILE_FILE_SZ`: `16384` bytes
- **Touch calibration isolation** (`settings_manager.cpp`): stored in ESP32 NVS flash (`hid_cal` namespace), never overwritten by SD card `settings.json`.
