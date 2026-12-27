#include "sd_manager.h"

SDManager::SDManager()
  : _csPin(SD_CS_PIN), _mounted(false), _lastCheckMs(0) {
  _lastError[0] = '\0';
}

void SDManager::setError(const char* msg) {
  strncpy(_lastError, msg, sizeof(_lastError) - 1);
  _lastError[sizeof(_lastError) - 1] = '\0';
}

void SDManager::deselectOtherSpi() {
  if (TFT_CS_PIN >= 0) digitalWrite(TFT_CS_PIN, HIGH);
  if (TOUCH_CS_PIN >= 0) digitalWrite(TOUCH_CS_PIN, HIGH);
}

bool SDManager::begin(int8_t csPin) {
  _csPin = csPin;
  pinMode(_csPin, OUTPUT);
  digitalWrite(_csPin, HIGH);
  deselectOtherSpi();
  delay(100);

  // Send 80+ idle clock pulses with all CS pins HIGH to cleanly reset a still-powered
  // SD card after soft reset / re-flash (no CMD0/CMD8 sent, zero conflict with sd_diskio).
  SPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
  for (uint8_t i = 0; i < 16; i++) {
    SPI.transfer(0xFF);
  }
  SPI.endTransaction();
  delay(20);

  // Try clean SD.begin() FIRST (no manual CMD0/CMD8 before mount so sd_diskio runs cleanly)
  static const uint32_t freqs[] = { 400000, 1000000, 4000000 };
  bool ok = false;
  for (uint8_t i = 0; i < 3; i++) {
    deselectOtherSpi();
    delay(40);
    bool b = SD.begin(_csPin, SPI, freqs[i], "/sd", 5, false);
    uint8_t ct = b ? SD.cardType() : 0;
    Serial.printf("[SD] Try %lu Hz -> begin=%d cardType=%u\n",
                  (unsigned long)freqs[i], b ? 1 : 0, (unsigned)ct);
    if (b && ct != CARD_NONE) {
      ok = true;
      Serial.printf("[SD] Mounted at %lu Hz\n", (unsigned long)freqs[i]);
      break;
    }
    SD.end();
    delay(40);
    // Re-initialize shared VSPI because SD.end() can reset SPI on ESP32 core 2.0.x
    SPI.begin(SPI_SCK_PIN, SPI_MISO_PIN, SPI_MOSI_PIN);
    pinMode(_csPin, OUTPUT);
    digitalWrite(_csPin, HIGH);
    deselectOtherSpi();
  }

  if (!ok) {
    // Only run raw CMD0/CMD8 electrical diagnostic when all mount attempts fail
    SPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
    for (uint8_t i = 0; i < 10; i++) SPI.transfer(0xFF);
    digitalWrite(_csPin, LOW);
    SPI.transfer(0x40); SPI.transfer(0x00); SPI.transfer(0x00);
    SPI.transfer(0x00); SPI.transfer(0x00); SPI.transfer(0x95);
    uint8_t cmd0Resp = 0xFF;
    for (uint8_t i = 0; i < 10; i++) {
      uint8_t r = SPI.transfer(0xFF);
      if (r != 0xFF) { cmd0Resp = r; break; }
    }
    digitalWrite(_csPin, HIGH);
    SPI.transfer(0xFF);
    SPI.endTransaction();

    _mounted = false;
    setError("SD card not detected");
    Serial.printf("[SD] Mount FAILED on CS=%d (CMD0=0x%02X)\n", _csPin, cmd0Resp);
    return false;
  }

  uint8_t cardType = SD.cardType();
  _mounted = true;
  _lastError[0] = '\0';
  Serial.printf("[SD] OK! type=%d size=%lluMB on CS=%d\n",
                cardType, SD.cardSize() / (1024ULL * 1024ULL), _csPin);
  ensureDefaultDirs();
  // Explicitly release SD CS so TFT and Touch have clean access to shared VSPI
  digitalWrite(_csPin, HIGH);
  deselectOtherSpi();
  return true;
}

bool SDManager::retryMount() {
  if (_mounted) {
    SD.end();
    _mounted = false;
  }
  return begin(_csPin);
}

