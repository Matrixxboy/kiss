#ifndef SD_MANAGER_H
#define SD_MANAGER_H

#include <Arduino.h>
#include <SD.h>
#include <SPI.h>
#include "config.h"

class SDManager {
public:
  SDManager();

  bool begin(int8_t csPin = SD_CS_PIN);
  bool retryMount();
  void update(); // Periodic lightweight health check (non-blocking)

  bool isMounted() const { return _mounted; }
  const char* getLastError() const { return _lastError; }
  uint64_t getTotalMB() const;
  uint64_t getUsedMB() const;

  bool ensureDir(const char* path);
  bool ensureDefaultDirs();

  int listDir(const char* path, FileEntry* outEntries, int maxEntries);
  bool exists(const char* path);
  bool readFileToString(const char* path, String& outContent, size_t maxBytes = MAX_PROFILE_FILE_SZ);
  bool writeStringToFile(const char* path, const String& content);
  bool appendLog(const char* line);
  bool clearLog();
  int readLogTail(String* outLines, int maxLines);
  bool deleteFile(const char* path);
  bool removeDir(const char* path);
  bool renamePath(const char* fromPath, const char* toPath);

  static bool isValidPath(const char* path);
  static bool isJsonFile(const char* name);
  static bool isScriptFile(const char* name);
  static bool isMarkdownFile(const char* name);
  static bool isEditableFile(const char* name);
  static String parentPath(const char* path);
  static String joinPath(const char* dir, const char* name);

private:
  void setError(const char* msg);
  void deselectOtherSpi();

  int8_t _csPin;
  bool _mounted;
  uint32_t _lastCheckMs;
  char _lastError[48];
};

#endif // SD_MANAGER_H
