/************************************************************************/
/**
 * @file chProjectSettingsUI.cpp
 * @author AccelMR
 * @date 2026/10/22
 * @brief Window that edits the settings of the open project.
 */
/************************************************************************/
#include "chProjectSettingsUI.h"

#include "chAlgorithm.h"
#include "chAssetDragDrop.h"
#include "chAssetManager.h"
#include "chConfigFile.h"
#include "chConsoleVariable.h"
#include "chEngineConfig.h"
#include "chEditorNotifications.h"
#include "chEnginePaths.h"
#include "chFileSystem.h"
#include "chInputManager.h"
#include "chInspectorWidgetsUI.h"
#include "chLogger.h"
#include "chMath.h"
#include "chPackageRules.h"
#include "chProjectDescriptor.h"
#include "chSceneAsset.h"
#include "chStringUtils.h"

#include "imgui.h"

#include "../../Content/Fonts/IconsFontAwsome5.h"

namespace chEngineSDK {
CH_LOG_DECLARE_STATIC(ProjectSettingsLog, All);

namespace {
ConsoleVariable<bool> g_cvarShowProjectSettings("Editor.ShowProjectSettings",
                                                false,
                                                "Shows the Project Settings window.",
                                                "ShowProjectSettings");

// Size the window gets the first time it opens; ImGui remembers it after.
constexpr float kWindowWidth = 760.0f;
constexpr float kWindowHeight = 560.0f;
constexpr float kSectionListWidth = 150.0f;
constexpr float kTargetColumnWidth = 70.0f;
constexpr float kScaleColumnWidth = 70.0f;

constexpr ImVec4 kWarningColor(1.0f, 0.75f, 0.3f, 1.0f);
constexpr ImVec4 kErrorColor(1.0f, 0.4f, 0.4f, 1.0f);

constexpr uint32 kNone = ~0u;
constexpr StringView kNewActionName = "NewAction";

const ANSICHAR* const kSectionNames[] = {ICON_FA_INFO_CIRCLE "  General", ICON_FA_GAMEPAD "  Input",
                                         ICON_FA_BOX_OPEN "  Packaging",
                                         ICON_FA_SLIDERS_H "  Settings"};
static_assert(sizeof(kSectionNames) / sizeof(kSectionNames[0])
              == static_cast<SIZE_T>(ProjectSettingsSection::COUNT));

// The config files a project has, in the order the Settings section looks for a key in them.
constexpr const ANSICHAR* kConfigFiles[] = {"Engine", "Game", "Editor"};
constexpr uint32 kConfigFileCount = 3;
constexpr uint32 kEngineFile = 0;
constexpr uint32 kGameFile = 1;
constexpr uint32 kEditorFile = 2;
static_assert(sizeof(kConfigFiles) / sizeof(kConfigFiles[0]) == kConfigFileCount);

struct VariableEntry
{
  IConsoleVariable* variable = nullptr;
  // The part of the name before the dot, which is also its .ini section.
  String section;
  // Index into kConfigFiles of the file a change goes into.
  uint32 file = 0;
};

struct BindingEntry
{
  InputBinding binding;
  // The text of a key the file has but that does not parse, kept so saving does not drop it.
  String unreadText;
};

struct ActionEntry
{
  String name;
  InputActionType type = InputActionType::Button;
  String context;
  Vector<BindingEntry> bindings;
  // The same action in the InputManager, to show the keys the player changed.
  InputActionId id = InputManager::INVALID_ACTION;
};

struct SettingsState
{
  ProjectSettingsSection section = ProjectSettingsSection::General;
  bool bFocus = false;
  bool bLoaded = false;
  // Filters the section list and the rows of every section.
  ANSICHAR search[64] = "";

  // General: a copy of the project file, written when a field is left.
  ProjectDescriptor descriptor;
  ANSICHAR projectName[128] = "";
  ANSICHAR projectDescription[1024] = "";
  UUID startupScene = UUID::null();
  UUID loadingSceneId = UUID::null();

  // Settings: every console variable sorted by name, and what the project and the engine
  // files hold, read when the window is shown.
  Vector<VariableEntry> variables;
  ConfigFile projectFiles[kConfigFileCount];
  ConfigFile engineFiles[kConfigFileCount];
  // Rows the General section shows, as indices into variables.
  uint32 windowTitle = ~0u;
  uint32 loadingScene = ~0u;

  // What <Project>/Config/Input.ini holds, in its order; written whole after every change.
  Vector<ActionEntry> actions;
  // Every context the actions name, Default first, for the context combo.
  Vector<String> contexts;

  // The name field shows the text being typed only for the action that has it.
  uint32 nameEditAction = kNone;
  ANSICHAR nameBuffer[64] = "";
  ANSICHAR newContextBuffer[64] = "";
  ANSICHAR keySearchBuffer[64] = "";

  // A capture in flight: the binding it goes to and the key it answered with. The serial
  // tells the answer of the last capture apart from one that was replaced.
  uint32 captureAction = kNone;
  uint32 captureBinding = kNone;
  uint32 captureSerial = 0;
  InputKey capturedKey = InputKey::None;
  bool bCaptureAnswered = false;

  // Changes to the list itself wait until it is drawn.
  uint32 deleteAction = kNone;
  uint32 removeAction = kNone;
  uint32 removeBinding = kNone;

  // Reused for the keys the player changed, built only for actions that show them.
  String playerKeys;

