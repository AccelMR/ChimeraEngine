/************************************************************************/
/**
 * @file chSceneGraphUI.h
 * @author AccelMR
 * @date 2025/10/29
 * @details
 *  Scene graph UI class for the Chimera Editor.
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"

#include "chModelExpand.h"
#include "chUUID.h"

namespace chEngineSDK {
class ContentAssetUI;
class EditorCamera;
class ModelAsset;
class PrefabAsset;

/**
 * Something the Scene Graph can create: an empty object, a shape, a sprite, a light... Each
 * one is also an editor command ("Create Point Light"), so the command palette makes them.
 */
struct SceneGraphCreateEntry {
  // Command id: "Create.PointLight".
  String id{};
  // The command's name: "Create Point Light".
  String commandName{};
  // The menu item: "Point Light" inside a submenu, "Create Empty" outside.
  String menuLabel{};
  const ANSICHAR* icon = "";
  // Entries sharing a submenu sit inside it; null for none.
  const ANSICHAR* submenu = nullptr;
  // parent is null for a root object.
  Function<SPtr<GameObject>(Scene&, GameObject*)> create{};
};

/**
 * Editor window that shows the GameObject hierarchy of the active scene, selects objects
 * (Ctrl adds, Shift picks a range, the arrow keys move and open rows, a double click frames)
 * and creates, renames, duplicates, hides or deletes them. Rows are a flat list rebuilt every
 * frame from the open nodes and only those on screen are drawn, so big scenes stay cheap. A
 * model, prefab or the selected objects dragged onto a row go inside it, or before or after
 * it near its edges; dropped on the empty area they become root objects. A search, by name
 * and by kind of object, shows the matches inside their parents. Prefab instances show in
 * blue and their content, which comes from the prefab, cannot be changed here.
 */
class SceneGraphUI
{
 public:
  SceneGraphUI() = default;

  void
  renderSceneGraphUI();

  /**
   * A dropped model is framed with this camera. Not owned; it outlives this window.
   */
  FORCEINLINE void
  setEditorCamera(EditorCamera* editorCamera)
  {
    m_editorCamera = editorCamera;
  }

  /**
   * Create Prefab puts new prefabs in this browser's folder. Not owned; it outlives this
   * window.
   */
  FORCEINLINE void
  setContentBrowser(const ContentAssetUI* contentBrowser)
  {
    m_contentBrowser = contentBrowser;
  }

  /**
   * Starts typing a new name for the active object in its row.
   */
  void
  renameSelected();

  NODISCARD static const Vector<SceneGraphCreateEntry>&
  getCreateEntries();

  /**
   * Makes entry index of getCreateEntries under parent (null: where new objects go), selects
   * it and starts renaming it. Do not call it while the tree is drawn.
   */
  void
  createObject(SIZE_T entryIndex, GameObject* parent);

 private:
  struct Row {
    // Null for a level header.
    const SPtr<GameObject>* object = nullptr;
    // Null for root objects.
    const SPtr<GameObject>* parent = nullptr;
    uint16 depth = 0;
    uint16 level = 0;
    bool bHasChildren = false;
    bool bOpen = false;
    // False for a parent shown only because something under it matches the search.
    bool bMatch = true;
  };

  NODISCARD bool
  isSearching() const;

  /**
   * Finds the objects that match the search again when the text, the kinds, the scene or its
   * revision changed, or a moment passed (scripts may add objects while playing).
   */
  void
  updateSearch(const Scene& scene);

  bool
  collectSearchMatches(const Vector<SPtr<GameObject>>& gameObjects);

  void
  revealActiveObject();

  void
  buildRows(const Scene& scene);

  void
  addObjectRows(const Vector<SPtr<GameObject>>& gameObjects, const SPtr<GameObject>* parent,
                uint16 depth, uint16 level, bool bOnlyLevel);

  NODISCARD SIZE_T
  findRow(const GameObject* gameObject) const;

  void
  renderToolbar();

  void
  renderTypeFilter();

  void
  renderCreateItems(const SPtr<GameObject>& parent);

