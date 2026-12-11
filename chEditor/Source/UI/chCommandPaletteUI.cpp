/************************************************************************/
/**
 * @file chCommandPaletteUI.cpp
 * @author AccelMR
 * @date 2026/12/10
 * @brief Search box that finds and runs anything in the editor from the keyboard.
 */
/************************************************************************/
#include "chCommandPaletteUI.h"

#include "../../Content/Fonts/IconsFontAwsome5.h"
#include "chAlgorithm.h"
#include "chAssetManager.h"
#include "chConsoleVariable.h"
#include "chContentAssetUI.h"
#include "chEditorCommands.h"
#include "chEditorScene.h"
#include "chEditorSelection.h"
#include "chEngineConfig.h"
#include "chGameObject.h"
#include "chMath.h"
#include "chScene.h"
#include "chStringUtils.h"
#include "chUIHelpers.h"
#include "chUUID.h"
#include "imgui.h"

#if USING(CH_CONSOLE)
#include "chConsole.h"
#endif // USING(CH_CONSOLE)

namespace chEngineSDK {
namespace {
ConfigDataKey g_dataRecent("CommandPalette.Recent",
                            "What the command palette picked last, newest first.");

constexpr SIZE_T kMaxRecent = 20;
constexpr SIZE_T kMaxEntries = 1000;
constexpr int32 kVisibleRows = 12;
constexpr const ANSICHAR* kRecentSection = "CommandPalette";
constexpr const ANSICHAR* kRecentKey = "Recent";

enum class EntryKind : uint8 { Command, Asset, Object, ConsoleCommand, Setting, ConsoleLine };

enum class SearchMode : uint8 {
  // Assets and scene objects.
  Default,
  Commands,
  Objects,
  Console
};

struct PaletteEntry {
  EntryKind kind = EntryKind::Command;
  int32 score = 0;
  const ANSICHAR* icon = "";
  String label{};
  String detail{};
  const EditorCommand* command = nullptr;
  UUID id = UUID::null();
};

struct RecentPick {
  EntryKind kind = EntryKind::Command;
  // Command id or console name; assets and objects use the UUID.
  String name{};
  UUID id = UUID::null();
};

struct PaletteState {
  bool bOpen = false;
  bool bJustOpened = false;
  bool bRecentLoaded = false;
  bool bScrollToSelected = false;
  ANSICHAR text[256] = {};
  // Text the field takes on its next frame (Tab completion).
  String pendingText;
  bool bHasPendingText = false;
  bool bNeedsRebuild = false;
  SearchMode mode = SearchMode::Default;
  String pattern;
  Vector<PaletteEntry> entries;
  int32 selected = 0;
  Vector<RecentPick> recent;
};

PaletteState&
getState()
{
  static PaletteState state;
  return state;
}

constexpr ANSICHAR
toLower(const ANSICHAR character) noexcept
{
  return character >= 'A' && character <= 'Z' ? static_cast<ANSICHAR>(character + 32)
                                              : character;
}

constexpr bool
isUpper(const ANSICHAR character) noexcept
{
  return character >= 'A' && character <= 'Z';
}

constexpr bool
isLetterOrDigit(const ANSICHAR character) noexcept
{
  return (character >= 'a' && character <= 'z') || isUpper(character)
         || (character >= '0' && character <= '9');
}

bool
isWordStart(const StringView text, const SIZE_T index) noexcept
{
  if (index == 0) {
    return true;
  }
  const ANSICHAR previous = text[index - 1];
  const ANSICHAR current = text[index];
  return !isLetterOrDigit(previous)
         || (isUpper(current) && !isUpper(previous) && isLetterOrDigit(previous));
}

/*
 * -1 when the pattern's letters (lower case, no spaces) do not all come in order in the
 * text. Higher for letters at word starts and next to each other, a little lower for long
 * texts, so "svas" finds "Save Scene As" and "ss" puts "Scene Settings" above "Glass".
 */
int32
fuzzyScore(const StringView text, const StringView pattern) noexcept
{
  if (pattern.empty()) {
    return 0;
  }
  int32 score = 0;
  SIZE_T matched = 0;
  SIZE_T last = 0;
  for (SIZE_T i = 0; i < text.size() && matched < pattern.size(); ++i) {
    if (toLower(text[i]) != pattern[matched]) {
      continue;
    }
    int32 points = 1;
    if (isWordStart(text, i)) {
      points += i == 0 ? 10 : 8;
    }
    if (matched > 0 && last + 1 == i) {
      points += 5;
    }
    score += points;
    last = i;
    ++matched;
  }
  if (matched < pattern.size()) {
    return -1;
  }
  return score - static_cast<int32>(text.size() / 8);
}

void
loadRecent(PaletteState& state)
{
  state.bRecentLoaded = true;
  const String* value = EngineConfig::getFile("Editor").getValue(kRecentSection, kRecentKey);
  if (!value) {
    return;
  }
  for (const String& item : StringUtils::splitString(*value, ',')) {
    const String text = StringUtils::trim(item);
    if (text.size() < 3 || text[1] != ':') {
      continue;
    }
    RecentPick pick;
    const StringView rest = StringView(text).substr(2);
    switch (text[0]) {
    case 'c':
      pick.kind = EntryKind::Command;
      pick.name = String(rest);
      break;
    case 'k':
      pick.kind = EntryKind::ConsoleCommand;
      pick.name = String(rest);
      break;
    case 'a':
    case 'o':
      pick.kind = text[0] == 'a' ? EntryKind::Asset : EntryKind::Object;
      if (!UUID::fromString(rest, pick.id)) {
        continue;
      }
      break;
    default:
      continue;
    }
    state.recent.push_back(std::move(pick));
    if (state.recent.size() >= kMaxRecent) {
      break;
    }
  }
}

void
saveRecent(const PaletteState& state)
{
  String value;
  for (const RecentPick& pick : state.recent) {
    if (!value.empty()) {
      value += ",";
    }
    switch (pick.kind) {
    case EntryKind::Command:
      value += "c:" + pick.name;
      break;
    case EntryKind::Asset:
      value += "a:" + pick.id.toString();
      break;
    case EntryKind::Object:
      value += "o:" + pick.id.toString();
      break;
    default:
      value += "k:" + pick.name;
      break;
    }
  }
  CH_PARAMETER_UNUSED(EngineConfig::setUserValue("Editor", kRecentSection, kRecentKey, value));
}

bool
isSamePick(const RecentPick& pick, const PaletteEntry& entry)
{
  switch (entry.kind) {
  case EntryKind::Command:
    return pick.kind == EntryKind::Command && pick.name == entry.command->desc.id;
  case EntryKind::Asset:
  case EntryKind::Object:
    return pick.kind == entry.kind && pick.id == entry.id;
  case EntryKind::ConsoleCommand:
  case EntryKind::Setting:
    return pick.kind == EntryKind::ConsoleCommand && pick.name == entry.label;
  default:
    return false;
  }
}

void
addRecent(PaletteState& state, const PaletteEntry& entry)
{
  if (entry.kind == EntryKind::ConsoleLine) {
    return;
  }
  Algorithm::removeAllIf(state.recent,
                         [&entry](const RecentPick& pick) { return isSamePick(pick, entry); });
  RecentPick pick;
  pick.kind = entry.kind == EntryKind::Setting ? EntryKind::ConsoleCommand : entry.kind;
  pick.id = entry.id;
  if (entry.kind == EntryKind::Command) {
    pick.name = entry.command->desc.id;
  }
  else if (entry.kind != EntryKind::Asset && entry.kind != EntryKind::Object) {
    pick.name = entry.label;
  }
  state.recent.insert(state.recent.begin(), std::move(pick));
  if (state.recent.size() > kMaxRecent) {
    state.recent.resize(kMaxRecent);
  }
  saveRecent(state);
}

void
addEntry(PaletteState& state, PaletteEntry&& entry)
{
  if (state.entries.size() < kMaxEntries * 4) {
    state.entries.push_back(std::move(entry));
  }
}

void
addCommands(PaletteState& state)
{
  for (const UniquePtr<EditorCommand>& command : EditorCommands::getAll()) {
    const EditorCommandDesc& desc = command->desc;
    const int32 score =
        Math::max(fuzzyScore(desc.name, state.pattern),
                  fuzzyScore(desc.category + " " + desc.name, state.pattern) - 4);
    if (score < 0) {
      continue;
    }
    addEntry(state, PaletteEntry{.kind = EntryKind::Command,
                                 .score = score,
                                 .icon = desc.icon,
                                 .label = desc.name,
                                 .detail = desc.category,
                                 .command = command.get()});
  }
}

void
addAssets(PaletteState& state)
{
  if (!AssetManager::isStarted()) {
    return;
  }
  for (const SPtr<IAsset>& asset : AssetManager::instance().getAllAssets()) {
    const StringView name = asset->getName();
    int32 score = fuzzyScore(name, state.pattern);
    if (score < 0 && !state.pattern.empty()) {
      // A folder name typed first ("maps main") also finds it, ranked lower.
      const int32 pathScore =
          fuzzyScore(String(asset->getAssetPath()) + "/" + String(name), state.pattern);
      score = pathScore < 0 ? -1 : pathScore / 2;
    }
    if (score < 0) {
      continue;
    }
    addEntry(state,
             PaletteEntry{.kind = EntryKind::Asset,
                          .score = score,
                          .icon = chUIHelpers::UIHelpers::getIconFromAssetType(asset).icon,
                          .label = String(name),
                          .detail = String(asset->getAssetPath()),
                          .id = asset->getUUID()});
  }
}

void
addObject(PaletteState& state, const GameObject& object)
{
  const int32 score = fuzzyScore(object.getName(), state.pattern);
  if (score >= 0) {
    const GameObject* parent = object.getParent();
    addEntry(state, PaletteEntry{.kind = EntryKind::Object,
                                 .score = score,
                                 .icon = ICON_FA_CUBE,
                                 .label = object.getName(),
                                 .detail = parent ? "in " + parent->getName() : "Scene object",
                                 .id = object.getUUID()});
  }
  for (const SPtr<GameObject>& child : object.getChildren()) {
    addObject(state, *child);
  }
}

void
addObjects(PaletteState& state)
{
  if (const SPtr<Scene>& scene = EditorScene::getScene()) {
    for (const SPtr<GameObject>& root : scene->getRootGameObjects()) {
      addObject(state, *root);
    }
  }
}

#if USING(CH_CONSOLE)
void
addConsole(PaletteState& state, const StringView line)
{
  // Arguments typed: the line runs as it is.
  if (line.find(' ') != StringView::npos) {
    addEntry(state, PaletteEntry{.kind = EntryKind::ConsoleLine,
                                 .score = 0,
                                 .icon = ICON_FA_TERMINAL,
                                 .label = String(line),
                                 .detail = "Run in the console"});
    return;
  }
  for (const ConsoleCommand* command : Console::getCommands()) {
    const int32 score = fuzzyScore(command->getName(), state.pattern);
    if (score < 0) {
      continue;
    }
    String detail = command->getUsage();
    if (!command->getHelp().empty()) {
      detail += detail.empty() ? command->getHelp() : "   " + command->getHelp();
    }
    addEntry(state, PaletteEntry{.kind = EntryKind::ConsoleCommand,
                                 .score = score,
                                 .icon = ICON_FA_TERMINAL,
                                 .label = command->getName(),
                                 .detail = std::move(detail)});
  }
  for (const IConsoleVariable* variable : ConsoleVariables::getAll()) {
    const int32 score = fuzzyScore(variable->getName(), state.pattern);
    if (score < 0) {
      continue;
    }
    addEntry(state, PaletteEntry{.kind = EntryKind::Setting,
                                 .score = score,
                                 .icon = ICON_FA_SLIDERS_H,
                                 .label = variable->getName(),
                                 .detail = "= " + variable->toString() + "   "
                                           + variable->getHelp()});
  }
}
#endif // USING(CH_CONSOLE)

void
rebuild(PaletteState& state)
{
  StringView text = state.text;
  state.mode = SearchMode::Default;
  if (!text.empty()) {
    switch (text[0]) {
    case '>':
      state.mode = SearchMode::Commands;
      break;
    case '@':
      state.mode = SearchMode::Objects;
      break;
    case ':':
      state.mode = SearchMode::Console;
      break;
    default:
      break;
    }
    if (state.mode != SearchMode::Default) {
      text.remove_prefix(1);
    }
  }
  while (!text.empty() && text.front() == ' ') {
    text.remove_prefix(1);
  }

  state.pattern.clear();
  for (const ANSICHAR character : text) {
    if (character != ' ') {
      state.pattern += toLower(character);
    }
  }

  state.entries.clear();
  switch (state.mode) {
  case SearchMode::Commands:
    addCommands(state);
    break;
  case SearchMode::Objects:
    addObjects(state);
    break;
  case SearchMode::Console:
#if USING(CH_CONSOLE)
    addConsole(state, text);
#endif // USING(CH_CONSOLE)
    break;
  default:
    addAssets(state);
    addObjects(state);
    break;
  }

  // Recent picks first on an empty field, and a small push when typing.
  const bool bEmpty = state.pattern.empty();
  for (PaletteEntry& entry : state.entries) {
    for (SIZE_T i = 0; i < state.recent.size(); ++i) {
      if (isSamePick(state.recent[i], entry)) {
        entry.score +=
            bEmpty ? 10000 - static_cast<int32>(i) * 10 : static_cast<int32>(kMaxRecent - i);
        break;
      }
    }
  }
  Algorithm::sort(state.entries, [](const PaletteEntry& a, const PaletteEntry& b) {
    if (a.score != b.score) {
      return a.score > b.score;
    }
    return StringUtils::compareIgnoreCase(a.label, b.label) < 0;
  });
  if (state.entries.size() > kMaxEntries) {
    state.entries.resize(kMaxEntries);
  }
  state.selected = 0;
  state.bScrollToSelected = true;
}

bool
canRun(const PaletteEntry& entry)
{
  return entry.kind != EntryKind::Command || EditorCommands::isEnabled(*entry.command);
}

void
run(PaletteState& state, const PaletteEntry& entry)
{
  if (!canRun(entry)) {
    return;
  }
  state.bOpen = false;
  addRecent(state, entry);
  switch (entry.kind) {
  case EntryKind::Command:
    EditorCommands::execute(*entry.command);
    break;
  case EntryKind::Asset:
    if (AssetManager::isStarted()) {
      if (const SPtr<IAsset> asset = AssetManager::instance().getAsset(entry.id)) {
        ContentAssetUI::openAsset(asset);
      }
    }
    break;
  case EntryKind::Object:
    if (const SPtr<Scene>& scene = EditorScene::getScene()) {
      if (const SPtr<GameObject> object = scene->findGameObject(entry.id)) {
        EditorSelection::setSelectedGameObject(object);
        if (const EditorCommand* frame = EditorCommands::find("Viewport.Frame")) {
          EditorCommands::execute(*frame);
        }
      }
    }
    break;
  default:
#if USING(CH_CONSOLE)
    CH_PARAMETER_UNUSED(Console::execute(entry.label));
#endif // USING(CH_CONSOLE)
    break;
  }
}

/*
 * Tab on a console entry: its name and a space, ready for the arguments.
 */
void
completeSelected(PaletteState& state)
{
  if (state.mode != SearchMode::Console || state.entries.empty()) {
    return;
  }
  const PaletteEntry& entry = state.entries[static_cast<SIZE_T>(state.selected)];
  if (entry.kind == EntryKind::ConsoleCommand || entry.kind == EntryKind::Setting) {
    state.pendingText = ":" + entry.label + " ";
    state.bHasPendingText = true;
  }
}

int32
onTextCallback(ImGuiInputTextCallbackData* data)
{
  PaletteState& state = getState();
  const int32 count = static_cast<int32>(state.entries.size());
  if (data->EventFlag == ImGuiInputTextFlags_CallbackCompletion) {
    completeSelected(state);
  }
  else if (data->EventFlag == ImGuiInputTextFlags_CallbackHistory && count > 0) {
    // The field keeps the arrows, so keyboard navigation never takes the focus from it.
    const int32 step = data->EventKey == ImGuiKey_UpArrow ? count - 1 : 1;
    state.selected = (state.selected + step) % count;
    state.bScrollToSelected = true;
  }
  if (state.bHasPendingText) {
    state.bNeedsRebuild = true;
    state.bHasPendingText = false;
    data->DeleteChars(0, data->BufTextLen);
    data->InsertChars(0, state.pendingText.c_str());
  }
  return 0;
}

const ANSICHAR*
getKindName(const EntryKind kind)
{
  switch (kind) {
  case EntryKind::Command:
    return "Command";
  case EntryKind::Asset:
    return "Asset";
  case EntryKind::Object:
    return "Object";
  case EntryKind::ConsoleCommand:
    return "Console";
  case EntryKind::Setting:
    return "Setting";
  default:
    return "";
  }
}

/*
 * One row: icon and name, then the detail in gray, the shortcut or kind on the right.
 */
bool
renderRow(const PaletteEntry& entry, const bool bSelected)
{
  const bool bEnabled = canRun(entry);
  const bool bClicked = ImGui::Selectable("##Row", bSelected, ImGuiSelectableFlags_None,
                                          ImVec2(0.0f, ImGui::GetTextLineHeight()));
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  ImDrawList* drawList = ImGui::GetWindowDrawList();
  const ImGuiStyle& style = ImGui::GetStyle();
  const ImU32 textColor = ImGui::GetColorU32(bEnabled ? ImGuiCol_Text : ImGuiCol_TextDisabled);
  const ImU32 grayColor = ImGui::GetColorU32(ImGuiCol_TextDisabled);
  const float fontSize = ImGui::GetFontSize();

  const ANSICHAR* right = getKindName(entry.kind);
  bool bChecked = false;
  if (entry.kind == EntryKind::Command) {
    right = entry.command->shortcutLabel.c_str();
    bChecked = EditorCommands::isChecked(*entry.command);
  }
  const float rightWidth = ImGui::CalcTextSize(right).x;
  const float rightX = max.x - rightWidth - style.ItemSpacing.x;

  float x = min.x + style.ItemSpacing.x;
  drawList->AddText(ImVec2(x, min.y), textColor, entry.icon);
  x += fontSize * 1.6f;
  drawList->PushClipRect(min, ImVec2(rightX - fontSize, max.y), true);
  drawList->AddText(ImVec2(x, min.y), textColor, entry.label.c_str());
  x += ImGui::CalcTextSize(entry.label.c_str()).x + fontSize;
  if (bChecked) {
    drawList->AddText(ImVec2(x, min.y), ImGui::GetColorU32(ImGuiCol_CheckMark), ICON_FA_CHECK);
    x += fontSize * 1.5f;
  }
  drawList->AddText(ImVec2(x, min.y), grayColor, entry.detail.c_str());
  drawList->PopClipRect();
  drawList->AddText(ImVec2(rightX, min.y), grayColor, right);
  return bClicked;
}

const ANSICHAR*
getHint(const SearchMode mode)
{
  switch (mode) {
  case SearchMode::Commands:
    return "Editor commands";
  case SearchMode::Objects:
    return "Objects in the scene";
  case SearchMode::Console:
    return "Console commands and settings; type the arguments after a space";
  default:
    return "Assets and scene objects";
  }
}
} // namespace

/*
 */
void
CommandPaletteUI::open()
{
  PaletteState& state = getState();
  if (!state.bRecentLoaded) {
    loadRecent(state);
  }
  state.bOpen = true;
  state.bJustOpened = true;
  state.text[0] = '\0';
  // Also empties a field still being edited from the last time it was open.
  state.pendingText.clear();
  state.bHasPendingText = true;
  rebuild(state);
}

/*
 */
void
CommandPaletteUI::toggle()
{
  if (getState().bOpen) {
    getState().bOpen = false;
  }
  else {
    open();
  }
}

/*
 */
bool
CommandPaletteUI::isOpen()
{
  return getState().bOpen;
}

/*
 */
void
CommandPaletteUI::render()
{
  PaletteState& state = getState();
  if (!state.bOpen) {
    return;
  }
  const ImGuiViewport* viewport = ImGui::GetMainViewport();
  const float fontSize = ImGui::GetFontSize();
  const float width = Math::min(fontSize * 50.0f, viewport->WorkSize.x * 0.9f);
  ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + viewport->WorkSize.x * 0.5f,
                                 viewport->WorkPos.y + fontSize * 2.0f),
                          ImGuiCond_Always, ImVec2(0.5f, 0.0f));
  ImGui::SetNextWindowViewport(viewport->ID);
  if (state.bJustOpened) {
    ImGui::SetNextWindowFocus();
  }
  constexpr ImGuiWindowFlags kFlags =
      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize
      | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking
      | ImGuiWindowFlags_AlwaysAutoResize;
  if (!ImGui::Begin("###CommandPalette", nullptr, kFlags)) {
    ImGui::End();
    return;
  }

  // A click elsewhere closes it, like a popup.
  if (!state.bJustOpened && !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    state.bOpen = false;
  }

  if (state.bJustOpened || state.bHasPendingText) {
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::SetNextItemWidth(width);
  const bool bChanged = ImGui::InputTextWithHint(
      "##Search", "Search assets and objects;  > commands   @ objects   : console", state.text,
      sizeof(state.text),
      ImGuiInputTextFlags_CallbackAlways | ImGuiInputTextFlags_CallbackCompletion
          | ImGuiInputTextFlags_CallbackHistory,
      onTextCallback);
  state.bJustOpened = false;
  if (bChanged || state.bNeedsRebuild) {
    state.bNeedsRebuild = false;
    rebuild(state);
  }

  const int32 count = static_cast<int32>(state.entries.size());
  if (ImGui::IsKeyPressed(ImGuiKey_PageDown, true) && count > 0) {
    state.selected = Math::min(state.selected + kVisibleRows, count - 1);
    state.bScrollToSelected = true;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_PageUp, true) && count > 0) {
    state.selected = Math::max(state.selected - kVisibleRows, 0);
    state.bScrollToSelected = true;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
    state.bOpen = false;
  }
  const PaletteEntry* toRun = nullptr;
  if ((ImGui::IsKeyPressed(ImGuiKey_Enter, false)
       || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))
      && count > 0) {
    toRun = &state.entries[static_cast<SIZE_T>(state.selected)];
  }

  const ImGuiStyle& style = ImGui::GetStyle();
  const float rowHeight = ImGui::GetTextLineHeight() + style.ItemSpacing.y;
  const int32 rows = Math::min(Math::max(count, 1), kVisibleRows);
  if (ImGui::BeginChild("##Results", ImVec2(width, rowHeight * static_cast<float>(rows)),
                        ImGuiChildFlags_None)) {
    if (count == 0) {
#if !USING(CH_CONSOLE)
      if (state.mode == SearchMode::Console) {
        ImGui::TextDisabled("This build has no console.");
      }
      else
#endif // !USING(CH_CONSOLE)
      {
        ImGui::TextDisabled("Nothing matches.");
      }
    }
    ImGuiListClipper clipper;
    clipper.Begin(count, rowHeight);
    if (state.bScrollToSelected) {
      clipper.IncludeItemByIndex(state.selected);
    }
    while (clipper.Step()) {
      for (int32 i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
        ImGui::PushID(i);
        const bool bSelected = i == state.selected;
        if (renderRow(state.entries[static_cast<SIZE_T>(i)], bSelected)) {
          toRun = &state.entries[static_cast<SIZE_T>(i)];
        }
        if (bSelected && state.bScrollToSelected) {
          ImGui::SetScrollHereY();
          state.bScrollToSelected = false;
        }
        if (ImGui::IsItemHovered()
            && ImGui::GetIO().MouseDelta.x + ImGui::GetIO().MouseDelta.y != 0.0f) {
          state.selected = i;
        }
        ImGui::PopID();
      }
    }
  }
  ImGui::EndChild();
  ImGui::TextDisabled("%s.  Enter opens, Tab completes, Esc closes.", getHint(state.mode));
  ImGui::End();

  if (toRun) {
    // Copied: running may close the palette and the list is rebuilt on the next open.
    const PaletteEntry entry = *toRun;
    run(state, entry);
  }
}

} // namespace chEngineSDK
