/************************************************************************/
/**
 * @file chSceneGraphUI.cpp
 * @author AccelMR
 * @date 2025/10/29
 * @details
 *  Scene graph UI class for the Chimera Editor.
 */
/************************************************************************/

#include "chSceneGraphUI.h"

#include "chAlgorithm.h"
#include "chAnimatorComponent.h"
#include "chAssetDragDrop.h"
#include "chAssetManager.h"
#include "chAudioSourceComponent.h"
#include "chCameraComponent.h"
#include "chComponentSectionUI.h"
#include "chContentAssetUI.h"
#include "chEditorCamera.h"
#include "chEditorCommands.h"
#include "chEditorScene.h"
#include "chEditorSelection.h"
#include "chEditorVisibility.h"
#include "chGameObject.h"
#include "chLightComponent.h"
#include "chMath.h"
#include "chModel.h"
#include "chModelAsset.h"
#include "chModelComponent.h"
#include "chModelExpand.h"
#include "chPrefabAsset.h"
#include "chScene.h"
#include "chSceneManager.h"
#include "chScriptAsset.h"
#include "chScriptComponent.h"
#include "chShapeComponent.h"
#include "chSkyLightComponent.h"
#include "chSpriteAnimatorComponent.h"
#include "chSpriteComponent.h"
#include "chStringUtils.h"
#include "chTextComponent.h"

#include "imgui.h"

#include "../../Content/Fonts/IconsFontAwsome5.h"