  // Config/Package.ini, read when the window is shown and written at every change.
  PackageRules packageRules;
  // Every scene of the project, sorted, for the ticks.
  Vector<String> scenePaths;
  // How many assets each AlwaysInclude entry names, counted only when the list changes.
  Vector<uint32> entryAssetCounts;
  ANSICHAR newEntryBuffer[256] = "";
  uint32 removeEntry = kNone;
};

NODISCARD SettingsState&
getState()
{
  static SettingsState state;
  return state;
}

/*
 * True when the search is empty or the text holds it.
 */
NODISCARD bool
matchesSearch(const SettingsState& state, StringView text)
{
  return state.search[0] == '\0' ||
         StringUtils::containsIgnoreCase(text, StringView(state.search));
}

NODISCARD Path
getProjectBindingsPath()
{
  return EnginePaths::getProjectConfigDirectory().join(
      Path(String(InputManager::BINDINGS_FILE_NAME)));
}

NODISCARD Path
getPlayerBindingsPath()
{
  return EnginePaths::getConfigDirectory().join(Path(String(InputManager::BINDINGS_FILE_NAME)));
}

/*
 * Action and context names are read by scripts and written as Input.ini section names, so
 * they keep to letters, digits and underscores.
 */
NODISCARD bool
isValidName(StringView name)
{
  if (name.empty()) {
    return false;
  }
  for (const ANSICHAR character : name) {
    const bool bLetter =
        (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z');
    const bool bDigit = character >= '0' && character <= '9';
    if (!bLetter && !bDigit && character != '_') {
      return false;
    }
  }
  return true;
}

NODISCARD uint32
findActionEntry(const SettingsState& state, StringView name, uint32 ignored = kNone)
{
  for (uint32 i = 0; i < state.actions.size(); ++i) {
    if (i != ignored && StringUtils::equalsIgnoreCase(state.actions[i].name, name)) {
      return i;
    }
  }
  return kNone;
}

NODISCARD String
makeUniqueActionName(const SettingsState& state)
{
  String name(kNewActionName);
  ANSICHAR number[StringUtils::MAX_INTEGER_CHARS];
  for (uint32 suffix = 1; findActionEntry(state, name) != kNone; ++suffix) {
    name = kNewActionName;
    name += StringUtils::toChars(number, suffix);
  }
  return name;
}

void
rebuildContexts(SettingsState& state)
{
  state.contexts.clear();
  state.contexts.emplace_back(InputManager::DEFAULT_CONTEXT);
  for (const ActionEntry& action : state.actions) {
    bool bKnown = false;
    for (const String& context : state.contexts) {
      bKnown = bKnown || StringUtils::equalsIgnoreCase(context, action.context);
    }
    if (!bKnown) {
      state.contexts.push_back(action.context);
    }
  }
}

void
refreshActionIds(SettingsState& state)
{
  const InputManager& input = InputManager::instance();
  for (ActionEntry& action : state.actions) {
    action.id = input.findAction(action.name);
  }
}

/*
 * Only the project's own file: the engine's layer stays out, so nothing of it is copied
 * into the project when it is saved.
 */
void
loadActions(SettingsState& state)
{
  state.bLoaded = true;
  state.actions.clear();
  state.nameEditAction = kNone;

  ConfigFile file;
  file.load(getProjectBindingsPath());
  for (const ConfigFile::Section& section : file.getSections()) {
    if (section.name.empty()) {
      continue;
    }
    ActionEntry action;
    action.name = section.name;
    const String* typeText = file.getValue(section.name, "Type");
    if (!InputManager::parseActionType(typeText ? StringView(*typeText) : StringView(),
                                       action.type)) {
      CH_LOG_WARNING(ProjectSettingsLog,
                     "Input action {0}: unknown type \"{1}\"; shown as Button.", section.name,
                     *typeText);
    }
    const String* contextText = file.getValue(section.name, "Context");
    action.context = contextText && !contextText->empty()
                         ? *contextText
                         : String(InputManager::DEFAULT_CONTEXT);

    if (const String* keysText = file.getValue(section.name, "Keys")) {
      StringView keys = *keysText;
      while (!keys.empty()) {
        const SIZE_T comma = keys.find(',');
        const StringView item = StringUtils::trimView(keys.substr(0, comma));
        keys = comma == StringView::npos ? StringView() : keys.substr(comma + 1);
        if (item.empty()) {
          continue;
        }
        BindingEntry entry;
        if (!InputManager::parseBinding(item, entry.binding)) {
          entry.unreadText = item;
        }
        action.bindings.push_back(std::move(entry));
      }
    }
    state.actions.push_back(std::move(action));
  }

  rebuildContexts(state);
  refreshActionIds(state);
}

/*
 * Writes the whole file again (its comments are lost) and loads the actions from every
 * layer, so the change reaches the game at once, also during Play.
 */
void
saveActions(SettingsState& state)
{
  ConfigFile file;
  String keys;
  for (const ActionEntry& action : state.actions) {
    keys.clear();
    for (const BindingEntry& entry : action.bindings) {
      // A row whose key was never picked has nothing to write yet.
      if (entry.unreadText.empty() && entry.binding.key == InputKey::None) {
        continue;
      }
      if (!keys.empty()) {
        keys += ", ";
      }
      keys += entry.unreadText.empty() ? InputManager::bindingToString(entry.binding, action.type)
                                       : entry.unreadText;
    }
    file.setValue(action.name, "Type", InputManager::getActionTypeName(action.type));
    file.setValue(action.name, "Keys", keys);
    if (!StringUtils::equalsIgnoreCase(action.context, InputManager::DEFAULT_CONTEXT)) {
      file.setValue(action.name, "Context", action.context);
    }
  }

  const Path path = getProjectBindingsPath();
  if (!file.save(path)) {
    CH_LOG_ERROR(ProjectSettingsLog, "Could not save the input actions to {0}.", path);
    return;
  }
  InputManager::instance().loadBindings();
  rebuildContexts(state);
  refreshActionIds(state);
}

/*
 * Removes the keys the player saved for one action, or for all of them when the name is
 * empty, from /Saved/Config/Input.ini.
 */
void
clearPlayerBindings(SettingsState& state, StringView actionName)
{
  ConfigFile kept;
  if (!actionName.empty()) {
    ConfigFile saved;
    saved.load(getPlayerBindingsPath());
    for (const ConfigFile::Section& section : saved.getSections()) {
      if (StringUtils::equalsIgnoreCase(section.name, actionName)) {
        continue;
      }
      for (const ConfigFile::Entry& entry : section.entries) {
        kept.setValue(section.name, entry.key, entry.value);
      }
    }
  }

  const Path path = getPlayerBindingsPath();
  if (!kept.save(path)) {
    CH_LOG_ERROR(ProjectSettingsLog, "Could not save the player's input bindings to {0}.",
                 path);
    return;
  }
  InputManager::instance().loadBindings();
  refreshActionIds(state);
}

NODISCARD bool
hasPlayerBindings(const InputManager& input, InputActionId id)
{
  if (id == InputManager::INVALID_ACTION) {
    return false;
  }
  const Span<const InputBinding> current = input.getBindings(id);
  const Span<const InputBinding> defaults = input.getDefaultBindings(id);
  if (current.size() != defaults.size()) {
    return true;
  }
  for (SIZE_T i = 0; i < current.size(); ++i) {
    if (current[i] != defaults[i]) {
      return true;
    }
  }
  return false;
}

/*
 * After a change of type or key, moves targets whose meaning is clear (a button needs
 * none, an Axis1D action only has X); the rest is left for the user and shown in red.
 */
void
fixTarget(InputBinding& binding, InputActionType type)
{
  const InputKeyType keyType = InputKeyUtils::getType(binding.key);
  if (type == InputActionType::Button
      || (type == InputActionType::Axis2D && keyType == InputKeyType::Axis2D)) {
    binding.target = InputAxisTarget::None;
  }
  else if (type == InputActionType::Axis1D) {
    if (binding.target == InputAxisTarget::PositiveY) {
      binding.target = InputAxisTarget::PositiveX;
    }
    else if (binding.target == InputAxisTarget::NegativeY) {
      binding.target = InputAxisTarget::NegativeX;
    }
  }
}

void
cancelCapture(SettingsState& state)
{
  if (state.captureAction != kNone && !state.bCaptureAnswered && InputManager::isStarted()) {
    InputManager::instance().cancelKeyCapture();
  }
  state.captureAction = kNone;
  state.captureBinding = kNone;
  state.bCaptureAnswered = false;
}

void
startCapture(SettingsState& state, uint32 actionIndex, uint32 bindingIndex)
{
  state.captureAction = actionIndex;
  state.captureBinding = bindingIndex;
  state.bCaptureAnswered = false;
  const uint32 serial = ++state.captureSerial;
  InputManager::instance().captureNextKey([serial](InputKey key) {
    SettingsState& current = getState();
    if (current.captureSerial == serial && current.captureAction != kNone) {
      current.capturedKey = key;
      current.bCaptureAnswered = true;
    }
  });
}

/*
 * Runs after the list is drawn, so the capture button stays disabled on the frame the key
 * arrives and that key cannot press it again.
 */
void
applyCapturedKey(SettingsState& state)
{
  if (state.captureAction == kNone) {
    return;
  }
  if (!state.bCaptureAnswered) {
    // Cancelled by someone else, such as Stop resetting the game state.
    if (!InputManager::instance().isCapturingKey()) {
      cancelCapture(state);
    }
    return;
  }

  const uint32 actionIndex = state.captureAction;
  const uint32 bindingIndex = state.captureBinding;
  const InputKey key = state.capturedKey;
  state.captureAction = kNone;
  state.captureBinding = kNone;
  state.bCaptureAnswered = false;
  if (key == InputKey::Escape || actionIndex >= state.actions.size()
      || bindingIndex >= state.actions[actionIndex].bindings.size()) {
    return;
  }
  ActionEntry& action = state.actions[actionIndex];
  BindingEntry& entry = action.bindings[bindingIndex];
  entry.unreadText.clear();
  entry.binding.key = key;
  fixTarget(entry.binding, action.type);
  saveActions(state);
}

void
renderKeyCombo(SettingsState& state, ActionEntry& action, BindingEntry& entry)
{
  const InputKey current = entry.binding.key;
  // Key names are views into a table, not terminated strings.
  ANSICHAR label[64];
  StringUtils::copyToBuffer(
      label, current == InputKey::None ? StringView("Pick a key") : InputKeyUtils::getName(current));

  ImGui::SetNextItemWidth(-FLT_MIN);
  if (!ImGui::BeginCombo("##key", label, ImGuiComboFlags_HeightLarge)) {
    return;
  }
  if (ImGui::IsWindowAppearing()) {
    state.keySearchBuffer[0] = '\0';
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::InputTextWithHint("##search", ICON_FA_SEARCH "  Search", state.keySearchBuffer,
                           sizeof(state.keySearchBuffer));
  const StringView search(state.keySearchBuffer);

  InputDevice lastDevice = InputDevice::None;
  for (uint32 i = 1; i < InputKeyUtils::KEY_COUNT; ++i) {
    const InputKey key = static_cast<InputKey>(i);
    const StringView name = InputKeyUtils::getName(key);
    if (!search.empty() && !StringUtils::containsIgnoreCase(name, search)) {
      continue;
    }
    const InputDevice device = InputKeyUtils::getDevice(key);
    if (search.empty() && device != lastDevice) {
      lastDevice = device;
      ImGui::SeparatorText(device == InputDevice::Keyboard ? "Keyboard"
                           : device == InputDevice::Mouse  ? "Mouse"
                                                           : "Gamepad");
    }
    ImGui::PushID(static_cast<int32>(i));
    StringUtils::copyToBuffer(label, name);
    if (ImGui::Selectable(label, key == current)) {
      entry.unreadText.clear();
      entry.binding.key = key;
      fixTarget(entry.binding, action.type);
      saveActions(state);
    }
    ImGui::PopID();
  }
  ImGui::EndCombo();
}

void
renderTargetCombo(SettingsState& state, const ActionEntry& action, BindingEntry& entry)
{
  const InputKeyType keyType = InputKeyUtils::getType(entry.binding.key);
  if (action.type == InputActionType::Button
      || (action.type == InputActionType::Axis2D && keyType == InputKeyType::Axis2D)) {
    ImGui::TextDisabled("-");
    return;
  }

  struct TargetChoice
  {
    InputAxisTarget target;
    const ANSICHAR* label;
  };
  constexpr TargetChoice kAxis1DChoices[] = {{InputAxisTarget::PositiveX, "+"},
                                             {InputAxisTarget::NegativeX, "-"}};
  constexpr TargetChoice kAxis2DChoices[] = {{InputAxisTarget::PositiveX, "+X"},
                                             {InputAxisTarget::NegativeX, "-X"},
                                             {InputAxisTarget::PositiveY, "+Y"},
                                             {InputAxisTarget::NegativeY, "-Y"}};
  const bool bAxis1D = action.type == InputActionType::Axis1D;
  const Span<const TargetChoice> choices = bAxis1D ? Span<const TargetChoice>(kAxis1DChoices)
                                                   : Span<const TargetChoice>(kAxis2DChoices);

  // An Axis1D binding without a target goes up, like "+".
  const InputAxisTarget shown = bAxis1D && entry.binding.target == InputAxisTarget::None
                                    ? InputAxisTarget::PositiveX
                                    : entry.binding.target;
  const ANSICHAR* preview = "Pick";
  for (const TargetChoice& choice : choices) {
    if (choice.target == shown) {
      preview = choice.label;
    }
  }

  ImGui::SetNextItemWidth(-FLT_MIN);
  if (ImGui::BeginCombo("##target", preview)) {
    for (const TargetChoice& choice : choices) {
      if (ImGui::Selectable(choice.label, choice.target == shown)) {
        entry.binding.target = choice.target;
        saveActions(state);
      }
    }
    ImGui::EndCombo();
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Where the key puts its value in the action.");
  }
}

void
renderBindingRow(SettingsState& state, uint32 actionIndex, uint32 bindingIndex)
{
  ActionEntry& action = state.actions[actionIndex];
  BindingEntry& entry = action.bindings[bindingIndex];
  ImGui::PushID(static_cast<int32>(bindingIndex));
  ImGui::TableNextRow();

  ImGui::TableNextColumn();
  if (!entry.unreadText.empty()) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(kErrorColor, ICON_FA_EXCLAMATION_TRIANGLE "  %s",
                       entry.unreadText.c_str());
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("This key cannot be read; it is kept as written. Pick a key to "
                        "replace it.");
    }
    ImGui::TableNextColumn();
    ImGui::TableNextColumn();
  }
  else {
    const bool bValid = InputManager::isBindingValid(entry.binding, action.type);
    if (!bValid) {
      ImGui::PushStyleColor(ImGuiCol_Text, kErrorColor);
    }
    renderKeyCombo(state, action, entry);
    if (!bValid) {
      ImGui::PopStyleColor();
      if (ImGui::IsItemHovered() && entry.binding.key != InputKey::None) {
        ImGui::SetTooltip("This key does not fit the action's type: a button or one-axis key "
                          "in an Axis2D action needs a target, and a 2D key only fits an "
                          "Axis2D action. The game skips it.");
      }
    }

    ImGui::TableNextColumn();
    renderTargetCombo(state, action, entry);

    ImGui::TableNextColumn();
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::DragFloat("##scale", &entry.binding.scale, 0.01f, 0.0f, 0.0f, "x%.3g");
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      saveActions(state);
    }
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("Multiplies the key's value.");
    }
  }