void SDManager::update() {
  // Lightweight periodic check every 10 seconds to detect actual card removal.
  // Require 2 consecutive failures so a transient shared-SPI hiccup doesn't unmount SD.
  if (!_mounted) return;
  uint32_t now = millis();
  if (now - _lastCheckMs < 10000UL) return;
  _lastCheckMs = now;

  static uint8_t missCount = 0;
  deselectOtherSpi();
  if (SD.cardType() == CARD_NONE) {
    missCount++;
    if (missCount >= 2) {
      missCount = 0;
      _mounted = false;
      setError("SD card removed");
    }
  } else {
    missCount = 0;
  }
}

uint64_t SDManager::getTotalMB() const {
  if (!_mounted) return 0;
  return SD.totalBytes() / (1024ULL * 1024ULL);
}

uint64_t SDManager::getUsedMB() const {
  if (!_mounted) return 0;
  return SD.usedBytes() / (1024ULL * 1024ULL);
}

bool SDManager::isValidPath(const char* path) {
  if (!path || path[0] != '/') return false;
  if (strlen(path) >= MAX_PATH_LEN) return false;
  // Prevent directory traversal
  if (strstr(path, "..") != nullptr) return false;
  return true;
}

bool SDManager::isJsonFile(const char* name) {
  if (!name) return false;
  size_t len = strlen(name);
  if (len < 5) return false;
  const char* ext = name + len - 5;
  return (strcasecmp(ext, ".json") == 0);
}

bool SDManager::isScriptFile(const char* name) {
  if (!name) return false;
  size_t len = strlen(name);
  if (len >= 4) {
    const char* ext4 = name + len - 4;
    if (strcasecmp(ext4, ".txt") == 0 || strcasecmp(ext4, ".scr") == 0) return true;
  }
  return false;
}

bool SDManager::isMarkdownFile(const char* name) {
  if (!name) return false;
  size_t len = strlen(name);
  if (len < 3) return false;
  return (strcasecmp(name + len - 3, ".md") == 0);
}

bool SDManager::isEditableFile(const char* name) {
  return isScriptFile(name) || isJsonFile(name) || isMarkdownFile(name);
}

String SDManager::parentPath(const char* path) {
  if (!path || strcmp(path, "/") == 0) return String("/");
  String p(path);
  while (p.length() > 1 && p.endsWith("/")) p.remove(p.length() - 1);
  int idx = p.lastIndexOf('/');
  if (idx <= 0) return String("/");
  return p.substring(0, idx);
}

String SDManager::joinPath(const char* dir, const char* name) {
  String d(dir ? dir : "/");
  String n(name ? name : "");
  while (n.startsWith("/")) n.remove(0, 1);
  if (d == "/") return "/" + n;
  if (d.endsWith("/")) return d + n;
  return d + "/" + n;
}

bool SDManager::ensureDir(const char* path) {
  if (!_mounted || !isValidPath(path)) return false;
  deselectOtherSpi();
  if (SD.exists(path)) return true;
  if (!SD.mkdir(path)) {
    setError("Failed to create folder");
    return false;
  }
  return true;
}

bool SDManager::ensureDefaultDirs() {
  bool ok = true;
  ok &= ensureDir(DIR_PROFILES);
  ok &= ensureDir(DIR_SCRIPTS);
  ok &= ensureDir(DIR_CONFIG);
  ok &= ensureDir(DIR_LOGS);
  return ok;
}

bool SDManager::exists(const char* path) {
  if (!_mounted || !isValidPath(path)) return false;
  deselectOtherSpi();
  return SD.exists(path);
}