namespace chEngineSDK {

namespace {
const SPtr<GameObject> kNoParent;

// How often a search looks at the scene again when nothing told it the scene changed.
constexpr float kSearchRefreshSeconds = 0.5f;
// Component icons shown at the end of a row before "+N".
constexpr uint32 kMaxComponentIcons = 5;

/*
 * Kinds of object the search can keep, one bit each.
 */
enum ObjectKind : uint32 {
  kKindLights = 1u << 0,
  kKindCameras = 1u << 1,
  kKindModels = 1u << 2,
  kKindShapes = 1u << 3,
  kKindSprites = 1u << 4,
  kKindText = 1u << 5,
  kKindAudio = 1u << 6,
  kKindPrefabs = 1u << 7,
  kKindScripts = 1u << 8,
};

struct KindInfo {
  uint32 bit;
  const ANSICHAR* label;
};

constexpr KindInfo kKinds[] = {
    {kKindLights, ICON_FA_LIGHTBULB "  Lights"},
    {kKindCameras, ICON_FA_VIDEO "  Cameras"},
    {kKindModels, ICON_FA_CUBE "  Models"},
    {kKindShapes, ICON_FA_SHAPES "  Shapes"},
    {kKindSprites, ICON_FA_IMAGE "  Sprites"},
    {kKindText, ICON_FA_FONT "  Text"},
    {kKindAudio, ICON_FA_VOLUME_UP "  Audio"},
    {kKindPrefabs, ICON_FA_CUBES "  Prefab Instances"},
    {kKindScripts, ICON_FA_FILE_CODE "  Scripts"},
};

uint32
getObjectKinds(const GameObject& gameObject)
{
  uint32 kinds = gameObject.getPrefab().isNull() ? 0 : kKindPrefabs;
  for (const UniquePtr<Component>& component : gameObject.getComponents()) {
    const UUID& typeId = component->getTypeId();
    if (typeId == TypeTraits<DirectionalLightComponent>::getTypeId()
        || typeId == TypeTraits<PointLightComponent>::getTypeId()
        || typeId == TypeTraits<SpotLightComponent>::getTypeId()
        || typeId == TypeTraits<SkyLightComponent>::getTypeId()) {
      kinds |= kKindLights;
    }
    else if (typeId == TypeTraits<CameraComponent>::getTypeId()) {
      kinds |= kKindCameras;
    }
    else if (typeId == TypeTraits<ModelComponent>::getTypeId()) {
      kinds |= kKindModels;
    }
    else if (typeId == TypeTraits<ShapeComponent>::getTypeId()) {
      kinds |= kKindShapes;
    }
    else if (typeId == TypeTraits<SpriteComponent>::getTypeId()
             || typeId == TypeTraits<SpriteAnimatorComponent>::getTypeId()) {
      kinds |= kKindSprites;
    }
    else if (typeId == TypeTraits<TextComponent>::getTypeId()) {
      kinds |= kKindText;
    }
    else if (typeId == TypeTraits<AudioSourceComponent>::getTypeId()) {
      kinds |= kKindAudio;
    }
    else if (typeId == TypeTraits<ScriptComponent>::getTypeId()) {
      kinds |= kKindScripts;
    }
  }
  return kinds;
}

/**
 * True when ancestor is gameObject or one of its parents, so deleting ancestor removes
 * gameObject too.
 */
bool
isInSubtree(const GameObject* gameObject, const GameObject& ancestor)
{
  for (; gameObject; gameObject = gameObject->getParent()) {
    if (gameObject == &ancestor) {
      return true;
    }
  }
  return false;
}

/*
 * A light, sky light or camera wins over a model on the same object, since that is what
 * such an object is for. outPrimary is the component the icon stands for (null for empty
 * objects and prefab instances), so the row does not show it again at its end.
 */
const ANSICHAR*
getObjectIcon(const GameObject& gameObject, const Component*& outPrimary)
{
  outPrimary = nullptr;
  if (!gameObject.getPrefab().isNull()) {
    return ICON_FA_CUBES;
  }
  const ANSICHAR* icon = nullptr;
  const Component* drawn = nullptr;
  const Component* audio = nullptr;
  for (const UniquePtr<Component>& component : gameObject.getComponents()) {
    const UUID& typeId = component->getTypeId();
    const ANSICHAR* exclusiveIcon = nullptr;
    if (typeId == TypeTraits<DirectionalLightComponent>::getTypeId()) {
      exclusiveIcon = ICON_FA_SUN;
    }
    else if (typeId == TypeTraits<PointLightComponent>::getTypeId()) {
      exclusiveIcon = ICON_FA_LIGHTBULB;
    }
    else if (typeId == TypeTraits<SpotLightComponent>::getTypeId()) {
      exclusiveIcon = ICON_FA_BULLSEYE;
    }
    else if (typeId == TypeTraits<SkyLightComponent>::getTypeId()) {
      exclusiveIcon = ICON_FA_CLOUD_SUN;
    }
    else if (typeId == TypeTraits<CameraComponent>::getTypeId()) {
      exclusiveIcon = ICON_FA_VIDEO;
    }
    if (exclusiveIcon) {
      outPrimary = component.get();
      return exclusiveIcon;
    }
    if (drawn) {
      continue;
    }
    if (typeId == TypeTraits<ModelComponent>::getTypeId()) {
      icon = ICON_FA_CUBE;
    }
    else if (typeId == TypeTraits<ShapeComponent>::getTypeId()) {
      icon = ICON_FA_SHAPES;
    }
    else if (typeId == TypeTraits<SpriteComponent>::getTypeId()) {
      icon = ICON_FA_IMAGE;
    }
    else if (typeId == TypeTraits<TextComponent>::getTypeId()) {
      icon = ICON_FA_FONT;
    }
    else if (typeId == TypeTraits<AudioSourceComponent>::getTypeId() && !audio) {
      audio = component.get();
    }
    if (icon) {
      drawn = component.get();
    }
  }
  // Sound only names objects that show nothing; what they draw names them better.
  if (icon) {
    outPrimary = drawn;
    return icon;
  }
  outPrimary = audio;
  return audio ? ICON_FA_VOLUME_UP : ICON_FA_DOT_CIRCLE;
}

template <typename ComponentType>
SPtr<GameObject>
createWithComponent(Scene& scene, const ANSICHAR* name, GameObject* parent)
{
  const SPtr<GameObject> gameObject = scene.createGameObject(name, parent);
  gameObject->addComponent<ComponentType>();
  return gameObject;
}

template <typename ComponentType>
SceneGraphCreateEntry
makeComponentEntry(const ANSICHAR* idName, const ANSICHAR* objectName, const ANSICHAR* icon,
                   const ANSICHAR* submenu)
{
  const String name(objectName);
  return {.id = StringUtils::format("Create.{0}", idName),
          .commandName = StringUtils::format("Create {0}", name),
          .menuLabel = submenu ? name : StringUtils::format("Create {0}", name),
          .icon = icon,
          .submenu = submenu,
          .create = [objectName](Scene& scene, GameObject* parent) {
            return createWithComponent<ComponentType>(scene, objectName, parent);
          }};
}

/*
 * The items of one submenu, or those outside any submenu when submenu is null; true for the
 * index of the one clicked.
 */
bool
renderCreateMenuItems(const ANSICHAR* submenu, SIZE_T& outClicked)
{
  const Vector<SceneGraphCreateEntry>& entries = SceneGraphUI::getCreateEntries();
  bool bClicked = false;
  for (SIZE_T i = 0; i < entries.size(); ++i) {
    const SceneGraphCreateEntry& entry = entries[i];
    const bool bSameMenu = submenu ? (entry.submenu && StringView(entry.submenu) == submenu)
                                   : entry.submenu == nullptr;
    if (!bSameMenu) {
      continue;
    }
    ImGui::PushID(static_cast<int32>(i));
    ImGui::TextUnformatted(entry.icon);
    ImGui::SameLine();
    if (ImGui::MenuItem(entry.menuLabel.c_str())) {
      outClicked = i;
      bClicked = true;
    }
    ImGui::PopID();
  }
  return bClicked;
}
} // namespace

/*
 */
const Vector<SceneGraphCreateEntry>&
SceneGraphUI::getCreateEntries()
{
  static const Vector<SceneGraphCreateEntry> entries = [] {
    Vector<SceneGraphCreateEntry> list;
    list.push_back({.id = "Create.Empty",
                    .commandName = "Create Empty Object",
                    .menuLabel = "Create Empty",
                    .icon = ICON_FA_PLUS,
                    .create = [](Scene& scene, GameObject* parent) {
                      return scene.createGameObject("GameObject", parent);
                    }});
    for (uint32 i = 0; i < static_cast<uint32>(ShapeType::COUNT); ++i) {
      const ShapeType type = static_cast<ShapeType>(i);
      const ANSICHAR* name = MeshGenerator::getName(type);
      list.push_back({.id = StringUtils::format("Create.Shape.{0}", name),
                      .commandName = StringUtils::format("Create Shape: {0}", name),
                      .menuLabel = name,
                      .icon = ICON_FA_SHAPES,
                      .submenu = "Shape",
                      .create = [type, name](Scene& scene, GameObject* parent) {
                        const SPtr<GameObject> gameObject =
                            scene.createGameObject(name, parent);
                        gameObject->addComponent<ShapeComponent>(ShapeDesc{.type = type});
                        return gameObject;
                      }});
    }
    list.push_back(
        makeComponentEntry<SpriteComponent>("Sprite", "Sprite", ICON_FA_IMAGE, nullptr));
    list.push_back({.id = "Create.Text",
                    .commandName = "Create Text",
                    .menuLabel = "Create Text",
                    .icon = ICON_FA_FONT,
                    .create = [](Scene& scene, GameObject* parent) {
                      const SPtr<GameObject> gameObject =
                          scene.createGameObject("Text", parent);
                      gameObject->addComponent<TextComponent>("Text");
                      return gameObject;
                    }});
    list.push_back(makeComponentEntry<DirectionalLightComponent>(
        "DirectionalLight", "Directional Light", ICON_FA_SUN, "Light"));
    list.push_back(makeComponentEntry<PointLightComponent>("PointLight", "Point Light",
                                                           ICON_FA_LIGHTBULB, "Light"));
    list.push_back(makeComponentEntry<SpotLightComponent>("SpotLight", "Spot Light",
                                                          ICON_FA_BULLSEYE, "Light"));
    list.push_back(makeComponentEntry<SkyLightComponent>("SkyLight", "Sky Light",
                                                         ICON_FA_CLOUD_SUN, "Light"));
    list.push_back(
        makeComponentEntry<CameraComponent>("Camera", "Camera", ICON_FA_VIDEO, nullptr));
    return list;
  }();
  return entries;
}

/*
 */
void
SceneGraphUI::createObject(SIZE_T entryIndex, GameObject* parent)
{
  const Vector<SceneGraphCreateEntry>& entries = getCreateEntries();
  const SPtr<Scene> scene = SceneManager::instance().getActiveScene().lock();
  if (!scene || entryIndex >= entries.size()) {
    return;
  }
  const SPtr<GameObject> gameObject =
      entries[entryIndex].create(*scene, parent ? parent : EditorScene::getDefaultParent());
  EditorSelection::setSelectedGameObject(gameObject);
  EditorScene::recordCreated(*gameObject, "Create");
  m_rangeAnchor = gameObject.get();
  beginRename(gameObject);
}

/*
 */
void
SceneGraphUI::renderSceneGraphUI()
{
  const SPtr<Scene> scene = SceneManager::instance().getActiveScene().lock();
  const ANSICHAR* sceneName = scene ? scene->getName().c_str() : "No Active Scene";
  if (m_windowTitle.empty() || m_titleSceneName != sceneName) {
    m_titleSceneName = sceneName;
    // "###" keeps the window ID fixed, so ImGui keeps its position and docking when the
    // scene changes.
    m_windowTitle = StringUtils::format(ICON_FA_SITEMAP "  Scene Graph - {0}###SceneGraph",
                                        m_titleSceneName);
  }

  ImGui::Begin(m_windowTitle.c_str(), &m_isVisible);
  if (!scene) {
    ImGui::End();
    return;
  }

  reportShortcutContext();
  renderToolbar();
  updateSearch(*scene);
  revealActiveObject();
  buildRows(*scene);

  // The arrow keys move the selection here, so ImGui's own keyboard navigation stays out.
  ImGui::BeginChild("##tree", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoNavInputs);
  handleKeyboard();

  const SIZE_T revealRow = m_revealTarget ? findRow(m_revealTarget) : NO_ROW;
  const SIZE_T renameRow = m_renaming ? findRow(m_renaming.get()) : NO_ROW;
  ImGuiListClipper clipper;
  clipper.Begin(static_cast<int32>(m_rows.size()));
  // Drawn even when scrolled away: the one to scroll to, and the one whose field has focus.
  if (revealRow != NO_ROW) {
    clipper.IncludeItemByIndex(static_cast<int32>(revealRow));
  }
  if (renameRow != NO_ROW) {
    clipper.IncludeItemByIndex(static_cast<int32>(renameRow));
  }
  while (clipper.Step()) {
    for (int32 i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
      renderRow(*scene, static_cast<SIZE_T>(i));
    }
  }
  clipper.End();

  if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)
      && !ImGui::IsAnyItemHovered()) {
    EditorSelection::clear();
  }
  renderEmptyAreaContextMenu(*scene);
  renderEmptyAreaDropTarget();
  ImGui::EndChild();

  applyPendingChanges(*scene);
  m_lastSeenActive = EditorSelection::getSelectedGameObject().get();
  ImGui::End();
}