  ImGui::TableNextColumn();
  const bool bCapturing =
      state.captureAction == actionIndex && state.captureBinding == bindingIndex;
  ImGui::BeginDisabled(bCapturing);
  if (ImGui::SmallButton(bCapturing ? ICON_FA_KEYBOARD "  Press a key..." : ICON_FA_KEYBOARD)) {
    cancelCapture(state);
    startCapture(state, actionIndex, bindingIndex);
  }
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip(bCapturing ? "Press the key, mouse button or gamepad button to use. "
                                   "Esc cancels."
                                 : "Use the next key pressed.");
  }
  ImGui::SameLine();
  if (ImGui::SmallButton(ICON_FA_TRASH)) {
    state.removeAction = actionIndex;
    state.removeBinding = bindingIndex;
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Remove this key.");
  }
  ImGui::PopID();
}

void
renderNameField(SettingsState& state, uint32 actionIndex)
{
  ActionEntry& action = state.actions[actionIndex];
  ANSICHAR shownName[64];
  ANSICHAR* buffer = shownName;
  if (state.nameEditAction == actionIndex) {
    buffer = state.nameBuffer;
  }
  else {
    StringUtils::copyToBuffer(shownName, action.name);
  }

  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::InputText("##name", buffer, sizeof(shownName));
  if (ImGui::IsItemActivated()) {
    state.nameEditAction = actionIndex;
    StringUtils::copyToBuffer(state.nameBuffer, action.name);
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Letters, digits and _. Scripts that look the action up by name must "
                      "use the new name.");
  }
  if (!ImGui::IsItemDeactivated()) {
    return;
  }

  state.nameEditAction = kNone;
  const StringView name = StringUtils::trimView(StringView(state.nameBuffer));
  if (name == action.name) {
    return;
  }
  if (!isValidName(name)) {
    CH_LOG_WARNING(ProjectSettingsLog,
                   "\"{0}\" cannot name an input action: use letters, digits and _.", name);
    return;
  }
  if (findActionEntry(state, name, actionIndex) != kNone) {
    CH_LOG_WARNING(ProjectSettingsLog, "There is already an input action named {0}.", name);
    return;
  }
  action.name = name;
  saveActions(state);
}

void
renderContextCombo(SettingsState& state, ActionEntry& action)
{
  ImGui::SetNextItemWidth(-FLT_MIN);
  if (!ImGui::BeginCombo("##context", action.context.c_str())) {
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("Game code turns contexts on and off; an action reads as up while "
                        "its context is off.");
    }
    return;
  }
  if (ImGui::IsWindowAppearing()) {
    state.newContextBuffer[0] = '\0';
  }
  for (const String& context : state.contexts) {
    if (ImGui::Selectable(context.c_str(),
                          StringUtils::equalsIgnoreCase(context, action.context))) {
      action.context = context;
      saveActions(state);
      break;
    }
  }
  ImGui::Separator();
  ImGui::SetNextItemWidth(-FLT_MIN);
  if (ImGui::InputTextWithHint("##newContext", "New context (Enter)", state.newContextBuffer,
                               sizeof(state.newContextBuffer),
                               ImGuiInputTextFlags_EnterReturnsTrue)) {
    const StringView name = StringUtils::trimView(StringView(state.newContextBuffer));
    if (isValidName(name)) {
      action.context = name;
      saveActions(state);
      ImGui::CloseCurrentPopup();
    }
    else {
      CH_LOG_WARNING(ProjectSettingsLog,
                     "\"{0}\" cannot name an input context: use letters, digits and _.", name);
    }
  }
  ImGui::EndCombo();
}

