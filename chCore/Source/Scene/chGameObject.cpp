/************************************************************************/
/**
 * @file chGameObject.cpp
 * @author AccelMR
 * @date 2025/10/29
 * @brief
 *  GameObject class representing an entity in the scene.
 */
/************************************************************************/
#include "chGameObject.h"

#include "chComponentRegister.h"

#include "chAlgorithm.h"
#include "chBox.h"
#include "chMath.h"
#include "chScene.h"
#include "chScriptManager.h"
#include "chScriptObjectTypes.h"
#include "chStringUtils.h"

namespace chEngineSDK {

/*
 */
GameObject::GameObject(const String& name, Scene* scene)
 : Object(name, UUID::createRandom()),
   m_scene(scene)
{
  m_transform.m_owner = this;
}

/*
 */
GameObject::~GameObject()
{
  // Children kept alive elsewhere must not stay registered in a scene they left.
  if (m_scene) {
    setRegisteredRecursive(false);
  }
  if (m_scriptHandle != ScriptClassInfo::NO_REFERENCE) {
    ScriptTraits<GameObject>::release(*this);
  }
}

/*
 */
bool
GameObject::isDestroyRequested() const
{
  for (const GameObject* current = this; current; current = current->m_parent) {
    if (current->m_bDestroyRequested) {
      return true;
    }
  }
  return false;
}

/*
 */
GameObject*
GameObject::getOutermostPrefabInstance()
{
  GameObject* outermost = nullptr;
  for (GameObject* current = this; current; current = current->m_parent) {
    if (!current->m_prefab.isNull()) {
      outermost = current;
    }
  }
  return outermost;
}

/*
 */
SceneLevelId
GameObject::getLevel() const
{
  const GameObject* root = this;
  while (root->m_parent) {
    root = root->m_parent;
  }
  return root->m_level;
}

/*
 */
Matrix4
GameObject::getCurrentWorldMatrix() const
{
  bool bChainDirty = false;
  for (const GameObject* current = this; current && !bChainDirty;
       current = current->getParent()) {
    bChainDirty = current->getTransform().isDirty();
  }
  if (!bChainDirty) {
    return m_transform.getWorldMatrix();
  }
  Matrix4 world = m_transform.getLocalMatrix();
  for (const GameObject* parent = getParent(); parent; parent = parent->getParent()) {
    world = world * parent->getTransform().getLocalMatrix();
  }
  return world;
}

/*
 */
bool
GameObject::getHierarchyWorldBounds(AABox& outBounds) const
{
  bool bFound = false;
  const auto addBounds = [&outBounds, &bFound](const AABox& bounds) {
    if (bFound) {
      outBounds.growToIncludeBox(bounds);
    }
    else {
      outBounds = bounds;
      bFound = true;
    }
  };

  AABox bounds(Vector3::ZERO, Vector3::ZERO);
  for (const UniquePtr<Component>& component : m_components) {
    if (component->getWorldBounds(bounds)) {
      addBounds(bounds);
    }
  }
  for (const SPtr<GameObject>& child : m_children) {
    if (child->getHierarchyWorldBounds(bounds)) {
      addBounds(bounds);
    }
  }
  return bFound;
}

/*
 */
void
GameObject::formatTo(String& output, const FormatSpec& spec) const
{
  CH_PARAMETER_UNUSED(spec);
  output += "GameObject(";
  output += m_name;
  output += ", ";
  output += m_uuid.toString();
  output += ')';
}

/*
 */
String
GameObject::toString() const
{
  return StringUtils::toString(*this);
}

/*
 */
Component&
GameObject::attachComponent(UniquePtr<Component>&& component, const UUID& typeId)
{
  component->m_owner = this;
  component->m_typeId = typeId;
  Component& attached = *component;
  m_components.push_back(std::move(component));

  if (m_scene && attached.isEnabled()) {
    attached.setRegistered(true);
  }
  return attached;
}

/*
 */
Component*
GameObject::addComponentByType(const UUID& typeId)
{
  UniquePtr<Component> component = ComponentRegister::create(typeId);
  if (!component) {
    return nullptr;
  }
  return &attachComponent(std::move(component), typeId);
}

/*
 */
void
GameObject::removeComponent(Component& component)
{
  CH_ASSERT(component.getOwner() == this);
  if (component.isRegistered()) {
    component.setRegistered(false);
  }
  Algorithm::removeFirstIf(m_components, [&component](const UniquePtr<Component>& owned) {
    return owned.get() == &component;
  });
}

#if USING(CH_EDITOR)
/*
 */
Component&
GameObject::replaceComponent(Component& component, UniquePtr<Component>&& replacement)
{
  CH_ASSERT(component.getOwner() == this);
  CH_ASSERT(replacement && !replacement->getOwner());
  if (component.isRegistered()) {
    component.setRegistered(false);
  }
  replacement->m_owner = this;
  replacement->m_typeId = component.getTypeId();
  replacement->m_enabled = component.isEnabled();
  Component& attached = *replacement;
  for (UniquePtr<Component>& owned : m_components) {
    if (owned.get() == &component) {
      owned = std::move(replacement);
      break;
    }
  }
  if (m_scene && attached.isEnabled()) {
    attached.setRegistered(true);
  }
  return attached;
}

/*
 */
void
GameObject::moveComponent(const Component& component, SIZE_T index)
{
  SIZE_T from = m_components.size();
  for (SIZE_T i = 0; i < m_components.size(); ++i) {
    if (m_components[i].get() == &component) {
      from = i;
      break;
    }
  }
  if (from == m_components.size()) {
    return;
  }
  index = Math::min(index, m_components.size() - 1);
  UniquePtr<Component> moved = std::move(m_components[from]);
  m_components.erase(m_components.begin() + static_cast<int64>(from));
  m_components.insert(m_components.begin() + static_cast<int64>(index), std::move(moved));
}
#endif // USING(CH_EDITOR)

/*
 */
void
GameObject::setRegisteredRecursive(bool registered)
{
  for (const UniquePtr<Component>& component : m_components) {
    if (component->isEnabled()) {
      component->setRegistered(registered);
    }
  }
  for (const SPtr<GameObject>& child : m_children) {
    child->setRegisteredRecursive(registered);
  }
  if (!registered && m_scene) {
    if (m_dirtyTransformSlot != NO_SLOT) {
      m_scene->removeDirtyTransform(*this);
    }
    m_scene = nullptr;
  }
}

/*
 */
void
GameObject::markTransformDirty()
{
  if (m_scene) {
    m_scene->addDirtyTransform(*this);
  }
}

/*
 */
void
GameObject::updateWorldMatrices(const Matrix4& parentWorldMatrix)
{
  m_transform.updateWorldMatrix(parentWorldMatrix);
  for (const UniquePtr<Component>& component : m_components) {
    if (component->isRegistered()) {
      component->onTransformChanged();
    }
  }

  for (const SPtr<GameObject>& child : m_children) {
    child->updateWorldMatrices(m_transform.getWorldMatrix());
  }
}

} // namespace chEngineSDK
