/************************************************************************/
/**
 * @file chContentAssetUI.h
 * @author AccelMR
 * @date 2025/07/17
 * @brief
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"
#include "chEventSystem.h"
#include "chPath.h"

namespace chEngineSDK {
class MaterialInterfaceAsset;
class TextureAsset;

/**
 * Editor window that lists the project assets in a grid or a table, with search and
 * type filters, a folder tree and a clickable path with back and forward history. The
 * filtered list is only rebuilt when the assets or the filters change, and only the
 * visible rows are drawn. Models are dragged from here onto the scene, and assets and
 * folders onto folders to move them.
 */
class ContentAssetUI
{
 public:
  ContentAssetUI();
  ~ContentAssetUI() = default;

  void
  renderContentAssetUI();

  /**
   * Reloads the asset list from the AssetManager.
   */
  void
  refreshAssets();

  /**
   * The folder the browser shows, where new assets go.
   */
  NODISCARD const Path&
  getCurrentFolderPath() const;

  /**
   * Starts renaming the selected folder, else the selected asset.
   */
  void
  renameSelected();

  /**
   * Opens what can be opened: scenes, prefabs in prefab mode, scripts in the program the
   * system uses for .lua files; the rest goes to the Asset Inspector.
   */
  static void
  openAsset(const SPtr<IAsset>& asset);

  /**
   * Brings the browser forward on the asset's folder with only the asset selected.
   */
  static void
  revealAsset(const SPtr<IAsset>& asset);

  /**
   * The selected assets, or nothing while none is selected. Used by the shortcuts.
   */
  NODISCARD bool
  hasSelectedAssets() const;

  /**
   * Asks to delete the selected assets; a popup lists them first.
   */
  void
  deleteSelected();

  /**
   * Opens the active asset as a double click does.
   */
  void
  openSelected();

  /**
   * Selects every asset the browser shows (the folder, or the search results).
   */
  void
  selectAllVisible();

  /**
   * Copies each selected asset next to it with a new UUID and selects the copies.
   */
  void
  duplicateSelected();

  /**
   * Puts the virtual path of each selected asset on the clipboard, one per line.
   */
  void
  copySelectedPaths() const;

 private:
  /**
   * The assets an action from the asset's context menu applies to: the whole selection when
   * the asset is part of it, else the asset alone.
   */
  NODISCARD Vector<SPtr<IAsset>>
  getActionTargets(const SPtr<IAsset>& asset) const;

  /**
   * Keeps the assets that are not loaded (what uses a loaded one would keep pointing at it)
   * and opens the popup that lists them.
   */
  void
  requestDelete(const Vector<SPtr<IAsset>>& assets);

  void
  deleteAssets();

  void
  duplicateAssets(const Vector<SPtr<IAsset>>& assets);

  void
  copyPaths(const Vector<SPtr<IAsset>>& assets) const;

  /**
   * The assets whose saved references name this one; found again only when the asset
   * changes, while its menu is open.
   */
  NODISCARD const Vector<SPtr<IAsset>>&
  findReferencers(const SPtr<IAsset>& asset);

  void
  renderReferencedByMenu(const SPtr<IAsset>& asset);

  /**
   * The arrow keys move the active asset through what is shown: in the grid by tiles and
   * rows, in the list by rows. Shift selects the range from the anchor.
   */
  void
  handleArrowKeys();

  /**
   * Imports the files dropped from the system this frame into the folder shown; a dropped
   * folder brings every file inside that an importer reads.
   */
  void
  importDroppedFiles();

  void
  renderDeleteConfirmationPopup();

  void
  renderAssetContextMenu(const SPtr<IAsset>& asset);

  void
  startInlineRename(const SPtr<IAsset>& asset);

  void
  finishInlineRename();

  void
  cancelInlineRename();

  /**
   * Draws the rename field if this asset is being renamed. Returns false otherwise, so
   * the caller draws the name as usual.
   */
  bool
  renderInlineRename(const SPtr<IAsset>& asset);

  void
  startFolderRename(uint32 folderIndex);

  /**
   * Same as renderInlineRename, for a folder.
   */
  bool
  renderFolderRename(uint32 folderIndex);

  void
  renderRenameField();

  /**
   * Position of the item whose rename field waits for focus, counting the visible
   * subfolders first, or -1. The clippers draw it even when it is out of view.
   */
  NODISCARD int32
  findRenameFocusItem() const;

  void
  reportShortcutContext();

  /**
   * Makes the last ImGui item a drag source for the folder, so it can be moved.
   */
  void
  folderDragSource(uint32 folderIndex);

