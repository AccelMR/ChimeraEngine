/************************************************************************/
/**
 * @file chInspectorUI.cpp
 * @author AccelMR
 * @date 2025/10/29
 * @details
 *  Inspector UI class for the Chimera Editor.
 */
/************************************************************************/

#include "chInspectorUI.h"

#include "chAnimationClipAsset.h"
#include "chAnimationGraphAsset.h"
#include "chAnimationGraphEditorUI.h"
#include "chAnimationTimelineUI.h"
#include "chAnimatorComponent.h"
#include "chAssetDragDrop.h"
#include "chAssetManager.h"
#include "chCameraComponent.h"
#include "chCameraPreviewUI.h"
#include "chComponentEditorUI.h"
#include "chComponentSectionUI.h"
#include "chEditorScene.h"
#include "chEditorSelection.h"
#include "chGameObject.h"
#include "chITexture.h"
#include "chImGuiRenderer.h"
#include "chInspectorWidgetsUI.h"
#include "chLightComponent.h"
#include "chMaterialAsset.h"
#include "chMaterialEditorUI.h"
#include "chMaterialInstanceAsset.h"
#include "chMaterialInterfaceAsset.h"
#include "chModel.h"
#include "chModelAsset.h"
#include "chModelComponent.h"
#include "chPrefabAsset.h"
#include "chPropertyWidgetsUI.h"
#include "chQuaternion.h"
#include "chRotator.h"
#include "chScene.h"
#include "chScriptAsset.h"
#include "chScriptComponent.h"
#include "chScriptPropertiesUI.h"
#include "chShapeComponent.h"
#include "chSkeletonAsset.h"
#include "chSkyLightComponent.h"
#include "chSpriteAnimatorComponent.h"
#include "chSpriteAtlasAsset.h"
#include "chSpriteAtlasEditorUI.h"
#include "chSpriteComponent.h"
#include "chSpriteMaterialAsset.h"
#include "chStringUtils.h"
#include "chTextureAsset.h"
#include "chUIHelpers.h"
#include "chViewportTools.h"

#include "chMath.h"

#include "imgui.h"

#include "../../Content/Fonts/IconsFontAwsome5.h"

namespace chEngineSDK {

namespace {

// The colors most editors and the gizmo give each axis: X red, Y green, Z blue.
constexpr ImVec4 kAxisColors[3] = {ImVec4(0.75f, 0.18f, 0.18f, 1.0f),
                                   ImVec4(0.25f, 0.60f, 0.18f, 1.0f),
                                   ImVec4(0.18f, 0.38f, 0.82f, 1.0f)};
constexpr ImVec4 kAxisHoverColors[3] = {ImVec4(0.90f, 0.30f, 0.30f, 1.0f),
                                        ImVec4(0.38f, 0.75f, 0.30f, 1.0f),
                                        ImVec4(0.30f, 0.50f, 0.95f, 1.0f)};
constexpr const ANSICHAR* kAxisLabels[3] = {"X", "Y", "Z"};
constexpr const ANSICHAR* kAxisFieldIds[3] = {"##X", "##Y", "##Z"};
constexpr ImVec4 kGoodColor(0.4f, 0.85f, 0.4f, 1.0f);
constexpr ImVec4 kBadColor(0.95f, 0.4f, 0.4f, 1.0f);

/*
 * One row with the label, then a colored axis button and a drag field per component.
 * Clicking an axis button puts that component back to resetValue. True when a value
 * changed.
 */
bool
renderAxisRow(const ANSICHAR* label,
              float (&values)[3],
              float speed,
              float resetValue,
              const ANSICHAR* format,
              const ANSICHAR* const (&tooltips)[3])
{
  ImGui::PushID(label);
  InspectorWidgetsUI::label(label);

  const float buttonSize = ImGui::GetFrameHeight();
  const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
  const float fieldWidth = Math::max(
      (ImGui::GetContentRegionAvail().x - 3.0f * buttonSize - 2.0f * spacing) / 3.0f, 1.0f);

  bool bChanged = false;
  for (uint32 axis = 0; axis < 3; ++axis) {
    if (axis > 0) {
      ImGui::SameLine(0.0f, spacing);
    }
    ImGui::PushStyleColor(ImGuiCol_Button, kAxisColors[axis]);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, kAxisHoverColors[axis]);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, kAxisColors[axis]);
    if (ImGui::Button(kAxisLabels[axis], ImVec2(buttonSize, buttonSize))) {
      values[axis] = resetValue;
      bChanged = true;
    }
    ImGui::PopStyleColor(3);
    ImGui::SetItemTooltip("%s, click to reset", tooltips[axis]);

    // The field touches its button, so both read as one control.
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::SetNextItemWidth(fieldWidth);
    bChanged |= ImGui::DragFloat(kAxisFieldIds[axis], &values[axis], speed, 0.0f, 0.0f, format);
  }
  ImGui::PopID();
  return bChanged;
}

Span<const UUID>
getMaterialTypes()
{
  static const Array<UUID, 2> types = {AssetTypeTraits<MaterialAsset>::getTypeId(),
                                       AssetTypeTraits<MaterialInstanceAsset>::getTypeId()};
  return types;
}

template<typename AssetType>
Span<const UUID>
getAssetTypes()
{
  static const UUID type = AssetTypeTraits<AssetType>::getTypeId();
  return Span<const UUID>(&type, 1);
}

template<typename AssetType>
SPtr<AssetType>
loadAs(const UUID& assetId)
{
  const SPtr<IAsset> asset = InspectorWidgetsUI::loadAsset(assetId);
  return asset && asset->isTypeOf<AssetType>() ? std::static_pointer_cast<AssetType>(asset)
                                               : nullptr;
}

UUID
getAssetId(const SPtr<IAsset>& asset, const UUID& fallback)
{
  return asset ? asset->getUUID() : fallback;
}

/*
 * The material's values under a closed node: they belong to the shared asset, so they are
 * one click away instead of filling the section.
 */
void
renderMaterialValues(const SPtr<MaterialInterfaceAsset>& material)
{
  if (!material) {
    return;
  }
  const bool bOpen = ImGui::TreeNodeEx("##materialValues", ImGuiTreeNodeFlags_None,
                                       ICON_FA_PALETTE "  %s values", material->getName());
  ImGui::SetItemTooltip("The material is shared: every object using it changes");
  if (bOpen) {
    MaterialEditorUI::render(material);
    ImGui::TreePop();
  }
}

/*
 * A label in the column and a text after it, for values that are only shown.
 */
void
renderInfoRow(const ANSICHAR* label, const ANSICHAR* text)
{
  InspectorWidgetsUI::label(label);
  ImGui::TextUnformatted(text);
}
} // namespace

/*
 */