/*
 */
void
SceneGraphUI::reportShortcutContext()
{
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    EditorCommands::setContextActive(EditorCommandContext::SceneGraph);
  }
}

/*
 */
void
SceneGraphUI::renameSelected()
{
  beginRename(EditorSelection::getSelectedGameObject());
}

/*
 */
void
SceneGraphUI::renderToolbar()
{
  if (ImGui::Button(ICON_FA_PLUS)) {
    ImGui::OpenPopup("CreatePopup");
  }
  ImGui::SetItemTooltip("Create an object");
  if (ImGui::BeginPopup("CreatePopup")) {
    renderCreateItems(nullptr);
    ImGui::EndPopup();
  }

  ImGui::SameLine();
  const ImGuiStyle& style = ImGui::GetStyle();
  const float filterWidth =
      ImGui::CalcTextSize(ICON_FA_FILTER).x + style.FramePadding.x * 2.0f;
  ImGui::SetNextItemWidth(-(filterWidth + style.ItemSpacing.x));
  ImGui::InputTextWithHint("##search", ICON_FA_SEARCH "  Search", m_searchBuffer,
                           sizeof(m_searchBuffer));
  ImGui::SameLine();
  renderTypeFilter();
}

/*
 */
void
SceneGraphUI::renderTypeFilter()
{
  const bool bActive = m_typeFilter != 0;
  if (bActive) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
  }
  if (ImGui::Button(ICON_FA_FILTER)) {
    ImGui::OpenPopup("TypeFilter");
  }
  if (bActive) {
    ImGui::PopStyleColor();
  }
  ImGui::SetItemTooltip("%s", bActive ? "Showing only some kinds of object"
                                      : "Show only some kinds of object");
  if (!ImGui::BeginPopup("TypeFilter")) {
    return;
  }
  for (const KindInfo& kind : kKinds) {
    bool bOn = (m_typeFilter & kind.bit) != 0;
    if (ImGui::Checkbox(kind.label, &bOn)) {
      m_typeFilter = bOn ? (m_typeFilter | kind.bit) : (m_typeFilter & ~kind.bit);
    }
  }
  ImGui::Separator();
  if (ImGui::Selectable("Show All Kinds", false,
                        bActive ? 0 : ImGuiSelectableFlags_Disabled)) {
    m_typeFilter = 0;
  }
  ImGui::EndPopup();
}

/*
 */
void
SceneGraphUI::renderCreateItems(const SPtr<GameObject>& parent)
{
  SIZE_T clicked = NO_ROW;
  bool bClicked = renderCreateMenuItems(nullptr, clicked);
  if (ImGui::BeginMenu(ICON_FA_SHAPES "  Create Shape")) {
    bClicked |= renderCreateMenuItems("Shape", clicked);
    ImGui::EndMenu();
  }
  if (ImGui::BeginMenu(ICON_FA_LIGHTBULB "  Create Light")) {
    bClicked |= renderCreateMenuItems("Light", clicked);
    ImGui::EndMenu();
  }
  if (bClicked) {
    m_pendingCreate = clicked;
    m_pendingCreateParent = parent;
  }
}

/*
 */
bool
SceneGraphUI::isSearching() const
{
  return m_searchBuffer[0] != '\0' || m_typeFilter != 0;
}

/*
 */
void
SceneGraphUI::updateSearch(const Scene& scene)
{
  if (!isSearching()) {
    m_searchMatches.clear();
    m_searchShown.clear();
    m_lastSearchText.clear();
    return;
  }
  m_searchAge += ImGui::GetIO().DeltaTime;
  const uint32 revision = EditorScene::getRevision();
  if (m_lastSearchText == m_searchBuffer && m_lastTypeFilter == m_typeFilter
      && m_lastSearchScene == &scene && m_lastSearchRevision == revision
      && m_searchAge < kSearchRefreshSeconds) {
    return;
  }
  m_lastSearchText = m_searchBuffer;
  m_lastTypeFilter = m_typeFilter;
  m_lastSearchScene = &scene;
  m_lastSearchRevision = revision;
  m_searchAge = 0.0f;
  m_searchMatches.clear();
  m_searchShown.clear();
  const SPtr<GameObject>& prefabRoot = EditorScene::getPrefabRoot();
  collectSearchMatches(prefabRoot ? prefabRoot->getChildren() : scene.getRootGameObjects());
}

/*
 * True when something in gameObjects or under them matches, so their parent is shown too.
 */
bool
SceneGraphUI::collectSearchMatches(const Vector<SPtr<GameObject>>& gameObjects)
{
  bool bAnyShown = false;
  for (const SPtr<GameObject>& gameObject : gameObjects) {
    const bool bNameMatch =
        m_searchBuffer[0] == '\0'
        || StringUtils::containsIgnoreCase(gameObject->getName(), m_searchBuffer);
    const bool bMatch =
        bNameMatch && (m_typeFilter == 0 || (getObjectKinds(*gameObject) & m_typeFilter) != 0);
    const bool bChildShown = collectSearchMatches(gameObject->getChildren());
    if (bMatch) {
      m_searchMatches.insert(gameObject.get());
    }
    if (bMatch || bChildShown) {
      m_searchShown.insert(gameObject.get());
      bAnyShown = true;
    }
  }
  return bAnyShown;
}

