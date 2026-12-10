/************************************************************************/
/**
 * @file chEditorCommands.cpp
 * @author AccelMR
 * @date 2026/12/10
 * @brief Actions of the editor with their keyboard shortcuts.
 */
/************************************************************************/
#include "chEditorCommands.h"

#include "chConfigFile.h"
#include "chDisplayEvent.h"
#include "chEditorScene.h"
#include "chEnginePaths.h"
#include "chInputManager.h"
#include "chLogger.h"
#include "chStringUtils.h"
#include "imgui.h"

namespace chEngineSDK {

CH_LOG_DECLARE_STATIC(EditorCommandsLog, All);

namespace {
constexpr ANSICHAR kShortcutsFile[] = "Config/EditorShortcuts.ini";
constexpr ANSICHAR kShortcutsSection[] = "Shortcuts";

// Panels first, so their meaning of a key wins over a Global one.
constexpr Array<EditorCommandContext, 6> kContextOrder = {
    EditorCommandContext::Viewport,   EditorCommandContext::GraphEditor,
    EditorCommandContext::SceneGraph, EditorCommandContext::ContentBrowser,
    EditorCommandContext::OutputLog,  EditorCommandContext::Global};

struct CommandsState {
  Vector<UniquePtr<EditorCommand>> commands;
  EditorCommandContextFlags activeContexts = EditorCommandContext::Global;
  EditorCommand* capturing = nullptr;
  SIZE_T captureIndex = 0;
};

CommandsState&
getState()
{
  static CommandsState state;
  return state;
}

Path
getShortcutsPath()
{
  return EnginePaths::getEditorUserDirectory().join(Path(kShortcutsFile));
}

const ANSICHAR*
getContextName(const EditorCommandContext context) noexcept
{
  switch (context) {
  case EditorCommandContext::Viewport:
    return "Viewport";
  case EditorCommandContext::SceneGraph:
    return "Scene Graph";
  case EditorCommandContext::ContentBrowser:
    return "Content Browser";
  case EditorCommandContext::OutputLog:
    return "Output Log";
  case EditorCommandContext::GraphEditor:
    return "Animation Graph Editor";
  case EditorCommandContext::Global:
  case EditorCommandContext::None:
  default:
    return "Everywhere";
  }
}

String
makeChordLabel(const KeyChord& chord)
{
  if (!chord.isValid()) {
    return {};
  }
  String label;
  if (chord.bControl) {
    label += "Ctrl+";
  }
  if (chord.bShift) {
    label += "Shift+";
  }
  if (chord.bAlt) {
    label += "Alt+";
  }
  // The layout's name ("`" rather than Grave), as the user sees it on the keyboard.
  label += InputManager::isStarted() ? InputManager::instance().getKeyDisplayName(chord.key)
                                     : String(InputKeyUtils::getName(chord.key));
  return label;
}

void
rebuildLabels(EditorCommand& command)
{
  command.shortcutLabel = makeChordLabel(command.shortcuts[0]);
  if (command.shortcuts[1].isValid()) {
    const String second = makeChordLabel(command.shortcuts[1]);
    command.shortcutLabel =
        command.shortcutLabel.empty() ? second : command.shortcutLabel + " or " + second;
  }
}

NODISCARD bool
isModifierKey(const InputKey key) noexcept
{
  switch (key) {
  case InputKey::LeftShift:
  case InputKey::RightShift:
  case InputKey::LeftControl:
  case InputKey::RightControl:
  case InputKey::LeftAlt:
  case InputKey::RightAlt:
  case InputKey::LeftSuper:
  case InputKey::RightSuper:
    return true;
  default:
    return false;
  }
}

const KeyChord&
getDefaultShortcut(const EditorCommand& command, const SIZE_T index) noexcept
{
  return index == 0 ? command.desc.shortcut : command.desc.secondShortcut;
}

void
saveUserShortcuts()
{
  ConfigFile config;
  for (const UniquePtr<EditorCommand>& command : getState().commands) {
    if (command->isDefault()) {
      continue;
    }
    // Both are written, so a cleared one stays cleared.
    config.setValue(kShortcutsSection, command->desc.id, command->shortcuts[0].toString());
    config.setValue(kShortcutsSection, command->desc.id + ".2",
                    command->shortcuts[1].toString());
  }
  if (!config.save(getShortcutsPath())) {
    CH_LOG_ERROR(EditorCommandsLog, "Could not save the keyboard shortcuts to {0}.",
                 getShortcutsPath());
  }
}
} // namespace

/*
 */
String
KeyChord::toString() const
{
  if (!isValid()) {
    return {};
  }
  String text;
  if (bControl) {
    text += "Ctrl+";
  }
  if (bShift) {
    text += "Shift+";
  }
  if (bAlt) {
    text += "Alt+";
  }
  text += InputKeyUtils::getName(key);
  return text;
}

/*
 */
bool
KeyChord::parse(const StringView text, KeyChord& outChord)
{
  outChord = KeyChord{};
  const String trimmed = StringUtils::trim(String(text));
  if (trimmed.empty()) {
    return true;
  }
  const Vector<String> parts = StringUtils::splitString(trimmed, '+');
  KeyChord chord;
  for (SIZE_T i = 0; i < parts.size(); ++i) {
    const String part = StringUtils::trim(parts[i]);
    if (i + 1 == parts.size()) {
      chord.key = InputKeyUtils::fromName(part);
    }
    else if (StringUtils::equalsIgnoreCase(part, "Ctrl")) {
      chord.bControl = true;
    }
    else if (StringUtils::equalsIgnoreCase(part, "Shift")) {
      chord.bShift = true;
    }
    else if (StringUtils::equalsIgnoreCase(part, "Alt")) {
      chord.bAlt = true;
    }
    else {
      return false;
    }
  }
  if (!chord.isValid() || !InputKeyUtils::isKeyboardOrMouseButton(chord.key)) {
    return false;
  }
  outChord = chord;
  return true;
}

/*
 */
bool
EditorCommand::isDefault() const noexcept
{
  return shortcuts[0] == desc.shortcut && shortcuts[1] == desc.secondShortcut;
}

/*
 */
EditorCommand&
EditorCommands::add(EditorCommandDesc desc)
{
  CommandsState& state = getState();
  CH_ASSERT(!find(desc.id) && "Two editor commands share an id.");
  UniquePtr<EditorCommand> command = chMakeUnique<EditorCommand>();
  command->desc = std::move(desc);
  command->shortcuts = {command->desc.shortcut, command->desc.secondShortcut};
  command->menuLabel = String(command->desc.icon) + "  " + command->desc.name;
  for (const EditorCommandContext context : kContextOrder) {
    if (command->desc.contexts.isSet(context)) {
      if (!command->contextLabel.empty()) {
        command->contextLabel += ", ";
      }
      command->contextLabel += getContextName(context);
    }
  }
  rebuildLabels(*command);
  state.commands.push_back(std::move(command));
  return *state.commands.back();
}

/*
 */
void
EditorCommands::loadUserShortcuts()
{
  ConfigFile config;
  if (!config.load(getShortcutsPath())) {
    return;
  }
  for (const UniquePtr<EditorCommand>& command : getState().commands) {
    for (SIZE_T i = 0; i < EditorCommand::MAX_SHORTCUTS; ++i) {
      const String key = i == 0 ? command->desc.id : command->desc.id + ".2";
      const String* value = config.getValue(kShortcutsSection, key);
      if (!value) {
        continue;
      }
      KeyChord chord;
      if (!KeyChord::parse(*value, chord)) {
        CH_LOG_WARNING(EditorCommandsLog, "{0}: '{1}' for {2} names no key; kept the default.",
                       getShortcutsPath(), *value, key);
        continue;
      }
      command->shortcuts[i] = chord;
    }
    rebuildLabels(*command);
  }
}

/*
 */
void
EditorCommands::shutDown()
{
  CommandsState& state = getState();
  state.capturing = nullptr;
  state.commands.clear();
}

/*
 */
EditorCommand*
EditorCommands::find(const StringView id)
{
  for (const UniquePtr<EditorCommand>& command : getState().commands) {
    if (command->desc.id == id) {
      return command.get();
    }
  }
  return nullptr;
}

/*
 */
const Vector<UniquePtr<EditorCommand>>&
EditorCommands::getAll()
{
  return getState().commands;
}

/*
 */
bool
EditorCommands::isEnabled(const EditorCommand& command)
{
  if (command.desc.flags.isSet(EditorCommandOption::OnlyWhilePlaying)
      && !EditorScene::isPlaying()) {
    return false;
  }
  return !command.desc.isEnabled || command.desc.isEnabled();
}

/*
 */
bool
EditorCommands::isChecked(const EditorCommand& command)
{
  return command.desc.isChecked && command.desc.isChecked();
}

/*
 */
bool
EditorCommands::execute(const EditorCommand& command)
{
  if (!command.desc.execute || !isEnabled(command)) {
    return false;
  }
  command.desc.execute();
  return true;
}

/*
 */
const ANSICHAR*
EditorCommands::getShortcutLabel(const StringView id)
{
  const EditorCommand* command = find(id);
  return command ? command->shortcutLabel.c_str() : "";
}

/*
 */
String
EditorCommands::getChordLabel(const KeyChord& chord)
{
  return makeChordLabel(chord);
}

/*
 */
bool
EditorCommands::menuItem(const StringView id, const bool bSelected)
{
  const EditorCommand* command = find(id);
  if (!command) {
    return false;
  }
  const bool bClicked =
      ImGui::MenuItem(command->menuLabel.c_str(), command->shortcutLabel.c_str(),
                      bSelected || isChecked(*command), isEnabled(*command));
  if (bClicked) {
    execute(*command);
  }
  return bClicked;
}

/*
 */
void
EditorCommands::beginFrame()
{
  getState().activeContexts = EditorCommandContext::Global;
}

/*
 */
void
EditorCommands::setContextActive(const EditorCommandContext context)
{
  getState().activeContexts.set(context);
}

/*
 */
bool
EditorCommands::handleKey(const KeyEvent& event)
{
  CommandsState& state = getState();
  if (event.bRepeat || isModifierKey(event.key)) {
    return false;
  }
  const KeyChord chord{.key = event.key,
                       .bControl = event.hasControl(),
                       .bShift = event.hasShift(),
                       .bAlt = event.hasAlt()};

  if (state.capturing) {
    if (!event.bDown) {
      return true;
    }
    if (event.key != InputKey::Escape || chord.bControl || chord.bShift || chord.bAlt) {
      setShortcut(*state.capturing, state.captureIndex, chord);
    }
    state.capturing = nullptr;
    return true;
  }

  const bool bTyping = ImGui::GetCurrentContext() && ImGui::GetIO().WantTextInput;
  for (const EditorCommandContext context : kContextOrder) {
    if (!state.activeContexts.isSet(context)) {
      continue;
    }
    for (const UniquePtr<EditorCommand>& command : state.commands) {
      const EditorCommandDesc& desc = command->desc;
      if (!desc.contexts.isSet(context)
          || desc.flags.isSet(EditorCommandOption::OnRelease) == event.bDown
          || (command->shortcuts[0] != chord && command->shortcuts[1] != chord)) {
        continue;
      }
      if (bTyping && !desc.flags.isSet(EditorCommandOption::WhileTyping)) {
        continue;
      }
      // A disabled command leaves the key to the next place (Escape stops Play once the
      // viewport has nothing to clear).
      if (execute(*command)) {
        return true;
      }
    }
  }
  return false;
}

/*
 */
void
EditorCommands::setShortcut(EditorCommand& command, const SIZE_T index, const KeyChord& chord)
{
  if (index >= EditorCommand::MAX_SHORTCUTS) {
    return;
  }
  command.shortcuts[index] = chord;
  rebuildLabels(command);
  saveUserShortcuts();
}

/*
 */
void
EditorCommands::resetShortcuts(EditorCommand& command)
{
  command.shortcuts = {command.desc.shortcut, command.desc.secondShortcut};
  rebuildLabels(command);
  saveUserShortcuts();
}

/*
 */
void
EditorCommands::resetAllShortcuts()
{
  for (const UniquePtr<EditorCommand>& command : getState().commands) {
    command->shortcuts = {command->desc.shortcut, command->desc.secondShortcut};
    rebuildLabels(*command);
  }
  saveUserShortcuts();
}

/*
 */
const EditorCommand*
EditorCommands::findConflict(const EditorCommand& command, const SIZE_T index)
{
  const KeyChord& chord = command.shortcuts[index];
  if (!chord.isValid()) {
    return nullptr;
  }
  const bool bOnRelease = command.desc.flags.isSet(EditorCommandOption::OnRelease);
  for (const UniquePtr<EditorCommand>& other : getState().commands) {
    if (other.get() == &command
        || other->desc.flags.isSet(EditorCommandOption::OnRelease) != bOnRelease
        || !(other->desc.contexts & command.desc.contexts)) {
      continue;
    }
    if (other->shortcuts[0] == chord || other->shortcuts[1] == chord) {
      return other.get();
    }
  }
  return nullptr;
}

/*
 */
void
EditorCommands::beginCapture(EditorCommand& command, const SIZE_T index)
{
  CommandsState& state = getState();
  state.capturing = &command;
  state.captureIndex = index;
}

/*
 */
void
EditorCommands::cancelCapture()
{
  getState().capturing = nullptr;
}

/*
 */
bool
EditorCommands::isCapturing(const EditorCommand& command, const SIZE_T index)
{
  const CommandsState& state = getState();
  return state.capturing == &command && state.captureIndex == index;
}

} // namespace chEngineSDK
