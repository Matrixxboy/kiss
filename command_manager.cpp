#include "command_manager.h"
#include <ArduinoJson.h>

// Patterns explicitly blocked from automatic/macro execution
static const char* const BLOCKED_PATTERNS[] = {
  "downloadstring",
  "downloadfile",
  "invoke-webrequest",
  "invoke-expression",
  "iex ",
  "iex(",
  "-encodedcommand",
  "-enc ",
  "iwr ",
  "curl ",
  "wget ",
  "certutil",
  "bitsadmin",
  "urlcache",
  "mshta",
  "rundll32",
  "regsvr32",
  "net localgroup",
  "whoami /priv",
  "secedit",
  "uac",
  "runas ",
  "sudo ",
  "eval(",
  "exec(",
  "powersh" // blocks powershell/pwsh payloads inside typing macros
};
static const size_t NUM_BLOCKED_PATTERNS = sizeof(BLOCKED_PATTERNS) / sizeof(BLOCKED_PATTERNS[0]);

CommandManager::CommandManager(SDManager& sd, BLEManager& ble, SettingsManager& settings)
  : _sd(sd),
    _ble(ble),
    _settings(settings),
    _usingFallback(false),
    _count(0),
    _selectedIndex(0),
    _catCount(0),
    _execState(EXEC_IDLE),
    _execCmdIndex(-1),
    _execStepIndex(0),
    _execSubPhase(0),
    _execCharIndex(0),
    _execStartMs(0),
    _execStepStartMs(0),
    _execNextActionMs(0),
    _execPercent(0) {
  strncpy(_activePath, DEFAULT_PROFILE_PATH, sizeof(_activePath) - 1);
  _activePath[sizeof(_activePath) - 1] = '\0';
  strncpy(_profileName, "Default", sizeof(_profileName) - 1);
  _profileName[sizeof(_profileName) - 1] = '\0';
  _lastLoadError[0] = '\0';
  _execStatus[0] = '\0';
  _execError[0] = '\0';
  memset(_commands, 0, sizeof(_commands));
  memset(&_scriptCommand, 0, sizeof(_scriptCommand));
  memset(_categories, 0, sizeof(_categories));
}

bool CommandManager::containsBlockedPattern(const char* text, const char** matchedReason) {
  if (!text || text[0] == '\0') return false;
  String lower(text);
  lower.toLowerCase();

  for (size_t i = 0; i < NUM_BLOCKED_PATTERNS; i++) {
    if (lower.indexOf(BLOCKED_PATTERNS[i]) >= 0) {
      if (matchedReason) *matchedReason = BLOCKED_PATTERNS[i];
      return true;
    }
  }
  return false;
}

bool CommandManager::isSensitiveCombo(uint8_t modifiers, const char* keyName) {
  if (!keyName) return false;
  if ((modifiers & MOD_GUI) && strcasecmp(keyName, "r") == 0) return true;
  if ((modifiers & MOD_ALT) && strcasecmp(keyName, "F4") == 0) return true;
  if ((modifiers & MOD_CTRL) && (modifiers & MOD_ALT) &&
      (strcasecmp(keyName, "DELETE") == 0 || strcasecmp(keyName, "DEL") == 0)) return true;
  if ((modifiers & MOD_GUI) && strcasecmp(keyName, "l") == 0) return true;
  return false;
}

bool CommandManager::validateCommand(Command& cmd) {
  cmd.valid = false;
  cmd.validationError[0] = '\0';

  if (cmd.name[0] == '\0') {
    strncpy(cmd.validationError, "Missing command name", sizeof(cmd.validationError) - 1);
    return false;
  }
  if (cmd.stepCount == 0 || cmd.stepCount > MAX_STEPS_PER_CMD) {
    strncpy(cmd.validationError, "Invalid step count", sizeof(cmd.validationError) - 1);
    return false;
  }

  for (uint8_t i = 0; i < cmd.stepCount; i++) {
    CommandStep& s = cmd.steps[i];
    if (s.type == STEP_TEXT) {
      const char* reason = nullptr;
      if (containsBlockedPattern(s.value, &reason)) {
        snprintf(cmd.validationError, sizeof(cmd.validationError), "Blocked: %.24s", reason ? reason : "unsafe");
        return false;
      }
      if (s.value[0] == '\0') {
        strncpy(cmd.validationError, "Empty text step", sizeof(cmd.validationError) - 1);
        return false;
      }
    } else if (s.type == STEP_KEY || s.type == STEP_COMBO) {
      if (BLEManager::resolveKeyCode(s.value) == 0) {
        snprintf(cmd.validationError, sizeof(cmd.validationError), "Unknown key: %.16s", s.value);
        return false;
      }
      if (s.type == STEP_COMBO && isSensitiveCombo(s.modifiers, s.value)) {
        cmd.sensitive = true;
      }
    } else if (s.type == STEP_DELAY) {
      if (s.delayMs > 10000) {
        strncpy(cmd.validationError, "Delay > 10s limit", sizeof(cmd.validationError) - 1);
        return false;
      }
    } else if (s.type == STEP_MEDIA) {
      if (s.value[0] == '\0') {
        strncpy(cmd.validationError, "Empty media key", sizeof(cmd.validationError) - 1);
        return false;
      }
    }
  }

  // Safety rule: every command requires explicit confirmation
  cmd.requiresConfirm = true;
  cmd.valid = true;
  return true;
}