void
renderAction(SettingsState& state, const InputManager& input, uint32 actionIndex)
{
  ActionEntry& action = state.actions[actionIndex];
  ImGui::PushID(static_cast<int32>(actionIndex));

  const bool bOpen = ImGui::TreeNodeEx("##action",
                                       ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_DefaultOpen
                                           | ImGuiTreeNodeFlags_SpanAvailWidth,
                                       "%s  (%s)", action.name.c_str(),
                                       InputManager::getActionTypeName(action.type).data());
  if (ImGui::BeginPopupContextItem("##actionMenu")) {
    if (ImGui::MenuItem(ICON_FA_TRASH "  Delete Action")) {
      state.deleteAction = actionIndex;
    }
    ImGui::EndPopup();
  }
  if (!bOpen) {
    ImGui::PopID();
    return;
  }

  InspectorWidgetsUI::label("Name");
  renderNameField(state, actionIndex);

  InspectorWidgetsUI::label("Type");
  if (ImGui::BeginCombo("##type", InputManager::getActionTypeName(action.type).data())) {
    constexpr InputActionType kTypes[] = {InputActionType::Button, InputActionType::Axis1D,
                                          InputActionType::Axis2D};
    for (const InputActionType type : kTypes) {
      if (ImGui::Selectable(InputManager::getActionTypeName(type).data(), type == action.type)) {
        action.type = type;
        for (BindingEntry& entry : action.bindings) {
          fixTarget(entry.binding, type);
        }
        saveActions(state);
      }
    }
    ImGui::EndCombo();
  }

  InspectorWidgetsUI::label("Context");
  renderContextCombo(state, action);

  if (hasPlayerBindings(input, action.id)) {
    state.playerKeys.clear();
    for (const InputBinding& binding : input.getBindings(action.id)) {
      if (!state.playerKeys.empty()) {
        state.playerKeys += ", ";
      }
      state.playerKeys += InputManager::bindingToString(binding, action.type);
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(kWarningColor, ICON_FA_EXCLAMATION_TRIANGLE "  Changed by the player to: %s",
                       state.playerKeys.empty() ? "(no keys)" : state.playerKeys.c_str());
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("Saved in Saved/Config/Input.ini (a rebinding menu, or a script that "
                        "saved its bindings). These keys win over the ones below.");
    }
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear")) {
      clearPlayerBindings(state, action.name);
    }
  }

  constexpr ImGuiTableFlags kKeyTableFlags =
      ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH;
  if (ImGui::BeginTable("##keys", 4, kKeyTableFlags)) {
    ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Target", ImGuiTableColumnFlags_WidthFixed, kTargetColumnWidth);
    ImGui::TableSetupColumn("Scale", ImGuiTableColumnFlags_WidthFixed, kScaleColumnWidth);
    ImGui::TableSetupColumn("##buttons", ImGuiTableColumnFlags_WidthFixed);
    for (uint32 i = 0; i < action.bindings.size(); ++i) {
      renderBindingRow(state, actionIndex, i);
    }
    ImGui::EndTable();
  }
  if (action.bindings.empty()) {
    ImGui::TextDisabled("No keys.");
  }
  if (ImGui::Button(ICON_FA_PLUS "  Add Key")) {
    action.bindings.push_back(BindingEntry{});
    cancelCapture(state);
    startCapture(state, actionIndex, static_cast<uint32>(action.bindings.size() - 1));
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Adds a key and waits for it to be pressed (Esc to pick it from the "
                      "list instead).");
  }

  ImGui::TreePop();
  ImGui::PopID();
}

/*
 * Structural changes run after the list is drawn; they move indices, so a capture in flight
 * is dropped.
 */
void
applyPendingChanges(SettingsState& state)
{
  if (state.deleteAction != kNone) {
    const uint32 index = state.deleteAction;
    state.deleteAction = kNone;
    if (index < state.actions.size()) {
      cancelCapture(state);
      state.nameEditAction = kNone;
      state.actions.erase(state.actions.begin() + index);
      saveActions(state);
    }
  }
  if (state.removeAction != kNone) {
    const uint32 actionIndex = state.removeAction;
    const uint32 bindingIndex = state.removeBinding;
    state.removeAction = kNone;
    state.removeBinding = kNone;
    if (actionIndex < state.actions.size()
        && bindingIndex < state.actions[actionIndex].bindings.size()) {
      cancelCapture(state);
      Vector<BindingEntry>& bindings = state.actions[actionIndex].bindings;
      bindings.erase(bindings.begin() + bindingIndex);
      saveActions(state);
    }
  }
}

void
renderInputSection(SettingsState& state)
{
  const InputManager& input = InputManager::instance();

  ImGui::TextWrapped("The actions of this project and their keys, saved in Config/Input.ini "
                     "at every change. Scripts read them with Input.findAction(name).");
  if (ImGui::Button(ICON_FA_PLUS "  Add Action")) {
    ActionEntry action;
    action.name = makeUniqueActionName(state);
    action.context = InputManager::DEFAULT_CONTEXT;
    state.actions.push_back(std::move(action));
    saveActions(state);
  }
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_SYNC "  Reload")) {
    cancelCapture(state);
    loadActions(state);
  }
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("Reads Config/Input.ini again, after it was changed outside the "
                      "editor.");
  }

  uint32 playerChanges = 0;
  for (const ActionEntry& action : state.actions) {
    playerChanges += hasPlayerBindings(input, action.id) ? 1 : 0;
  }
  if (playerChanges > 0) {
    ImGui::TextColored(kWarningColor,
                       ICON_FA_EXCLAMATION_TRIANGLE "  The player changed the keys of %u "
                                                    "action(s); those win in Play.",
                       playerChanges);
    ImGui::SameLine();
    if (ImGui::SmallButton("Clear All")) {
      clearPlayerBindings(state, StringView());
    }
  }
  ImGui::Separator();

  if (state.actions.empty()) {
    ImGui::TextDisabled("No input actions yet.");
  }
  for (uint32 i = 0; i < state.actions.size(); ++i) {
    if (matchesSearch(state, state.actions[i].name)) {
      renderAction(state, input, i);
    }
  }

  applyPendingChanges(state);
  applyCapturedKey(state);
}

NODISCARD Path
getPackageRulesPath()
{
  return EnginePaths::getProjectConfigDirectory().join(Path(String(PackageRules::FILE_NAME)));
}

/*
 * Walks every asset once per entry, so it runs only when the list changes.
 */
void
countEntryAssets(SettingsState& state)
{
  const Vector<SPtr<IAsset>> assets = AssetManager::instance().getAllAssets();
  state.entryAssetCounts.assign(state.packageRules.alwaysInclude.size(), 0);
  for (SIZE_T i = 0; i < state.packageRules.alwaysInclude.size(); ++i) {
    const String& entry = state.packageRules.alwaysInclude[i];
    for (const SPtr<IAsset>& asset : assets) {
      if (PackageRules::matches(entry, PackageRules::getAssetPath(*asset))) {
        ++state.entryAssetCounts[i];
      }
    }
  }
}

void
loadPackaging(SettingsState& state)
{
  state.packageRules = PackageRules::load(getPackageRulesPath());
  state.scenePaths.clear();
  for (const SPtr<IAsset>& asset : AssetManager::instance().getAllAssets()) {
    if (asset->isTypeOf<SceneAsset>()) {
      state.scenePaths.push_back(PackageRules::getAssetPath(*asset));
    }
  }
  Algorithm::sort(state.scenePaths);
  countEntryAssets(state);
}

void
savePackaging(SettingsState& state)
{
  if (!state.packageRules.save(getPackageRulesPath())) {
    CH_LOG_ERROR(ProjectSettingsLog, "Could not write {0}", getPackageRulesPath());
  }
  countEntryAssets(state);
}