/*
 */
void
SceneGraphUI::revealActiveObject()
{
  const GameObject* active = EditorSelection::getSelectedGameObject().get();
  m_revealTarget = active != m_lastSeenActive ? active : nullptr;
  if (!m_revealTarget) {
    return;
  }
  for (const GameObject* parent = m_revealTarget->getParent(); parent;
       parent = parent->getParent()) {
    m_openObjects.insert(parent->getUUID());
  }
  Algorithm::removeAll(m_closedLevels, static_cast<uint16>(m_revealTarget->getLevel()));
}

/*
 */
void
SceneGraphUI::buildRows(const Scene& scene)
{
  m_rows.clear();
  // In prefab mode only the prefab is shown; the light that shows it is not part of it.
  const SPtr<GameObject>& prefabRoot = EditorScene::getPrefabRoot();
  if (prefabRoot.get() != m_lastPrefabRoot) {
    m_lastPrefabRoot = prefabRoot.get();
    if (prefabRoot) {
      m_openObjects.insert(prefabRoot->getUUID());
    }
  }

  if (prefabRoot) {
    // The root is a member of no vector, so it goes in by hand.
    if (!isSearching()) {
      const bool bOpen = m_openObjects.contains(prefabRoot->getUUID());
      m_rows.push_back({.object = &prefabRoot,
                        .bHasChildren = !prefabRoot->getChildren().empty(),
                        .bOpen = bOpen});
      if (bOpen) {
        addObjectRows(prefabRoot->getChildren(), &prefabRoot, 1, 0, false);
      }
    }
    else {
      addObjectRows(prefabRoot->getChildren(), nullptr, 0, 0, false);
    }
    return;
  }

  // A header per level only while sublevels are loaded (Play), the map first.
  if (!isSearching() && scene.getLevels().size() > 1) {
    for (const SceneLevel& level : scene.getLevels()) {
      const uint16 levelId = static_cast<uint16>(level.id);
      const bool bOpen = !Algorithm::contains(m_closedLevels, levelId);
      m_rows.push_back({.level = levelId, .bHasChildren = true, .bOpen = bOpen});
      if (bOpen) {
        addObjectRows(scene.getRootGameObjects(), nullptr, 1, levelId, true);
      }
    }
    return;
  }
  addObjectRows(scene.getRootGameObjects(), nullptr, 0, 0, false);
}

/*
 * While searching only matches and their parents go in, every one open; otherwise the
 * children of open rows. bOnlyLevel keeps the roots of one level.
 */
void
SceneGraphUI::addObjectRows(const Vector<SPtr<GameObject>>& gameObjects,
                            const SPtr<GameObject>* parent, uint16 depth, uint16 level,
                            bool bOnlyLevel)
{
  const bool bSearching = isSearching();
  for (const SPtr<GameObject>& gameObject : gameObjects) {
    if (bOnlyLevel && gameObject->getLevel() != level) {
      continue;
    }
    if (bSearching && !m_searchShown.contains(gameObject.get())) {
      continue;
    }
    const bool bHasChildren = !gameObject->getChildren().empty();
    const bool bOpen =
        bHasChildren && (bSearching || m_openObjects.contains(gameObject->getUUID()));
    m_rows.push_back({.object = &gameObject,
                      .parent = parent,
                      .depth = depth,
                      .level = level,
                      .bHasChildren = bHasChildren,
                      .bOpen = bOpen,
                      .bMatch = !bSearching || m_searchMatches.contains(gameObject.get())});
    if (bOpen) {
      addObjectRows(gameObject->getChildren(), &gameObject, static_cast<uint16>(depth + 1),
                    level, false);
    }
  }
}

/*
 */
SIZE_T
SceneGraphUI::findRow(const GameObject* gameObject) const
{
  for (SIZE_T i = 0; i < m_rows.size(); ++i) {
    if (m_rows[i].object && m_rows[i].object->get() == gameObject) {
      return i;
    }
  }
  return NO_ROW;
}

/*
 * Up and Down move the selection (Shift extends it from the anchor), Right opens a row or
 * goes to its first child, Left closes it or goes to its parent.
 */
void
SceneGraphUI::handleKeyboard()
{
  if (!ImGui::IsWindowFocused() || ImGui::GetIO().WantTextInput || m_rows.empty()) {
    return;
  }
  const bool bUp = ImGui::IsKeyPressed(ImGuiKey_UpArrow);
  const bool bDown = ImGui::IsKeyPressed(ImGuiKey_DownArrow);
  const bool bLeft = ImGui::IsKeyPressed(ImGuiKey_LeftArrow);
  const bool bRight = ImGui::IsKeyPressed(ImGuiKey_RightArrow);
  if (!bUp && !bDown && !bLeft && !bRight) {
    return;
  }

  const SIZE_T current = findRow(EditorSelection::getSelectedGameObject().get());
  SIZE_T target = NO_ROW;
  if (current == NO_ROW) {
    // Nothing selected here yet: the first or last row is where the keys start.
    for (SIZE_T i = 0; i < m_rows.size() && (bDown || bRight); ++i) {
      if (m_rows[i].object) {
        target = i;
        break;
      }
    }
    for (SIZE_T i = m_rows.size(); i > 0 && (bUp || bLeft); --i) {
      if (m_rows[i - 1].object) {
        target = i - 1;
        break;
      }
    }
  }
  else if (bUp || bDown) {
    for (SIZE_T i = current; bUp ? i > 0 : i + 1 < m_rows.size();) {
      i = bUp ? i - 1 : i + 1;
      if (m_rows[i].object) {
        target = i;
        break;
      }
    }
  }
  else {
    const Row& row = m_rows[current];
    const bool bCanToggle = row.bHasChildren && !isSearching();
    if (bRight && bCanToggle && !row.bOpen) {
      setOpen(**row.object, true, false);
    }
    else if (bRight && row.bOpen && current + 1 < m_rows.size()) {
      target = current + 1;
    }
    else if (bLeft && bCanToggle && row.bOpen) {
      setOpen(**row.object, false, false);
    }
    else if (bLeft && row.parent) {
      target = findRow(row.parent->get());
    }
  }
  if (target == NO_ROW) {
    return;
  }

  const SPtr<GameObject>& gameObject = *m_rows[target].object;
  if (ImGui::GetIO().KeyShift && (bUp || bDown)) {
    if (!m_rangeAnchor && current != NO_ROW) {
      m_rangeAnchor = m_rows[current].object->get();
    }
    m_pendingRangeEnd = gameObject.get();
  }
  else {
    EditorSelection::setSelectedGameObject(gameObject);
    m_rangeAnchor = gameObject.get();
  }
}

/*
 */