int SDManager::listDir(const char* path, FileEntry* outEntries, int maxEntries) {
  if (!_mounted || !outEntries || maxEntries <= 0) {
    setError("SD not mounted");
    return -1;
  }
  if (!isValidPath(path)) {
    setError("Invalid path");
    return -1;
  }

  deselectOtherSpi();
  File root = SD.open(path);
  if (!root || !root.isDirectory()) {
    setError("Cannot open folder");
    if (root) root.close();
    return -1;
  }

  int count = 0;
  File entry = root.openNextFile();
  while (entry && count < maxEntries) {
    const char* rawName = entry.name();
    // ESP32 SD may return full path or basename; extract basename
    const char* base = strrchr(rawName, '/');
    base = base ? (base + 1) : rawName;

    // Skip hidden/system entries
    if (base[0] != '.' && base[0] != '\0') {
      FileEntry& fe = outEntries[count];
      strncpy(fe.name, base, sizeof(fe.name) - 1);
      fe.name[sizeof(fe.name) - 1] = '\0';

      String full = joinPath(path, base);
      strncpy(fe.path, full.c_str(), sizeof(fe.path) - 1);
      fe.path[sizeof(fe.path) - 1] = '\0';

      fe.isDir = entry.isDirectory();
      fe.size = fe.isDir ? 0 : (uint32_t)entry.size();
      count++;
    }
    entry.close();
    entry = root.openNextFile();
  }
  root.close();

  // Simple sort: directories first, then alphabetical
  for (int i = 0; i < count - 1; i++) {
    for (int j = i + 1; j < count; j++) {
      bool swapIt = false;
      if (outEntries[i].isDir != outEntries[j].isDir) {
        swapIt = !outEntries[i].isDir && outEntries[j].isDir;
      } else if (strcasecmp(outEntries[i].name, outEntries[j].name) > 0) {
        swapIt = true;
      }
      if (swapIt) {
        FileEntry tmp = outEntries[i];
        outEntries[i] = outEntries[j];
        outEntries[j] = tmp;
      }
    }
  }

  _lastError[0] = '\0';
  return count;
}

bool SDManager::readFileToString(const char* path, String& outContent, size_t maxBytes) {
  outContent = "";
  if (!_mounted) {
    setError("SD not mounted");
    return false;
  }
  if (!isValidPath(path)) {
    setError("Invalid file path");
    return false;
  }

  deselectOtherSpi();
  File f = SD.open(path, FILE_READ);
  if (!f) {
    setError("File not found");
    return false;
  }
  if (f.isDirectory()) {
    f.close();
    setError("Path is a directory");
    return false;
  }

  size_t sz = f.size();
  if (sz > maxBytes) {
    f.close();
    setError("File too large");
    return false;
  }

  outContent.reserve(sz + 1);
  while (f.available()) {
    outContent += (char)f.read();
  }
  f.close();
  // Release SD CS and MISO on shared SPI bus so Touch/TFT keep working cleanly
  digitalWrite(_csPin, HIGH);
  SPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
  SPI.transfer(0xFF);
  SPI.endTransaction();
  _lastError[0] = '\0';
  return true;
}

bool SDManager::writeStringToFile(const char* path, const String& content) {
  if (!_mounted) {
    setError("SD not mounted");
    return false;
  }
  if (!isValidPath(path)) {
    setError("Invalid file path");
    return false;
  }

  deselectOtherSpi();
  // Write atomically via a temporary file so power loss mid-write won't corrupt the target
  String tmpPath = String(path) + ".tmp";
  if (SD.exists(tmpPath.c_str())) {
    SD.remove(tmpPath.c_str());
  }

  File f = SD.open(tmpPath.c_str(), FILE_WRITE);
  if (!f) {
    // Fallback to direct write if temp filename exceeds FAT limits
    f = SD.open(path, FILE_WRITE);
    if (!f) {
      setError("Write failed");
      return false;
    }
    size_t written = f.print(content);
    f.flush();
    f.close();
    digitalWrite(_csPin, HIGH);
    SPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
    SPI.transfer(0xFF);
    SPI.endTransaction();
    delay(10);
    if (written != content.length()) {
      setError("Incomplete write");
      return false;
    }
    _lastError[0] = '\0';
    return true;
  }

  size_t written = f.print(content);
  f.flush();
  f.close();

  bool ok = (written == content.length());
  if (ok) {
    if (SD.exists(path)) {
      SD.remove(path);
    }
    if (!SD.rename(tmpPath.c_str(), path)) {
      setError("Atomic rename failed");
      ok = false;
    }
  } else {
    SD.remove(tmpPath.c_str());
    setError("Incomplete write");
  }

  // Explicitly release SD CS and clock MISO high so XPT2046 touch stays responsive
  digitalWrite(_csPin, HIGH);
  SPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
  SPI.transfer(0xFF);
  SPI.endTransaction();
  delay(10);

  if (!ok) {
    return false;
  }
  _lastError[0] = '\0';
  return true;
}

