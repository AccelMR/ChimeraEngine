/************************************************************************/
/**
 * @file chKeyboardShortcutsUI.cpp
 * @author AccelMR
 * @date 2026/12/10
 * @brief Window that lists the editor's commands and changes their shortcuts.
 */
/************************************************************************/
#include "chKeyboardShortcutsUI.h"

#include "../../Content/Fonts/IconsFontAwsome5.h"
#include "chEditorCommands.h"
#include "chStringUtils.h"
#include "imgui.h"

namespace chEngineSDK {
namespace {
constexpr ImVec4 kConflictColor(1.0f, 0.45f, 0.4f, 1.0f);

struct ShortcutsState {
  bool bOpen = false;
  bool bFocusSearch = false;
  ANSICHAR search[96] = {};
};

ShortcutsState&
getState()
{
  static ShortcutsState state;
  return state;
}

bool
passesSearch(const EditorCommand& command, const StringView search)
{
  return search.empty() || StringUtils::containsIgnoreCase(command.desc.name, search)
         || StringUtils::containsIgnoreCase(command.desc.category, search)
         || StringUtils::containsIgnoreCase(command.shortcutLabel, search);
}

void
renderShortcutCell(EditorCommand& command, const SIZE_T index)
{
  ImGui::PushID(static_cast<int32>(index));
  const KeyChord& chord = command.shortcuts[index];
  const bool bCapturing = EditorCommands::isCapturing(command, index);
  const EditorCommand* conflict = EditorCommands::findConflict(command, index);

  String label;
  if (bCapturing) {
    label = "Press the keys...";
  }
  else if (chord.isValid()) {
    label = EditorCommands::getChordLabel(chord);
  }
  else {
    label = "-";
  }
  if (conflict) {
    ImGui::PushStyleColor(ImGuiCol_Text, kConflictColor);
  }
  else if (!chord.isValid() && !bCapturing) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  }
  if (bCapturing) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
  }
  const bool bClicked = ImGui::Button(label.c_str(), ImVec2(-FLT_MIN, 0.0f));
  if (bCapturing) {
    ImGui::PopStyleColor();
  }
  if (conflict || (!chord.isValid() && !bCapturing)) {
    ImGui::PopStyleColor();
  }

