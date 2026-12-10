/************************************************************************/
/**
 * @file chInspectorWidgetsUI.cpp
 * @author AccelMR
 * @date 2026/12/09
 * @brief Rows the Object Inspector sections share: labels in a column and asset slots.
 */
/************************************************************************/
#include "chInspectorWidgetsUI.h"

#include "chAlgorithm.h"
#include "chAnimationGraphAsset.h"
#include "chAnimationGraphEditorUI.h"
#include "chAssetDragDrop.h"
#include "chAssetInspectorUI.h"
#include "chAssetManager.h"
#include "chAssetThumbnails.h"
#include "chMath.h"
#include "chScriptAsset.h"
#include "chStringUtils.h"
#include "chUIHelpers.h"

#include "imgui.h"

#include "../../Content/Fonts/IconsFontAwsome5.h"

namespace chEngineSDK {
namespace {
// The picker of one slot is open at a time; its list is made when it opens and dropped when
// it closes, so no asset is held while no list is shown.
ImGuiID g_pickerOwner = 0;
Vector<SPtr<IAsset>> g_pickerAssets;
ANSICHAR g_pickerSearch[64] = "";

void
fillPicker(Span<const UUID> typeIds)
{
  g_pickerAssets.clear();
  AssetManager& assetManager = AssetManager::instance();
  for (const UUID& typeId : typeIds) {
    assetManager.getAssetsOfType(typeId, g_pickerAssets);
  }
  Algorithm::sort(g_pickerAssets, [](const SPtr<IAsset>& a, const SPtr<IAsset>& b) {
    return StringUtils::compareIgnoreCase(a->getName(), b->getName()) < 0;
  });
}

/*
 * The popup listing every asset of the slot's types. True when one was picked (or None).
 */
bool
renderPicker(const AssetSlotDesc& desc, UUID& assetId)
{
  const ImGuiID pickerId = ImGui::GetID("##assetPicker");
  if (!ImGui::BeginPopup("##assetPicker")) {
    if (g_pickerOwner == pickerId) {
      g_pickerOwner = 0;
      g_pickerAssets.clear();
    }
    return false;
  }
  if (g_pickerOwner != pickerId) {
    g_pickerOwner = pickerId;
    g_pickerSearch[0] = '\0';
    fillPicker(desc.typeIds);
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 16.0f);
  ImGui::InputTextWithHint("##search", ICON_FA_SEARCH "  Search", g_pickerSearch,
                           sizeof(g_pickerSearch));
  const StringView search(g_pickerSearch);

  bool bPicked = false;
  if (desc.bCanClear && search.empty()
      && ImGui::Selectable(ICON_FA_TIMES "  None", assetId.isNull())) {
    assetId = UUID::null();
    bPicked = true;
  }
  const float listHeight = ImGui::GetTextLineHeightWithSpacing() * 14.0f;
  if (ImGui::BeginChild("##list", ImVec2(ImGui::GetFontSize() * 16.0f, listHeight),
                        ImGuiChildFlags_None)) {
    bool bAnyShown = false;
    for (const SPtr<IAsset>& listed : g_pickerAssets) {
      if (!search.empty() && !StringUtils::containsIgnoreCase(listed->getName(), search)) {
        continue;
      }
      bAnyShown = true;
      ImGui::PushID(listed.get());
      ImGui::TextUnformatted(chUIHelpers::UIHelpers::getIconFromAssetType(listed).icon);
      ImGui::SameLine();
      if (ImGui::Selectable(listed->getName(), listed->getUUID() == assetId)) {
        assetId = listed->getUUID();
        bPicked = true;
      }
      ImGui::SetItemTooltip("%s", listed->getAssetPath());
      ImGui::PopID();
    }
    if (!bAnyShown) {
      ImGui::TextDisabled(g_pickerAssets.empty() ? "The project has none" : "Nothing matches");
    }
  }
  ImGui::EndChild();
  if (bPicked) {
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
  return bPicked;
}
} // namespace

/*
 * Measured from the window's left edge, so rows inside trees end their label column where
 * the rows outside do.
 */
float
InspectorWidgetsUI::getContentLeft()
{
  return ImGui::GetWindowPos().x + ImGui::GetStyle().WindowPadding.x;
}

/*
 */
float
InspectorWidgetsUI::getContentWidth()
{
  return ImGui::GetCursorScreenPos().x - getContentLeft() + ImGui::GetContentRegionAvail().x;
}

/*
 * A share of the width, within limits, so narrow panels keep room for the widgets and wide
 * ones do not push them far from their names.
 */
float
InspectorWidgetsUI::getLabelWidth()
{
  const float fontSize = ImGui::GetFontSize();
  return Math::clamp(getContentWidth() * 0.38f, fontSize * 4.0f, fontSize * 9.0f);
}

/*
 */
void
InspectorWidgetsUI::label(const ANSICHAR* text, const ANSICHAR* tooltip)
{
  const float spacing = ImGui::GetStyle().ItemSpacing.x;
  ImGui::AlignTextToFramePadding();
  const ImVec2 start = ImGui::GetCursorScreenPos();
  const float columnEnd = getContentLeft() + getLabelWidth();
  const float width = Math::max(columnEnd - start.x, spacing * 2.0f);
  const float textWidth = ImGui::CalcTextSize(text).x;
  // A long label is cut at the column instead of pushing the widget.
  ImGui::PushClipRect(
      start, ImVec2(start.x + width - spacing, start.y + ImGui::GetFrameHeight()), true);
  ImGui::TextUnformatted(text);
  ImGui::PopClipRect();
  if (ImGui::IsItemHovered()) {
    if (tooltip) {
      ImGui::SetTooltip("%s", tooltip);
    }
    else if (textWidth > width - spacing) {
      ImGui::SetTooltip("%s", text);
    }
  }
  ImGui::SameLine(0.0f, 0.0f);
  ImGui::SetCursorScreenPos(ImVec2(start.x + width, ImGui::GetCursorScreenPos().y));
  ImGui::SetNextItemWidth(-FLT_MIN);
}

/*
 */
void
InspectorWidgetsUI::valueRow(const ANSICHAR* text, const ANSICHAR* format, ...)
{
  label(text);
  va_list arguments;
  va_start(arguments, format);
  ImGui::TextV(format, arguments);
  va_end(arguments);
}

/*
 */
void
InspectorWidgetsUI::valueRowText(const ANSICHAR* text, StringView value,
                                 const ANSICHAR* tooltip)
{
  label(text);
  ImGui::TextUnformatted(value.data(), value.data() + value.size());
  if (tooltip) {
    ImGui::SetItemTooltip("%s", tooltip);
  }
}

/*
 */
bool
InspectorWidgetsUI::iconButton(const ANSICHAR* icon, const ANSICHAR* tooltip)
{
  const float size = ImGui::GetFrameHeight();
  const bool bClicked = ImGui::Button(icon, ImVec2(size, size));
  if (tooltip) {
    ImGui::SetItemTooltip("%s", tooltip);
  }
  return bClicked;
}

/*
 */
SPtr<IAsset>
InspectorWidgetsUI::loadAsset(const UUID& assetId)
{
  if (assetId.isNull()) {
    return nullptr;
  }
  AssetManager& assetManager = AssetManager::instance();
  SPtr<IAsset> asset = assetManager.getAsset(assetId);
  if (!asset || !assetManager.syncLoadAsset(asset)) {
    return nullptr;
  }
  return asset;
}

/*
 */
void
InspectorWidgetsUI::openAsset(const SPtr<IAsset>& asset)
{
  if (!asset) {
    return;
  }
  if (asset->isTypeOf<ScriptAsset>()) {
    chUIHelpers::UIHelpers::openScript(asset->getFilePath());
  }
  else if (asset->isTypeOf<AnimationGraphAsset>()) {
    AnimationGraphEditorUI::open(asset);
  }
  else {
    AssetInspectorUI::open(asset);
  }
}

/*
 * Thumbnail, name button (opens the picker), open and clear buttons; the whole row takes
 * drops.
 */
bool
InspectorWidgetsUI::assetSlot(const AssetSlotDesc& desc, UUID& assetId)
{
  ImGui::PushID(desc.label);
  label(desc.label, desc.tooltip);

  const SPtr<IAsset> asset =
      assetId.isNull() ? nullptr : AssetManager::instance().getAsset(assetId);
  const ANSICHAR* assetName = desc.noneText;
  if (asset) {
    assetName = asset->getName();
  }
  else if (!assetId.isNull()) {
    assetName = desc.missingText;
  }

  const float size = ImGui::GetFrameHeight();
  const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
  const bool bShowClear = desc.bCanClear && !desc.bReadOnly && !assetId.isNull();
  const float buttonsWidth = (asset && !desc.bReadOnly ? size + spacing : 0.0f)
                             + (bShowClear ? size + spacing : 0.0f) + desc.trailingWidth;

  bool bChanged = false;
  ImGui::BeginGroup();
  const uint64 thumbnail = asset ? AssetThumbnails::get(asset) : 0;
  if (thumbnail != 0) {
    ImGui::Image(static_cast<ImTextureID>(thumbnail), ImVec2(size, size));
  }
  else {
    const ANSICHAR* icon =
        asset ? chUIHelpers::UIHelpers::getIconFromAssetType(asset).icon : ICON_FA_BAN;
    ImGui::BeginDisabled(!asset);
    ImGui::Button(icon, ImVec2(size, size));
    ImGui::EndDisabled();
  }
  ImGui::SameLine(0.0f, spacing);
  const float nameWidth = Math::max(ImGui::GetContentRegionAvail().x - buttonsWidth, 1.0f);
  if (asset == nullptr && !assetId.isNull()) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.45f, 0.45f, 1.0f));
  }
  ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.0f, 0.5f));
  const bool bNameClicked = ImGui::Button(assetName, ImVec2(nameWidth, 0.0f));
  ImGui::PopStyleVar();
  if (desc.bReadOnly) {
    if (asset) {
      AssetDragDrop::source(*asset);
    }
    if (bNameClicked) {
      openAsset(asset);
    }
  }
  else if (bNameClicked) {
    ImGui::OpenPopup("##assetPicker");
  }
  if (asset == nullptr && !assetId.isNull()) {
    ImGui::PopStyleColor();
  }
  const ImVec2 pickerPosition(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y);
  if (desc.bReadOnly) {
    if (asset) {
      ImGui::SetItemTooltip("%s\nClick to open it, or drag it", asset->getAssetPath());
    }
  }
  else if (asset) {
    ImGui::SetItemTooltip("%s\nClick to pick another, or drop one from the Content Browser",
                          asset->getAssetPath());
  }
  else {
    ImGui::SetItemTooltip("Click to pick one, or drop one from the Content Browser");
  }
  if (asset && !desc.bReadOnly) {
    ImGui::SameLine(0.0f, spacing);
    if (iconButton(ICON_FA_EXTERNAL_LINK_ALT, "Open")) {
      openAsset(asset);
    }
  }
  if (bShowClear) {
    ImGui::SameLine(0.0f, spacing);
    if (iconButton(ICON_FA_TIMES, "Clear")) {
      assetId = UUID::null();
      bChanged = true;
    }
  }
  ImGui::EndGroup();
  if (!desc.bReadOnly && ImGui::BeginDragDropTarget()) {
    if (const SPtr<IAsset> dropped = AssetDragDrop::acceptAssetOfTypes(desc.typeIds)) {
      assetId = dropped->getUUID();
      bChanged = true;
    }
    ImGui::EndDragDropTarget();
  }
  if (ImGui::IsPopupOpen("##assetPicker")) {
    ImGui::SetNextWindowPos(pickerPosition, ImGuiCond_Appearing);
  }
  bChanged |= renderPicker(desc, assetId);
  ImGui::PopID();
  return bChanged;
}

} // namespace chEngineSDK