void
InspectorUI::renderInspectorUI()
{
  // The id stays "Inspector", so layouts saved before the rename keep the panel's place.
  ImGui::Begin(ICON_FA_INFO_CIRCLE "  Object Inspector###Inspector", nullptr);
  SPtr<GameObject> selected = EditorSelection::getSelectedGameObject();
  // Dragging a Scene Graph row selects it as the drag starts, so while the button is held
  // the object shown when it went down stays, and the drag can end on one of its fields.
  // The drop arrives on the frame the button is released, while the payload still exists.
  if (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !ImGui::GetDragDropPayload()) {
    m_shownObject = selected;
  }
  else if (SPtr<GameObject> shown = m_shownObject.lock(); shown && shown->getScene()) {
    selected = std::move(shown);
  }
  if (!selected) {
    m_rotationOwner = nullptr;
    ImGui::TextDisabled("Select an object in the scene or the Scene Graph.");
    ImGui::TextDisabled("Double click an asset in the Content Browser to inspect it.");
    ImGui::End();
    return;
  }

  // What an instance holds comes from its prefab and is not saved with the scene, so it is
  // shown but cannot be edited; only the instance's own name and transform can.
  GameObject* instance = selected->getOutermostPrefabInstance();
  const bool bOwnTransform = !instance || instance == selected.get();
  renderObjectHeader(*selected, instance == nullptr);
  if (instance) {
    renderPrefabInstance(*selected, *instance);
  }
  ImGui::Separator();

  ImGui::BeginDisabled(!bOwnTransform);
  if (passesFilter("Transform")) {
    renderTransform(*selected);
  }
  ImGui::EndDisabled();

  ImGui::BeginDisabled(instance != nullptr);
  const Vector<UniquePtr<Component>>& components = selected->getComponents();
  // Removing, moving or replacing waits for applyPending, so the list does not change here.
  for (const UniquePtr<Component>& component : components) {
    renderComponent(*component);
  }
  ImGui::EndDisabled();
  if (!instance) {
    ComponentSectionUI::applyPending(*selected);
  }
  ImGui::End();
}

/*
 */
void
InspectorUI::renderObjectHeader(GameObject& gameObject, bool bEditable)
{
  if (m_headerOwner != &gameObject) {
    m_headerOwner = &gameObject;
    StringUtils::copyToBuffer(m_uuidText, gameObject.getUUID().toString());
  }

  const ImGuiStyle& style = ImGui::GetStyle();
  const ANSICHAR* addText = ICON_FA_PLUS "  Add Component";
  const float addWidth = ImGui::CalcTextSize(addText).x + style.FramePadding.x * 2.0f;
  const float nameWidth =
      Math::max(ImGui::GetContentRegionAvail().x - addWidth - style.ItemSpacing.x, 1.0f);

  // An object inside an instance cannot be renamed; the instance root can.
  GameObject* instance = gameObject.getOutermostPrefabInstance();
  ImGui::BeginDisabled(instance && instance != &gameObject);
  renderName(gameObject, nameWidth);
  ImGui::EndDisabled();
  ImGui::SameLine();
  ImGui::BeginDisabled(!bEditable);
  ComponentSectionUI::renderAddButton(gameObject, addWidth);
  ImGui::EndDisabled();

  // Only the active object is edited here; the others move with it through the gizmo.
  const SIZE_T selectedCount = EditorSelection::getSelection().size();
  if (selectedCount > 1) {
    ImGui::TextDisabled(ICON_FA_LAYER_GROUP "  %u selected, showing the last one",
                        static_cast<uint32>(selectedCount));
    ImGui::SameLine();
  }
  const Scene* scene = gameObject.getScene();
  if (scene && scene->getLevels().size() > 1) {
    if (const SceneLevel* level = scene->findLevelById(gameObject.getLevel())) {
      ImGui::TextDisabled(ICON_FA_LAYER_GROUP "  %s", level->name.c_str());
      ImGui::SetItemTooltip("The level the object belongs to");
      ImGui::SameLine();
    }
  }
  // The start of the id is enough to tell objects apart; the whole one is copied.
  ImGui::TextDisabled(ICON_FA_FINGERPRINT "  %.8s", m_uuidText);
  ImGui::SetItemTooltip("%s\nClick to copy the id", m_uuidText);
  if (ImGui::IsItemClicked()) {
    ImGui::SetClipboardText(m_uuidText);
  }

  ImGui::SetNextItemWidth(-FLT_MIN);
  ImGui::InputTextWithHint("##filter", ICON_FA_FILTER "  Filter components", m_filter,
                           sizeof(m_filter), ImGuiInputTextFlags_EscapeClearsAll);
}

/*
 * The name changes once the field is left or Enter is pressed, so a rename is one undo step
 * and the Scene Graph does not change on every key.
 */
void
InspectorUI::renderName(GameObject& gameObject, float width)
{
  if (m_nameOwner != &gameObject || !m_bEditingName) {
    m_nameOwner = &gameObject;
    StringUtils::copyToBuffer(m_nameBuffer, gameObject.getName());
  }
  ImGui::SetNextItemWidth(width);
  ImGui::InputText("##Name", m_nameBuffer, sizeof(m_nameBuffer));
  m_bEditingName = ImGui::IsItemActive();
  if (ImGui::IsItemDeactivatedAfterEdit()) {
    const StringView name = StringUtils::trimView(StringView(m_nameBuffer));
    if (!name.empty() && name != gameObject.getName()) {
      EditorScene::recordChange(gameObject, "Rename");
      gameObject.setName(String(name));
    }
  }
}

/*
 */
bool
InspectorUI::passesFilter(const ANSICHAR* name) const
{
  return m_filter[0] == '\0' || StringUtils::containsIgnoreCase(name, StringView(m_filter));
}

/*
 * Engine types have a hand-written body; described types (plugins, text, audio, post
 * process) draw their entries; anything else only gets the header, so it can still be
 * disabled, removed or moved.
 */
void
InspectorUI::renderComponent(Component& component)
{
  const UUID& typeId = component.getTypeId();
  const ComponentTypeInfo info = ComponentSectionUI::getTypeInfo(typeId);
  const ANSICHAR* name = info.name;
  if (typeId == TypeTraits<ScriptComponent>::getTypeId()) {
    // A script section is named after its script, which is what the user looks for.
    const SPtr<ScriptAsset>& script = static_cast<ScriptComponent&>(component).getScript();
    if (script) {
      name = script->getName();
    }
    if (!passesFilter(name) && !passesFilter(info.name)) {
      return;
    }
  }
  else if (!passesFilter(name)) {
    return;
  }

  if (ComponentEditorUI::renderComponent(component)) {
    return;
  }
  if (!ComponentSectionUI::begin(component, info.icon, name)) {
    return;
  }
  if (typeId == TypeTraits<ModelComponent>::getTypeId()) {
    renderModelComponent(static_cast<ModelComponent&>(component));
  }
  else if (typeId == TypeTraits<AnimatorComponent>::getTypeId()) {
    renderAnimatorComponent(static_cast<AnimatorComponent&>(component));
  }
  else if (typeId == TypeTraits<ShapeComponent>::getTypeId()) {
    renderShapeComponent(static_cast<ShapeComponent&>(component));
  }
  else if (typeId == TypeTraits<SpriteComponent>::getTypeId()) {
    renderSpriteComponent(static_cast<SpriteComponent&>(component));
  }
  else if (typeId == TypeTraits<SpriteAnimatorComponent>::getTypeId()) {
    renderSpriteAnimatorComponent(static_cast<SpriteAnimatorComponent&>(component));
  }
  else if (typeId == TypeTraits<DirectionalLightComponent>::getTypeId() ||
           typeId == TypeTraits<PointLightComponent>::getTypeId() ||
           typeId == TypeTraits<SpotLightComponent>::getTypeId()) {
    renderLightComponent(static_cast<LightComponent&>(component));
  }
  else if (typeId == TypeTraits<SkyLightComponent>::getTypeId()) {
    renderSkyLightComponent(static_cast<SkyLightComponent&>(component));
  }
  else if (typeId == TypeTraits<CameraComponent>::getTypeId()) {
    renderCameraComponent(static_cast<CameraComponent&>(component));
  }
  else if (typeId == TypeTraits<ScriptComponent>::getTypeId()) {
    renderScriptComponent(static_cast<ScriptComponent&>(component));
  }
  else {
    ImGui::TextDisabled("This component has no editor.");
  }
  ComponentSectionUI::end();
}