void
SceneGraphUI::setOpen(const GameObject& gameObject, bool bOpen, bool bRecursive)
{
  if (bOpen) {
    m_openObjects.insert(gameObject.getUUID());
  }
  else {
    m_openObjects.erase(gameObject.getUUID());
  }
  if (bRecursive) {
    for (const SPtr<GameObject>& child : gameObject.getChildren()) {
      setOpen(*child, bOpen, true);
    }
  }
}

/*
 */
void
SceneGraphUI::applyPendingChanges(Scene& scene)
{
  if (m_pendingRangeEnd) {
    // Every row is known now, so both ends of the range have their place.
    const SIZE_T anchor = m_rangeAnchor ? findRow(m_rangeAnchor) : NO_ROW;
    const SIZE_T end = findRow(m_pendingRangeEnd);
    if (end != NO_ROW && anchor != NO_ROW) {
      EditorSelection::clear();
      for (SIZE_T i = Math::min(anchor, end); i <= Math::max(anchor, end); ++i) {
        if (m_rows[i].object) {
          EditorSelection::add(*m_rows[i].object);
        }
      }
      EditorSelection::add(*m_rows[end].object);
    }
    else if (end != NO_ROW) {
      EditorSelection::setSelectedGameObject(*m_rows[end].object);
    }
    m_pendingRangeEnd = nullptr;
  }

  if (m_pendingCreate != NO_ROW) {
    createObject(m_pendingCreate, m_pendingCreateParent.get());
    m_pendingCreate = NO_ROW;
    m_pendingCreateParent.reset();
  }
  if (m_pendingModel || m_pendingPrefab) {
    addPendingObject(scene);
  }
  if (m_pendingExpand) {
    EditorScene::recordChange(*m_pendingExpand, "Expand");
    if (ModelExpand::expand(scene, *m_pendingExpand, m_pendingExpandMode)) {
      m_openObjects.insert(m_pendingExpand->getUUID());
    }
    m_pendingExpand.reset();
  }
}

/*
 */
void
SceneGraphUI::renderRow(Scene& scene, SIZE_T rowIndex)
{
  const Row& row = m_rows[rowIndex];
  if (!row.object) {
    renderLevelRow(scene, row);
    return;
  }
  const SPtr<GameObject>& gameObject = *row.object;
  const SPtr<GameObject>& parent = row.parent ? *row.parent : kNoParent;
  const bool bSelected = EditorSelection::isSelected(*gameObject);
  const bool bSearching = isSearching();

  const ImGuiStyle& style = ImGui::GetStyle();
  const float rowStartX = ImGui::GetCursorPosX();
  const float eyeWidth = ImGui::GetFontSize() * 1.4f;
  ImGui::SetCursorPosX(rowStartX + eyeWidth + style.IndentSpacing * row.depth);

  // The arrow opens and closes; a double click frames instead (Unity and Unreal do so).
  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanFullWidth
                             | ImGuiTreeNodeFlags_NoTreePushOnOpen
                             | ImGuiTreeNodeFlags_AllowOverlap;
  // While searching every shown row is open, so it has no arrow to close it.
  if (!row.bHasChildren || bSearching) {
    flags |= ImGuiTreeNodeFlags_Leaf;
  }
  if (bSelected) {
    flags |= ImGuiTreeNodeFlags_Selected;
  }

  // What is below an instance comes from its prefab, so it cannot be changed here: the
  // instance shows in blue and its content in gray, as in Unity.
  const GameObject* instance = gameObject->getOutermostPrefabInstance();
  const bool bInstanceRoot = instance == gameObject.get();
  const bool bInsideInstance = instance && !bInstanceRoot;
  const bool bLocked = instance != nullptr;
  const bool bPrefabRoot = gameObject == EditorScene::getPrefabRoot();
  const bool bHidden = EditorVisibility::isHidden(gameObject.get());

  // Objects can share a name, so the pointer keeps their tree nodes apart.
  ImGui::PushID(gameObject.get());
  if (!bSearching && row.bHasChildren) {
    ImGui::SetNextItemOpen(row.bOpen, ImGuiCond_Always);
  }
  int32 colorCount = 0;
  if (bLocked) {
    ImGui::PushStyleColor(ImGuiCol_Text, bInstanceRoot ? ImVec4(0.45f, 0.7f, 1.0f, 1.0f)
                                                       : ImVec4(0.55f, 0.55f, 0.6f, 1.0f));
    ++colorCount;
  }
  if (!row.bMatch || bHidden) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ++colorCount;
  }
  const Component* primary = nullptr;
  const ANSICHAR* icon = getObjectIcon(*gameObject, primary);
  const bool bRenaming = m_renaming == gameObject;
  bool bOpen = false;
  if (bRenaming) {
    // Without the full width, so the name field after the icon gets the clicks.
    bOpen = ImGui::TreeNodeEx("##node", flags & ~ImGuiTreeNodeFlags_SpanFullWidth, "%s", icon);
  }
  else {
    bOpen = ImGui::TreeNodeEx("##node", flags, "%s  %s", icon, gameObject->getName().c_str());
  }
  ImGui::PopStyleColor(colorCount);
  if (!bSearching && row.bHasChildren && ImGui::IsItemToggledOpen()) {
    // Alt opens or closes everything under it too.
    setOpen(*gameObject, bOpen, ImGui::GetIO().KeyAlt);
  }
  if (m_revealTarget == gameObject.get() && !ImGui::IsItemVisible()) {
    ImGui::SetScrollHereY(0.5f);
  }

  if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen()) {
    handleRowClick(gameObject, bSelected);
  }
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)
      && !ImGui::IsItemToggledOpen()) {
    EditorSelection::setSelectedGameObject(gameObject);
    if (const EditorCommand* frame = EditorCommands::find("Viewport.Frame")) {
      EditorCommands::execute(*frame);
    }
  }
  // The context menu acts on the selection, so it must hold the row it opens on.
  if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && !bSelected) {
    EditorSelection::setSelectedGameObject(gameObject);
  }
  if (m_pendingSingleSelect == gameObject.get()
      && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
    const ImGuiIO& io = ImGui::GetIO();
    if (io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left]
        < io.MouseDragThreshold * io.MouseDragThreshold) {
      EditorSelection::setSelectedGameObject(gameObject);
      m_rangeAnchor = gameObject.get();
    }
    m_pendingSingleSelect = nullptr;
  }

  if (!bRenaming && !bInsideInstance && !bPrefabRoot) {
    // A drop acts on the selection, so a row dragged without being selected becomes it.
    if (!bSelected && ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
      EditorSelection::setSelectedGameObject(gameObject);
    }
    AssetDragDrop::source(*gameObject);
  }

  if (ImGui::BeginDragDropTarget()) {
    if (!bLocked) {
      if (SPtr<ModelAsset> model = AssetDragDrop::acceptModel()) {
        m_pendingModel = std::move(model);
        m_pendingParent = gameObject;
      }
      if (SPtr<PrefabAsset> prefab = AssetDragDrop::acceptPrefab()) {
        m_pendingPrefab = std::move(prefab);
        m_pendingParent = gameObject;
      }
    }
    // A search result may not show its siblings, the prefab's root has no siblings in prefab
    // mode, and nothing can be put next to the content of an instance.
    const bool bSiblingsAllowed =
        !bSearching && !bPrefabRoot && !(parent && parent->getOutermostPrefabInstance());
    acceptObjectDrop(gameObject, parent, bLocked, bSiblingsAllowed);
    ImGui::EndDragDropTarget();
  }

  // Inside the PushID of this object, so a fixed popup name is unique.
  if (ImGui::BeginPopupContextItem("GameObjectContext")) {
    renderObjectContextMenu(scene, gameObject, bLocked, bInsideInstance, bPrefabRoot);
    ImGui::EndPopup();
  }
  if (bRenaming) {
    renderRenameField(*gameObject);
  }
  else {
    renderComponentIcons(*gameObject, primary);
  }
  renderEyeButton(*gameObject, rowStartX);
  ImGui::PopID();
}

