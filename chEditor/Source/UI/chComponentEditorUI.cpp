/************************************************************************/
/**
 * @file chComponentEditorUI.cpp
 * @author AccelMR
 * @date 2026/11/13
 * @brief Inspector sections of components described for the editor.
 */
/************************************************************************/
#include "chComponentEditorUI.h"

#include "chComponentEditor.h"
#include "chComponentSectionUI.h"
#include "chEditorScene.h"
#include "chGameObject.h"
#include "chKeyCurveWidgetsUI.h"
#include "chPropertyWidgetsUI.h"

#include "imgui.h"

#include "../../Content/Fonts/IconsFontAwsome5.h"

namespace chEngineSDK {
namespace {
// The keys of the gradient or curve being drawn, reused so drawing them does not allocate.
Vector<GradientKey> g_gradientKeys;
Vector<CurveKey> g_curveKeys;

UnorderedMap<UUID, ComponentSectionFunction>&
getCustomSections()
{
  static UnorderedMap<UUID, ComponentSectionFunction> sections;
  return sections;
}

const ANSICHAR*
tooltipOrNull(const String& tooltip)
{
  return tooltip.empty() ? nullptr : tooltip.c_str();
}

void
renderTooltip(const String& tooltip)
{
  if (!tooltip.empty()) {
    ImGui::SetItemTooltip("%s", tooltip.c_str());
  }
}

/*
 * Each element of a List entry as a node with a row per field, a button to remove it and
 * one to add another.
 */
void
renderList(Component& component, const ComponentEditorEntry& entry)
{
  GameObject& owner = *component.getOwner();
  const SIZE_T count = entry.listCount(component);
  const bool bOpen = ImGui::TreeNodeEx(&entry, ImGuiTreeNodeFlags_DefaultOpen, "%s (%u)",
                                       entry.label.c_str(), static_cast<uint32>(count));
  renderTooltip(entry.tooltip);
  if (!bOpen) {
    return;
  }
  SIZE_T toRemove = count;
  for (SIZE_T i = 0; i < count; ++i) {
    ImGui::PushID(static_cast<int32>(i));
    const bool bItemOpen = ImGui::TreeNodeEx("item", ImGuiTreeNodeFlags_DefaultOpen, "%s %u",
                                             entry.itemName.c_str(), static_cast<uint32>(i + 1));
    ImGui::SameLine();
    // The remove button at the right edge.
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x -
                         ImGui::GetFrameHeight());
    if (ImGui::SmallButton(ICON_FA_TRASH)) {
      toRemove = i;
    }
    if (bItemOpen) {
      for (const ComponentListField& field : entry.fields) {
        ImGui::PushID(&field);
        ScriptPropertyValue value;
        value.type = field.type;
        field.getter(component, i, value);
        const PropertyWidgetDesc widget{.label = field.label.c_str(),
                                        .minimum = field.minimum,
                                        .maximum = field.maximum,
                                        .widget = field.widget,
                                        .names = field.names,
                                        .tooltip = tooltipOrNull(field.tooltip)};
        if (PropertyWidgetsUI::render(widget, value, owner)) {
          EditorScene::recordChange(owner, "Edit " + field.label);
          field.setter(component, i, value);
        }
        ImGui::PopID();
      }
      ImGui::TreePop();
    }
    ImGui::PopID();
  }
  if (toRemove < count) {
    EditorScene::recordChange(owner, "Remove " + entry.itemName);
    entry.listRemove(component, toRemove);
  }
  ImGui::BeginDisabled(count >= entry.maxCount);
  if (ImGui::SmallButton(ICON_FA_PLUS "  Add")) {
    EditorScene::recordChange(owner, "Add " + entry.itemName);
    entry.listAdd(component);
  }
  ImGui::EndDisabled();
  ImGui::TreePop();
}

/*
 * True when Remove was clicked.
 */
void
renderEntries(Component& component, const ComponentEditorDesc& desc)
{
  GameObject& owner = *component.getOwner();
  for (const ComponentEditorEntry& entry : desc.entries) {
    ImGui::PushID(&entry);
    switch (entry.kind) {
    case ComponentEditorEntryKind::Header:
      ImGui::SeparatorText(entry.label.c_str());
      break;
    case ComponentEditorEntryKind::Action:
      if (ImGui::Button(entry.label.c_str(), ImVec2(-FLT_MIN, 0.0f))) {
        entry.action(component);
      }
      if (!entry.tooltip.empty()) {
        ImGui::SetItemTooltip("%s", entry.tooltip.c_str());
      }
      break;
    case ComponentEditorEntryKind::Property: {
      ScriptPropertyValue value;
      value.type = entry.type;
      entry.getter(component, value);
      const PropertyWidgetDesc widget{.label = entry.label.c_str(),
                                      .minimum = entry.minimum,
                                      .maximum = entry.maximum,
                                      .widget = entry.widget,
                                      .names = entry.names,
                                      .tooltip = tooltipOrNull(entry.tooltip)};
      if (PropertyWidgetsUI::render(widget, value, owner)) {
        EditorScene::recordChange(owner, "Edit " + entry.label);
        entry.setter(component, value);
      }
      break;
    }
    case ComponentEditorEntryKind::Gradient: {
      const Span<const GradientKey> keys = entry.gradientGetter(component);
      g_gradientKeys.assign(keys.begin(), keys.end());
      if (KeyCurveWidgetsUI::renderGradient(entry.label.c_str(), g_gradientKeys,
                                            entry.maxCount)) {
        EditorScene::recordChange(owner, "Edit " + entry.label);
        entry.gradientSetter(component, g_gradientKeys);
      }
      break;
    }
    case ComponentEditorEntryKind::Curve: {
      const Span<const CurveKey> keys = entry.curveGetter(component);
      g_curveKeys.assign(keys.begin(), keys.end());
      if (KeyCurveWidgetsUI::renderCurve(entry.label.c_str(), g_curveKeys,
                                         static_cast<float>(entry.minimum),
                                         static_cast<float>(entry.maximum),
                                         static_cast<float>(entry.emptyValue),
                                         entry.maxCount)) {
        EditorScene::recordChange(owner, "Edit " + entry.label);
        entry.curveSetter(component, g_curveKeys);
      }
      break;
    }
    case ComponentEditorEntryKind::List:
      renderList(component, entry);
      break;
    }
    ImGui::PopID();
  }
  const UnorderedMap<UUID, ComponentSectionFunction>& sections = getCustomSections();
  if (const auto it = sections.find(desc.typeId); it != sections.end()) {
    it->second(component);
  }
}
} // namespace

/*
 */
bool
ComponentEditorUI::renderComponent(Component& component)
{
  const ComponentEditorDesc* desc = ComponentEditorRegister::find(component.getTypeId());
  if (!desc) {
    return false;
  }
  if (ComponentSectionUI::begin(component, ICON_FA_PUZZLE_PIECE, desc->displayName.c_str())) {
    renderEntries(component, *desc);
    ComponentSectionUI::end();
  }
  return true;
}

/*
 */
void
ComponentEditorUI::setCustomSection(const UUID& typeId, ComponentSectionFunction function)
{
  getCustomSections()[typeId] = function;
}

} // namespace chEngineSDK