bool SDManager::appendLog(const char* line) {
  if (!_mounted || !line) return false;
  ensureDir(DIR_LOGS);
  deselectOtherSpi();

  // Rotate log when it exceeds MAX_LOG_FILE_SZ
  if (SD.exists(LOG_FILE_PATH)) {
    File check = SD.open(LOG_FILE_PATH, FILE_READ);
    if (check) {
      size_t sz = check.size();
      check.close();
      if (sz >= MAX_LOG_FILE_SZ) {
        if (SD.exists(LOG_BAK_PATH)) SD.remove(LOG_BAK_PATH);
        SD.rename(LOG_FILE_PATH, LOG_BAK_PATH);
      }
    }
  }

  File f = SD.open(LOG_FILE_PATH, FILE_APPEND);
  if (!f) return false;
  f.println(line);
  f.close();
  digitalWrite(_csPin, HIGH);
  SPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
  SPI.transfer(0xFF);
  SPI.endTransaction();
  return true;
}

bool SDManager::clearLog() {
  if (!_mounted) return false;
  deselectOtherSpi();
  bool ok = true;
  if (SD.exists(LOG_FILE_PATH)) ok &= SD.remove(LOG_FILE_PATH);
  if (SD.exists(LOG_BAK_PATH))  ok &= SD.remove(LOG_BAK_PATH);
  return ok;
}

int SDManager::readLogTail(String* outLines, int maxLines) {
  if (!_mounted || !outLines || maxLines <= 0) return 0;
  deselectOtherSpi();
  File f = SD.open(LOG_FILE_PATH, FILE_READ);
  if (!f) return 0;

  // Read at most the last 2 KB to keep RAM usage small on ESP32
  size_t sz = f.size();
  const size_t window = 2048;
  if (sz > window) {
    f.seek(sz - window);
    // Discard partial first line
    while (f.available()) {
      if (f.read() == '\n') break;
    }
  }

  int count = 0;
  String cur;
  while (f.available()) {
    char c = (char)f.read();
    if (c == '\r') continue;
    if (c == '\n') {
      if (cur.length() > 0) {
        if (count < maxLines) {
          outLines[count++] = cur;
        } else {
          for (int i = 0; i < maxLines - 1; i++) outLines[i] = outLines[i + 1];
          outLines[maxLines - 1] = cur;
        }
        cur = "";
      }
    } else if (cur.length() < 96) {
      cur += c;
    }
  }
  if (cur.length() > 0) {
    if (count < maxLines) {
      outLines[count++] = cur;
    } else {
      for (int i = 0; i < maxLines - 1; i++) outLines[i] = outLines[i + 1];
      outLines[maxLines - 1] = cur;
    }
  }
  f.close();
  digitalWrite(_csPin, HIGH);
  SPI.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
  SPI.transfer(0xFF);
  SPI.endTransaction();
  return count;
}

bool SDManager::deleteFile(const char* path) {
  if (!_mounted || !isValidPath(path)) {
    setError("Cannot delete file");
    return false;
  }
  deselectOtherSpi();
  if (!SD.remove(path)) {
    setError("Delete failed");
    return false;
  }
  _lastError[0] = '\0';
  return true;
}

bool SDManager::removeDir(const char* path) {
  if (!_mounted || !isValidPath(path) || strcmp(path, "/") == 0) {
    setError("Cannot remove folder");
    return false;
  }
  deselectOtherSpi();
  if (!SD.rmdir(path)) {
    setError("Folder not empty");
    return false;
  }
  _lastError[0] = '\0';
  return true;
}

bool SDManager::renamePath(const char* fromPath, const char* toPath) {
  if (!_mounted || !isValidPath(fromPath) || !isValidPath(toPath)) {
    setError("Invalid rename path");
    return false;
  }
  deselectOtherSpi();
  if (!SD.rename(fromPath, toPath)) {
    setError("Rename failed");
    return false;
  }
  _lastError[0] = '\0';
  return true;
}