uint8_t CommandManager::parseModifiers(const char* modStr) {
  if (!modStr) return MOD_NONE;
  uint8_t m = MOD_NONE;
  String s(modStr);
  s.toUpperCase();
  if (s.indexOf("CTRL") >= 0)  m |= MOD_CTRL;
  if (s.indexOf("SHIFT") >= 0) m |= MOD_SHIFT;
  if (s.indexOf("ALT") >= 0)   m |= MOD_ALT;
  if (s.indexOf("GUI") >= 0 || s.indexOf("WIN") >= 0) m |= MOD_GUI;
  return m;
}

String CommandManager::modifiersToString(uint8_t mods) {
  String out;
  if (mods & MOD_CTRL)  out += "CTRL+";
  if (mods & MOD_SHIFT) out += "SHIFT+";
  if (mods & MOD_ALT)   out += "ALT+";
  if (mods & MOD_GUI)   out += "GUI+";
  if (out.endsWith("+")) out.remove(out.length() - 1);
  return out;
}

StepType CommandManager::parseStepType(const char* typeStr) {
  if (!typeStr) return STEP_TEXT;
  if (strcasecmp(typeStr, "text") == 0)   return STEP_TEXT;
  if (strcasecmp(typeStr, "key") == 0)    return STEP_KEY;
  if (strcasecmp(typeStr, "combo") == 0)  return STEP_COMBO;
  if (strcasecmp(typeStr, "delay") == 0)  return STEP_DELAY;
  if (strcasecmp(typeStr, "return") == 0 || strcasecmp(typeStr, "enter") == 0) return STEP_RETURN;
  if (strcasecmp(typeStr, "media") == 0)  return STEP_MEDIA;
  return STEP_TEXT;
}

const char* CommandManager::stepTypeToString(StepType t) {
  switch (t) {
    case STEP_TEXT:   return "text";
    case STEP_KEY:    return "key";
    case STEP_COMBO:  return "combo";
    case STEP_DELAY:  return "delay";
    case STEP_RETURN: return "return";
    case STEP_MEDIA:  return "media";
    default:          return "text";
  }
}

void CommandManager::loadFallbackCommands() {
  _count = 0;
  _usingFallback = true;
  strncpy(_profileName, "Built-in Safe", sizeof(_profileName) - 1);
  _profileName[sizeof(_profileName) - 1] = '\0';

  // Safe command 1: Greeting snippet
  Command& c0 = _commands[_count++];
  memset(&c0, 0, sizeof(Command));
  strncpy(c0.id, "hello", sizeof(c0.id) - 1);
  strncpy(c0.name, "Hello Greeting", sizeof(c0.name) - 1);
  strncpy(c0.description, "Types a friendly greeting", sizeof(c0.description) - 1);
  strncpy(c0.category, "Text", sizeof(c0.category) - 1);
  c0.enabled = true;
  c0.sensitive = false;
  c0.stepCount = 2;
  c0.steps[0].type = STEP_TEXT;
  strncpy(c0.steps[0].value, "Hello from ESP32 BLE HID Controller!", sizeof(c0.steps[0].value) - 1);
  c0.steps[1].type = STEP_RETURN;
  validateCommand(c0);

  // Safe command 2: Media Play/Pause
  Command& c1 = _commands[_count++];
  memset(&c1, 0, sizeof(Command));
  strncpy(c1.id, "play_pause", sizeof(c1.id) - 1);
  strncpy(c1.name, "Play / Pause", sizeof(c1.name) - 1);
  strncpy(c1.description, "Toggle media playback", sizeof(c1.description) - 1);
  strncpy(c1.category, "Media", sizeof(c1.category) - 1);
  c1.enabled = true;
  c1.sensitive = false;
  c1.stepCount = 1;
  c1.steps[0].type = STEP_MEDIA;
  strncpy(c1.steps[0].value, "PLAY_PAUSE", sizeof(c1.steps[0].value) - 1);
  validateCommand(c1);

  // Safe command 3: Copy shortcut
  Command& c2 = _commands[_count++];
  memset(&c2, 0, sizeof(Command));
  strncpy(c2.id, "copy", sizeof(c2.id) - 1);
  strncpy(c2.name, "Copy (Ctrl+C)", sizeof(c2.name) - 1);
  strncpy(c2.description, "Copies current selection", sizeof(c2.description) - 1);
  strncpy(c2.category, "Shortcut", sizeof(c2.category) - 1);
  c2.enabled = true;
  c2.sensitive = false;
  c2.stepCount = 1;
  c2.steps[0].type = STEP_COMBO;
  c2.steps[0].modifiers = MOD_CTRL;
  strncpy(c2.steps[0].value, "c", sizeof(c2.steps[0].value) - 1);
  validateCommand(c2);

  // Safe command 4: Lock Screen (marked sensitive)
  Command& c3 = _commands[_count++];
  memset(&c3, 0, sizeof(Command));
  strncpy(c3.id, "lock_pc", sizeof(c3.id) - 1);
  strncpy(c3.name, "Lock Screen", sizeof(c3.name) - 1);
  strncpy(c3.description, "Sends Win+L to lock desktop", sizeof(c3.description) - 1);
  strncpy(c3.category, "System", sizeof(c3.category) - 1);
  c3.enabled = true;
  c3.sensitive = true;
  c3.stepCount = 1;
  c3.steps[0].type = STEP_COMBO;
  c3.steps[0].modifiers = MOD_GUI;
  strncpy(c3.steps[0].value, "l", sizeof(c3.steps[0].value) - 1);
  validateCommand(c3);

  _selectedIndex = 0;
  rebuildCategories();
}