  /**
   * Makes the last ImGui item a target for assets and folders, which move into folder, and
   * for objects dragged from the Scene Graph, which become prefabs there.
   */
  void
  acceptFolderDrop(const Path& folder);

  /**
   * The move runs after the frame's lists are drawn, because it reads the folders from
   * disk again. When a setting names by its path what moves, it asks first. A
   * dragged asset that is part of a selection moves the whole selection.
   */
  void
  requestAssetMove(const SPtr<IAsset>& asset, const Path& folder);

  /**
   * Keeps the browser's selection in step with the asset EditorSelection holds, which
   * other windows may change; that one is the active asset of the selection.
   */
  void
  syncAssetSelection();

  NODISCARD bool
  isAssetSelected(const SPtr<IAsset>& asset) const;

  /**
   * Call after an asset's item. A click selects it, Ctrl+click toggles it, Shift+click
   * selects the drawn range from the last plain or Ctrl click. A plain click on part of a
   * selection waits for the release without a drag, so the selection can be dragged.
   */
  void
  handleAssetClick(const SPtr<IAsset>& asset);

  void
  selectOnlyAsset(const SPtr<IAsset>& asset);

  void
  renderDeleteFolderPopup();

  void
  requestFolderMove(const Path& folder, const Path& newFolder);

  void
  applyPendingMove();

  void
  renderMoveConfirmationPopup();

  /**
   * The settings that name, by path, an asset the pending move takes elsewhere (startup
   * scene, package rules). Assets reference each other by UUID, so only text paths in config
   * files break.
   */
  void
  findBrokenPaths();

  /**
   * One row: Add and Import menus, navigation, the path, search, type filter, view mode and
   * settings.
   */
  void
  renderToolbar();

  void
  renderNavigationButtons();

  /**
   * Back and forward with the mouse side buttons or Alt+Left/Right, Alt+Up for the parent.
   */
  void
  handleNavigationShortcuts();

  void
  goBack();

  void
  goForward();

  void
  goUp();

  void
  renderTypeFilterButton(const ANSICHAR* label);

  /**
   * The active type filters as buttons that remove them; nothing while every type shows.
   */
  void
  renderFilterChips();

  void
  renderViewSettings();

  /**
   * Ctrl+wheel over the tiles changes their size; saved once Ctrl is released.
   */
  void
  handleTileZoom();

  void
  renderCreateMenuItems();

  void
  renderImportMenuItems();

  void
  renderAssetDisplayArea();

  void
  renderEmptyState();

  void
  rebuildVisibleAssets();

  NODISCARD bool
  shouldShowAsset(const SPtr<IAsset>& asset) const;

  NODISCARD bool
  passesFolderFilter(const SPtr<IAsset>& asset) const;

  NODISCARD bool
  passesSearchFilter(const SPtr<IAsset>& asset) const;

  NODISCARD bool
  passesTypeFilter(const SPtr<IAsset>& asset) const;

  void
  renderGridView();

  void
  renderGridAssetItem(const SPtr<IAsset>& asset, int32 column);

  void
  renderAssetIconButton(const SPtr<IAsset>& asset);

  void
  renderAssetNameInGrid(const SPtr<IAsset>& asset);

  void
  renderListView();

  void
  setupTableColumns();

  void
  renderListAssetItem(const SPtr<IAsset>& asset);

  void
  renderSelectableAssetName(const SPtr<IAsset>& asset);

  void
  renderAssetTooltip(const SPtr<IAsset>& asset);

  void
  handleAssetContextMenu(const SPtr<IAsset>& asset);

  void
  handleEmptyAreaContextMenu();

  void
  renderEmptyAreaContextMenu();

  /**
   * Reads the folders under /Game from disk again, keeping the current folder when it
   * still exists.
   */
  void
  rebuildFolderTree();

  void
  scanFolder(uint32 folderIndex);

  NODISCARD uint32
  findFolder(const Path& path) const;

  void
  renderFolderTree();

  void
  renderFolderTreeNode(uint32 folderIndex);

  /**
   * The path from /Game to the current folder in at most maxWidth; folders at its start
   * that do not fit go into a menu.
   */
  void
  renderBreadcrumb(float maxWidth);

  void
  renderBreadcrumbSegment(uint32 folderIndex);

  /**
   * The arrow after a folder of the path; it lists that folder's subfolders, marking
   * shownChild.
   */
  void
  renderBreadcrumbChevron(uint32 folderIndex, uint32 shownChild);

  /**
   * Takes effect after the frame's folder and asset lists are drawn, so the lists being
   * drawn do not change under them. The folder shown now goes into the back history.
   */
  void
  requestFolder(uint32 folderIndex);