/*
 */
void
InspectorUI::renderPrefabInstance(GameObject& selected, GameObject& instance)
{
  const SPtr<IAsset> asset = AssetManager::instance().getAsset(instance.getPrefab());
  const SPtr<PrefabAsset> prefab = asset ? asset->as<PrefabAsset>() : nullptr;
  const ANSICHAR* prefabName = prefab ? prefab->getName() : "(missing)";
  if (&selected == &instance) {
    ImGui::TextDisabled(ICON_FA_CUBES "  Instance of %s", prefabName);
  }
  else {
    ImGui::TextDisabled(ICON_FA_CUBES "  Part of %s, an instance of %s",
                        instance.getName().c_str(), prefabName);
  }

  if (prefab && ImGui::SmallButton("Edit Prefab")) {
    EditorScene::requestEditPrefab(prefab);
  }
  if (&selected == &instance) {
    ImGui::SameLine();
    if (ImGui::SmallButton("Unpack")) {
      // The content stays; it is saved with the scene from now on.
      EditorScene::recordChange(instance, "Unpack");
      instance.setPrefab(UUID::null());
    }
  }
}

/*
 */
void
InspectorUI::renderTransform(GameObject& gameObject)
{
  const bool bOpen = ImGui::CollapsingHeader(ICON_FA_VECTOR_SQUARE "  Transform###Transform",
                                             ImGuiTreeNodeFlags_DefaultOpen);
  ImGui::SetItemTooltip("Right click to reset");

  Transform& transform = gameObject.getTransform();
  // Every instance is placed where it is dropped, so the prefab keeps no position; its
  // rotation and scale are what new instances start with.
  const bool bPrefabRoot = &gameObject == EditorScene::getPrefabRoot().get();
  if (ImGui::BeginPopupContextItem("##transformMenu")) {
    if (ImGui::MenuItem("Reset Position", nullptr, false, !bPrefabRoot)) {
      EditorScene::recordChange(gameObject, "Reset Position");
      transform.setLocalPosition(Vector3::ZERO);
    }
    if (ImGui::MenuItem("Reset Rotation")) {
      EditorScene::recordChange(gameObject, "Reset Rotation");
      transform.setLocalRotation(Quaternion::IDENTITY);
    }
    if (ImGui::MenuItem("Reset Scale")) {
      EditorScene::recordChange(gameObject, "Reset Scale");
      transform.setLocalScale(Vector3::UNIT);
    }
    ImGui::EndPopup();
  }
  if (!bOpen) {
    return;
  }

  // Read again also when something else (the viewport gizmo) turned the object.
  if (m_rotationOwner != &gameObject || transform.getLocalRotation() != m_rotationShown) {
    m_rotationOwner = &gameObject;
    m_rotationShown = transform.getLocalRotation();
    const Rotator rotator = transform.getLocalRotation().toRotator();
    m_rotationDegrees[0] = rotator.roll.valueDegree();
    m_rotationDegrees[1] = rotator.pitch.valueDegree();
    m_rotationDegrees[2] = rotator.yaw.valueDegree();
  }

  if (bPrefabRoot) {
    ImGui::TextWrapped("Prefab root: position is locked, each instance goes where it is "
                       "dropped. Rotation and scale are what new instances start with; "
                       "placed instances keep their own.");
  }

  const Vector3& position = transform.getLocalPosition();
  float positionValues[3] = {position.x, position.y, position.z};
  static constexpr const ANSICHAR* kPositionTooltips[3] = {"X (forward)", "Y (right)",
                                                           "Z (up)"};
  ImGui::BeginDisabled(bPrefabRoot);
  if (renderAxisRow("Position", positionValues, 0.01f, 0.0f, "%.3f", kPositionTooltips)) {
    EditorScene::recordChange(gameObject, "Move");
    transform.setLocalPosition(
        Vector3(positionValues[0], positionValues[1], positionValues[2]));
  }
  ImGui::EndDisabled();

  static constexpr const ANSICHAR* kRotationTooltips[3] = {
      "Roll (around X)", "Pitch (around Y)", "Yaw (around Z)"};
  if (renderAxisRow("Rotation", m_rotationDegrees, 0.5f, 0.0f, "%.1f", kRotationTooltips)) {
    EditorScene::recordChange(gameObject, "Rotate");
    transform.setLocalRotation(
        Quaternion(Rotator(m_rotationDegrees[1], m_rotationDegrees[2], m_rotationDegrees[0])));
    m_rotationShown = transform.getLocalRotation();
  }

  const Vector3& scale = transform.getLocalScale();
  float scaleValues[3] = {scale.x, scale.y, scale.z};
  static constexpr const ANSICHAR* kScaleTooltips[3] = {"X", "Y", "Z"};
  if (renderAxisRow("Scale", scaleValues, 0.01f, 1.0f, "%.3f", kScaleTooltips)) {
    EditorScene::recordChange(gameObject, "Scale");
    transform.setLocalScale(Vector3(scaleValues[0], scaleValues[1], scaleValues[2]));
  }
  ImGui::Spacing();
}

/*
 */
void
InspectorUI::renderModelComponent(ModelComponent& modelComponent)
{
  GameObject& gameObject = *modelComponent.getOwner();
  const SPtr<Model>& model = modelComponent.getModel();
  const uint32 nodeIndex = modelComponent.getNodeIndex();

  if (modelComponent.isWholeModel()) {
    UUID modelId = getAssetId(modelComponent.getModelAsset(), UUID::null());
    const AssetSlotDesc slot{.label = "Model",
                             .typeIds = getAssetTypes<ModelAsset>(),
                             .noneText = "None"};
    if (InspectorWidgetsUI::assetSlot(slot, modelId)) {
      EditorScene::recordChange(gameObject, "Set Model");
      modelComponent.setModel(loadAs<ModelAsset>(modelId));
    }
  }
  else if (model && nodeIndex < model->getNodeCount()) {
    const ANSICHAR* nodeName = model->getNodes()[nodeIndex].name.c_str();
    const SPtr<ModelAsset>& modelAsset = modelComponent.getModelAsset();
    renderInfoRow("Model", modelAsset ? modelAsset->getName() : "(missing)");
    InspectorWidgetsUI::label("Part");
    if (modelComponent.getMeshIndex() == ModelComponent::ALL) {
      ImGui::Text("Node %s", nodeName);
    }
    else {
      ImGui::Text("Node %s, mesh %u", nodeName, modelComponent.getMeshIndex());
    }
  }

  if (model && modelComponent.isWholeModel()) {
    InspectorWidgetsUI::label("Nodes");
    ImGui::Text("%u", model->getNodeCount());
  }
  if (model && model->hasSkeleton()) {
    const SPtr<SkeletonAsset>& skeleton = model->getSkeleton();
    renderInfoRow("Skeleton", skeleton ? skeleton->getName() : "(missing)");
#if USING(CH_DEBUG_DRAW)
    InspectorWidgetsUI::label("Show Skeleton", "Draws the bones in the viewport");
    bool bShowSkeleton = ViewportTools::areSkeletonsVisible();
    if (ImGui::Checkbox("##ShowSkeleton", &bShowSkeleton)) {
      ViewportTools::setSkeletonsVisible(bShowSkeleton);
    }
#endif // USING(CH_DEBUG_DRAW)
  }

  const Vector<uint32>& usedSlots = modelComponent.getUsedMaterialSlots();
  if (usedSlots.empty()) {
    return;
  }
  ImGui::SeparatorText("Materials");
  for (const uint32 slot : usedSlots) {
    ImGui::PushID(static_cast<int32>(slot));
    renderMaterialSlot(modelComponent, slot);
    ImGui::PopID();
  }
}