/*
 * Entries are virtual paths without a trailing '/'; one already listed is not added again.
 */
void
addAlwaysIncluded(SettingsState& state, StringView path)
{
  String entry = StringUtils::trim(String(path));
  while (entry.size() > 1 && entry.back() == '/') {
    entry.pop_back();
  }
  if (entry.empty() || entry.front() != '/' ||
      Algorithm::contains(state.packageRules.alwaysInclude, entry)) {
    return;
  }
  state.packageRules.alwaysInclude.push_back(std::move(entry));
  savePackaging(state);
}

void
renderPackagedScenes(SettingsState& state)
{
  ImGui::SeparatorText("Scenes");
  const String* startup = EngineConfig::getFile("Game").getValue("Game", "StartupScene");
  ImGui::TextDisabled("The startup scene (Game.ini, or the one picked in File > Package "
                      "Project) always goes in.");
  if (state.scenePaths.empty()) {
    ImGui::TextDisabled("The project has no scenes yet.");
  }
  Vector<String>& scenes = state.packageRules.scenes;
  for (const String& path : state.scenePaths) {
    if (!matchesSearch(state, path)) {
      continue;
    }
    const bool bStartup = startup && *startup == path;
    bool bChecked = bStartup || Algorithm::contains(scenes, path);
    ImGui::BeginDisabled(bStartup);
    if (ImGui::Checkbox(path.c_str(), &bChecked)) {
      if (bChecked) {
        scenes.push_back(path);
      }
      else {
        Algorithm::removeFirst(scenes, path);
      }
      savePackaging(state);
    }
    ImGui::EndDisabled();
    if (bStartup) {
      ImGui::SameLine();
      ImGui::TextDisabled("(startup)");
    }
  }
}

void
renderAlwaysIncluded(SettingsState& state)
{
  ImGui::SeparatorText("Always include");
  ImGui::TextWrapped("Folders or assets that go in even when no scene uses them, for what "
                     "code names only by text, such as Scene.instantiate(\"/Game/Enemies/"
                     "Orc\"). Drop folders or assets from the Content Browser into the list.");

  const Vector<String>& entries = state.packageRules.alwaysInclude;
  const float rows = static_cast<float>(Math::max(entries.size(), SIZE_T(3)));
  if (ImGui::BeginChild("##AlwaysInclude",
                        ImVec2(0.0f, rows * ImGui::GetFrameHeightWithSpacing() +
                                         ImGui::GetStyle().WindowPadding.y * 2.0f),
                        ImGuiChildFlags_Borders)) {
    if (entries.empty()) {
      ImGui::TextDisabled("Nothing yet.");
    }
    for (uint32 i = 0; i < entries.size(); ++i) {
      ImGui::PushID(static_cast<int32>(i));
      if (ImGui::SmallButton(ICON_FA_TRASH)) {
        state.removeEntry = i;
      }
      ImGui::SetItemTooltip("Remove from the list");
      ImGui::SameLine();
      const uint32 count = i < state.entryAssetCounts.size() ? state.entryAssetCounts[i] : 0;
      if (count == 0) {
        ImGui::TextColored(kErrorColor, "%s", entries[i].c_str());
        ImGui::SetItemTooltip("Names no asset: it was moved, renamed or deleted.");
      }
      else {
        ImGui::TextUnformatted(entries[i].c_str());
        ImGui::SameLine();
        ImGui::TextDisabled(count == 1 ? "(1 asset)" : "(%u assets)", count);
      }
      ImGui::PopID();
    }
  }
  ImGui::EndChild();
  if (ImGui::BeginDragDropTarget()) {
    String folder;
    if (AssetDragDrop::acceptFolder(folder)) {
      addAlwaysIncluded(state, folder);
    }
    else if (const SPtr<IAsset> asset = AssetDragDrop::acceptAnyAsset()) {
      addAlwaysIncluded(state, PackageRules::getAssetPath(*asset));
    }
    ImGui::EndDragDropTarget();
  }

  ImGui::SetNextItemWidth(-ImGui::CalcTextSize("Add").x - ImGui::GetStyle().FramePadding.x * 2.0f -
                          ImGui::GetStyle().ItemSpacing.x);
  const bool bEnter = ImGui::InputTextWithHint("##NewEntry", "/Game/Folder or /Game/Asset",
                                               state.newEntryBuffer,
                                               sizeof(state.newEntryBuffer),
                                               ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::SameLine();
  if (ImGui::Button("Add") || bEnter) {
    addAlwaysIncluded(state, state.newEntryBuffer);
    state.newEntryBuffer[0] = '\0';
  }

  if (state.removeEntry != kNone) {
    if (state.removeEntry < entries.size()) {
      state.packageRules.alwaysInclude.erase(state.packageRules.alwaysInclude.begin() +
                                             state.removeEntry);
      savePackaging(state);
    }
    state.removeEntry = kNone;
  }
}

void
renderPackagingSection(SettingsState& state)
{
  ImGui::TextWrapped("What a package of this project holds, saved in Config/Package.ini at "
                     "every change. Each scene and asset goes in with everything it uses.");
  ImGui::SameLine();
  if (ImGui::SmallButton(ICON_FA_SYNC "  Reload")) {
    loadPackaging(state);
  }
  ImGui::SetItemTooltip("Reads Config/Package.ini and the scene list again.");
  renderPackagedScenes(state);
  renderAlwaysIncluded(state);
}

NODISCARD Path
getProjectConfigPath(uint32 file)
{
  return EnginePaths::getProjectConfigDirectory().join(Path(String(kConfigFiles[file]) + ".ini"));
}

/*
 * Sets (or with a null value removes) one key of an .ini file and keeps everything else as it
 * was: comments, order and line endings. ConfigFile::save would drop the comments the
 * shipped files explain every setting with.
 */
bool
writeIniValue(const Path& path, StringView section, StringView key, const String* value)
{
  String text;
  if (FileSystem::isFile(path)) {
    const Vector<uint8> bytes = FileSystem::fastRead(path);
    text.assign(bytes.begin(), bytes.end());
  }
  const bool bCrlf = text.find("\r\n") != String::npos;
  Vector<String> lines;
  SIZE_T start = 0;
  while (start < text.size()) {
    SIZE_T end = text.find('\n', start);
    if (end == String::npos) {
      end = text.size();
    }
    String line = text.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    lines.push_back(std::move(line));
    start = end + 1;
  }

  String newLine;
  if (value) {
    newLine = String(key) + "=";
    const bool bQuote = !value->empty() && (value->front() == ' ' || value->back() == ' ' ||
                                            value->front() == '"');
    newLine += bQuote ? "\"" + *value + "\"" : *value;
  }

  SIZE_T sectionLine = lines.size();
  SIZE_T sectionEnd = lines.size();
  SIZE_T keyLine = lines.size();
  for (SIZE_T i = 0; i < lines.size(); ++i) {
    const StringView trimmed = StringUtils::trimView(lines[i]);
    if (trimmed.size() >= 2 && trimmed.front() == '[' && trimmed.back() == ']') {
      if (sectionLine != lines.size()) {
        sectionEnd = i;
        break;
      }
      if (StringUtils::equalsIgnoreCase(trimmed.substr(1, trimmed.size() - 2), section)) {
        sectionLine = i;
      }
      continue;
    }
    if (sectionLine == lines.size() || trimmed.empty() || trimmed.front() == ';' ||
        trimmed.front() == '#') {
      continue;
    }
    const SIZE_T equals = trimmed.find('=');
    if (equals != StringView::npos &&
        StringUtils::equalsIgnoreCase(StringUtils::trimView(trimmed.substr(0, equals)), key)) {
      keyLine = i;
    }
  }

  if (keyLine != lines.size()) {
    if (value) {
      lines[keyLine] = newLine;
    }
    else {
      lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(keyLine));
    }
  }
  else if (value) {
    if (sectionLine == lines.size()) {
      if (!lines.empty() && !lines.back().empty()) {
        lines.emplace_back();
      }
      lines.push_back("[" + String(section) + "]");
      lines.push_back(newLine);
    }
    else {
      // After the section's last line that is not blank, so the blank line before the next
      // section stays.
      SIZE_T insertAt = sectionEnd;
      while (insertAt > sectionLine + 1 && StringUtils::trimView(lines[insertAt - 1]).empty()) {
        --insertAt;
      }
      lines.insert(lines.begin() + static_cast<std::ptrdiff_t>(insertAt), newLine);
    }
  }
  else {
    return true;
  }

  const ANSICHAR* lineEnd = bCrlf ? "\r\n" : "\n";
  String output;
  for (SIZE_T i = 0; i < lines.size(); ++i) {
    if (i + 1 == lines.size() && lines[i].empty()) {
      break;
    }
    output += lines[i];
    output += lineEnd;
  }
  CH_PARAMETER_UNUSED(FileSystem::createDirectories(path.getDirectory()));
  SPtr<DataStream> stream = FileSystem::createAndOpenFile(path);
  if (!stream) {
    CH_LOG_ERROR(ProjectSettingsLog, "Could not write {0}", path);
    return false;
  }
  const SIZE_T written = stream->write(output.data(), output.size());
  stream->close();
  return written == output.size();
}