bool CommandManager::loadProfile(const char* path) {
  if (!_sd.isMounted()) {
    strncpy(_lastLoadError, "SD card unavailable", sizeof(_lastLoadError) - 1);
    loadFallbackCommands();
    return false;
  }

  String raw;
  if (!_sd.readFileToString(path, raw, MAX_PROFILE_FILE_SZ)) {
    strncpy(_lastLoadError, _sd.getLastError(), sizeof(_lastLoadError) - 1);
    loadFallbackCommands();
    return false;
  }

#if ARDUINOJSON_VERSION_MAJOR >= 7
  JsonDocument doc;
#else
  DynamicJsonDocument doc(MAX_PROFILE_FILE_SZ);
#endif

  DeserializationError err = deserializeJson(doc, raw);
  if (err) {
    snprintf(_lastLoadError, sizeof(_lastLoadError), "JSON err: %.24s", err.c_str());
    loadFallbackCommands();
    return false;
  }

  JsonArray arr = doc["commands"].as<JsonArray>();
  if (arr.isNull()) {
    strncpy(_lastLoadError, "Missing 'commands' array", sizeof(_lastLoadError) - 1);
    loadFallbackCommands();
    return false;
  }

  _count = 0;
  _usingFallback = false;
  _lastLoadError[0] = '\0';

  strncpy(_activePath, path, sizeof(_activePath) - 1);
  _activePath[sizeof(_activePath) - 1] = '\0';

  const char* pName = doc["profileName"] | "Profile";
  strncpy(_profileName, pName, sizeof(_profileName) - 1);
  _profileName[sizeof(_profileName) - 1] = '\0';

  for (JsonObject obj : arr) {
    if (_count >= MAX_COMMANDS) break;
    Command& c = _commands[_count];
    memset(&c, 0, sizeof(Command));

    strncpy(c.id, obj["id"] | "cmd", sizeof(c.id) - 1);
    strncpy(c.name, obj["name"] | "Unnamed", sizeof(c.name) - 1);
    strncpy(c.description, obj["description"] | "", sizeof(c.description) - 1);
    strncpy(c.category, obj["category"] | "General", sizeof(c.category) - 1);
    c.enabled = obj["enabled"] | true;
    c.sensitive = obj["sensitive"] | false;
    c.requiresConfirm = true;

    JsonArray steps = obj["steps"].as<JsonArray>();
    if (!steps.isNull()) {
      for (JsonObject st : steps) {
        if (c.stepCount >= MAX_STEPS_PER_CMD) break;
        CommandStep& s = c.steps[c.stepCount++];
        s.type = parseStepType(st["type"] | "text");
        s.modifiers = parseModifiers(st["mods"] | "");
        s.delayMs = (uint16_t)(st["delayMs"] | 0);
        const char* val = st["value"] | "";
        strncpy(s.value, val, sizeof(s.value) - 1);
        s.value[sizeof(s.value) - 1] = '\0';
      }
    }

    validateCommand(c);
    _count++;
  }

  _selectedIndex = (_count > 0) ? 0 : -1;
  rebuildCategories();
  _settings.setActiveProfile(_activePath);
  return true;
}

bool CommandManager::saveActiveProfile() {
  if (!_sd.isMounted()) return false;
  _sd.ensureDir(DIR_PROFILES);

#if ARDUINOJSON_VERSION_MAJOR >= 7
  JsonDocument doc;
#else
  DynamicJsonDocument doc(MAX_PROFILE_FILE_SZ);
#endif

  doc["profileName"] = _profileName;
  doc["version"] = 1;

#if ARDUINOJSON_VERSION_MAJOR >= 7
  JsonArray arr = doc["commands"].to<JsonArray>();
#else
  JsonArray arr = doc.createNestedArray("commands");
#endif

  for (int i = 0; i < _count; i++) {
    const Command& c = _commands[i];
#if ARDUINOJSON_VERSION_MAJOR >= 7
    JsonObject obj = arr.add<JsonObject>();
#else
    JsonObject obj = arr.createNestedObject();
#endif
    obj["id"] = c.id;
    obj["name"] = c.name;
    obj["description"] = c.description;
    obj["category"] = c.category;
    obj["enabled"] = c.enabled;
    obj["sensitive"] = c.sensitive;

#if ARDUINOJSON_VERSION_MAJOR >= 7
    JsonArray steps = obj["steps"].to<JsonArray>();
#else
    JsonArray steps = obj.createNestedArray("steps");
#endif
    for (uint8_t j = 0; j < c.stepCount; j++) {
      const CommandStep& s = c.steps[j];
#if ARDUINOJSON_VERSION_MAJOR >= 7
      JsonObject st = steps.add<JsonObject>();
#else
      JsonObject st = steps.createNestedObject();
#endif
      st["type"] = stepTypeToString(s.type);
      if (s.type == STEP_COMBO && s.modifiers != MOD_NONE) {
        st["mods"] = modifiersToString(s.modifiers);
      }
      if (s.type == STEP_DELAY) {
        st["delayMs"] = s.delayMs;
      } else if (s.value[0] != '\0') {
        st["value"] = s.value;
      }
    }
  }

  String out;
  serializeJsonPretty(doc, out);
  if (_sd.writeStringToFile(_activePath, out)) {
    _usingFallback = false;
    return true;
  }
  return false;
}