/*
 */
void
SceneGraphUI::renderLevelRow(const Scene& scene, const Row& row)
{
  const SceneLevel* level = scene.findLevelById(static_cast<SceneLevelId>(row.level));
  if (!level) {
    return;
  }
  ImGui::PushID(static_cast<int32>(row.level));
  ImGui::SetNextItemOpen(row.bOpen, ImGuiCond_Always);
  const bool bOpen = ImGui::TreeNodeEx(
      "##level", ImGuiTreeNodeFlags_SpanFullWidth | ImGuiTreeNodeFlags_NoTreePushOnOpen,
      "%s  %s", level->id == Scene::MAP_LEVEL ? ICON_FA_MAP : ICON_FA_LAYER_GROUP,
      level->name.c_str());
  if (ImGui::IsItemToggledOpen()) {
    if (bOpen) {
      Algorithm::removeAll(m_closedLevels, row.level);
    }
    else {
      m_closedLevels.push_back(row.level);
    }
  }
  ImGui::PopID();
}

/*
 * The eye hides the object, and everything under it, from the viewport while editing. On a
 * selected row it applies to the whole selection.
 */
void
SceneGraphUI::renderEyeButton(const GameObject& gameObject, float x)
{
  const bool bItself = EditorVisibility::isHiddenItself(gameObject);
  const bool bByParent = !bItself && EditorVisibility::isHidden(&gameObject);
  const bool bPlaying = EditorScene::isPlaying();

  ImGui::SameLine();
  ImGui::SetCursorPosX(x);
  const float fontSize = ImGui::GetFontSize();
  const ImVec2 min = ImGui::GetCursorScreenPos();
  const bool bClicked = ImGui::InvisibleButton("##eye", ImVec2(fontSize * 1.4f, fontSize));
  const bool bHovered = ImGui::IsItemHovered();
  if (bHovered) {
    ImGui::SetTooltip("%s", bPlaying    ? "Hiding objects only works while editing"
                            : bItself   ? "Show in the viewport"
                            : bByParent ? "Hidden because a parent is hidden"
                                        : "Hide in the viewport (not saved)");
  }
  if (bClicked && !bPlaying) {
    const bool bHide = !bItself;
    if (EditorSelection::isSelected(gameObject)) {
      for (const SPtr<GameObject>& selected : EditorSelection::getSelection()) {
        if (EditorVisibility::isHiddenItself(*selected) != bHide) {
          EditorVisibility::toggle(*selected);
        }
      }
    }
    else {
      EditorVisibility::toggle(gameObject);
    }
  }

  // Shown on every hidden row and on any row the mouse is over, so the tree stays quiet.
  const bool bRowHovered = ImGui::IsMouseHoveringRect(
      ImVec2(ImGui::GetWindowPos().x, min.y),
      ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowWidth(), min.y + fontSize));
  if (!bItself && !bByParent && !bHovered && !bRowHovered) {
    return;
  }
  const ImU32 color = ImGui::GetColorU32(
      bItself && !bPlaying ? ImGuiCol_Text : ImGuiCol_TextDisabled, bHovered ? 1.0f : 0.8f);
  ImGui::GetWindowDrawList()->AddText(min, color,
                                      bItself || bByParent ? ICON_FA_EYE_SLASH : ICON_FA_EYE);
}

/*
 */
void
SceneGraphUI::renderComponentIcons(const GameObject& gameObject, const Component* primary)
{
  const ANSICHAR* icons[kMaxComponentIcons];
  uint32 iconCount = 0;
  uint32 extraCount = 0;
  for (const UniquePtr<Component>& component : gameObject.getComponents()) {
    if (component.get() == primary) {
      continue;
    }
    if (iconCount < kMaxComponentIcons) {
      icons[iconCount++] = ComponentSectionUI::getTypeInfo(component->getTypeId()).icon;
    }
    else {
      ++extraCount;
    }
  }
  if (iconCount == 0) {
    return;
  }

  const ImGuiStyle& style = ImGui::GetStyle();
  const float spacing = style.ItemInnerSpacing.x;
  ANSICHAR extraText[StringUtils::MAX_INTEGER_CHARS + 2] = "";
  if (extraCount > 0) {
    ANSICHAR digits[StringUtils::MAX_INTEGER_CHARS];
    const StringView count = StringUtils::toChars(digits, extraCount);
    extraText[0] = '+';
    for (SIZE_T i = 0; i < count.size(); ++i) {
      extraText[i + 1] = count[i];
    }
    extraText[count.size() + 1] = '\0';
  }
  float width = extraCount > 0 ? ImGui::CalcTextSize(extraText).x : -spacing;
  for (uint32 i = 0; i < iconCount; ++i) {
    width += ImGui::CalcTextSize(icons[i]).x + spacing;
  }

  const ImVec2 rowMin = ImGui::GetItemRectMin();
  // The row spans the whole width, so its end is the end of the visible area.
  const float right = ImGui::GetItemRectMax().x - style.FramePadding.x;
  ImVec2 position(right - width, rowMin.y);
  const ImVec2 areaMin = position;
  const ImU32 color = ImGui::GetColorU32(ImGuiCol_TextDisabled);
  ImDrawList& drawList = *ImGui::GetWindowDrawList();
  for (uint32 i = 0; i < iconCount; ++i) {
    drawList.AddText(position, color, icons[i]);
    position.x += ImGui::CalcTextSize(icons[i]).x + spacing;
  }
  if (extraCount > 0) {
    drawList.AddText(position, color, extraText);
  }

  // Drawn on the list, not as items, so they never take the row's clicks or drags.
  if (!ImGui::IsWindowHovered()
      || !ImGui::IsMouseHoveringRect(areaMin,
                                     ImVec2(right, areaMin.y + ImGui::GetFontSize()))) {
    return;
  }
  ImGui::BeginTooltip();
  for (const UniquePtr<Component>& component : gameObject.getComponents()) {
    const ComponentTypeInfo info = ComponentSectionUI::getTypeInfo(component->getTypeId());
    const ANSICHAR* name = info.name ? info.name : "Component";
    const ScriptComponent* script =
        component->getTypeId() == TypeTraits<ScriptComponent>::getTypeId()
            ? static_cast<const ScriptComponent*>(component.get())
            : nullptr;
    if (script && script->getScript()) {
      ImGui::Text("%s  %s: %s", info.icon, name, script->getScript()->getName());
    }
    else {
      ImGui::Text("%s  %s", info.icon, name);
    }
  }
  ImGui::EndTooltip();
}