  void
  pushHistory(Vector<Path>& history);

  void
  renderGridFolderItem(uint32 folderIndex, int32 column);

  void
  renderListFolderItem(uint32 folderIndex);

  void
  handleFolderContextMenu(uint32 folderIndex);

  /**
   * Makes a folder in parentIndex, shows the parent and starts renaming the new one.
   */
  void
  createFolder(uint32 parentIndex);

  /**
   * Writes a new script from a template into the current folder. Null on failure.
   */
  SPtr<IAsset>
  createScript();

  /**
   * Makes an empty animation graph in the current folder. Null on failure.
   */
  SPtr<IAsset>
  createAnimationGraph();

  /**
   * A new atlas in the current folder (texture's folder when one is given) showing the
   * whole texture as one frame; opened in the Asset Inspector.
   */
  SPtr<IAsset>
  createSpriteAtlas(const SPtr<TextureAsset>& texture);

  /**
   * A new instance of parent next to it (in the current folder without one), saved at once.
   */
  SPtr<IAsset>
  createMaterialInstance(const SPtr<MaterialInterfaceAsset>& parent);

  /**
   * Refreshes the list and starts renaming an asset just made.
   */
  void
  onAssetCreated(const SPtr<IAsset>& asset);

  /**
   * Empty while searching, because a search lists the assets of every subfolder.
   */
  NODISCARD const Vector<uint32>&
  getVisibleSubfolders() const;

 private:
  static constexpr uint32 INVALID_FOLDER = ~0u;

  struct FolderNode
  {
    // Virtual, like /Game/Skeleton.
    Path path;
    String name;
    uint32 parent = INVALID_FOLDER;
    Vector<uint32> children;
  };

  Vector<SPtr<IAsset>> m_assets;

  // Read from disk on refresh only; [0] is /Game.
  Vector<FolderNode> m_folders;
  uint32 m_currentFolder = 0;
  uint32 m_requestedFolder = INVALID_FOLDER;
  // Opens the tree down to the current folder once, after it was picked outside the tree.
  bool m_bRevealCurrentFolder = false;

  // Indices in m_assets of the assets that pass the filters.
  Vector<uint32> m_visibleAssets;
  bool m_needsFilterUpdate = true;

  Vector<SPtr<IAsset>> m_assetsToDelete;
  // Loaded assets left out of the deletion, and other assets that reference what goes.
  uint32 m_deleteSkippedCount = 0;
  uint32 m_deleteReferencerCount = 0;
  bool m_bOpenDeleteConfirmation = false;

  SPtr<IAsset> m_referencedAsset;
  Vector<SPtr<IAsset>> m_referencers;

  // Columns of the grid drawn last frame; 1 in the list.
  int32 m_gridColumns = 1;
  bool m_bAreaFocused = false;
  // Position in m_visibleAssets to scroll to once it is drawn, or -1.
  int32 m_scrollToVisible = -1;
  Vector<Path> m_droppedFiles;

  Path m_folderToDelete;
  uint32 m_folderToDeleteAssets = 0;
  bool m_bOpenDeleteFolder = false;

  // The last one is EditorSelection's asset.
  Vector<SPtr<IAsset>> m_selectedAssets;
  SPtr<IAsset> m_selectionAnchor;

  // Picked by a click on a folder tile or row; an asset click clears it. Used by F2.
  uint32 m_selectedFolder = INVALID_FOLDER;

  bool m_isRenaming = false;
  SPtr<IAsset> m_renamingAsset = nullptr;
  uint32 m_renamingFolder = INVALID_FOLDER;
  ANSICHAR m_renameBuffer[256] = {0};
  // Also keeps the renamed row drawn and scrolls to it, for a new asset out of view.
  bool m_renameFocusRequested = false;
  // Set for a script just made from the template, whose class is named after the file.
  bool m_bRenameRewritesScript = false;

  // Either assets or a folder (m_moveFolder not empty) move into m_moveTarget.
  bool m_bMoveRequested = false;
  bool m_bMoveConfirmed = false;
  Vector<SPtr<IAsset>> m_moveAssets;
  Path m_moveFolder;
  Path m_moveTarget;
  Vector<String> m_moveWarnings;
  bool m_bOpenMoveConfirmation = false;

  // Folder paths, not indices, because the tree is read again after every change.
  Vector<Path> m_backHistory;
  Vector<Path> m_forwardHistory;

  ANSICHAR m_searchBuffer[256] = "";
  bool m_bTileSizeChanged = false;

  HEvent m_onAssetImported;
  HEvent m_onSceneCreated;
  HEvent m_onFileDropped;
};
} // namespace chEngineSDK