/*
 * The section and key part of a setting name: "Renderer.SSAO" is [Renderer] SSAO.
 */
void
splitVariableName(StringView name, StringView& outSection, StringView& outKey)
{
  const SIZE_T dot = name.find('.');
  outSection = dot == StringView::npos ? StringView() : name.substr(0, dot);
  outKey = dot == StringView::npos ? name : name.substr(dot + 1);
}

/*
 * The "Section.Key" names a shipped file lists, set or commented out, so a setting goes into
 * the file the engine documents it in.
 */
void
collectListedKeys(const Path& path, UnorderedSet<String>& outKeys)
{
  if (!FileSystem::isFile(path)) {
    return;
  }
  const Vector<uint8> bytes = FileSystem::fastRead(path);
  const StringView text(reinterpret_cast<const ANSICHAR*>(bytes.data()), bytes.size());
  String section;
  SIZE_T start = 0;
  while (start < text.size()) {
    SIZE_T end = text.find('\n', start);
    if (end == StringView::npos) {
      end = text.size();
    }
    StringView line = StringUtils::trimView(text.substr(start, end - start));
    start = end + 1;
    if (line.size() >= 2 && line.front() == '[' && line.back() == ']') {
      section = String(line.substr(1, line.size() - 2));
      continue;
    }
    while (!line.empty() && (line.front() == ';' || line.front() == '#')) {
      line = StringUtils::trimView(line.substr(1));
    }
    const SIZE_T equals = line.find('=');
    if (equals == StringView::npos || section.empty()) {
      continue;
    }
    outKeys.insert(StringUtils::toLower(section + "." +
                                        String(StringUtils::trimView(line.substr(0, equals)))));
  }
}

/*
 * Reads the project's files and lists every console variable with the file it goes into:
 * the one the project already sets it in, else the one the shipped defaults list it in,
 * else Editor.ini for Editor.*, Game.ini for Game.*, Engine.ini for the rest.
 */
void
loadSettings(SettingsState& state)
{
  const Path engineFiles[kConfigFileCount] = {Path("/Engine/Config/Engine.ini"),
                                              Path("/Engine/Config/Game.ini"),
                                              Path("/Editor/Config/Editor.ini")};
  UnorderedSet<String> listedKeys[kConfigFileCount];
  for (uint32 file = 0; file < kConfigFileCount; ++file) {
    state.projectFiles[file].clear();
    state.engineFiles[file].clear();
    const Path projectPath = getProjectConfigPath(file);
    if (FileSystem::isFile(projectPath)) {
      CH_PARAMETER_UNUSED(state.projectFiles[file].load(projectPath));
    }
    if (FileSystem::isFile(engineFiles[file])) {
      CH_PARAMETER_UNUSED(state.engineFiles[file].load(engineFiles[file]));
    }
    collectListedKeys(engineFiles[file], listedKeys[file]);
  }

  state.variables.clear();
  for (IConsoleVariable* variable : ConsoleVariables::getAll()) {
    VariableEntry entry;
    entry.variable = variable;
    StringView section;
    StringView key;
    splitVariableName(variable->getName(), section, key);
    entry.section = section;
    const String lowerName = StringUtils::toLower(variable->getName());
    entry.file = kConfigFileCount;
    for (uint32 file = 0; file < kConfigFileCount && entry.file == kConfigFileCount; ++file) {
      if (state.projectFiles[file].getValue(section, key)) {
        entry.file = file;
      }
    }
    for (uint32 file = 0; file < kConfigFileCount && entry.file == kConfigFileCount; ++file) {
      if (listedKeys[file].contains(lowerName)) {
        entry.file = file;
      }
    }
    if (entry.file == kConfigFileCount) {
      entry.file = section == "Editor" ? kEditorFile
                   : section == "Game" ? kGameFile
                                       : kEngineFile;
    }
    state.variables.push_back(std::move(entry));
  }
  Algorithm::sort(state.variables, [](const VariableEntry& a, const VariableEntry& b) {
    return StringUtils::compareIgnoreCase(a.variable->getName(), b.variable->getName()) < 0;
  });

  // Rows of the General section, found once instead of by name every frame.
  state.windowTitle = kNone;
  state.loadingScene = kNone;
  for (uint32 i = 0; i < state.variables.size(); ++i) {
    const String& name = state.variables[i].variable->getName();
    if (name == "Window.Title") {
      state.windowTitle = i;
    }
    else if (name == "Game.LoadingScene") {
      state.loadingScene = i;
    }
  }
}

NODISCARD bool
isSetByProject(const SettingsState& state, const VariableEntry& entry)
{
  StringView section;
  StringView key;
  splitVariableName(entry.variable->getName(), section, key);
  return state.projectFiles[entry.file].getValue(section, key) != nullptr;
}

const ANSICHAR*
getSourceName(ConsoleVariableSource source)
{
  switch (source) {
    case ConsoleVariableSource::Default:
      return "the engine's default";
    case ConsoleVariableSource::EngineConfig:
      return "the engine's config files";
    case ConsoleVariableSource::ProjectConfig:
      return "the project";
    case ConsoleVariableSource::UserConfig:
      return "your Saved/Config files";
    case ConsoleVariableSource::CommandLine:
      return "the command line";
    case ConsoleVariableSource::Code:
      return "code";
    case ConsoleVariableSource::Console:
      return "the editor or the console";
  }
  return "";
}

/*
 * Writes the value into the project's file and gives it to the setting, which keeps it only
 * when nothing above the project set it.
 */
void
applyVariableText(SettingsState& state, VariableEntry& entry, const String& text)
{
  IConsoleVariable& variable = *entry.variable;
  StringView section;
  StringView key;
  splitVariableName(variable.getName(), section, key);
  if (!writeIniValue(getProjectConfigPath(entry.file), section, key, &text)) {
    return;
  }
  state.projectFiles[entry.file].setValue(section, key, text);
  CH_PARAMETER_UNUSED(variable.setFromString(text, ConsoleVariableSource::ProjectConfig));
  if (variable.requiresRestart()) {
    EditorNotifications::notifyBrief(NotificationLevel::Info, variable.getName(),
                                     "Applies at the next start.");
  }
}

/*
 * Takes the key out of the project's file and gives the setting what the engine's file or
 * the code holds, unless a source above the project set it.
 */
void
resetVariable(SettingsState& state, VariableEntry& entry)
{
  IConsoleVariable& variable = *entry.variable;
  StringView section;
  StringView key;
  splitVariableName(variable.getName(), section, key);
  const Path path = getProjectConfigPath(entry.file);
  if (!writeIniValue(path, section, key, nullptr)) {
    return;
  }
  state.projectFiles[entry.file].clear();
  if (FileSystem::isFile(path)) {
    CH_PARAMETER_UNUSED(state.projectFiles[entry.file].load(path));
  }
  if (variable.getSource() > ConsoleVariableSource::ProjectConfig) {
    return;
  }
  if (const String* engineValue = state.engineFiles[entry.file].getValue(section, key)) {
    CH_PARAMETER_UNUSED(
        variable.replaceFromString(*engineValue, ConsoleVariableSource::EngineConfig));
  }
  else {
    CH_PARAMETER_UNUSED(
        variable.replaceFromString(variable.defaultToString(), ConsoleVariableSource::Default));
  }
}

