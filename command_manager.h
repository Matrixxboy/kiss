#ifndef COMMAND_MANAGER_H
#define COMMAND_MANAGER_H

#include <Arduino.h>
#include "config.h"
#include "sd_manager.h"
#include "ble_manager.h"
#include "settings_manager.h"

class CommandManager {
public:
  CommandManager(SDManager& sd, BLEManager& ble, SettingsManager& settings);

  // Profile loading / saving
  bool loadProfile(const char* path);
  bool saveActiveProfile();
  bool createNewProfile(const char* path, const char* profileTitle);
  void loadFallbackCommands();

  const char* getActiveProfilePath() const { return _activePath; }
  const char* getProfileName() const { return _profileName; }
  const char* getLastLoadError() const { return _lastLoadError; }
  bool isUsingFallback() const { return _usingFallback; }

  // Command access & CRUD
  int getCount() const { return _count; }
  int getEnabledCount() const;
  int getCategoryCount() const { return _catCount; }
  const char* getCategory(int index) const;
  const Command* getCommand(int index) const;
  Command* getCommandMutable(int index);
  int getSelectedIndex() const { return _selectedIndex; }
  void setSelectedIndex(int index);
  const Command* getSelectedCommand() const;

  int addCommand(const char* name, const char* description, const char* category,
                 const char* textPayload, bool addEnter, bool sensitive);
  bool deleteCommand(int index);
  bool toggleEnabled(int index);
  bool updateCommandText(int index, const char* newText);
  bool updateCommandName(int index, const char* newName);
  bool updateCommandDesc(int index, const char* newDesc);
  void cycleCommandCategory(int index);
  void rebuildCategories();

  // Validation & security guardrails
  static bool validateCommand(Command& cmd);
  static bool containsBlockedPattern(const char* text, const char** matchedReason);
  static bool isSensitiveCombo(uint8_t modifiers, const char* keyName);

  // Script loading & execution (from /scripts/*.txt or *.scr on SD)
  bool requestScriptExecution(const char* path);
  static const int SCRIPT_CMD_INDEX = -2;

  // Non-blocking execution engine
  bool requestExecution(int index);  // Always enters confirmation prompt
  bool confirmExecution();           // Starts non-blocking execution after explicit confirm
  void cancelExecution(const char* reason = "Cancelled by user");
  void update();                     // Call every loop() — zero blocking delays!

  ExecState getExecState() const { return _execState; }
  bool isExecFinished() const;
  void clearExecState();

  int getExecCommandIndex() const { return _execCmdIndex; }
  uint8_t getExecPercent() const { return _execPercent; }
  uint8_t getExecCurrentStep() const { return _execStepIndex; }
  uint8_t getExecTotalSteps() const;
  uint32_t getExecElapsedMs() const;
  const char* getExecStatus() const { return _execStatus; }
  const char* getExecError() const { return _execError; }

  static uint8_t parseModifiers(const char* modStr);
  static String modifiersToString(uint8_t mods);
  static StepType parseStepType(const char* typeStr);
  static const char* stepTypeToString(StepType t);

private:
  void finishExecution(ExecState state, const char* status, const char* err = "");
  void logExecution(const char* result);

  SDManager& _sd;
  BLEManager& _ble;
  SettingsManager& _settings;

  char _activePath[MAX_PATH_LEN];
  char _profileName[28];
  char _lastLoadError[48];
  bool _usingFallback;

  Command _commands[MAX_COMMANDS];
  Command _scriptCommand;
  int _count;
  int _selectedIndex;

  char _categories[MAX_CATEGORIES][MAX_CATEGORY_LEN];
  int _catCount;

  // Execution state machine
  ExecState _execState;
  int _execCmdIndex;
  uint8_t _execStepIndex;
  uint8_t _execSubPhase;   // 0 = start step, 1 = typing/holding, 2 = post-release wait
  uint16_t _execCharIndex;
  uint32_t _execStartMs;
  uint32_t _execStepStartMs;
  uint32_t _execNextActionMs;
  uint8_t _execPercent;
  char _execStatus[48];
  char _execError[48];
};

#endif // COMMAND_MANAGER_H