bool CommandManager::createNewProfile(const char* path, const char* profileTitle) {
  if (!_sd.isMounted() || !SDManager::isValidPath(path)) return false;
  strncpy(_activePath, path, sizeof(_activePath) - 1);
  _activePath[sizeof(_activePath) - 1] = '\0';
  strncpy(_profileName, profileTitle ? profileTitle : "New Profile", sizeof(_profileName) - 1);
  _profileName[sizeof(_profileName) - 1] = '\0';
  _count = 0;
  _selectedIndex = -1;
  addCommand("Sample Note", "Simple text macro", "Text", "Hello World!", true, false);
  rebuildCategories();
  bool ok = saveActiveProfile();
  if (ok) {
    _settings.setActiveProfile(_activePath);
    _settings.save();
  }
  return ok;
}

int CommandManager::getEnabledCount() const {
  int n = 0;
  for (int i = 0; i < _count; i++) {
    if (_commands[i].enabled && _commands[i].valid) n++;
  }
  return n;
}

const char* CommandManager::getCategory(int index) const {
  if (index < 0 || index >= _catCount) return "All";
  return _categories[index];
}

void CommandManager::rebuildCategories() {
  _catCount = 0;
  for (int i = 0; i < _count; i++) {
    const char* cat = _commands[i].category;
    if (cat[0] == '\0') continue;
    bool exists = false;
    for (int j = 0; j < _catCount; j++) {
      if (strcasecmp(_categories[j], cat) == 0) {
        exists = true;
        break;
      }
    }
    if (!exists && _catCount < MAX_CATEGORIES) {
      strncpy(_categories[_catCount], cat, MAX_CATEGORY_LEN - 1);
      _categories[_catCount][MAX_CATEGORY_LEN - 1] = '\0';
      _catCount++;
    }
  }
}

const Command* CommandManager::getCommand(int index) const {
  if (index == SCRIPT_CMD_INDEX) return &_scriptCommand;
  if (index < 0 || index >= _count) return nullptr;
  return &_commands[index];
}

Command* CommandManager::getCommandMutable(int index) {
  if (index == SCRIPT_CMD_INDEX) return &_scriptCommand;
  if (index < 0 || index >= _count) return nullptr;
  return &_commands[index];
}

void CommandManager::setSelectedIndex(int index) {
  if (_count == 0) {
    _selectedIndex = -1;
  } else {
    _selectedIndex = constrain(index, 0, _count - 1);
  }
}

const Command* CommandManager::getSelectedCommand() const {
  return getCommand(_selectedIndex);
}

int CommandManager::addCommand(const char* name, const char* description, const char* category,
                               const char* textPayload, bool addEnter, bool sensitive) {
  if (_count >= MAX_COMMANDS) return -1;
  Command& c = _commands[_count];
  memset(&c, 0, sizeof(Command));

  snprintf(c.id, sizeof(c.id), "cmd_%lu", (unsigned long)millis() % 100000UL);
  strncpy(c.name, name ? name : "New Command", sizeof(c.name) - 1);
  strncpy(c.description, description ? description : "Custom text macro", sizeof(c.description) - 1);
  strncpy(c.category, category ? category : "Text", sizeof(c.category) - 1);
  c.enabled = true;
  c.sensitive = sensitive;
  c.requiresConfirm = true;

  c.stepCount = 1;
  c.steps[0].type = STEP_TEXT;
  strncpy(c.steps[0].value, textPayload ? textPayload : "Sample text", sizeof(c.steps[0].value) - 1);
  if (addEnter && c.stepCount < MAX_STEPS_PER_CMD) {
    c.steps[c.stepCount++].type = STEP_RETURN;
  }

  validateCommand(c);
  int idx = _count++;
  _selectedIndex = idx;
  rebuildCategories();
  return idx;
}

bool CommandManager::deleteCommand(int index) {
  if (index < 0 || index >= _count) return false;
  for (int i = index; i < _count - 1; i++) {
    _commands[i] = _commands[i + 1];
  }
  _count--;
  if (_selectedIndex >= _count) _selectedIndex = _count - 1;
  rebuildCategories();
  return true;
}

bool CommandManager::toggleEnabled(int index) {
  if (index < 0 || index >= _count) return false;
  _commands[index].enabled = !_commands[index].enabled;
  return true;
}

bool CommandManager::updateCommandText(int index, const char* newText) {
  if (index < 0 || index >= _count || !newText) return false;
  Command& c = _commands[index];
  // Update first text step, or convert step 0 if single step
  for (uint8_t i = 0; i < c.stepCount; i++) {
    if (c.steps[i].type == STEP_TEXT) {
      strncpy(c.steps[i].value, newText, sizeof(c.steps[i].value) - 1);
      c.steps[i].value[sizeof(c.steps[i].value) - 1] = '\0';
      return validateCommand(c);
    }
  }
  return false;
}