/*
 * One setting as a row: the key in the label column (colored when the project sets it), a
 * widget for its type, and a reset button when the project sets it. A setting a source above
 * the project holds is shown but not edited, since the project's value would not show.
 */
void
renderVariableRow(SettingsState& state, VariableEntry& entry, const ANSICHAR* label)
{
  IConsoleVariable& variable = *entry.variable;
  ImGui::PushID(&variable);
  const bool bSetByProject = isSetByProject(state, entry);
  const bool bOverridden = variable.getSource() > ConsoleVariableSource::ProjectConfig;
  if (bSetByProject) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_CheckMark));
  }
  InspectorWidgetsUI::label(label, variable.getHelp().c_str());
  if (bSetByProject) {
    ImGui::PopStyleColor();
  }
  if (ImGui::BeginItemTooltip()) {
    ImGui::Text("%s (%s)", variable.getName().c_str(), variable.getTypeName().data());
    ImGui::TextUnformatted(variable.getHelp().c_str());
    ImGui::TextDisabled("Goes into Config/%s.ini. Set by %s.", kConfigFiles[entry.file],
                        getSourceName(variable.getSource()));
    if (variable.requiresRestart()) {
      ImGui::TextDisabled("Read only when the engine starts.");
    }
    ImGui::EndTooltip();
  }

  const float buttonWidth = ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x;
  ImGui::SetNextItemWidth(Math::max(ImGui::GetContentRegionAvail().x - buttonWidth, 1.0f));
  ImGui::BeginDisabled(bOverridden);
  const StringView type = variable.getTypeName();
  if (type == "bool") {
    auto& typed = static_cast<ConsoleVariable<bool>&>(variable);
    bool bValue = typed.get();
    if (ImGui::Checkbox("##value", &bValue)) {
      applyVariableText(state, entry, bValue ? "true" : "false");
    }
  }
  else if (type == "int") {
    auto& typed = static_cast<ConsoleVariable<int32>&>(variable);
    int32 value = typed.get();
    if (ImGui::DragInt("##value", &value, 0.2f)) {
      CH_PARAMETER_UNUSED(typed.set(value, ConsoleVariableSource::ProjectConfig));
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      applyVariableText(state, entry, typed.toString());
    }
  }
  else if (type == "float") {
    auto& typed = static_cast<ConsoleVariable<float>&>(variable);
    float value = typed.get();
    if (ImGui::DragFloat("##value", &value, 0.01f, 0.0f, 0.0f, "%g")) {
      CH_PARAMETER_UNUSED(typed.set(value, ConsoleVariableSource::ProjectConfig));
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      applyVariableText(state, entry, typed.toString());
    }
  }
  else {
    auto& typed = static_cast<ConsoleVariable<String>&>(variable);
    ANSICHAR buffer[256];
    StringUtils::copyToBuffer(buffer, typed.get());
    ImGui::InputText("##value", buffer, sizeof(buffer));
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      applyVariableText(state, entry, String(buffer));
    }
  }
  ImGui::EndDisabled();
  if (bOverridden && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
    ImGui::SetTooltip("Set by %s, which wins over the project; change it there.",
                      getSourceName(variable.getSource()));
  }

  ImGui::SameLine();
  if (bSetByProject) {
    if (InspectorWidgetsUI::iconButton(ICON_FA_UNDO, "Take it out of the project's file")) {
      resetVariable(state, entry);
    }
  }
  else {
    ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
  }
  ImGui::PopID();
}

/*
 * Every console variable grouped by the part of its name before the dot.
 */
void
renderSettingsSection(SettingsState& state)
{
  ImGui::TextWrapped("Every setting of the engine and the loaded plugins. A change goes into "
                     "the project's Config folder; colored names are set there. Settings the "
                     "command line or your Saved/Config files set win over the project and "
                     "cannot be edited here.");
  if (ImGui::SmallButton(ICON_FA_SYNC "  Reload")) {
    loadSettings(state);
  }
  ImGui::SetItemTooltip("Reads the project's Config files again.");
  ImGui::Separator();

  const bool bSearching = state.search[0] != '\0';
  SIZE_T shown = 0;
  SIZE_T groupStart = 0;
  while (groupStart < state.variables.size()) {
    const String& section = state.variables[groupStart].section;
    SIZE_T groupEnd = groupStart + 1;
    while (groupEnd < state.variables.size() &&
           StringUtils::equalsIgnoreCase(state.variables[groupEnd].section, section)) {
      ++groupEnd;
    }
    SIZE_T matches = 0;
    for (SIZE_T i = groupStart; i < groupEnd; ++i) {
      const IConsoleVariable& variable = *state.variables[i].variable;
      if (matchesSearch(state, variable.getName()) || matchesSearch(state, variable.getHelp())) {
        ++matches;
      }
    }
    if (matches > 0) {
      shown += matches;
      if (bSearching) {
        ImGui::SetNextItemOpen(true);
      }
      const ANSICHAR* sectionName = section.empty() ? "Other" : section.c_str();
      if (ImGui::CollapsingHeader(sectionName)) {
        for (SIZE_T i = groupStart; i < groupEnd; ++i) {
          VariableEntry& entry = state.variables[i];
          const IConsoleVariable& variable = *entry.variable;
          if (!matchesSearch(state, variable.getName()) &&
              !matchesSearch(state, variable.getHelp())) {
            continue;
          }
          StringView sectionPart;
          StringView key;
          splitVariableName(variable.getName(), sectionPart, key);
          // The key part is a tail of the name, so its text ends with the name's '\0'.
          renderVariableRow(state, entry, key.data());
        }
      }
    }
    groupStart = groupEnd;
  }
  if (shown == 0) {
    ImGui::TextDisabled("No setting matches.");
  }
}

/*
 * The text a project file gives a key, or empty.
 */
NODISCARD StringView
getProjectValue(const SettingsState& state, uint32 file, StringView section, StringView key)
{
  const String* value = state.projectFiles[file].getValue(section, key);
  return value ? StringView(*value) : StringView();
}

/*
 * The UUID of the scene a path names, looked up when the General section loads and after a
 * change, since findScene walks every asset.
 */
NODISCARD UUID
findSceneId(StringView path)
{
  if (path.empty() || !AssetManager::isStarted()) {
    return UUID::null();
  }
  const SPtr<SceneAsset> scene = AssetManager::instance().findScene(path);
  return scene ? scene->getUUID() : UUID::null();
}

void
loadGeneral(SettingsState& state)
{
  state.descriptor = EnginePaths::getProjectDescriptor();
  StringUtils::copyToBuffer(state.projectName, state.descriptor.name);
  StringUtils::copyToBuffer(state.projectDescription, state.descriptor.description);
  state.startupScene = findSceneId(getProjectValue(state, kGameFile, "Game", "StartupScene"));
  state.loadingSceneId = state.loadingScene != kNone
                             ? findSceneId(static_cast<const ConsoleVariable<String>*>(
                                               state.variables[state.loadingScene].variable)
                                               ->get())
                             : UUID::null();
}

NODISCARD String
getScenePath(const UUID& sceneId)
{
  const SPtr<IAsset> scene = sceneId.isNull() ? nullptr : AssetManager::instance().getAsset(sceneId);
  return scene ? PackageRules::getAssetPath(*scene) : String();
}

void
saveDescriptor(SettingsState& state)
{
  if (!state.descriptor.save(EnginePaths::getProjectFile())) {
    CH_LOG_ERROR(ProjectSettingsLog, "Could not write {0}", EnginePaths::getProjectFile());
  }
}

/*
 * The project file and the scenes and title the game starts with.
 */
