/************************************************************************/
/**
 * @file chScriptDefinitionsUI.cpp
 * @author AccelMR
 * @date 2026/10/22
 * @brief
 *  Writes the script API for code editors when the project opens.
 */
/************************************************************************/
#include "chScriptDefinitionsUI.h"

#include "chEditorNotifications.h"
#include "chEnginePaths.h"
#include "chFileSystem.h"
#include "chLogger.h"
#include "chScriptApi.h"
#include "chScriptManager.h"

#include <cstring>

namespace chEngineSDK {

CH_LOG_DECLARE_STATIC(ScriptDefinitionsLog, All);

namespace {
// Relative to the project folder, as .luarc.json names it.
constexpr const ANSICHAR* kDefinitionFolder = "Saved/ScriptDefinitions";
constexpr const ANSICHAR* kDefinitionFile = "/Saved/ScriptDefinitions/chimera.d.lua";
constexpr const ANSICHAR* kLuaLsConfigFile = ".luarc.json";

struct DefinitionsState
{
  bool bPending = false;
  bool bDefinitionsChanged = false;
  bool bConfigWritten = false;
  String error;
};

DefinitionsState&
getState()
{
  static DefinitionsState state;
  return state;
}

/*
 * Writes text into path unless the file already holds it, so the date only changes with the
 * API and code editors do not read it again for nothing.
 */
bool
writeIfChanged(const Path& path, const String& text, bool& outChanged)
{
  outChanged = false;
  if (FileSystem::exists(path)) {
    const Vector<uint8> current = FileSystem::fastRead(path);
    if (current.size() == text.size() &&
        std::memcmp(current.data(), text.data(), text.size()) == 0) {
      return true;
    }
  }
  const SPtr<DataStream> stream = FileSystem::createAndOpenFile(path);
  if (!stream || stream->write(text.data(), text.size()) != text.size()) {
    return false;
  }
  outChanged = true;
  return true;
}

void
writeFiles(DefinitionsState& state)
{
  const ScriptApiDescription* description =
      ScriptManager::isStarted() ? ScriptManager::instance().getApiDescription() : nullptr;
  if (!description) {
    state.error = "The script runtime is not running.";
    return;
  }
  const Path definitionFile(kDefinitionFile);
  if (!writeIfChanged(definitionFile, description->writeDefinitions(),
                      state.bDefinitionsChanged)) {
    state.error = "Could not write " + definitionFile.toString() + ".";
    CH_LOG_ERROR(ScriptDefinitionsLog, "{0}", state.error);
    return;
  }
  if (state.bDefinitionsChanged) {
    CH_LOG_INFO(ScriptDefinitionsLog, "Script definitions written to {0}.", definitionFile);
  }

  // The project's own configuration wins: it is only written when missing.
  const Path configFile = EnginePaths::getProjectDirectory().join(Path(kLuaLsConfigFile));
  if (!FileSystem::exists(configFile)) {
    bool bChanged = false;
    if (!writeIfChanged(configFile, ScriptApiDescription::writeLuaLsConfig(kDefinitionFolder),
                        bChanged)) {
      state.error = "Could not write " + configFile.toString() + ".";
      CH_LOG_ERROR(ScriptDefinitionsLog, "{0}", state.error);
      return;
    }
    state.bConfigWritten = true;
    CH_LOG_INFO(ScriptDefinitionsLog, "Wrote {0} for code editors.", configFile);
  }
}
} // namespace

/*
 */
void
ScriptDefinitionsUI::requestUpdate()
{
  DefinitionsState& state = getState();
  state = DefinitionsState();
  state.bPending = EnginePaths::hasProject();
}

/*
 */
void
ScriptDefinitionsUI::render()
{
  DefinitionsState& state = getState();
  if (!state.bPending) {
    return;
  }
  state.bPending = false;
  writeFiles(state);

  if (!state.error.empty()) {
    EditorNotifications::notify(NotificationLevel::Error, "Script API not written",
                                state.error);
    return;
  }
  // Nothing to say when the files already held this API.
  if (!state.bDefinitionsChanged && !state.bConfigWritten) {
    return;
  }
  String text = String(kDefinitionFolder) + ". Open the project folder in a code editor "
                                            "with the Lua language server (LuaLS) to "
                                            "complete the engine API.";
  if (state.bConfigWritten) {
    text += String(" ") + kLuaLsConfigFile + " created.";
  }
  EditorNotifications::notify(NotificationLevel::Success, "Script API written for code editors",
                              text);
}

} // namespace chEngineSDK