bool CommandManager::updateCommandName(int index, const char* newName) {
  if (index < 0 || index >= _count || !newName || newName[0] == '\0') return false;
  strncpy(_commands[index].name, newName, sizeof(_commands[index].name) - 1);
  _commands[index].name[sizeof(_commands[index].name) - 1] = '\0';
  return validateCommand(_commands[index]);
}

bool CommandManager::updateCommandDesc(int index, const char* newDesc) {
  if (index < 0 || index >= _count || !newDesc) return false;
  strncpy(_commands[index].description, newDesc, sizeof(_commands[index].description) - 1);
  _commands[index].description[sizeof(_commands[index].description) - 1] = '\0';
  return true;
}

void CommandManager::cycleCommandCategory(int index) {
  static const char* const PRESET_CATS[] = { "Text", "Shortcut", "Media", "System", "Work", "General" };
  static const int NUM_CATS = 6;
  if (index < 0 || index >= _count) return;
  Command& c = _commands[index];
  int next = 0;
  for (int i = 0; i < NUM_CATS; i++) {
    if (strcasecmp(c.category, PRESET_CATS[i]) == 0) {
      next = (i + 1) % NUM_CATS;
      break;
    }
  }
  strncpy(c.category, PRESET_CATS[next], sizeof(c.category) - 1);
  c.category[sizeof(c.category) - 1] = '\0';
  rebuildCategories();
}

