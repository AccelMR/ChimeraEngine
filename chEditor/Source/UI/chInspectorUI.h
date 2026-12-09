/************************************************************************/
/**
 * @file chInspectorUI.h
 * @author AccelMR
 * @date 2025/10/29
 * @details
 *  Inspector UI class for the Chimera Editor.
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"

#include "chQuaternion.h"

namespace chEngineSDK {
class AnimationGraphInstance;
class AnimatorComponent;
class CameraComponent;
class Component;
class LightComponent;
class ScriptComponent;
class ShapeComponent;
class SpriteAnimatorComponent;
class SpriteComponent;
class SkyLightComponent;

/**
 * Exists so the selected GameObject of the open scene can be seen and edited: its name,
 * transform and components, drawn in the order the object holds them, each under the header
 * every component shares. Assets have their own window, the Asset Inspector.
 */
class InspectorUI
{
 public:
  InspectorUI() = default;

  void
  renderInspectorUI();

 private:
  /**
   * Name, Add Component, the id and level, and the component filter.
   */
  void
  renderObjectHeader(GameObject& gameObject, bool bEditable);

  void
  renderName(GameObject& gameObject, float width);

  /**
   * The section of one component, when its name passes the filter.
   */
  void
  renderComponent(Component& component);

  NODISCARD bool
  passesFilter(const ANSICHAR* name) const;

  /**
   * Says which prefab selected comes from, with buttons to edit or unpack it.
   */
  void
  renderPrefabInstance(GameObject& selected, GameObject& instance);

  void
  renderTransform(GameObject& gameObject);

  void
  renderModelComponent(ModelComponent& modelComponent);

  void
  renderShapeComponent(ShapeComponent& shapeComponent);

  void
  renderSpriteComponent(SpriteComponent& spriteComponent);

  void
  renderSpriteAnimatorComponent(SpriteAnimatorComponent& animator);

  void
  renderLightComponent(LightComponent& light);

  void
  renderSkyLightComponent(SkyLightComponent& skyLight);

  void
  renderCameraComponent(CameraComponent& camera);

  void
  renderScriptComponent(ScriptComponent& scriptComponent);

  void
  renderAnimatorComponent(AnimatorComponent& animator);

  /**
   * The state of every layer and the parameters, which can be changed to try the graph in
   * the editor (they are not saved).
   */
  void
  renderAnimationGraphState(AnimationGraphInstance& instance);

  void
  renderMaterialSlot(ModelComponent& modelComponent, uint32 slot);

  // The rotation is edited as angles but stored as a quaternion, and converting back each
  // frame would make the angles jump (a yaw of 180 can come back as pitch and roll 180).
  // So the angles are kept while the same object stays selected.
  const GameObject* m_rotationOwner = nullptr;
  // Roll, pitch, yaw: the turns around X, Y and Z, so they share the axis colors.
  float m_rotationDegrees[3] = {0.0f, 0.0f, 0.0f};
  // The rotation the angles were last read from or written to.
  Quaternion m_rotationShown = Quaternion::IDENTITY;

  // The object shown, kept while the left button is held (see renderInspectorUI).
  WeakPtr<GameObject> m_shownObject;

  // Read again from the object whenever the field is not being typed in.
  const GameObject* m_nameOwner = nullptr;
  ANSICHAR m_nameBuffer[256] = "";
  bool m_bEditingName = false;

  // Made when another object shows, so the header formats nothing per frame.
  const GameObject* m_headerOwner = nullptr;
  ANSICHAR m_uuidText[40] = "";
  ANSICHAR m_filter[64] = "";
};

} // namespace chEngineSDK