/*
 * Clearing a slot only drops this object's override; the model's own material stays.
 */
void
InspectorUI::renderMaterialSlot(ModelComponent& modelComponent, uint32 slot)
{
  GameObject& gameObject = *modelComponent.getOwner();
  const ModelMaterialSlot& modelSlot = modelComponent.getModel()->getMaterialSlots()[slot];
  const SPtr<MaterialInterfaceAsset>& material = modelComponent.getMaterial(slot);
  const bool bOverride = modelComponent.getMaterialOverride(slot) != nullptr;

  UUID materialId = getAssetId(material, UUID::null());
  const AssetSlotDesc desc{
      .label = modelSlot.name.c_str(),
      .typeIds = getMaterialTypes(),
      .noneText = "None",
      .tooltip = bOverride ? "Set on this object only; clear it to use the model's material"
                           : "The model's material; picking another sets it on this object "
                             "only",
      .bCanClear = bOverride};
  if (InspectorWidgetsUI::assetSlot(desc, materialId)) {
    EditorScene::recordChange(gameObject, materialId.isNull() ? "Clear Material"
                                                              : "Set Material");
    modelComponent.setMaterial(
        slot, MaterialInterfaceAsset::fromAsset(InspectorWidgetsUI::loadAsset(materialId)));
  }
  renderMaterialValues(modelComponent.getMaterial(slot));
}

/*
 * Only the sizes the shape's type reads are shown; the others keep their values, so
 * switching the type back finds them again. A drag builds a new mesh on every change,
 * which is cheap at these vertex counts.
 */
void
InspectorUI::renderShapeComponent(ShapeComponent& shapeComponent)
{
  GameObject& gameObject = *shapeComponent.getOwner();

  ShapeDesc shape = shapeComponent.getShape();
  bool bChanged = false;
  InspectorWidgetsUI::label("Type");
  if (ImGui::BeginCombo("##Type", MeshGenerator::getName(shape.type))) {
    for (uint32 i = 0; i < static_cast<uint32>(ShapeType::COUNT); ++i) {
      const ShapeType type = static_cast<ShapeType>(i);
      if (ImGui::Selectable(MeshGenerator::getName(type), type == shape.type)) {
        bChanged |= type != shape.type;
        shape.type = type;
      }
    }
    ImGui::EndCombo();
  }

  const float minSize = MeshGenerator::MIN_SIZE;
  constexpr float kMaxSize = 100000.0f;
  constexpr float kSizeSpeed = 0.01f;
  const auto dragCount = [&bChanged](const ANSICHAR* label, const ANSICHAR* tooltip,
                                     uint32& value, uint32 low, uint32 high) {
    InspectorWidgetsUI::label(label, tooltip);
    ImGui::PushID(label);
    int32 count = static_cast<int32>(value);
    if (ImGui::DragInt("##count", &count, 0.2f, static_cast<int32>(low),
                       static_cast<int32>(high), "%d", ImGuiSliderFlags_AlwaysClamp)) {
      value = static_cast<uint32>(count);
      bChanged = true;
    }
    ImGui::PopID();
  };
  switch (shape.type) {
    case ShapeType::Plane:
      InspectorWidgetsUI::label("Size");
      bChanged |= ImGui::DragFloat2("##Size", &shape.size.x, kSizeSpeed, minSize, kMaxSize);
      dragCount("Subdivisions", nullptr, shape.subdivisions, 1,
                MeshGenerator::MAX_SUBDIVISIONS);
      break;
    case ShapeType::Box:
      InspectorWidgetsUI::label("Size");
      bChanged |= ImGui::DragFloat3("##Size", &shape.size.x, kSizeSpeed, minSize, kMaxSize);
      break;
    case ShapeType::Sphere:
    case ShapeType::Capsule:
    case ShapeType::Cylinder:
    case ShapeType::Cone:
      InspectorWidgetsUI::label("Radius");
      bChanged |= ImGui::DragFloat("##Radius", &shape.radius, kSizeSpeed, minSize, kMaxSize);
      if (shape.type != ShapeType::Sphere) {
        InspectorWidgetsUI::label("Height", shape.type == ShapeType::Capsule
                                                ? "From tip to tip; at least twice the radius"
                                                : nullptr);
        bChanged |=
            ImGui::DragFloat("##Height", &shape.height, kSizeSpeed, minSize, kMaxSize);
      }
      dragCount("Segments", "Sides around the Z axis", shape.segments,
                MeshGenerator::MIN_SEGMENTS, MeshGenerator::MAX_SEGMENTS);
      if (shape.type == ShapeType::Sphere || shape.type == ShapeType::Capsule) {
        dragCount("Rings", "Rows from pole to pole", shape.rings, MeshGenerator::MIN_RINGS,
                  MeshGenerator::MAX_RINGS);
      }
      break;
    case ShapeType::COUNT:
      break;
  }
  if (bChanged) {
    EditorScene::recordChange(gameObject, "Edit Shape");
    shapeComponent.setShape(shape);
  }

  // Picking a material sets it on this shape only; editing it changes the shared asset.
  UUID materialId = getAssetId(shapeComponent.getMaterial(), shapeComponent.getMaterialId());
  const AssetSlotDesc slot{.label = "Material",
                           .typeIds = getMaterialTypes(),
                           .noneText = "Default",
                           .missingText = "Missing material"};
  if (InspectorWidgetsUI::assetSlot(slot, materialId)) {
    EditorScene::recordChange(gameObject, materialId.isNull() ? "Clear Material"
                                                              : "Set Material");
    shapeComponent.setMaterial(
        MaterialInterfaceAsset::fromAsset(InspectorWidgetsUI::loadAsset(materialId)));
  }
  renderMaterialValues(shapeComponent.getMaterial());
}

/*
 */