// =============================================================================
// SD Card Script Loader (/scripts/*.txt or *.scr)
// Supports both KISS syntax and common safe DuckyScript-style directives:
//   # / // / REM <comment>
//   STRING <text> / TYPE <text>
//   STRINGLN <text>           (types text then presses Enter)
//   ENTER / RETURN
//   DELAY <ms>                (max 10000 ms)
//   DEFAULT_DELAY <ms>        (inserts default pause after each step, max 2000 ms)
//   REPEAT <n>                (repeats the previous step N times, bounded by MAX_STEPS_PER_CMD)
//   KEY <name>                (or standalone key: ESC, TAB, UP, DOWN, F1-F12...)
//   COMBO <MODS> <key>        (e.g. COMBO CTRL+SHIFT s)
//   GUI/CTRL/ALT/SHIFT <key>  (e.g. GUI r, CTRL c, ALT F4, CTRL-ALT DELETE)
//   MEDIA <name>              (e.g. MEDIA PLAY_PAUSE, VOL_UP, MUTE)
// =============================================================================
bool CommandManager::requestScriptExecution(const char* path) {
  if (_execState == EXEC_RUNNING) return false;
  if (!_sd.isMounted()) {
    _execCmdIndex = -1;
    finishExecution(EXEC_FAILED, "SD not mounted", "Insert SD card first");
    return false;
  }

  String raw;
  if (!_sd.readFileToString(path, raw, 8192)) {
    _execCmdIndex = -1;
    finishExecution(EXEC_FAILED, "Script read failed", _sd.getLastError());
    return false;
  }

  // Strip UTF-8 BOM if saved by Windows Notepad
  if (raw.length() >= 3 &&
      (uint8_t)raw[0] == 0xEF && (uint8_t)raw[1] == 0xBB && (uint8_t)raw[2] == 0xBF) {
    raw.remove(0, 3);
  }

  memset(&_scriptCommand, 0, sizeof(_scriptCommand));
  const char* base = strrchr(path, '/');
  base = base ? (base + 1) : path;
  strncpy(_scriptCommand.id, "script", sizeof(_scriptCommand.id) - 1);
  strncpy(_scriptCommand.name, base, sizeof(_scriptCommand.name) - 1);
  strncpy(_scriptCommand.description, path, sizeof(_scriptCommand.description) - 1);
  strncpy(_scriptCommand.category, "Script", sizeof(_scriptCommand.category) - 1);
  _scriptCommand.enabled = true;
  _scriptCommand.requiresConfirm = true;

  int pos = 0;
  int len = raw.length();
  uint16_t defaultDelayMs = 0;
  while (pos < len && _scriptCommand.stepCount < MAX_STEPS_PER_CMD) {
    int nl = raw.indexOf('\n', pos);
    String line = (nl >= 0) ? raw.substring(pos, nl) : raw.substring(pos);
    pos = (nl >= 0) ? (nl + 1) : len;

    line.replace("\r", "");
    line.trim();
    if (line.length() == 0 || line.startsWith("#") || line.startsWith("//")) continue;

    // Split on first space or tab
    int sp = line.indexOf(' ');
    int tb = line.indexOf('\t');
    if (tb >= 0 && (sp < 0 || tb < sp)) sp = tb;

    String cmd = (sp >= 0) ? line.substring(0, sp) : line;
    String arg = (sp >= 0) ? line.substring(sp + 1) : "";
    cmd.toUpperCase();
    arg.trim();

    if (cmd == "REM") continue;

    if (cmd == "DEFAULT_DELAY" || cmd == "DEFAULTDELAY") {
      defaultDelayMs = (uint16_t)constrain(arg.toInt(), 0, 2000);
      continue;
    }

    if (cmd == "REPEAT") {
      if (_scriptCommand.stepCount == 0) continue;
      int times = constrain(arg.toInt(), 1, MAX_STEPS_PER_CMD);
      CommandStep prev = _scriptCommand.steps[_scriptCommand.stepCount - 1];
      for (int r = 0; r < times && _scriptCommand.stepCount < MAX_STEPS_PER_CMD; r++) {
        _scriptCommand.steps[_scriptCommand.stepCount++] = prev;
        if (defaultDelayMs > 0 && _scriptCommand.stepCount < MAX_STEPS_PER_CMD && prev.type != STEP_DELAY) {
          CommandStep& ds = _scriptCommand.steps[_scriptCommand.stepCount++];
          ds.type = STEP_DELAY;
          ds.delayMs = defaultDelayMs;
        }
      }
      continue;
    }

    uint8_t stepCountBefore = _scriptCommand.stepCount;
    CommandStep& st = _scriptCommand.steps[_scriptCommand.stepCount];
    if (cmd == "STRING" || cmd == "TYPE") {
      if (arg.length() == 0) continue; // Ignore blank STRING lines safely
      st.type = STEP_TEXT;
      strncpy(st.value, arg.c_str(), sizeof(st.value) - 1);
      _scriptCommand.stepCount++;
    } else if (cmd == "STRINGLN") {
      if (arg.length() > 0) {
        st.type = STEP_TEXT;
        strncpy(st.value, arg.c_str(), sizeof(st.value) - 1);
        _scriptCommand.stepCount++;
      }
      if (_scriptCommand.stepCount < MAX_STEPS_PER_CMD) {
        _scriptCommand.steps[_scriptCommand.stepCount].type = STEP_RETURN;
        _scriptCommand.stepCount++;
      }
    } else if (cmd == "ENTER" || cmd == "RETURN") {
      st.type = STEP_RETURN;
      _scriptCommand.stepCount++;
    } else if (cmd == "DELAY") {
      st.type = STEP_DELAY;
      st.delayMs = (uint16_t)constrain(arg.toInt(), 0, 10000);
      _scriptCommand.stepCount++;
    } else if (cmd == "KEY") {
      if (arg.length() > 0) {
        st.type = STEP_KEY;
        strncpy(st.value, arg.c_str(), sizeof(st.value) - 1);
        _scriptCommand.stepCount++;
      }
    } else if (cmd == "MEDIA") {
      if (arg.length() > 0) {
        st.type = STEP_MEDIA;
        strncpy(st.value, arg.c_str(), sizeof(st.value) - 1);
        _scriptCommand.stepCount++;
      }
    } else if (cmd == "COMBO") {
      int sp2 = arg.indexOf(' ');
      if (sp2 > 0) {
        String mods = arg.substring(0, sp2);
        String key = arg.substring(sp2 + 1);
        key.trim();
        st.type = STEP_COMBO;
        st.modifiers = parseModifiers(mods.c_str());
        strncpy(st.value, key.c_str(), sizeof(st.value) - 1);
        _scriptCommand.stepCount++;
      } else {
        _execCmdIndex = SCRIPT_CMD_INDEX;
        Serial.printf("[SCR] Bad COMBO: %s\n", line.c_str());
        finishExecution(EXEC_FAILED, "Bad COMBO syntax", line.c_str());
        return false;
      }
    } else {
      // Check DuckyScript-style modifier combos (e.g. "GUI r", "CTRL-ALT DELETE", "ALT F4")
      uint8_t mods = parseModifiers(cmd.c_str());
      if (mods != MOD_NONE && arg.length() > 0) {
        st.type = STEP_COMBO;
        st.modifiers = mods;
        strncpy(st.value, arg.c_str(), sizeof(st.value) - 1);
        _scriptCommand.stepCount++;
      } else if (mods != MOD_NONE && arg.length() == 0) {
        // Standalone modifier tap (e.g. "GUI")
        st.type = STEP_KEY;
        strncpy(st.value, cmd.c_str(), sizeof(st.value) - 1);
        _scriptCommand.stepCount++;
      } else if (BLEManager::resolveKeyCode(cmd.c_str()) != 0 && arg.length() == 0) {
        // Standalone named key (e.g. TAB, ESC, UP, DOWN, LEFT, RIGHT, F1-F12)
        st.type = STEP_KEY;
        strncpy(st.value, cmd.c_str(), sizeof(st.value) - 1);
        _scriptCommand.stepCount++;
      } else {
        _execCmdIndex = SCRIPT_CMD_INDEX;
        Serial.printf("[SCR] Unknown directive '%s' in %s\n", cmd.c_str(), base);
        finishExecution(EXEC_FAILED, "Unknown script cmd", cmd.c_str());
        return false;
      }
    }

    // Apply DEFAULT_DELAY after newly added non-delay steps when space permits
    if (defaultDelayMs > 0 &&
        _scriptCommand.stepCount > stepCountBefore &&
        _scriptCommand.stepCount < MAX_STEPS_PER_CMD &&
        _scriptCommand.steps[_scriptCommand.stepCount - 1].type != STEP_DELAY) {
      CommandStep& ds = _scriptCommand.steps[_scriptCommand.stepCount++];
      ds.type = STEP_DELAY;
      ds.delayMs = defaultDelayMs;
    }
  }

  _execCmdIndex = SCRIPT_CMD_INDEX;
  if (!validateCommand(_scriptCommand)) {
    Serial.printf("[SCR] Validation failed for %s: %s\n", base, _scriptCommand.validationError);
    finishExecution(EXEC_FAILED, "Script blocked/invalid", _scriptCommand.validationError);
    return false;
  }
  if (!_ble.isConnected()) {
    finishExecution(EXEC_FAILED, "BLE not connected", "Pair host device first");
    return false;
  }

  _execState = EXEC_AWAITING_CONFIRM;
  _execPercent = 0;
  _execStepIndex = 0;
  _execError[0] = '\0';
  strncpy(_execStatus, "Awaiting confirmation", sizeof(_execStatus) - 1);
  return true;
}