  if (bClicked) {
    if (bCapturing) {
      EditorCommands::cancelCapture();
    }
    else {
      EditorCommands::beginCapture(command, index);
    }
  }
  if (ImGui::IsItemHovered()) {
    if (bCapturing) {
      ImGui::SetTooltip("Press the new keys, with Ctrl, Shift or Alt if wanted. Escape "
                        "cancels.");
    }
    else if (conflict) {
      ImGui::SetTooltip("%s (%s) uses the same keys there.\nClick to change; right click "
                        "to clear.",
                        conflict->desc.name.c_str(), conflict->contextLabel.c_str());
    }
    else {
      ImGui::SetTooltip("Click, then press the new keys; right click to clear.");
    }
  }
  if (ImGui::BeginPopupContextItem("ShortcutMenu")) {
    if (ImGui::MenuItem(ICON_FA_TIMES "  Clear", nullptr, false, chord.isValid())) {
      EditorCommands::setShortcut(command, index, KeyChord{});
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
}

void
renderTable(const StringView search)
{
  constexpr ImGuiTableFlags kFlags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH
                                     | ImGuiTableFlags_ScrollY
                                     | ImGuiTableFlags_SizingStretchProp;
  if (!ImGui::BeginTable("Shortcuts", 5, kFlags)) {
    return;
  }
  const float fontSize = ImGui::GetFontSize();
  ImGui::TableSetupScrollFreeze(0, 1);
  ImGui::TableSetupColumn("Command", ImGuiTableColumnFlags_WidthStretch, 3.0f);
  ImGui::TableSetupColumn("Shortcut", ImGuiTableColumnFlags_WidthFixed, fontSize * 9.0f);
  ImGui::TableSetupColumn("Also", ImGuiTableColumnFlags_WidthFixed, fontSize * 9.0f);
  ImGui::TableSetupColumn("Works in", ImGuiTableColumnFlags_WidthStretch, 2.0f);
  ImGui::TableSetupColumn("##Reset", ImGuiTableColumnFlags_WidthFixed,
                          ImGui::GetFrameHeight());
  ImGui::TableHeadersRow();

  const String* category = nullptr;
  for (const UniquePtr<EditorCommand>& owned : EditorCommands::getAll()) {
    EditorCommand& command = *owned;
    if (!passesSearch(command, search)) {
      continue;
    }
    if (!category || *category != command.desc.category) {
      category = &command.desc.category;
      ImGui::TableNextRow();
      ImGui::TableSetColumnIndex(0);
      ImGui::SeparatorText(category->c_str());
    }
    ImGui::PushID(&command);
    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(command.menuLabel.c_str());
    ImGui::TableSetColumnIndex(1);
    renderShortcutCell(command, 0);
    ImGui::TableSetColumnIndex(2);
    renderShortcutCell(command, 1);
    ImGui::TableSetColumnIndex(3);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", command.contextLabel.c_str());
    ImGui::TableSetColumnIndex(4);
    if (!command.isDefault()) {
      if (ImGui::SmallButton(ICON_FA_UNDO)) {
        EditorCommands::resetShortcuts(command);
      }
      if (ImGui::IsItemHovered()) {
        const String defaults =
            EditorCommands::getChordLabel(command.desc.shortcut)
            + (command.desc.secondShortcut.isValid()
                   ? " or " + EditorCommands::getChordLabel(command.desc.secondShortcut)
                   : String());
        ImGui::SetTooltip("Back to %s", defaults.empty() ? "no shortcut" : defaults.c_str());
      }
    }
    ImGui::PopID();
  }
  ImGui::EndTable();
}
} // namespace

/*
 */
void
KeyboardShortcutsUI::open()
{
  ShortcutsState& state = getState();
  state.bOpen = true;
  state.bFocusSearch = true;
  ImGui::SetWindowFocus("###KeyboardShortcuts");
}

/*
 */
void
KeyboardShortcutsUI::render()
{
  ShortcutsState& state = getState();
  if (!state.bOpen) {
    return;
  }
  const float fontSize = ImGui::GetFontSize();
  const ImGuiViewport* viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(fontSize * 50.0f, fontSize * 32.0f), ImGuiCond_FirstUseEver);
  const bool bVisible =
      ImGui::Begin(ICON_FA_KEYBOARD "  Keyboard Shortcuts###KeyboardShortcuts", &state.bOpen);
  if (bVisible) {
    if (state.bFocusSearch) {
      ImGui::SetKeyboardFocusHere();
      state.bFocusSearch = false;
    }
    const float resetWidth = ImGui::CalcTextSize(ICON_FA_UNDO "  Reset All").x
                             + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - resetWidth
                            - ImGui::GetStyle().ItemSpacing.x);
    ImGui::InputTextWithHint("##Search", ICON_FA_SEARCH "  Search commands or keys",
                             state.search, sizeof(state.search));
    ImGui::SameLine();
    bool bAllDefault = true;
    for (const UniquePtr<EditorCommand>& command : EditorCommands::getAll()) {
      bAllDefault = bAllDefault && command->isDefault();
    }
    ImGui::BeginDisabled(bAllDefault);
    if (ImGui::Button(ICON_FA_UNDO "  Reset All")) {
      EditorCommands::resetAllShortcuts();
    }
    ImGui::EndDisabled();
    ImGui::TextDisabled("Changes apply at once and are kept for every project.");
    renderTable(state.search);
  }
  ImGui::End();
  if (!state.bOpen) {
    EditorCommands::cancelCapture();
  }
}

} // namespace chEngineSDK