void
InspectorUI::renderLightComponent(LightComponent& light)
{
  GameObject& gameObject = *light.getOwner();
  PointLightComponent* pointLight = gameObject.getComponent<PointLightComponent>();
  SpotLightComponent* spotLight = gameObject.getComponent<SpotLightComponent>();
  if (pointLight != &light) {
    pointLight = nullptr;
  }
  if (spotLight != &light) {
    spotLight = nullptr;
  }

  const LinearColor& color = light.getColor();
  float colorValues[3] = {color.r, color.g, color.b};
  InspectorWidgetsUI::label("Color");
  if (ImGui::ColorEdit3("##Color", colorValues, ImGuiColorEditFlags_Float)) {
    EditorScene::recordChange(gameObject, "Edit Color");
    light.setColor(LinearColor(colorValues[0], colorValues[1], colorValues[2], 1.0f));
  }

  float intensity = light.getIntensity();
  InspectorWidgetsUI::label("Intensity");
  if (ImGui::DragFloat("##Intensity", &intensity, 0.05f, 0.0f, 10000.0f)) {
    EditorScene::recordChange(gameObject, "Edit Intensity");
    light.setIntensity(intensity);
  }

  bool bCastShadows = light.getCastShadows();
  InspectorWidgetsUI::label("Cast Shadows");
  if (ImGui::Checkbox("##CastShadows", &bCastShadows)) {
    EditorScene::recordChange(gameObject, "Edit Cast Shadows");
    light.setCastShadows(bCastShadows);
  }

  if (pointLight) {
    float range = pointLight->getRange();
    InspectorWidgetsUI::label("Range");
    if (ImGui::DragFloat("##Range", &range, 0.1f, 0.0f, 100000.0f)) {
      EditorScene::recordChange(gameObject, "Edit Range");
      pointLight->setRange(range);
    }
  }

  if (spotLight) {
    float range = spotLight->getRange();
    InspectorWidgetsUI::label("Range");
    if (ImGui::DragFloat("##Range", &range, 0.1f, 0.0f, 100000.0f)) {
      EditorScene::recordChange(gameObject, "Edit Range");
      spotLight->setRange(range);
    }
    float inner = spotLight->getInnerConeAngle().valueDegree();
    float outer = spotLight->getOuterConeAngle().valueDegree();
    InspectorWidgetsUI::label("Inner Angle");
    const bool bInnerChanged =
        ImGui::SliderFloat("##InnerAngle", &inner, 0.0f, 89.0f, "%.1f deg");
    InspectorWidgetsUI::label("Outer Angle");
    const bool bOuterChanged =
        ImGui::SliderFloat("##OuterAngle", &outer, 0.0f, 89.0f, "%.1f deg");
    if (bInnerChanged || bOuterChanged) {
      EditorScene::recordChange(gameObject, "Edit Cone");
      spotLight->setConeAngles(Degree(inner), Degree(outer));
    }
  }
}

/*
 * Every field is one undo step per edit; a drag records once, when it starts, because the
 * open history entry already holds the object.
 */