// =============================================================================
// Non-blocking Execution Engine
// =============================================================================
bool CommandManager::requestExecution(int index) {
  if (_execState == EXEC_RUNNING) return false;
  Command* c = getCommandMutable(index);
  if (!c) return false;

  // Set index BEFORE any failure log so history.log records the real command name
  _execCmdIndex = index;
  _selectedIndex = index;

  if (!c->enabled) {
    finishExecution(EXEC_FAILED, "Command is disabled", "Enable before running");
    return false;
  }
  if (!validateCommand(*c)) {
    finishExecution(EXEC_FAILED, "Validation failed", c->validationError);
    return false;
  }
  if (!_ble.isConnected()) {
    finishExecution(EXEC_FAILED, "BLE not connected", "Pair host device first");
    return false;
  }

  _execState = EXEC_AWAITING_CONFIRM;
  _execPercent = 0;
  _execStepIndex = 0;
  _execError[0] = '\0';
  strncpy(_execStatus, "Awaiting confirmation", sizeof(_execStatus) - 1);
  return true;
}

bool CommandManager::confirmExecution() {
  if (_execState != EXEC_AWAITING_CONFIRM) return false;
  Command* c = getCommandMutable(_execCmdIndex);
  if (!c || !c->valid || !c->enabled) {
    finishExecution(EXEC_FAILED, "Command invalid", "Aborted before start");
    return false;
  }
  if (!_ble.isConnected()) {
    finishExecution(EXEC_FAILED, "BLE disconnected", "Cannot start macro");
    return false;
  }

  uint32_t now = millis();
  _execState = EXEC_RUNNING;
  _execStepIndex = 0;
  _execSubPhase = 0;
  _execCharIndex = 0;
  _execStartMs = now;
  _execStepStartMs = now;
  _execNextActionMs = now;
  _execPercent = 0;
  _execError[0] = '\0';
  snprintf(_execStatus, sizeof(_execStatus), "Starting step 1/%d", c->stepCount);
  return true;
}

void CommandManager::cancelExecution(const char* reason) {
  if (_execState == EXEC_AWAITING_CONFIRM) {
    _execState = EXEC_IDLE;
    _execCmdIndex = -1;
    _execStatus[0] = '\0';
    return;
  }
  if (_execState == EXEC_RUNNING) {
    _ble.releaseAll();
    finishExecution(EXEC_CANCELLED, "Execution cancelled", reason ? reason : "Cancelled");
  }
}

void CommandManager::finishExecution(ExecState state, const char* status, const char* err) {
  _ble.releaseAll();
  _execState = state;
  strncpy(_execStatus, status ? status : "", sizeof(_execStatus) - 1);
  _execStatus[sizeof(_execStatus) - 1] = '\0';
  strncpy(_execError, err ? err : "", sizeof(_execError) - 1);
  _execError[sizeof(_execError) - 1] = '\0';
  if (state == EXEC_COMPLETED) _execPercent = 100;

  if (state == EXEC_COMPLETED) logExecution("OK");
  else if (state == EXEC_CANCELLED) logExecution("CANCEL");
  else if (state == EXEC_TIMEOUT) logExecution("TIMEOUT");
  else if (state == EXEC_FAILED) logExecution("FAIL");
}

void CommandManager::logExecution(const char* result) {
  if (!_settings.data().enableHistoryLog || !_sd.isMounted()) return;
  const Command* c = getCommand(_execCmdIndex);
  char buf[96];
  snprintf(buf, sizeof(buf), "[%lus] %s : %s (%s)",
           (unsigned long)(millis() / 1000UL),
           c ? c->name : "unknown",
           result,
           _execError[0] ? _execError : "done");
  _sd.appendLog(buf);
}

bool CommandManager::isExecFinished() const {
  return (_execState == EXEC_COMPLETED ||
          _execState == EXEC_CANCELLED ||
          _execState == EXEC_FAILED ||
          _execState == EXEC_TIMEOUT);
}

void CommandManager::clearExecState() {
  _execState = EXEC_IDLE;
  _execCmdIndex = -1;
  _execPercent = 0;
  _execStatus[0] = '\0';
  _execError[0] = '\0';
}

uint8_t CommandManager::getExecTotalSteps() const {
  const Command* c = getCommand(_execCmdIndex);
  return c ? c->stepCount : 0;
}

uint32_t CommandManager::getExecElapsedMs() const {
  if (_execStartMs == 0) return 0;
  return millis() - _execStartMs;
}