void
renderGeneralSection(SettingsState& state)
{
  ImGui::SeparatorText("Project");
  if (matchesSearch(state, "Name")) {
    InspectorWidgetsUI::label("Name",
                              "Shown in the project browser and given to packages by default. "
                              "The .chproject file keeps its own name.");
    ImGui::InputText("##ProjectName", state.projectName, sizeof(state.projectName));
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      const StringView name = StringUtils::trimView(StringView(state.projectName));
      if (ProjectDescriptor::isValidName(name)) {
        state.descriptor.name = name;
        saveDescriptor(state);
      }
      else {
        EditorNotifications::notify(NotificationLevel::Warning, "Invalid project name",
                                    "It cannot hold / \\ : * ? \" < > | or end with a dot "
                                    "or a space.");
        StringUtils::copyToBuffer(state.projectName, state.descriptor.name);
      }
    }
  }
  if (matchesSearch(state, "Description")) {
    InspectorWidgetsUI::label("Description");
    ImGui::InputTextMultiline("##ProjectDescription", state.projectDescription,
                              sizeof(state.projectDescription),
                              ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * 3.5f));
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      state.descriptor.description = state.projectDescription;
      saveDescriptor(state);
    }
  }
  if (matchesSearch(state, "Engine Version")) {
    InspectorWidgetsUI::valueRowText("Engine Version", state.descriptor.engineVersion,
                                     "The engine that wrote the project file last.");
  }

  ImGui::SeparatorText("Game");
  static const UUID kSceneTypes[] = {AssetTypeTraits<SceneAsset>::getTypeId()};
  if (matchesSearch(state, "Startup Scene")) {
    if (InspectorWidgetsUI::assetSlot({.label = "Startup Scene",
                                       .typeIds = kSceneTypes,
                                       .noneText = "None (/Game/Maps/Main)",
                                       .missingText = "Missing scene",
                                       .tooltip = "The map the game opens first (Game.ini "
                                                  "[Game] StartupScene). The editor opens it "
                                                  "too while you have not saved another."},
                                      state.startupScene)) {
      const String path = getScenePath(state.startupScene);
      CH_PARAMETER_UNUSED(writeIniValue(getProjectConfigPath(kGameFile), "Game",
                                        "StartupScene", path.empty() ? nullptr : &path));
      state.projectFiles[kGameFile].clear();
      CH_PARAMETER_UNUSED(state.projectFiles[kGameFile].load(getProjectConfigPath(kGameFile)));
    }
  }
  if (state.loadingScene != kNone && matchesSearch(state, "Loading Scene")) {
    VariableEntry& entry = state.variables[state.loadingScene];
    if (InspectorWidgetsUI::assetSlot({.label = "Loading Scene",
                                       .typeIds = kSceneTypes,
                                       .noneText = "None (the old map stays until the new one "
                                                   "is in)",
                                       .missingText = "Missing scene",
                                       .tooltip = entry.variable->getHelp().c_str()},
                                      state.loadingSceneId)) {
      if (state.loadingSceneId.isNull()) {
        resetVariable(state, entry);
      }
      else {
        applyVariableText(state, entry, getScenePath(state.loadingSceneId));
      }
    }
  }
  if (state.windowTitle != kNone && matchesSearch(state, "Window Title")) {
    renderVariableRow(state, state.variables[state.windowTitle], "Window Title");
  }
}

/*
 * Whether a section shows anything for the search, so the list can hide the ones that do not.
 */
NODISCARD bool
sectionHasMatches(const SettingsState& state, ProjectSettingsSection section)
{
  if (state.search[0] == '\0') {
    return true;
  }
  switch (section) {
    case ProjectSettingsSection::General:
      for (const ANSICHAR* label : {"Name", "Description", "Engine Version", "Startup Scene",
                                    "Loading Scene", "Window Title"}) {
        if (matchesSearch(state, label)) {
          return true;
        }
      }
      return false;
    case ProjectSettingsSection::Input:
      return Algorithm::containsIf(state.actions, [&state](const ActionEntry& action) {
        return matchesSearch(state, action.name);
      });
    case ProjectSettingsSection::Packaging:
      return Algorithm::containsIf(state.scenePaths,
                                   [&state](const String& path) {
                                     return matchesSearch(state, path);
                                   }) ||
             Algorithm::containsIf(state.packageRules.alwaysInclude,
                                   [&state](const String& entry) {
                                     return matchesSearch(state, entry);
                                   });
    case ProjectSettingsSection::Settings:
      return Algorithm::containsIf(state.variables, [&state](const VariableEntry& entry) {
        return matchesSearch(state, entry.variable->getName()) ||
               matchesSearch(state, entry.variable->getHelp());
      });
    case ProjectSettingsSection::COUNT:
      break;
  }
  return false;
}
} // namespace

/*
 */
void
ProjectSettingsUI::render()
{
  SettingsState& state = getState();
  if (!g_cvarShowProjectSettings.get()) {
    return;
  }
  if (!state.bLoaded) {
    loadActions(state);
    loadPackaging(state);
    loadSettings(state);
    loadGeneral(state);
  }

  ImGui::SetNextWindowSize(ImVec2(kWindowWidth, kWindowHeight), ImGuiCond_FirstUseEver);
  if (state.bFocus) {
    state.bFocus = false;
    ImGui::SetNextWindowFocus();
  }
  bool bVisible = true;
  if (ImGui::Begin(ICON_FA_COGS "  Project Settings###ProjectSettings", &bVisible)) {
    if (ImGui::BeginChild("##sections", ImVec2(kSectionListWidth, 0.0f),
                          ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX)) {
      ImGui::SetNextItemWidth(-FLT_MIN);
      ImGui::InputTextWithHint("##search", ICON_FA_SEARCH "  Search", state.search,
                               sizeof(state.search));
      ImGui::SetItemTooltip("Filters the sections and their rows: action names, scenes, and "
                            "setting names or help");
      bool bCurrentShown = false;
      ProjectSettingsSection firstShown = ProjectSettingsSection::COUNT;
      for (uint32 i = 0; i < static_cast<uint32>(ProjectSettingsSection::COUNT); ++i) {
        const ProjectSettingsSection section = static_cast<ProjectSettingsSection>(i);
        if (!sectionHasMatches(state, section)) {
          continue;
        }
        if (firstShown == ProjectSettingsSection::COUNT) {
          firstShown = section;
        }
        bCurrentShown |= state.section == section;
        if (ImGui::Selectable(kSectionNames[i], state.section == section)) {
          state.section = section;
        }
      }
      if (firstShown == ProjectSettingsSection::COUNT) {
        ImGui::TextDisabled("Nothing matches.");
      }
      // A search that empties the shown section moves to the first one with matches.
      else if (!bCurrentShown) {
        state.section = firstShown;
      }
    }
    ImGui::EndChild();

    ImGui::SameLine();
    if (ImGui::BeginChild("##section")) {
      switch (state.section) {
      case ProjectSettingsSection::General:
        renderGeneralSection(state);
        break;
      case ProjectSettingsSection::Input:
        renderInputSection(state);
        break;
      case ProjectSettingsSection::Packaging:
        renderPackagingSection(state);
        break;
      case ProjectSettingsSection::Settings:
        renderSettingsSection(state);
        break;
      default:
        break;
      }
    }
    ImGui::EndChild();
  }
  ImGui::End();

  if (!bVisible) {
    setWindowVisible(false);
  }
}

/*
 */
bool
ProjectSettingsUI::isWindowVisible()
{
  return g_cvarShowProjectSettings.get();
}

/*
 */
void
ProjectSettingsUI::setWindowVisible(bool bVisible)
{
  SettingsState& state = getState();
  if (bVisible) {
    state.bLoaded = false;
    state.bFocus = true;
  }
  else {
    cancelCapture(state);
  }
  g_cvarShowProjectSettings.set(bVisible, ConsoleVariableSource::Console);
  EngineConfig::setUserValue("Editor", "Editor", "ShowProjectSettings",
                             bVisible ? "true" : "false");
}

/*
 */
void
ProjectSettingsUI::showSection(ProjectSettingsSection section)
{
  getState().section = section;
  setWindowVisible(true);
}

/*
 */
void
ProjectSettingsUI::shutDown()
{
  SettingsState& state = getState();
  cancelCapture(state);
  state.actions.clear();
  state.contexts.clear();
  state.bLoaded = false;
}

} // namespace chEngineSDK