/*
 */
void
SceneGraphUI::handleRowClick(const SPtr<GameObject>& gameObject, bool bSelected)
{
  const ImGuiIO& io = ImGui::GetIO();
  if (io.KeyCtrl) {
    EditorSelection::toggle(gameObject);
    m_rangeAnchor = gameObject.get();
  }
  else if (io.KeyShift && m_rangeAnchor) {
    // Applied once every row is drawn, since the range may end below this row.
    m_pendingRangeEnd = gameObject.get();
  }
  else if (bSelected && EditorSelection::getSelection().size() > 1) {
    m_pendingSingleSelect = gameObject.get();
  }
  else {
    EditorSelection::setSelectedGameObject(gameObject);
    m_rangeAnchor = gameObject.get();
  }
}

/*
 */
void
SceneGraphUI::acceptObjectDrop(const SPtr<GameObject>& gameObject,
                               const SPtr<GameObject>& parent, bool bLocked,
                               bool bSiblingsAllowed)
{
  const SPtr<GameObject> dragged = AssetDragDrop::getDraggedGameObject();
  if (!dragged) {
    return;
  }

  enum class DropPlace { Before, Inside, After };
  const ImVec2 min = ImGui::GetItemRectMin();
  const ImVec2 max = ImGui::GetItemRectMax();
  const float edge = (max.y - min.y) * 0.25f;
  const float mouseY = ImGui::GetMousePos().y;
  DropPlace place = DropPlace::Inside;
  if (bSiblingsAllowed && mouseY < min.y + edge) {
    place = DropPlace::Before;
  }
  else if (bSiblingsAllowed && mouseY > max.y - edge) {
    place = DropPlace::After;
  }

  // Refused before it highlights: the dragged object cannot go inside, before or after
  // itself or one of its children, nothing goes inside an instance, and a drop into its own
  // parent would change nothing. The other selected objects are checked when applied.
  if (isInSubtree(gameObject.get(), *dragged)
      || (place == DropPlace::Inside
          && (bLocked || dragged->getParent() == gameObject.get()))) {
    return;
  }
  constexpr ImGuiDragDropFlags kFlags =
      ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect;
  if (!AssetDragDrop::acceptGameObject(kFlags)) {
    return;
  }

  ImDrawList& drawList = *ImGui::GetWindowDrawList();
  const ImU32 color = ImGui::GetColorU32(ImGuiCol_DragDropTarget);
  if (place == DropPlace::Inside) {
    drawList.AddRect(min, max, color, 0.0f, 0, 2.0f);
  }
  else {
    const float lineY = place == DropPlace::Before ? min.y : max.y;
    drawList.AddLine(ImVec2(min.x, lineY), ImVec2(max.x, lineY), color, 2.0f);
  }

  if (!ImGui::GetDragDropPayload()->IsDelivery()) {
    return;
  }
  if (place == DropPlace::Inside) {
    EditorScene::requestReparent(gameObject, nullptr, false);
    m_openObjects.insert(gameObject->getUUID());
  }
  else {
    EditorScene::requestReparent(parent, gameObject, place == DropPlace::After);
  }
}

/*
 */
void
SceneGraphUI::renderObjectContextMenu(Scene& scene, const SPtr<GameObject>& gameObject,
                                      bool bLocked, bool bInsideInstance, bool bPrefabRoot)
{
  CH_PARAMETER_UNUSED(scene);
  if (ImGui::BeginMenu(ICON_FA_PLUS "  Create Child", !bLocked)) {
    renderCreateItems(gameObject);
    ImGui::EndMenu();
  }
  const ModelComponent* model = gameObject->getComponent<ModelComponent>();
  if (!bLocked && model && model->isWholeModel() && model->getModel()
      && !model->getModel()->hasSkeleton()
      && ImGui::BeginMenu(ICON_FA_OBJECT_UNGROUP "  Expand Model")) {
    if (ImGui::MenuItem(ICON_FA_SITEMAP "  By Node")) {
      m_pendingExpand = gameObject;
      m_pendingExpandMode = ModelExpandMode::PerNode;
    }
    if (ImGui::MenuItem(ICON_FA_TH_LARGE "  By Mesh")) {
      m_pendingExpand = gameObject;
      m_pendingExpandMode = ModelExpandMode::PerMesh;
    }
    ImGui::EndMenu();
  }
  const bool bHasChildren = !gameObject->getChildren().empty();
  if (ImGui::MenuItem(ICON_FA_FOLDER_OPEN "  Expand All", "Alt+click", false, bHasChildren)) {
    setOpen(*gameObject, true, true);
  }
  if (ImGui::MenuItem(ICON_FA_FOLDER "  Collapse All", nullptr, false, bHasChildren)) {
    setOpen(*gameObject, false, true);
  }

  // From here on the items act on the whole selection, which holds this row.
  ImGui::Separator();
  if (ImGui::MenuItem(ICON_FA_PEN "  Rename",
                      EditorCommands::getShortcutLabel("SceneGraph.Rename"), false,
                      !bInsideInstance)) {
    beginRename(gameObject);
  }
  if (ImGui::MenuItem(ICON_FA_COPY "  Copy", EditorCommands::getShortcutLabel("Edit.Copy"))) {
    EditorScene::copySelection();
  }
  if (ImGui::MenuItem(ICON_FA_PASTE "  Paste", EditorCommands::getShortcutLabel("Edit.Paste"),
                      false, EditorScene::canPaste())) {
    EditorScene::requestPaste();
  }
  if (ImGui::MenuItem(ICON_FA_CLONE "  Duplicate",
                      EditorCommands::getShortcutLabel("Edit.Duplicate"), false,
                      EditorScene::canDuplicateOrDelete(*gameObject))) {
    EditorScene::requestDuplicate();
  }
  const bool bHidden = EditorVisibility::isHiddenItself(*gameObject);
  if (ImGui::MenuItem(bHidden ? ICON_FA_EYE "  Show in Viewport"
                              : ICON_FA_EYE_SLASH "  Hide in Viewport",
                      nullptr, false, !EditorScene::isPlaying())) {
    for (const SPtr<GameObject>& selected : EditorSelection::getSelection()) {
      if (EditorVisibility::isHiddenItself(*selected) == bHidden) {
        EditorVisibility::toggle(*selected);
      }
    }
  }

  ImGui::Separator();
  if (ImGui::MenuItem(ICON_FA_CUBES "  Create Prefab", nullptr, false,
                      !bInsideInstance && m_contentBrowser)) {
    EditorScene::requestCreatePrefabs(m_contentBrowser->getCurrentFolderPath());
  }
  if (!gameObject->getPrefab().isNull()) {
    const SPtr<IAsset> asset = AssetManager::instance().getAsset(gameObject->getPrefab());
    const SPtr<PrefabAsset> prefab = asset ? asset->as<PrefabAsset>() : nullptr;
    if (ImGui::MenuItem(ICON_FA_EDIT "  Edit Prefab", nullptr, false, prefab != nullptr)) {
      EditorScene::requestEditPrefab(prefab);
    }
    if (ImGui::MenuItem(ICON_FA_UNLINK "  Unpack Prefab", nullptr, false, !bInsideInstance)) {
      // The content stays; it is saved with the scene from now on.
      EditorScene::recordChange(*gameObject, "Unpack");
      gameObject->setPrefab(UUID::null());
    }
  }

  ImGui::Separator();
  if (ImGui::MenuItem(ICON_FA_TRASH_ALT "  Delete",
                      EditorCommands::getShortcutLabel("Edit.Delete"), false,
                      !bInsideInstance && !bPrefabRoot)) {
    EditorScene::requestDelete();
  }
}

