/************************************************************************/
/**
 * @file chComponentSectionUI.h
 * @author AccelMR
 * @date 2026/12/09
 * @brief The header every component section of the Object Inspector shares, and Add
 *        Component.
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"

#include "chUUID.h"

namespace chEngineSDK {
class Component;
class GameObject;

/**
 * How the inspector names a component type and how Add Component offers it.
 */
struct ComponentTypeInfo
{
  const ANSICHAR* icon = nullptr;
  const ANSICHAR* name = nullptr;
  const ANSICHAR* category = nullptr;
  bool bAllowMultiple = false;
  // Types sharing a group other than 0 exclude each other (one light per object).
  uint32 exclusiveGroup = 0;
};

/**
 * Exists so every component section looks and behaves the same, whoever draws its body: a
 * header with the enabled box, the icon and name (grayed while disabled) and a menu (the
 * button at its right, or a right click) with Reset, Remove, Move Up, Move Down, Copy and
 * Paste. Menu actions wait until every section is drawn, since they change the component
 * list being walked. It also draws Add Component, which lists the engine's components, the
 * described ones of plugins and the project's scripts.
 */
class ComponentSectionUI
{
 public:
  /**
   * Draws the header of the component's section. True when the section is open; then draw
   * its body and call end().
   */
  static bool
  begin(Component& component, const ANSICHAR* icon, const ANSICHAR* name);

  static void
  end();

  /**
   * Applies the menu action picked while the sections were drawn. Call once after them.
   */
  static void
  applyPending(GameObject& gameObject);

  /**
   * The Add Component button with its popup; width 0 fills the row.
   */
  static void
  renderAddButton(GameObject& gameObject, float width);

  /**
   * How a type shows: the engine's own types, the described ones, or its registered name.
   */
  NODISCARD static ComponentTypeInfo
  getTypeInfo(const UUID& typeId);
};

} // namespace chEngineSDK
