/************************************************************************/
/**
 * @file chMaterialEditorUI.cpp
 * @author AccelMR
 * @date 2026/10/20
 * @brief Edits the values and textures of a material or material instance asset.
 */
/************************************************************************/
#include "chMaterialEditorUI.h"

#include "chAssetManager.h"
#include "chAssetThumbnails.h"
#include "chInspectorWidgetsUI.h"
#include "chLogger.h"
#include "chMaterial.h"
#include "chMaterialAsset.h"
#include "chMaterialInstanceAsset.h"
#include "chMath.h"
#include "chTextureAsset.h"

#include "imgui.h"

namespace chEngineSDK {
CH_LOG_DECLARE_STATIC(MaterialEditorLog, All);

namespace {
// In MaterialAlphaMode order.
constexpr const ANSICHAR* kAlphaModeNames[] = {"Opaque", "Mask"};
static_assert(sizeof(kAlphaModeNames) / sizeof(kAlphaModeNames[0])
              == static_cast<SIZE_T>(MaterialAlphaMode::COUNT));

/**
 * How one named value of Material is shown.
 */
struct ValueRow {
  const ANSICHAR* name = "";
  const ANSICHAR* label = "";
  float minimum = 0.0f;
  float maximum = 0.0f;
  // A drag instead of a slider, for values without a natural top.
  bool bDrag = false;
};

constexpr ValueRow kValueRows[] = {
    {.name = "baseColor",
     .label = "Base Color",
     .minimum = 0.0f,
     .maximum = 1.0f,
     .bDrag = false},
    {.name = "metallic",
     .label = "Metallic",
     .minimum = 0.0f,
     .maximum = 1.0f,
     .bDrag = false},
    {.name = "roughness",
     .label = "Roughness",
     .minimum = 0.0f,
     .maximum = 1.0f,
     .bDrag = false},
    // Above one is allowed: emissive light has no upper limit before the tonemap.
    {.name = "emissive",
     .label = "Emissive",
     .minimum = 0.0f,
     .maximum = 0.0f,
     .bDrag = false},
    {.name = "normalScale",
     .label = "Normal Scale",
     .minimum = 0.0f,
     .maximum = 4.0f,
     .bDrag = true},
    {.name = "occlusionStrength",
     .label = "Occlusion Strength",
     .minimum = 0.0f,
     .maximum = 1.0f,
     .bDrag = false},
    {.name = "alphaMode",
     .label = "Alpha Mode",
     .minimum = 0.0f,
     .maximum = 0.0f,
     .bDrag = false},
    {.name = "alphaCutoff",
     .label = "Alpha Cutoff",
     .minimum = 0.0f,
     .maximum = 1.0f,
     .bDrag = false},
    {.name = "twoSided",
     .label = "Two Sided",
     .minimum = 0.0f,
     .maximum = 0.0f,
     .bDrag = false},
};

// Shown under the parent row after a parent was refused, until another is picked.
String g_parentError;
const MaterialInstanceAsset* g_parentErrorOwner = nullptr;

/*
 */
const ANSICHAR*
getTextureLabel(MaterialTexture slot)
{
  switch (slot) {
  case MaterialTexture::BaseColor:
    return "Base Color";
  case MaterialTexture::MetallicRoughness:
    return "Metallic (B) Roughness (G)";
  case MaterialTexture::Normal:
    return "Normal";
  case MaterialTexture::Emissive:
    return "Emissive";
  case MaterialTexture::Occlusion:
    return "Occlusion (R)";
  case MaterialTexture::COUNT:
    break;
  }
  return "";
}

/*
 * Draws the widget of one value, filling the row up to the room kept for the override box.
 * True when it changed; bEditEnded is set when the edit finished this frame (combos and
 * checkboxes finish in the frame they change).
 */
bool
renderValueWidget(const ValueRow& row, Vector4& value, float trailingWidth, bool& bEditEnded)
{
  const uint32 parameter = Material::findParameter(row.name);
  CH_ASSERT(parameter != Material::NOT_FOUND);
  const MaterialParameterType type = Material::getParameters()[parameter].type;
  ImGui::SetNextItemWidth(Math::max(ImGui::GetContentRegionAvail().x - trailingWidth, 1.0f));
  bool bChanged = false;
  switch (type) {
  case MaterialParameterType::Color: {
    float color[4] = {value.x, value.y, value.z, value.w};
    if (row.maximum > row.minimum) {
      bChanged = ImGui::ColorEdit4("##value", color);
    }
    else {
      bChanged = ImGui::ColorEdit3("##value", color,
                                   ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Float);
    }
    value = Vector4(color[0], color[1], color[2], color[3]);
    bEditEnded = ImGui::IsItemDeactivatedAfterEdit();
    break;
  }
  case MaterialParameterType::Float:
    if (row.bDrag) {
      bChanged = ImGui::DragFloat("##value", &value.x, 0.01f, row.minimum, row.maximum);
    }
    else {
      bChanged = ImGui::SliderFloat("##value", &value.x, row.minimum, row.maximum);
    }
    bEditEnded = ImGui::IsItemDeactivatedAfterEdit();
    break;
  case MaterialParameterType::AlphaMode: {
    int32 mode = static_cast<int32>(value.x);
    bChanged = ImGui::Combo("##value", &mode, kAlphaModeNames,
                            static_cast<int32>(MaterialAlphaMode::COUNT));
    value.x = static_cast<float>(mode);
    bEditEnded = bChanged;
    break;
  }
  case MaterialParameterType::Bool: {
    bool bValue = value.x != 0.0f;
    bChanged = ImGui::Checkbox("##value", &bValue);
    value.x = bValue ? 1.0f : 0.0f;
    bEditEnded = bChanged;
    break;
  }
  case MaterialParameterType::COUNT:
    break;
  }
  return bChanged;
}

/*
 * The override box at the end of an instance row. True when it was toggled this frame.
 */
bool
renderOverrideCheckbox(bool& bOverridden)
{
  ImGui::SameLine();
  const bool bToggled = ImGui::Checkbox("##override", &bOverridden);
  ImGui::SetItemTooltip(bOverridden ? "Set by this instance; untick to use the parent's"
                                    : "Taken from the parent; tick to set it here");
  return bToggled;
}

/*
 * Room the override box takes at the end of a row.
 */
float
getOverrideWidth()
{
  return ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x;
}

/*
 * The parent row of an instance. True when the parent changed.
 */
bool
renderParent(MaterialInstanceAsset& instance)
{
  static const UUID kMaterialTypes[] = {AssetTypeTraits<MaterialAsset>::getTypeId(),
                                        AssetTypeTraits<MaterialInstanceAsset>::getTypeId()};
  UUID parentId = instance.getParentId();
  bool bChanged = false;
  if (InspectorWidgetsUI::assetSlot({.label = "Parent",
                                     .typeIds = kMaterialTypes,
                                     .noneText = "None (engine defaults)",
                                     .missingText = "Missing parent",
                                     .tooltip = "A material or another instance. Values left "
                                                "unticked below come from it."},
                                    parentId)) {
    const SPtr<MaterialInterfaceAsset> picked =
        MaterialInterfaceAsset::fromAsset(InspectorWidgetsUI::loadAsset(parentId));
    if (instance.setParent(picked)) {
      g_parentError.clear();
      bChanged = true;
    }
    else {
      g_parentError = picked.get() == &instance
                          ? String("An instance cannot be its own parent.")
                          : "That parent leads back to this instance or makes the chain "
                            "too long.";
      g_parentErrorOwner = &instance;
    }
  }
  if (g_parentErrorOwner == &instance && !g_parentError.empty()) {
    ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "%s", g_parentError.c_str());
  }
  ImGui::Separator();
  return bChanged;
}
} // namespace