  void
  handleKeyboard();

  void
  renderRow(Scene& scene, SIZE_T rowIndex);

  void
  renderLevelRow(const Scene& scene, const Row& row);

  void
  renderEyeButton(const GameObject& gameObject, float x);

  /**
   * Small icons of the components that the row icon does not name, at the row's right end.
   */
  void
  renderComponentIcons(const GameObject& gameObject, const Component* primary);

  void
  setOpen(const GameObject& gameObject, bool bOpen, bool bRecursive);

  void
  handleRowClick(const SPtr<GameObject>& gameObject, bool bSelected);

  /**
   * Takes objects dragged from this tree onto the row: inside it, or before or after it
   * near its top or bottom edge.
   */
  void
  acceptObjectDrop(const SPtr<GameObject>& gameObject, const SPtr<GameObject>& parent,
                   bool bLocked, bool bSiblingsAllowed);

  void
  reportShortcutContext();

  void
  applyPendingChanges(Scene& scene);

  void
  renderObjectContextMenu(Scene& scene, const SPtr<GameObject>& gameObject, bool bLocked,
                          bool bInsideInstance, bool bPrefabRoot);

  void
  renderEmptyAreaContextMenu(Scene& scene);

  void
  renderEmptyAreaDropTarget();

  void
  addPendingObject(Scene& scene);

  void
  beginRename(const SPtr<GameObject>& gameObject);

  /**
   * Draws the name field after the row's icon, in place of its name.
   */
  void
  renderRenameField(GameObject& gameObject);

  static constexpr SIZE_T NO_ROW = static_cast<SIZE_T>(-1);

  bool m_isVisible = true;
  EditorCamera* m_editorCamera = nullptr;
  const ContentAssetUI* m_contentBrowser = nullptr;

  // Adding, creating or expanding while the tree is drawn would change the lists the rows
  // point into, so they wait until the tree is done.
  SPtr<ModelAsset> m_pendingModel;
  SPtr<PrefabAsset> m_pendingPrefab;
  SPtr<GameObject> m_pendingParent;
  SPtr<GameObject> m_pendingExpand;
  ModelExpandMode m_pendingExpandMode = ModelExpandMode::Single;
  SIZE_T m_pendingCreate = NO_ROW;
  SPtr<GameObject> m_pendingCreateParent;

  // Every row of this frame, drawn or not. They point into the scene's own lists, which do
  // not change while the tree is drawn.
  Vector<Row> m_rows;
  // By UUID, so undo and Play (which keep UUIDs) keep rows open.
  UnorderedSet<UUID> m_openObjects;
  Vector<uint16> m_closedLevels;
  const GameObject* m_lastPrefabRoot = nullptr;

  // The pointers below are only compared, never followed.
  const GameObject* m_rangeAnchor = nullptr;
  const GameObject* m_pendingRangeEnd = nullptr;
  // A click on a row of a group selection selects it alone only once the button is released
  // without a drag, so the group can be dragged.
  const GameObject* m_pendingSingleSelect = nullptr;
  // Set when the active object changed, so its row is opened and scrolled to.
  const GameObject* m_lastSeenActive = nullptr;
  const GameObject* m_revealTarget = nullptr;

  SPtr<GameObject> m_renaming;
  ANSICHAR m_renameBuffer[256] = "";
  bool m_bRenameFocusRequested = false;

  ANSICHAR m_searchBuffer[128] = "";
  uint32 m_typeFilter = 0;
  // What updateSearch found, kept until it looks again.
  UnorderedSet<const GameObject*> m_searchMatches;
  UnorderedSet<const GameObject*> m_searchShown;
  String m_lastSearchText;
  uint32 m_lastTypeFilter = 0;
  const Scene* m_lastSearchScene = nullptr;
  uint32 m_lastSearchRevision = 0;
  float m_searchAge = 0.0f;

  // Rebuilt only when the scene name changes.
  String m_windowTitle;
  String m_titleSceneName;
};
} // namespace chEngineSDK