void
InspectorUI::renderSpriteComponent(SpriteComponent& spriteComponent)
{
  GameObject& gameObject = *spriteComponent.getOwner();

  // The image shown; a texture, an atlas or one of its frames can be dropped on it.
  constexpr ImVec2 kPreviewSize(64.0f, 64.0f);
  const SPtr<SpriteAtlasAsset>& atlas = spriteComponent.getAtlas();
  const SPtr<TextureAsset>& texture = spriteComponent.getTexture();
  const ITexture* gpuTexture = texture ? texture->getTexture().get() : nullptr;
  const uint64 textureId = gpuTexture ? ImGuiRenderer::getTextureId(*gpuTexture) : 0;
  InspectorWidgetsUI::label("Preview", "Drop a texture, an atlas or an atlas frame here");
  if (atlas) {
    ImGui::BeginGroup();
    SpriteAtlasEditorUI::drawFrame(*atlas, spriteComponent.getFrame(), kPreviewSize.x,
                                   kPreviewSize.y);
    ImGui::EndGroup();
  }
  else if (textureId != 0) {
    ImGui::Image(static_cast<ImTextureID>(textureId), kPreviewSize);
  }
  else {
    ImGui::Button("##noSpriteTexture", kPreviewSize);
  }
  if (ImGui::BeginDragDropTarget()) {
    SPtr<SpriteAtlasAsset> droppedAtlas;
    uint32 droppedFrame = 0;
    if (SPtr<TextureAsset> dropped = AssetDragDrop::acceptTexture()) {
      EditorScene::recordChange(gameObject, "Set Sprite Texture");
      spriteComponent.setTexture(dropped);
    }
    else if (SPtr<SpriteAtlasAsset> droppedSheet = AssetDragDrop::acceptSpriteAtlas()) {
      EditorScene::recordChange(gameObject, "Set Sprite Atlas");
      spriteComponent.setAtlasFrame(droppedSheet, 0);
    }
    else if (AssetDragDrop::acceptSpriteFrame(droppedAtlas, droppedFrame)) {
      EditorScene::recordChange(gameObject, "Set Sprite Frame");
      spriteComponent.setAtlasFrame(droppedAtlas, droppedFrame);
    }
    ImGui::EndDragDropTarget();
  }

  // An atlas replaces the texture: the sprite shows one of its frames.
  UUID atlasId = getAssetId(atlas, spriteComponent.getAtlasId());
  const AssetSlotDesc atlasSlot{.label = "Atlas",
                                .typeIds = getAssetTypes<SpriteAtlasAsset>(),
                                .noneText = "None",
                                .missingText = "Missing atlas",
                                .tooltip = "Shows one frame of the atlas instead of a texture"};
  if (InspectorWidgetsUI::assetSlot(atlasSlot, atlasId)) {
    if (atlasId.isNull()) {
      EditorScene::recordChange(gameObject, "Clear Sprite Atlas");
      spriteComponent.setTexture(nullptr);
    }
    else if (SPtr<SpriteAtlasAsset> picked = loadAs<SpriteAtlasAsset>(atlasId)) {
      EditorScene::recordChange(gameObject, "Set Sprite Atlas");
      spriteComponent.setAtlasFrame(picked, 0);
    }
  }
  if (atlas) {
    uint32 frame = spriteComponent.getFrame();
    InspectorWidgetsUI::label("Frame");
    if (SpriteAtlasEditorUI::pickFrame("##Frame", *atlas, frame)) {
      EditorScene::recordChange(gameObject, "Set Sprite Frame");
      spriteComponent.setFrame(frame);
    }
  }
  else {
    UUID textureAssetId = getAssetId(texture, spriteComponent.getTextureId());
    const AssetSlotDesc textureSlot{.label = "Texture",
                                    .typeIds = getAssetTypes<TextureAsset>(),
                                    .noneText = "None (a white square)",
                                    .missingText = "Missing texture"};
    if (InspectorWidgetsUI::assetSlot(textureSlot, textureAssetId)) {
      EditorScene::recordChange(gameObject, "Set Sprite Texture");
      spriteComponent.setTexture(loadAs<TextureAsset>(textureAssetId));
    }
    if (texture) {
      InspectorWidgetsUI::label("Size");
      ImGui::TextDisabled("%u x %u px", texture->getWidth(), texture->getHeight());
    }
  }

  // An atlas frame brings its own rectangle and pivot.
  ImGui::BeginDisabled(atlas != nullptr);
  Vector2 sourcePosition = spriteComponent.getSourcePosition();
  Vector2 sourceSize = spriteComponent.getSourceSize();
  InspectorWidgetsUI::label("Source Position",
                            "Top left corner of the part of the texture shown, in pixels");
  bool bRectChanged = ImGui::DragFloat2("##SourcePosition", &sourcePosition.x, 1.0f, 0.0f,
                                        100000.0f, "%.0f");
  InspectorWidgetsUI::label("Source Size", "In pixels; 0 shows the whole texture");
  bRectChanged |=
      ImGui::DragFloat2("##SourceSize", &sourceSize.x, 1.0f, 0.0f, 100000.0f, "%.0f");
  if (bRectChanged) {
    EditorScene::recordChange(gameObject, "Edit Source Rect");
    spriteComponent.setSourceRect(sourcePosition, sourceSize);
  }
  ImGui::EndDisabled();

  float pixelsPerUnit = spriteComponent.getPixelsPerUnit();
  InspectorWidgetsUI::label("Pixels Per Unit");
  if (ImGui::DragFloat("##PixelsPerUnit", &pixelsPerUnit, 0.5f,
                       SpriteComponent::MIN_PIXELS_PER_UNIT, 100000.0f, "%.2f")) {
    EditorScene::recordChange(gameObject, "Edit Pixels Per Unit");
    spriteComponent.setPixelsPerUnit(pixelsPerUnit);
  }

  Vector2 pivot = spriteComponent.getPivot();
  ImGui::BeginDisabled(atlas != nullptr);
  InspectorWidgetsUI::label("Pivot", "(0, 0) is the bottom left corner, (1, 1) the top right "
                                     "one");
  if (ImGui::DragFloat2("##Pivot", &pivot.x, 0.01f, -10.0f, 10.0f, "%.2f")) {
    EditorScene::recordChange(gameObject, "Edit Pivot");
    spriteComponent.setPivot(pivot);
  }
  ImGui::EndDisabled();

  LinearColor color = spriteComponent.getColor();
  InspectorWidgetsUI::label("Color");
  if (ImGui::ColorEdit4("##Color", &color.r, ImGuiColorEditFlags_Float)) {
    EditorScene::recordChange(gameObject, "Edit Color");
    spriteComponent.setColor(color);
  }

  bool bFlipX = spriteComponent.isFlippedX();
  bool bFlipY = spriteComponent.isFlippedY();
  InspectorWidgetsUI::label("Flip");
  bool bFlipChanged = ImGui::Checkbox("X##Flip", &bFlipX);
  ImGui::SameLine();
  bFlipChanged |= ImGui::Checkbox("Y##Flip", &bFlipY);
  if (bFlipChanged) {
    EditorScene::recordChange(gameObject, "Edit Flip");
    spriteComponent.setFlip(bFlipX, bFlipY);
  }

  int32 sortingLayer = spriteComponent.getSortingLayer();
  int32 order = spriteComponent.getOrder();
  InspectorWidgetsUI::label("Sorting Layer",
                            "Lower layers draw first, so higher ones cover them");
  bool bSortingChanged = ImGui::DragInt("##SortingLayer", &sortingLayer, 0.1f, INT16_MIN,
                                        INT16_MAX, "%d", ImGuiSliderFlags_AlwaysClamp);
  InspectorWidgetsUI::label("Order in Layer",
                            "Within a layer, lower orders draw first, so higher ones cover "
                            "them");
  bSortingChanged |= ImGui::DragInt("##Order", &order, 0.1f, INT16_MIN, INT16_MAX, "%d",
                                    ImGuiSliderFlags_AlwaysClamp);
  if (bSortingChanged) {
    EditorScene::recordChange(gameObject, "Edit Sorting");
    spriteComponent.setSorting(static_cast<int16>(sortingLayer), static_cast<int16>(order));
  }

  constexpr const ANSICHAR* kBlendNames[] = {"Alpha", "Additive"};
  static_assert(sizeof(kBlendNames) / sizeof(kBlendNames[0]) ==
                static_cast<SIZE_T>(SpriteBlendMode::COUNT));
  int32 blendMode = static_cast<int32>(spriteComponent.getBlendMode());
  InspectorWidgetsUI::label("Blend");
  if (ImGui::Combo("##Blend", &blendMode, kBlendNames,
                   static_cast<int32>(SpriteBlendMode::COUNT))) {
    EditorScene::recordChange(gameObject, "Edit Blend");
    spriteComponent.setBlendMode(static_cast<SpriteBlendMode>(blendMode));
  }

  constexpr const ANSICHAR* kFilterNames[] = {"Point", "Linear"};
  static_assert(sizeof(kFilterNames) / sizeof(kFilterNames[0]) ==
                static_cast<SIZE_T>(SpriteFilter::COUNT));
  int32 filter = static_cast<int32>(spriteComponent.getFilter());
  InspectorWidgetsUI::label("Filter", "Point keeps pixel art sharp; Linear smooths scaled "
                                      "images");
  if (ImGui::Combo("##Filter", &filter, kFilterNames,
                   static_cast<int32>(SpriteFilter::COUNT))) {
    EditorScene::recordChange(gameObject, "Edit Filter");
    spriteComponent.setFilter(static_cast<SpriteFilter>(filter));
  }

  ScriptPropertyValue material;
  material.type = ScriptPropertyType::SpriteMaterial;
  material.object = spriteComponent.getMaterialId();
  const PropertyWidgetDesc materialDesc{
      .label = "Material",
      .tooltip = "Shared: editing it changes every sprite that uses it"};
  if (PropertyWidgetsUI::render(materialDesc, material, gameObject)) {
    EditorScene::recordChange(gameObject, "Set Sprite Material");
    spriteComponent.setMaterialId(material.object);
  }
}

/*
 * The image turns with the GameObject's rotation, so it has no angle of its own here.
 */
void
InspectorUI::renderSkyLightComponent(SkyLightComponent& skyLight)
{
  GameObject& gameObject = *skyLight.getOwner();

  const SPtr<TextureAsset>& texture = skyLight.getTexture();
  UUID imageId = getAssetId(texture, skyLight.getTextureId());
  const AssetSlotDesc slot{.label = "Image",
                           .typeIds = getAssetTypes<TextureAsset>(),
                           .noneText = "None",
                           .missingText = "Missing image",
                           .tooltip = "An equirectangular HDR image"};
  if (InspectorWidgetsUI::assetSlot(slot, imageId)) {
    EditorScene::recordChange(gameObject, imageId.isNull() ? "Clear Sky Image"
                                                           : "Set Sky Image");
    skyLight.setTexture(loadAs<TextureAsset>(imageId));
  }

  // Equirectangular images are twice as wide as tall.
  const ITexture* gpuTexture = texture ? texture->getTexture().get() : nullptr;
  if (gpuTexture) {
    InspectorWidgetsUI::label("Preview");
    const float width = ImGui::GetContentRegionAvail().x;
    ImGui::Image(static_cast<ImTextureID>(ImGuiRenderer::getTextureId(*gpuTexture)),
                 ImVec2(width, width * 0.5f));
  }

  float intensity = skyLight.getIntensity();
  InspectorWidgetsUI::label("Intensity");
  if (ImGui::DragFloat("##Intensity", &intensity, 0.01f, 0.0f, 1000.0f)) {
    EditorScene::recordChange(gameObject, "Edit Intensity");
    skyLight.setIntensity(intensity);
  }

  bool bShowSky = skyLight.getShowSky();
  InspectorWidgetsUI::label("Show Sky", "Draws the image behind the scene");
  if (ImGui::Checkbox("##ShowSky", &bShowSky)) {
    EditorScene::recordChange(gameObject, "Edit Show Sky");
    skyLight.setShowSky(bShowSky);
  }
}