/*
 */
void
SceneGraphUI::renderEmptyAreaContextMenu(Scene& scene)
{
  if (!ImGui::BeginPopupContextWindow("EmptyAreaContextMenu_SceneGraph",
                                      ImGuiPopupFlags_MouseButtonRight
                                          | ImGuiPopupFlags_NoOpenOverItems)) {
    return;
  }
  renderCreateItems(nullptr);
  ImGui::Separator();
  if (ImGui::MenuItem(ICON_FA_PASTE "  Paste", EditorCommands::getShortcutLabel("Edit.Paste"),
                      false, EditorScene::canPaste())) {
    // Pasted where objects made without a parent go.
    EditorSelection::clear();
    EditorScene::requestPaste();
  }
  if (ImGui::MenuItem(ICON_FA_FOLDER_OPEN "  Expand All")) {
    for (const SPtr<GameObject>& root : scene.getRootGameObjects()) {
      setOpen(*root, true, true);
    }
  }
  if (ImGui::MenuItem(ICON_FA_FOLDER "  Collapse All")) {
    m_openObjects.clear();
  }
  if (ImGui::MenuItem(ICON_FA_EYE "  Show All in Viewport", nullptr, false,
                      EditorVisibility::hasHiddenObjects())) {
    EditorVisibility::showAll();
  }
  ImGui::EndPopup();
}

/*
 */
void
SceneGraphUI::renderEmptyAreaDropTarget()
{
  // Only while dragging: at other times the button would cover the empty area and keep
  // its context menu from opening.
  if (!ImGui::GetDragDropPayload()) {
    return;
  }

  const ImVec2 available = ImGui::GetContentRegionAvail();
  ImGui::InvisibleButton(
      "##emptyAreaDrop",
      ImVec2(Math::max(available.x, 1.0f), Math::max(available.y, ImGui::GetFrameHeight())));
  if (!ImGui::BeginDragDropTarget()) {
    return;
  }
  if (SPtr<ModelAsset> model = AssetDragDrop::acceptModel()) {
    m_pendingModel = std::move(model);
    m_pendingParent.reset();
  }
  if (SPtr<PrefabAsset> prefab = AssetDragDrop::acceptPrefab()) {
    m_pendingPrefab = std::move(prefab);
    m_pendingParent.reset();
  }
  // In prefab mode the empty area stands for the prefab's root.
  const SPtr<GameObject>& defaultParent = EditorScene::getPrefabRoot();
  const SPtr<GameObject> dragged = AssetDragDrop::getDraggedGameObject();
  if (dragged && dragged->getParent() != defaultParent.get()
      && AssetDragDrop::acceptGameObject()) {
    EditorScene::requestReparent(defaultParent, nullptr, false);
  }
  ImGui::EndDragDropTarget();
}

/*
 */
void
SceneGraphUI::addPendingObject(Scene& scene)
{
  GameObject* parent =
      m_pendingParent ? m_pendingParent.get() : EditorScene::getDefaultParent();
  const SPtr<GameObject> gameObject =
      m_pendingModel ? AssetDragDrop::createModelObject(scene, m_pendingModel, parent)
                     : AssetDragDrop::createPrefabObject(scene, m_pendingPrefab, parent);
  m_pendingModel.reset();
  m_pendingPrefab.reset();
  m_pendingParent.reset();
  if (!gameObject || !m_editorCamera) {
    return;
  }

  // Under a moved parent the render items are only in place after the transform update.
  scene.updateTransforms();
  AABox bounds(Vector3::ZERO, Vector3::ZERO);
  if (gameObject->getHierarchyWorldBounds(bounds)) {
    m_editorCamera->focus(bounds);
  }
}

/*
 */
void
SceneGraphUI::beginRename(const SPtr<GameObject>& gameObject)
{
  if (!gameObject) {
    return;
  }
  // What is inside an instance takes its names from the prefab.
  const GameObject* instance = gameObject->getOutermostPrefabInstance();
  if (instance && instance != gameObject.get()) {
    return;
  }
  m_renaming = gameObject;
  StringUtils::copyToBuffer(m_renameBuffer, gameObject->getName());
  m_bRenameFocusRequested = true;
}

/*
 * The name changes once, when Enter is pressed or the field is left, so a rename is one undo
 * step. Escape keeps the old name.
 */
void
SceneGraphUI::renderRenameField(GameObject& gameObject)
{
  ImGui::SameLine();
  ImGui::SetNextItemWidth(-FLT_MIN);
  if (m_bRenameFocusRequested) {
    ImGui::SetKeyboardFocusHere();
    m_bRenameFocusRequested = false;
  }
  const bool bEnter = ImGui::InputText("##rename", m_renameBuffer, sizeof(m_renameBuffer),
                                       ImGuiInputTextFlags_EnterReturnsTrue
                                           | ImGuiInputTextFlags_AutoSelectAll);
  if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    m_renaming.reset();
    return;
  }
  if (!bEnter && !ImGui::IsItemDeactivated()) {
    return;
  }

  const StringView name = StringUtils::trimView(StringView(m_renameBuffer));
  if (!name.empty() && name != gameObject.getName()) {
    EditorScene::recordChange(gameObject, "Rename");
    gameObject.setName(String(name));
  }
  m_renaming.reset();
}

} // namespace chEngineSDK