void CommandManager::update() {
  if (_execState != EXEC_RUNNING) return;

  uint32_t now = millis();
  Command* c = getCommandMutable(_execCmdIndex);
  if (!c) {
    finishExecution(EXEC_FAILED, "Command missing", "Internal index error");
    return;
  }

  // Check BLE link health
  if (!_ble.isConnected()) {
    finishExecution(EXEC_FAILED, "BLE disconnected", "Link lost mid-macro");
    return;
  }

  // Enforce global command timeout
  if ((now - _execStartMs) >= _settings.data().commandTimeoutMs) {
    finishExecution(EXEC_TIMEOUT, "Command timed out", "Exceeded max duration");
    return;
  }

  // Enforce per-step timeout
  if ((now - _execStepStartMs) >= _settings.data().stepTimeoutMs) {
    finishExecution(EXEC_TIMEOUT, "Step timed out", "Step took too long");
    return;
  }

  // Non-blocking wait until scheduled next action
  if ((int32_t)(now - _execNextActionMs) < 0) {
    return;
  }

  if (_execStepIndex >= c->stepCount) {
    finishExecution(EXEC_COMPLETED, "Completed successfully");
    return;
  }

  CommandStep& s = c->steps[_execStepIndex];

  switch (s.type) {
    case STEP_TEXT: {
      size_t len = strlen(s.value);
      if (_execCharIndex < len) {
        if (!_ble.sendChar(s.value[_execCharIndex])) {
          finishExecution(EXEC_FAILED, "Send failed", "BLE write error");
          return;
        }
        _execCharIndex++;
        float stepFrac = (len > 0) ? ((float)_execCharIndex / (float)len) : 1.0f;
        _execPercent = (uint8_t)(((float)_execStepIndex + stepFrac) * 100.0f / (float)c->stepCount);
        snprintf(_execStatus, sizeof(_execStatus), "Typing %u/%u", (unsigned)_execCharIndex, (unsigned)len);
        _execNextActionMs = now + _settings.data().typingDelayMs;
      } else {
        _execStepIndex++;
        _execCharIndex = 0;
        _execSubPhase = 0;
        _execStepStartMs = now;
        _execNextActionMs = now + 40;
      }
      break;
    }

    case STEP_RETURN: {
      if (_execSubPhase == 0) {
        snprintf(_execStatus, sizeof(_execStatus), "Pressing Enter");
        _ble.pressKey(KEY_RETURN);
        _execSubPhase = 1;
        _execNextActionMs = now + 60;
      } else {
        _ble.releaseAll();
        _execStepIndex++;
        _execSubPhase = 0;
        _execStepStartMs = now;
        _execPercent = (uint8_t)((float)_execStepIndex * 100.0f / (float)c->stepCount);
        _execNextActionMs = now + 50;
      }
      break;
    }

    case STEP_KEY: {
      uint8_t code = BLEManager::resolveKeyCode(s.value);
      if (code == 0) {
        finishExecution(EXEC_FAILED, "Invalid key", s.value);
        return;
      }
      if (_execSubPhase == 0) {
        snprintf(_execStatus, sizeof(_execStatus), "Key: %.16s", s.value);
        _ble.pressKey(code);
        _execSubPhase = 1;
        _execNextActionMs = now + 65;
      } else {
        _ble.releaseAll();
        _execStepIndex++;
        _execSubPhase = 0;
        _execStepStartMs = now;
        _execPercent = (uint8_t)((float)_execStepIndex * 100.0f / (float)c->stepCount);
        _execNextActionMs = now + 50;
      }
      break;
    }

    case STEP_COMBO: {
      uint8_t code = BLEManager::resolveKeyCode(s.value);
      if (code == 0) {
        finishExecution(EXEC_FAILED, "Invalid combo key", s.value);
        return;
      }
      if (_execSubPhase == 0) {
        String mods = modifiersToString(s.modifiers);
        snprintf(_execStatus, sizeof(_execStatus), "Combo: %.12s+%s", mods.c_str(), s.value);
        _ble.sendCombo(s.modifiers, code);
        _execSubPhase = 1;
        _execNextActionMs = now + 90;
      } else {
        _ble.releaseAll();
        _execStepIndex++;
        _execSubPhase = 0;
        _execStepStartMs = now;
        _execPercent = (uint8_t)((float)_execStepIndex * 100.0f / (float)c->stepCount);
        _execNextActionMs = now + 60;
      }
      break;
    }

    case STEP_MEDIA: {
      snprintf(_execStatus, sizeof(_execStatus), "Media: %.16s", s.value);
      if (!_ble.sendMediaKey(s.value)) {
        finishExecution(EXEC_FAILED, "Unknown media key", s.value);
        return;
      }
      _execStepIndex++;
      _execSubPhase = 0;
      _execStepStartMs = now;
      _execPercent = (uint8_t)((float)_execStepIndex * 100.0f / (float)c->stepCount);
      _execNextActionMs = now + 80;
      break;
    }

    case STEP_DELAY: {
      if (_execSubPhase == 0) {
        snprintf(_execStatus, sizeof(_execStatus), "Waiting %ums", s.delayMs);
        _execSubPhase = 1;
        _execNextActionMs = now + s.delayMs;
      } else {
        _execStepIndex++;
        _execSubPhase = 0;
        _execStepStartMs = now;
        _execPercent = (uint8_t)((float)_execStepIndex * 100.0f / (float)c->stepCount);
        _execNextActionMs = now;
      }
      break;
    }
  }
}