/*
 */
void
InspectorUI::renderScriptComponent(ScriptComponent& scriptComponent)
{
  GameObject& gameObject = *scriptComponent.getOwner();

  const SPtr<ScriptAsset>& script = scriptComponent.getScript();
  UUID scriptId = getAssetId(script, scriptComponent.getScriptId());
  const AssetSlotDesc slot{.label = "Script",
                           .typeIds = getAssetTypes<ScriptAsset>(),
                           .noneText = "None",
                           .missingText = "Missing script",
                           .bCanClear = false};
  if (InspectorWidgetsUI::assetSlot(slot, scriptId)) {
    if (SPtr<ScriptAsset> picked = loadAs<ScriptAsset>(scriptId)) {
      EditorScene::recordChange(gameObject, "Set Script");
      scriptComponent.setScript(picked);
    }
  }

  if (EditorScene::isPlaying()) {
    InspectorWidgetsUI::label("State");
    if (scriptComponent.isRunning()) {
      ImGui::TextColored(kGoodColor, "Running");
    }
    else if (scriptComponent.hasFailed()) {
      ImGui::TextColored(kBadColor, "Stopped after an error (see the Output Log)");
    }
    else {
      ImGui::TextDisabled("Not started");
    }
    if (script && scriptComponent.isEnabled()) {
      ImGui::SameLine();
      if (ImGui::SmallButton(ICON_FA_REDO "  Restart")) {
        static_cast<void>(scriptComponent.restart());
      }
      ImGui::SetItemTooltip("Runs onDestroy, then a new self and onStart");
    }
  }
  ScriptPropertiesUI::render(scriptComponent);
}

/*
 * The camera looks along the GameObject's forward axis, so it has no direction of its own
 * here.
 */
void
InspectorUI::renderCameraComponent(CameraComponent& camera)
{
  GameObject& gameObject = *camera.getOwner();

  const Scene* scene = gameObject.getScene();
  const CameraComponent* active = scene ? scene->getActiveCamera() : nullptr;
  InspectorWidgetsUI::label("Active",
                            "Only enabled cameras can be the one a game views through");
  if (active == &camera) {
    ImGui::TextColored(kGoodColor, ICON_FA_CHECK "  This camera");
  }
  else if (active) {
    ImGui::TextDisabled("%s", active->getOwner()->getName().c_str());
  }
  else {
    ImGui::TextDisabled("None");
  }

  int32 priority = camera.getPriority();
  InspectorWidgetsUI::label("Priority",
                            "The enabled camera with the highest priority is the one a game "
                            "views through (the last one among equals); scripts can pick "
                            "another with Scene.setActiveCamera");
  if (ImGui::DragInt("##Priority", &priority, 0.1f)) {
    EditorScene::recordChange(gameObject, "Edit Priority");
    camera.setPriority(priority);
  }

  constexpr const ANSICHAR* kProjectionNames[] = {"Perspective", "Orthographic"};
  static_assert(sizeof(kProjectionNames) / sizeof(kProjectionNames[0]) ==
                static_cast<SIZE_T>(CameraProjectionType::COUNT));
  int32 projection = static_cast<int32>(camera.getProjectionType());
  InspectorWidgetsUI::label("Projection");
  if (ImGui::Combo("##Projection", &projection, kProjectionNames,
                   static_cast<int32>(CameraProjectionType::COUNT))) {
    EditorScene::recordChange(gameObject, "Edit Projection");
    camera.setProjectionType(static_cast<CameraProjectionType>(projection));
  }

  if (camera.getProjectionType() == CameraProjectionType::Perspective) {
    float fieldOfView = camera.getFieldOfView().valueDegree();
    InspectorWidgetsUI::label("Field of View", "Horizontal");
    if (ImGui::SliderFloat("##FieldOfView", &fieldOfView, 1.0f, 170.0f, "%.1f deg")) {
      EditorScene::recordChange(gameObject, "Edit Field of View");
      camera.setFieldOfView(Degree(fieldOfView));
    }
  }
  else {
    float size = camera.getOrthographicSize();
    InspectorWidgetsUI::label("Size", "Half the visible height, in world units");
    if (ImGui::DragFloat("##Size", &size, 0.05f, 0.001f, 100000.0f)) {
      EditorScene::recordChange(gameObject, "Edit Size");
      camera.setOrthographicSize(size);
    }
  }

  float nearPlane = camera.getNearClipPlane();
  float farPlane = camera.getFarClipPlane();
  InspectorWidgetsUI::label("Near Plane");
  const bool bNearChanged = ImGui::DragFloat("##NearPlane", &nearPlane, 0.01f, 0.001f,
                                             farPlane * 0.5f, "%.3f",
                                             ImGuiSliderFlags_Logarithmic);
  InspectorWidgetsUI::label("Far Plane");
  const bool bFarChanged = ImGui::DragFloat("##FarPlane", &farPlane, 1.0f, nearPlane * 2.0f,
                                            1000000.0f, "%.1f", ImGuiSliderFlags_Logarithmic);
  if (bNearChanged || bFarChanged) {
    EditorScene::recordChange(gameObject, "Edit Clip Planes");
    camera.setClipPlanes(nearPlane, farPlane);
  }

  ImGui::SeparatorText("Preview");
  CameraPreviewUI::renderInspectorView(EditorSelection::getSelectedGameObject());
}

/*
 * Changing the animation or the speed is an undo step; scrubbing the time is not, like the
 * Animator's timeline.
 */
