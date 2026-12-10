/************************************************************************/
/**
 * @file chEditorVisibility.cpp
 * @author AccelMR
 * @date 2026/12/10
 * @brief Objects hidden in the editor viewport while editing.
 */
/************************************************************************/

#include "chEditorVisibility.h"

#include "chEditorScene.h"
#include "chGameObject.h"
#include "chScene.h"

namespace chEngineSDK {

namespace {
struct VisibilityState {
  UnorderedSet<UUID> hiddenIds;
  UnorderedSet<const GameObject*> hiddenObjects;
  // The edited scene the ids belong to; Play copies keep its UUIDs, other scenes do not.
  const Scene* scene = nullptr;
  bool bActive = false;
};

VisibilityState&
getState()
{
  static VisibilityState state;
  return state;
}

void
collectHidden(VisibilityState& state, const Vector<SPtr<GameObject>>& gameObjects,
              bool bHidden)
{
  for (const SPtr<GameObject>& gameObject : gameObjects) {
    const bool bThisHidden = bHidden || state.hiddenIds.contains(gameObject->getUUID());
    if (bThisHidden) {
      state.hiddenObjects.insert(gameObject.get());
    }
    collectHidden(state, gameObject->getChildren(), bThisHidden);
  }
}
} // namespace

/*
 */
void
EditorVisibility::update(const Scene& scene)
{
  VisibilityState& state = getState();
  state.hiddenObjects.clear();
  state.bActive = false;
  if (EditorScene::isPlaying()) {
    return;
  }
  if (state.scene != &scene) {
    state.scene = &scene;
    state.hiddenIds.clear();
  }
  if (state.hiddenIds.empty()) {
    return;
  }
  collectHidden(state, scene.getRootGameObjects(), false);
  state.bActive = true;
}

/*
 */
void
EditorVisibility::toggle(const GameObject& gameObject)
{
  VisibilityState& state = getState();
  const UUID& id = gameObject.getUUID();
  if (!state.hiddenIds.erase(id)) {
    state.hiddenIds.insert(id);
  }
}

/*
 */
bool
EditorVisibility::isHiddenItself(const GameObject& gameObject)
{
  return getState().hiddenIds.contains(gameObject.getUUID());
}

/*
 */
bool
EditorVisibility::isHidden(const GameObject* gameObject)
{
  const VisibilityState& state = getState();
  return state.bActive && gameObject && state.hiddenObjects.contains(gameObject);
}

/*
 */
bool
EditorVisibility::hasHiddenObjects()
{
  return !getState().hiddenIds.empty();
}

/*
 */
void
EditorVisibility::showAll()
{
  getState().hiddenIds.clear();
}

/*
 */
const UnorderedSet<const GameObject*>*
EditorVisibility::getHiddenObjects()
{
  const VisibilityState& state = getState();
  return state.bActive ? &state.hiddenObjects : nullptr;
}

} // namespace chEngineSDK
