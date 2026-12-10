/************************************************************************/
/**
 * @file chEditorVisibility.h
 * @author AccelMR
 * @date 2026/12/10
 * @brief Objects hidden in the editor viewport while editing.
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"

namespace chEngineSDK {
class GameObject;
class Scene;

/**
 * Exists so objects in the way can be hidden from the viewport while editing, like the eye of
 * Unreal's Outliner. Hiding an object hides everything under it. It is a view filter only: it
 * is not saved, is no undo step, does not mark the scene changed and does nothing during Play.
 * The hidden objects are kept by UUID, so undo and Play keep them hidden, and are forgotten
 * when another scene opens.
 */
class EditorVisibility
{
 public:
  /**
   * Call once per frame before the viewport is extracted. While something is hidden it walks
   * the scene once to know every hidden object, children included.
   */
  static void
  update(const Scene& scene);

  static void
  toggle(const GameObject& gameObject);

  /**
   * True when the eye of this object itself is off.
   */
  NODISCARD static bool
  isHiddenItself(const GameObject& gameObject);

  /**
   * True when the object or one of its parents is hidden, as of the last update.
   */
  NODISCARD static bool
  isHidden(const GameObject* gameObject);

  NODISCARD static bool
  hasHiddenObjects();

  static void
  showAll();

  /**
   * Every hidden object of the last update, for the viewport's extract and picking; null while
   * nothing is hidden or during Play.
   */
  NODISCARD static const UnorderedSet<const GameObject*>*
  getHiddenObjects();
};

} // namespace chEngineSDK