void
InspectorUI::renderSpriteAnimatorComponent(SpriteAnimatorComponent& animator)
{
  GameObject& gameObject = *animator.getOwner();

  const SPtr<SpriteAtlasAsset>& atlas = animator.getAtlas();
  const SpriteComponent* sprite = gameObject.getComponent<SpriteComponent>();
  const bool bOfferSpriteAtlas = sprite && sprite->getAtlas() && sprite->getAtlas() != atlas;
  const float useWidth = ImGui::GetFrameHeight();
  const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
  const float rowRight = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  UUID atlasId = getAssetId(atlas, animator.getAtlasId());
  const AssetSlotDesc slot{.label = "Atlas",
                           .typeIds = getAssetTypes<SpriteAtlasAsset>(),
                           .noneText = "None",
                           .missingText = "Missing atlas",
                           .trailingWidth = bOfferSpriteAtlas ? useWidth + spacing : 0.0f};
  if (InspectorWidgetsUI::assetSlot(slot, atlasId)) {
    EditorScene::recordChange(gameObject, "Set Animator Atlas");
    animator.setAtlas(loadAs<SpriteAtlasAsset>(atlasId));
  }
  if (bOfferSpriteAtlas) {
    ImGui::SameLine(0.0f, 0.0f);
    ImGui::SetCursorScreenPos(ImVec2(rowRight - useWidth, ImGui::GetItemRectMin().y));
    if (InspectorWidgetsUI::iconButton(ICON_FA_LINK, "Use the Sprite's atlas")) {
      EditorScene::recordChange(gameObject, "Set Animator Atlas");
      animator.setAtlas(sprite->getAtlas());
    }
  }
  if (!atlas) {
    return;
  }

  String animation = animator.getAnimationName();
  InspectorWidgetsUI::label("Animation");
  if (SpriteAtlasEditorUI::pickAnimation("##Animation", *atlas, animation)) {
    EditorScene::recordChange(gameObject, "Set Animation");
    static_cast<void>(animator.play(animation, true));
  }
  bool bPlaying = animator.isPlaying();
  InspectorWidgetsUI::label("Playing",
                            "Saved with the scene: the animation plays when the scene starts");
  if (ImGui::Checkbox("##Playing", &bPlaying)) {
    EditorScene::recordChange(gameObject, bPlaying ? "Play Animation" : "Pause Animation");
    if (bPlaying && animator.isFinished()) {
      static_cast<void>(animator.play(animator.getAnimationName(), true));
    }
    else {
      animator.setPlaying(bPlaying && !animator.getAnimationName().empty());
    }
  }
  ImGui::SameLine();
  if (ImGui::SmallButton(ICON_FA_STOP "  Stop")) {
    EditorScene::recordChange(gameObject, "Stop Animation");
    animator.stop();
  }

  float speed = animator.getSpeed();
  InspectorWidgetsUI::label("Speed", "Negative plays backwards");
  if (ImGui::DragFloat("##Speed", &speed, 0.01f, -10.0f, 10.0f, "%.2f")) {
    EditorScene::recordChange(gameObject, "Edit Animation Speed");
    animator.setSpeed(speed);
  }
  const uint32 index = atlas->getAtlas().findAnimation(animator.getAnimationName());
  if (index != SpriteAtlas::NOT_FOUND) {
    const float duration = atlas->getAtlas().getAnimations()[index].getDuration();
    float time = animator.getTime();
    InspectorWidgetsUI::label("Time");
    if (ImGui::SliderFloat("##Time", &time, 0.0f, duration, "%.2f s")) {
      animator.setTime(time);
    }
  }
}

/*
 */
void
InspectorUI::renderAnimatorComponent(AnimatorComponent& animator)
{
  GameObject& gameObject = *animator.getOwner();

  const SPtr<AnimationGraphAsset>& graphAsset = animator.getGraphAsset();
  UUID graphId = getAssetId(graphAsset, UUID::null());
  const AssetSlotDesc graphSlot{.label = "Graph",
                                .typeIds = getAssetTypes<AnimationGraphAsset>(),
                                .noneText = "None (plays clips)",
                                .tooltip = "Optional: a state machine that picks the clips"};
  if (InspectorWidgetsUI::assetSlot(graphSlot, graphId)) {
    EditorScene::recordChange(gameObject, graphId.isNull() ? "Clear Animation Graph"
                                                           : "Set Animation Graph");
    animator.setGraph(loadAs<AnimationGraphAsset>(graphId));
  }
  if (graphAsset && animator.getGraphAsset() == graphAsset) {
    if (EditorScene::isPlaying()) {
      // The Inspector shows the active selected object, which the editor holds shared.
      const SPtr<GameObject>& selected = EditorSelection::getSelectedGameObject();
      if (ImGui::SmallButton(ICON_FA_BUG "  Debug in Graph Editor") &&
          selected.get() == &gameObject) {
        AnimationGraphEditorUI::debugAnimator(selected);
      }
    }
    if (animator.hasGraph() && !animator.getGraphInstance().isBound()) {
      ImGui::TextDisabled("The graph does not run: the object has no model, or the graph "
                          "has errors (see the Animation Graph Editor).");
    }
    else if (animator.hasGraph()) {
      renderAnimationGraphState(animator.getGraphInstance());
    }
    else {
      ImGui::TextDisabled("The graph could not be loaded.");
    }
  }

  const SPtr<AnimationClipAsset>& clipAsset = animator.getClipAsset();
  UUID clipId = getAssetId(clipAsset, UUID::null());
  const AssetSlotDesc clipSlot{.label = animator.hasGraph() ? "Clip Over Graph" : "Clip",
                               .typeIds = getAssetTypes<AnimationClipAsset>(),
                               .noneText = "None"};
  if (InspectorWidgetsUI::assetSlot(clipSlot, clipId)) {
    EditorScene::recordChange(gameObject, clipId.isNull() ? "Clear Animation"
                                                          : "Set Animation");
    animator.play(loadAs<AnimationClipAsset>(clipId));
  }

  const ModelComponent* model = gameObject.getComponent<ModelComponent>();
  if (!model || !model->isWholeModel()) {
    ImGui::TextDisabled("Needs a whole model on this object.");
  }
  if (animator.getClip()) {
    if (model && model->isWholeModel() && !animator.hasBoundTracks()) {
      ImGui::TextDisabled("No node of this model has the name of a track.");
    }
    AnimationTimelineUI::render(animator, true);
  }
}

/*
 */
void
InspectorUI::renderAnimationGraphState(AnimationGraphInstance& instance)
{
  const AnimationGraph& graph = *instance.getGraph();
  const Vector<AnimationLayer>& layers = graph.getLayers();
  for (uint32 l = 0; l < layers.size(); ++l) {
    const AnimationLayer& layer = layers[l];
    const AnimationState& state = layer.states[instance.getCurrentState(l)];
    InspectorWidgetsUI::label(layer.name.c_str());
    ImGui::TextDisabled("%s%s, time %.2f", state.name.c_str(),
                        instance.isInTransition(l) ? " (fading in)" : "",
                        instance.getStateTime(l));
  }

  const Vector<AnimationParameter>& parameters = graph.getParameters();
  if (parameters.empty() ||
      !ImGui::TreeNodeEx("Parameters (not saved)###GraphParameters",
                         ImGuiTreeNodeFlags_DefaultOpen)) {
    return;
  }
  for (uint32 i = 0; i < parameters.size(); ++i) {
    const AnimationParameter& parameter = parameters[i];
    ImGui::PushID(static_cast<int32>(i));
    InspectorWidgetsUI::label(parameter.name.c_str());
    switch (parameter.type) {
    case AnimationParameterType::Float: {
      float value = instance.getFloat(i);
      if (ImGui::DragFloat("##value", &value, 0.05f)) {
        instance.setFloat(i, value);
      }
      break;
    }
    case AnimationParameterType::Int: {
      int32 value = instance.getInt(i);
      if (ImGui::DragInt("##value", &value)) {
        instance.setInt(i, value);
      }
      break;
    }
    case AnimationParameterType::Bool: {
      bool bValue = instance.getBool(i);
      if (ImGui::Checkbox("##value", &bValue)) {
        instance.setBool(i, bValue);
      }
      break;
    }
    case AnimationParameterType::Trigger:
      if (ImGui::Button("Fire")) {
        instance.setTrigger(i);
      }
      if (instance.getBool(i)) {
        ImGui::SameLine();
        ImGui::TextDisabled("waiting for a transition");
      }
      break;
    }
    ImGui::PopID();
  }
  ImGui::TreePop();
}

} // namespace chEngineSDK