/*
 */
void
MaterialEditorUI::render(const SPtr<MaterialInterfaceAsset>& materialAsset)
{
  const SPtr<MaterialAsset> material = materialAsset->as<MaterialAsset>();
  const SPtr<MaterialInstanceAsset> instance = materialAsset->as<MaterialInstanceAsset>();
  if (!material && !instance) {
    return;
  }

  // Saved once an edit ends instead of on every frame of a drag.
  bool bSave = false;
  if (instance) {
    bSave |= renderParent(*instance);
  }
  const float trailingWidth = instance ? getOverrideWidth() : 0.0f;

  for (const ValueRow& row : kValueRows) {
    const Material& resolved = materialAsset->getMaterial();
    if (StringView(row.name) == "alphaCutoff"
        && resolved.getAlphaMode() != MaterialAlphaMode::Mask) {
      continue;
    }

    ImGui::PushID(row.name);
    Vector4 value;
    const bool bHasValue = resolved.getValue(row.name, value);
    CH_ASSERT(bHasValue);
    CH_PARAMETER_UNUSED(bHasValue);

    const bool bOverridden =
        !instance || instance->getOverrides().findValue(row.name) != nullptr;
    InspectorWidgetsUI::label(row.label);
    ImGui::BeginDisabled(!bOverridden);
    bool bEditEnded = false;
    if (renderValueWidget(row, value, trailingWidth, bEditEnded)) {
      if (instance) {
        instance->setValue(row.name, value);
      }
      else {
        material->getMaterial().setValue(row.name, value);
        material->notifyMaterialChanged();
      }
    }
    bSave |= bEditEnded;
    ImGui::EndDisabled();

    bool bTicked = bOverridden;
    if (instance && renderOverrideCheckbox(bTicked)) {
      if (bTicked) {
        instance->setValue(row.name, value);
      }
      else {
        instance->resetValue(row.name);
      }
      bSave = true;
    }
    ImGui::PopID();
  }

  ImGui::SeparatorText("Textures");
  static const UUID kTextureTypes[] = {AssetTypeTraits<TextureAsset>::getTypeId()};
  for (uint32 i = 0; i < static_cast<uint32>(MaterialTexture::COUNT); ++i) {
    const MaterialTexture slot = static_cast<MaterialTexture>(i);
    ImGui::PushID(static_cast<int32>(i));

    const bool bOverridden =
        !instance || instance->getOverrides().findTexture(slot) != nullptr;
    ImGui::BeginDisabled(!bOverridden);
    UUID textureId = materialAsset->getMaterial().getTextureId(slot);
    if (InspectorWidgetsUI::assetSlot({.label = getTextureLabel(slot),
                                       .typeIds = kTextureTypes,
                                       .missingText = "Missing texture",
                                       .trailingWidth = trailingWidth},
                                      textureId)) {
      const SPtr<IAsset> picked = InspectorWidgetsUI::loadAsset(textureId);
      const SPtr<TextureAsset> texture = picked ? picked->as<TextureAsset>() : nullptr;
      if (instance) {
        instance->setTexture(slot, texture);
      }
      else {
        material->getMaterial().setTexture(slot, texture);
        material->notifyMaterialChanged();
      }
      bSave = true;
    }
    ImGui::EndDisabled();

    bool bTicked = bOverridden;
    if (instance && renderOverrideCheckbox(bTicked)) {
      if (bTicked) {
        instance->setTexture(slot, materialAsset->getMaterial().getTexture(slot));
      }
      else {
        instance->resetTexture(slot);
      }
      bSave = true;
    }
    ImGui::PopID();
  }

  if (!bSave) {
    return;
  }
  if (!AssetManager::instance().saveAsset(materialAsset)) {
    CH_LOG_ERROR(MaterialEditorLog, "Failed to save material {0}", materialAsset->getName());
  }
  AssetThumbnails::regenerate(*materialAsset);
  // Instances made from it read the values that changed, so they look different too.
  AssetThumbnails::regenerateInstancesOf(*materialAsset);
}

} // namespace chEngineSDK
