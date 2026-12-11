/************************************************************************/
/**
 * @file chContentAssetUI.cpp
 * @author AccelMR
 * @date 2025/07/17
 * @brief
 */
/************************************************************************/
#include "chContentAssetUI.h"
#include "chEditorCommands.h"

#include <bit>
#include <cstring>
#include <cstdio>
#include <ctime>

#if USING(CH_CODECS)
#include "chAssetCodec.h"
#include "chAssetCodecManager.h"
#endif // USING(CH_CODECS)

#include "chAlgorithm.h"
#include "chAssetDragDrop.h"
#include "chAssetInspectorUI.h"
#include "chAnimationClipAsset.h"
#include "chAnimationPreviewUI.h"
#include "chAnimationGraph.h"
#include "chAnimationGraphAsset.h"
#include "chAnimationGraphEditorUI.h"
#include "chSpriteAtlasAsset.h"
#include "chSpriteMaterialAsset.h"
#include "chSpriteAtlasEditorUI.h"
#include "chTextureAsset.h"
#include "chAssetManager.h"
#include "chAssetThumbnails.h"
#include "chConsoleVariable.h"
#include "chLogger.h"
#include "chStringUtils.h"
#include "chImportDialog.h"
#include "chEditorScene.h"
#include "chEditorNotifications.h"
#include "chEditorSelection.h"
#include "chEngineConfig.h"
#include "chEnginePaths.h"
#include "chEventDispatcherManager.h"
#include "chFileSystem.h"
#include "chMath.h"
#include "chProjectPackager.h"
#include "chUIHelpers.h"

#include "chPrefabAsset.h"
#include "chMaterialAsset.h"
#include "chMaterialInstanceAsset.h"
#include "chSceneAsset.h"
#include "chScriptAsset.h"

#include "imgui.h"

#include "../../Content/Fonts/IconsFontAwsome5.h"

namespace chEngineSDK {
using namespace chEngineSDK::chUIHelpers;

CH_LOG_DECLARE_STATIC(ContentAssetUILog, All);

namespace ContentAssetUIVars {
// Variable to control the visibility of the file explorer
static bool bShowContentWindow = false;
// Asked for by other windows; shown by the next frame the browser draws.
static WeakPtr<IAsset> g_assetToReveal;
} // namespace ContentAssetUIVars
using namespace ContentAssetUIVars;

namespace {

ConsoleVariable<bool> g_cvarListView("Editor.ContentBrowserListView",
                                     false,
                                     "The Content Browser shows a table instead of tiles.");
ConsoleVariable<float> g_cvarTileSize(
    "Editor.ContentBrowserTileSize",
    120.0f,
    "Pixels per side of the Content Browser tiles, 50 to 300; Ctrl+wheel over them changes it.");
ConsoleVariable<int32> g_cvarTypeFilter(
    "Editor.ContentBrowserTypeFilter",
    0,
    "Asset types the Content Browser shows, one bit per type in the order of the editor's "
    "AssetType; 0 shows every type.");
ConsoleVariable<int32> g_cvarSortColumn(
    "Editor.ContentBrowserSort",
    0,
    "How the Content Browser orders assets: 0 by name, 1 by type, 2 by date created.");
ConsoleVariable<bool> g_cvarSortDescending("Editor.ContentBrowserSortDescending",
                                           false,
                                           "The Content Browser lists assets in reverse order.");

/**
 * What the Content Browser orders assets by; the values are what Editor.ContentBrowserSort
 * stores.
 */
enum class ContentSort : int32
{
  Name = 0,
  Type = 1,
  Created = 2,
  COUNT
};

constexpr const ANSICHAR* kSortNames[] = {"Name", "Type", "Date Created"};
static_assert(sizeof(kSortNames) / sizeof(kSortNames[0]) ==
              static_cast<SIZE_T>(ContentSort::COUNT));

// A color per AssetType for the band under each tile, so the type reads at a glance.
constexpr ImU32 kTypeColors[] = {
    IM_COL32(120, 190, 255, 255), // Model
    IM_COL32(230, 110, 110, 255), // Texture
    IM_COL32(110, 210, 120, 255), // Material
    IM_COL32(200, 120, 230, 255), // Shader
    IM_COL32(90, 150, 255, 255),  // Prefab
    IM_COL32(240, 170, 70, 255),  // Scene
    IM_COL32(220, 220, 220, 255), // Skeleton
    IM_COL32(120, 230, 220, 255), // Animation
    IM_COL32(90, 200, 200, 255),  // AnimationGraph
    IM_COL32(240, 220, 90, 255),  // Script
    IM_COL32(250, 140, 190, 255), // SpriteAtlas
    IM_COL32(180, 180, 255, 255), // Font
    IM_COL32(255, 160, 110, 255), // Audio
    IM_COL32(170, 230, 110, 255), // SpriteMaterial
    IM_COL32(150, 230, 160, 255), // MaterialInstance
    IM_COL32(130, 130, 130, 255), // Unknown
};
static_assert(sizeof(kTypeColors) / sizeof(kTypeColors[0]) ==
              static_cast<SIZE_T>(AssetType::Unknown) + 1);

constexpr float kMinTileSize = 50.0f;
constexpr float kMaxTileSize = 300.0f;
constexpr float kTileZoomStep = 10.0f;
constexpr SIZE_T kMaxHistory = 64;

// The order of the filter menu: what goes in a scene first, then by topic.
constexpr AssetType kFilterTypes[] = {
    AssetType::Scene,          AssetType::Prefab,         AssetType::Model,
    AssetType::Material,       AssetType::MaterialInstance, AssetType::Texture,
    AssetType::Shader,         AssetType::SpriteAtlas,    AssetType::SpriteMaterial,
    AssetType::Skeleton,       AssetType::Animation,      AssetType::AnimationGraph,
    AssetType::Script,         AssetType::Audio,          AssetType::Font,
    AssetType::Unknown};
static_assert(static_cast<SIZE_T>(AssetType::Unknown) < 32,
              "The type filter keeps one bit per AssetType in an int32.");

NODISCARD uint32
getTypeBit(AssetType type)
{
  return 1u << static_cast<uint32>(type);
}

NODISCARD uint32
getTypeFilter()
{
  return static_cast<uint32>(g_cvarTypeFilter.get());
}

NODISCARD float
getTileSize()
{
  return Math::clamp(g_cvarTileSize.get(), kMinTileSize, kMaxTileSize);
}

void
saveSetting(StringView key, StringView value)
{
  EngineConfig::setUserValue("Editor", "Editor", key, value);
}

void
setTypeFilter(uint32 mask)
{
  g_cvarTypeFilter.set(static_cast<int32>(mask), ConsoleVariableSource::Console);
  ANSICHAR buffer[StringUtils::MAX_INTEGER_CHARS];
  saveSetting("ContentBrowserTypeFilter", StringUtils::toChars(buffer, g_cvarTypeFilter.get()));
}

void
saveTileSize()
{
  ANSICHAR buffer[StringUtils::MAX_FLOAT_CHARS];
  saveSetting("ContentBrowserTileSize", StringUtils::toChars(buffer, getTileSize()));
}

// "<icon>  <text>" into a stack buffer, for labels built at run time.
template<SIZE_T N>
const ANSICHAR*
makeLabel(ANSICHAR (&out)[N], StringView icon, StringView text)
{
  SIZE_T used = 0;
  for (const StringView part : {icon, StringView("  "), text}) {
    for (const ANSICHAR c : part) {
      if (used + 1 < N) {
        out[used++] = c;
      }
    }
  }
  out[used] = '\0';
  return out;
}

NODISCARD float
getButtonWidth(const ANSICHAR* label)
{
  return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
}

// Buttons of the path look like text until the mouse is over them.
void
pushFlatButtonColors(bool bHoverable)
{
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                        bHoverable ? ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered)
                                   : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                        bHoverable ? ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive)
                                   : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
}

// Tiles take the frame colors of the theme, so they stand out from the panel in any theme.
void
pushTileColors()
{
  ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_FrameBg));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                        ImGui::GetStyleColorVec4(ImGuiCol_FrameBgHovered));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                        ImGui::GetStyleColorVec4(ImGuiCol_FrameBgActive));
}


using FittedName = ANSICHAR[256];

/*
 * The name as it fits in the width: whole when it does, else cut with "..." at the end.
 */
NODISCARD const ANSICHAR*
fitName(const ANSICHAR* name, float width, FittedName& outBuffer)
{
  if (ImGui::CalcTextSize(name).x <= width) {
    return name;
  }
  const float ellipsisWidth = ImGui::CalcTextSize("...").x;
  SIZE_T length = Math::min(std::strlen(name), sizeof(outBuffer) - 4);
  while (length > 0 && ImGui::CalcTextSize(name, name + length).x + ellipsisWidth > width) {
    --length;
  }
  std::memcpy(outBuffer, name, length);
  std::memcpy(outBuffer + length, "...", 4);
  return outBuffer;
}

/*
 * A creation time from the editor data as local "YYYY-MM-DD" (or with the time of day);
 * empty when unknown.
 */
const ANSICHAR*
formatCreationTime(uint64 creationTime, bool bWithTime, ANSICHAR (&outBuffer)[32])
{
  outBuffer[0] = '\0';
  if (creationTime == 0) {
    return outBuffer;
  }
  const std::time_t time = static_cast<std::time_t>(creationTime);
  // std::localtime returns a pointer to shared static data, so it is not thread-safe; the
  // platform versions fill a local struct instead.
  struct tm timeInfo = {};
#if USING(CH_PLATFORM_WIN32)
  const bool bHasLocalTime = localtime_s(&timeInfo, &time) == 0;
#else
  const bool bHasLocalTime = localtime_r(&time, &timeInfo) != nullptr;
#endif
  if (bHasLocalTime) {
    std::strftime(outBuffer, sizeof(outBuffer), bWithTime ? "%Y-%m-%d %H:%M" : "%Y-%m-%d",
                  &timeInfo);
  }
  return outBuffer;
}

/*
 * The type name without its "Asset" ending, the way people say it: "Model", "Material".
 */
NODISCARD StringView
getTypeLabel(const IAsset& asset)
{
  StringView name(asset.getTypeName());
  constexpr StringView kSuffix = "Asset";
  if (name.size() > kSuffix.size() && name.ends_with(kSuffix)) {
    name.remove_suffix(kSuffix.size());
  }
  return name;
}

NODISCARD ContentSort
getSortColumn()
{
  const int32 value = g_cvarSortColumn.get();
  return value >= 0 && value < static_cast<int32>(ContentSort::COUNT)
             ? static_cast<ContentSort>(value)
             : ContentSort::Name;
}

void
setSort(ContentSort sort, bool bDescending)
{
  g_cvarSortColumn.set(static_cast<int32>(sort), ConsoleVariableSource::Console);
  g_cvarSortDescending.set(bDescending, ConsoleVariableSource::Console);
  ANSICHAR buffer[StringUtils::MAX_INTEGER_CHARS];
  saveSetting("ContentBrowserSort", StringUtils::toChars(buffer, g_cvarSortColumn.get()));
  saveSetting("ContentBrowserSortDescending", bDescending ? "true" : "false");
}

/*
 * Names every file system takes: no separators or characters Windows refuses, and no
 * trailing dot or space, which Windows drops.
 */
bool
isValidFileName(StringView name)
{
  if (name.empty() || name == "." || name == ".." || name.back() == '.' ||
      name.back() == ' ') {
    return false;
  }
  for (const ANSICHAR c : name) {
    if (static_cast<uint8>(c) < 32 || StringView("/\\:*?\"<>|").find(c) != StringView::npos) {
      return false;
    }
  }
  return true;
}

NODISCARD bool
isInsideFolder(StringView path, StringView folder)
{
  return path == folder || (path.size() > folder.size() && path.starts_with(folder) &&
                            path[folder.size()] == '/');
}

/*
 * The template names its class after the script, so the name must be a Lua identifier.
 */
bool
isLuaIdentifier(StringView name)
{
  if (name.empty() || (name[0] >= '0' && name[0] <= '9')) {
    return false;
  }
  for (const ANSICHAR c : name) {
    const bool bLetter = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    if (!bLetter && !(c >= '0' && c <= '9') && c != '_') {
      return false;
    }
  }
  return true;
}

String
makeScriptTemplate(const String& name)
{
  return StringUtils::format(
      "-- {0}: runs on every GameObject that has it while the game plays.\n"
      "-- The line below tells code editors what self holds (gameObject, transform...).\n"
      "---@class {0} : Script\n"
      "local {0} = {{}}\n"
      "\n"
      "-- Runs once, before the first update.\n"
      "function {0}:onStart()\n"
      "end\n"
      "\n"
      "-- Runs every frame; deltaTime is in seconds.\n"
      "function {0}:update(deltaTime)\n"
      "end\n"
      "\n"
      "-- Runs at the fixed rate, for logic that must not depend on the frame rate.\n"
      "-- function {0}:fixedUpdate(deltaTime)\n"
      "-- end\n"
      "\n"
      "-- Runs when the object is destroyed or the game stops.\n"
      "-- function {0}:onDestroy()\n"
      "-- end\n"
      "\n"
      "return {0}\n",
      name);
}

} // namespace

/*
 */
ContentAssetUI::ContentAssetUI()
{
  refreshAssets();
  m_onAssetImported =
      ImportDialog::onAssetImported([this](const SPtr<IAsset>&) { refreshAssets(); });
  m_onSceneCreated =
      EditorScene::onAssetCreated([this](const SPtr<IAsset>&) { refreshAssets(); });
  // Kept until the browser draws, which knows the folder it shows.
  m_onFileDropped = EventDispatcherManager::instance().OnFileDropped.connect(
      [this](const Path& file, float, float) { m_droppedFiles.push_back(file); });
}

/*
 */
void
ContentAssetUI::refreshAssets()
{
  AssetManager& assetManager = AssetManager::instance();
  m_assets = assetManager.getAllAssets();
  Algorithm::removeAllIf(m_selectedAssets, [&assetManager](const SPtr<IAsset>& asset) {
    return !assetManager.getAsset(asset->getUUID());
  });
  rebuildFolderTree();
  m_needsFilterUpdate = true;
}

/*
 */
void
ContentAssetUI::renderContentAssetUI()
{
  renderDeleteConfirmationPopup();
  renderDeleteFolderPopup();
  renderMoveConfirmationPopup();
  syncAssetSelection();

  const SPtr<IAsset> assetToReveal = g_assetToReveal.lock();
  // Dropped files land in the folder shown, so the browser comes forward to show where.
  if (assetToReveal || !m_droppedFiles.empty()) {
    ImGui::SetNextWindowFocus();
  }
  if (!ImGui::Begin(ICON_FA_FOLDER_OPEN "  Content Browser###ContentBrowser",
                    &bShowContentWindow)) {
    ImGui::End();
    return;
  }

  if (assetToReveal) {
    g_assetToReveal.reset();
    // A search would hide the folder's other assets and could hide this one.
    m_searchBuffer[0] = '\0';
    m_needsFilterUpdate = true;
    requestFolder(findFolder(Path(assetToReveal->getAssetPath())));
    selectOnlyAsset(assetToReveal);
  }

  importDroppedFiles();
  reportShortcutContext();
  handleNavigationShortcuts();
  renderToolbar();
  renderFilterChips();
  ImGui::Separator();

  // The folder tree on the left, the current folder's contents on the right.
  renderFolderTree();
  ImGui::SameLine();
  renderAssetDisplayArea();
  handleArrowKeys();

  if (m_requestedFolder != INVALID_FOLDER) {
    m_currentFolder = m_requestedFolder;
    m_requestedFolder = INVALID_FOLDER;
    m_selectedFolder = INVALID_FOLDER;
    m_bRevealCurrentFolder = true;
    // Assets of a folder no longer shown would move with a drag without being seen.
    if (m_selectedAssets.size() > 1) {
      m_selectedAssets.assign(1, m_selectedAssets.back());
    }
    m_needsFilterUpdate = true;
  }
  if (m_bMoveRequested && !m_bOpenMoveConfirmation) {
    applyPendingMove();
  }
  if (m_bTileSizeChanged && !ImGui::GetIO().KeyCtrl) {
    saveTileSize();
    m_bTileSizeChanged = false;
  }

  ImGui::End();
}

/*
 */
void
ContentAssetUI::renderToolbar()
{
  if (ImGui::Button(ICON_FA_PLUS "  Add")) {
    ImGui::OpenPopup("AddMenu");
  }
  ImGui::SetItemTooltip("Create a folder or an asset in this folder");
  if (ImGui::BeginPopup("AddMenu")) {
    renderCreateMenuItems();
    ImGui::EndPopup();
  }
#if USING(CH_CODECS)
  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_FILE_IMPORT "  Import")) {
    ImGui::OpenPopup("ImportMenu");
  }
  ImGui::SetItemTooltip("Import a file into this folder");
  if (ImGui::BeginPopup("ImportMenu")) {
    renderImportMenuItems();
    ImGui::EndPopup();
  }
#endif // USING(CH_CODECS)

  const ImGuiStyle& style = ImGui::GetStyle();
  ImGui::SameLine(0.0f, style.ItemSpacing.x * 3.0f);
  renderNavigationButtons();
  ImGui::SameLine();

  ANSICHAR filterLabel[32];
  const uint32 activeFilters = static_cast<uint32>(std::popcount(getTypeFilter()));
  if (activeFilters == 0) {
    StringUtils::copyToBuffer(filterLabel, ICON_FA_FILTER "##TypeFilter");
  }
  else {
    ANSICHAR count[StringUtils::MAX_INTEGER_CHARS];
    makeLabel(filterLabel, ICON_FA_FILTER, StringUtils::toChars(count, activeFilters));
  }
  const ANSICHAR* viewLabel = g_cvarListView.get() ? ICON_FA_TH_LARGE : ICON_FA_LIST;

  // The right side keeps its width; the path takes what is left.
  const float lineStart = ImGui::GetCursorPosX();
  const float available = ImGui::GetContentRegionAvail().x;
  const float fontSize = ImGui::GetFontSize();
  const float searchWidth = Math::clamp(available * 0.3f, fontSize * 8.0f, fontSize * 16.0f);
  const float rightWidth = searchWidth + getButtonWidth(filterLabel) +
                           getButtonWidth(viewLabel) + getButtonWidth(ICON_FA_COG) +
                           style.ItemSpacing.x * 3.0f;
  renderBreadcrumb(available - rightWidth - style.ItemSpacing.x * 2.0f);

  ImGui::SameLine(Math::max(lineStart + available - rightWidth, ImGui::GetCursorPosX()));
  ImGui::SetNextItemWidth(searchWidth);
  if (ImGui::InputTextWithHint("##search", ICON_FA_SEARCH "  Search", m_searchBuffer,
                               sizeof(m_searchBuffer),
                               ImGuiInputTextFlags_EscapeClearsAll)) {
    m_needsFilterUpdate = true;
  }
  ImGui::SetItemTooltip("Searches this folder and its subfolders; Esc clears it.");

  ImGui::SameLine();
  renderTypeFilterButton(filterLabel);

  ImGui::SameLine();
  if (ImGui::Button(viewLabel)) {
    g_cvarListView.set(!g_cvarListView.get(), ConsoleVariableSource::Console);
    saveSetting("ContentBrowserListView", g_cvarListView.get() ? "true" : "false");
  }
  ImGui::SetItemTooltip(g_cvarListView.get() ? "Show as tiles" : "Show as a list");

  ImGui::SameLine();
  renderViewSettings();
}

/*
 */
void
ContentAssetUI::renderNavigationButtons()
{
  ImGui::BeginDisabled(m_backHistory.empty());
  if (ImGui::Button(ICON_FA_ARROW_LEFT)) {
    goBack();
  }
  ImGui::SetItemTooltip("Back (Alt+Left or the mouse back button)");
  ImGui::EndDisabled();

  ImGui::SameLine();
  ImGui::BeginDisabled(m_forwardHistory.empty());
  if (ImGui::Button(ICON_FA_ARROW_RIGHT)) {
    goForward();
  }
  ImGui::SetItemTooltip("Forward (Alt+Right or the mouse forward button)");
  ImGui::EndDisabled();

  ImGui::SameLine();
  ImGui::BeginDisabled(m_folders[m_currentFolder].parent == INVALID_FOLDER);
  if (ImGui::Button(ICON_FA_ARROW_UP)) {
    goUp();
  }
  ImGui::SetItemTooltip("Parent folder (Alt+Up)");
  ImGui::EndDisabled();
}

/*
 */
void
ContentAssetUI::handleNavigationShortcuts()
{
  // ImGui numbers the mouse side buttons 3 (back) and 4 (forward).
  constexpr ImGuiMouseButton kMouseBack = 3;
  constexpr ImGuiMouseButton kMouseForward = 4;
  if (ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows)) {
    if (ImGui::IsMouseClicked(kMouseBack)) {
      goBack();
    }
    else if (ImGui::IsMouseClicked(kMouseForward)) {
      goForward();
    }
  }

  const ImGuiIO& io = ImGui::GetIO();
  if (!io.KeyAlt || io.WantTextInput ||
      !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    return;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false)) {
    goBack();
  }
  else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, false)) {
    goForward();
  }
  else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, false)) {
    goUp();
  }
}

/*
 */
void
ContentAssetUI::pushHistory(Vector<Path>& history)
{
  if (history.size() >= kMaxHistory) {
    history.erase(history.begin());
  }
  history.push_back(getCurrentFolderPath());
}

/*
 * Folders deleted or moved since are skipped.
 */
void
ContentAssetUI::goBack()
{
  while (!m_backHistory.empty()) {
    const uint32 target = findFolder(m_backHistory.back());
    m_backHistory.pop_back();
    if (target != INVALID_FOLDER && target != m_currentFolder) {
      pushHistory(m_forwardHistory);
      m_requestedFolder = target;
      return;
    }
  }
}

/*
 */
void
ContentAssetUI::goForward()
{
  while (!m_forwardHistory.empty()) {
    const uint32 target = findFolder(m_forwardHistory.back());
    m_forwardHistory.pop_back();
    if (target != INVALID_FOLDER && target != m_currentFolder) {
      pushHistory(m_backHistory);
      m_requestedFolder = target;
      return;
    }
  }
}

/*
 */
void
ContentAssetUI::goUp()
{
  const uint32 parent = m_folders[m_currentFolder].parent;
  if (parent != INVALID_FOLDER) {
    requestFolder(parent);
  }
}

/*
 */
void
ContentAssetUI::renderTypeFilterButton(const ANSICHAR* label)
{
  const uint32 filter = getTypeFilter();
  if (filter != 0) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
  }
  if (ImGui::Button(label)) {
    ImGui::OpenPopup("TypeFilter");
  }
  if (filter != 0) {
    ImGui::PopStyleColor();
  }
  ImGui::SetItemTooltip("Show only some asset types");

  if (!ImGui::BeginPopup("TypeFilter")) {
    return;
  }
  if (ImGui::MenuItem("Show All Types", nullptr, filter == 0)) {
    setTypeFilter(0);
    m_needsFilterUpdate = true;
  }
  ImGui::Separator();
  // Ticking several types keeps the menu open.
  ImGui::PushItemFlag(ImGuiItemFlags_AutoClosePopups, false);
  for (const AssetType type : kFilterTypes) {
    ANSICHAR itemLabel[64];
    makeLabel(itemLabel, UIHelpers::getAssetTypeIcon(type), UIHelpers::getAssetTypeLabel(type));
    const uint32 bit = getTypeBit(type);
    if (ImGui::MenuItem(itemLabel, nullptr, (filter & bit) != 0)) {
      setTypeFilter(filter ^ bit);
      m_needsFilterUpdate = true;
    }
  }
  ImGui::PopItemFlag();
  ImGui::EndPopup();
}

/*
 */
void
ContentAssetUI::renderFilterChips()
{
  const uint32 filter = getTypeFilter();
  if (filter == 0) {
    return;
  }

  // Chips wrap to a new line when the next one does not fit.
  const float lineEnd = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
  const float spacing = ImGui::GetStyle().ItemSpacing.x;
  bool bFirst = true;
  const auto placeNext = [&](float width) {
    if (!bFirst && ImGui::GetItemRectMax().x + spacing + width <= lineEnd) {
      ImGui::SameLine();
    }
    bFirst = false;
  };

  ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_Header));
  for (const AssetType type : kFilterTypes) {
    const uint32 bit = getTypeBit(type);
    if ((filter & bit) == 0) {
      continue;
    }
    ANSICHAR text[64];
    makeLabel(text, UIHelpers::getAssetTypeIcon(type), UIHelpers::getAssetTypeLabel(type));
    ANSICHAR label[80];
    makeLabel(label, text, ICON_FA_TIMES);
    placeNext(getButtonWidth(label));
    ImGui::PushID(static_cast<int32>(type));
    if (ImGui::SmallButton(label)) {
      setTypeFilter(filter & ~bit);
      m_needsFilterUpdate = true;
    }
    ImGui::SetItemTooltip("Stop showing only this type");
    ImGui::PopID();
  }
  ImGui::PopStyleColor();

  placeNext(getButtonWidth("Clear Filters"));
  if (ImGui::SmallButton("Clear Filters")) {
    setTypeFilter(0);
    m_needsFilterUpdate = true;
  }
}

/*
 */
void
ContentAssetUI::renderViewSettings()
{
  if (ImGui::Button(ICON_FA_COG "##ViewSettings")) {
    ImGui::OpenPopup("ViewSettings");
  }
  ImGui::SetItemTooltip("Order, tile size and thumbnails");
  if (!ImGui::BeginPopup("ViewSettings")) {
    return;
  }

  ImGui::SeparatorText("Order");
  int32 sort = static_cast<int32>(getSortColumn());
  bool bDescending = g_cvarSortDescending.get();
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
  const bool bSortChanged =
      ImGui::Combo("Sort By", &sort, kSortNames, static_cast<int32>(ContentSort::COUNT));
  if (ImGui::Checkbox("Descending", &bDescending) || bSortChanged) {
    setSort(static_cast<ContentSort>(sort), bDescending);
    m_needsFilterUpdate = true;
  }
  ImGui::SetItemTooltip("The list view's column headers also change the order.");

  ImGui::SeparatorText("Tiles");
  float tileSize = getTileSize();
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10.0f);
  if (ImGui::SliderFloat("Tile Size", &tileSize, kMinTileSize, kMaxTileSize, "%.0f")) {
    g_cvarTileSize.set(tileSize, ConsoleVariableSource::Console);
  }
  ImGui::SetItemTooltip("Ctrl+wheel over the tiles also changes it.");
  if (ImGui::IsItemDeactivatedAfterEdit()) {
    saveTileSize();
  }

  ImGui::SeparatorText("Thumbnails");
  AssetThumbnails::renderSettings();
  ImGui::EndPopup();
}

/*
 */
void
ContentAssetUI::handleTileZoom()
{
  const float wheel = ImGui::GetIO().MouseWheel;
  if (wheel == 0.0f || !ImGui::IsWindowHovered()) {
    return;
  }
  g_cvarTileSize.set(Math::clamp(getTileSize() + wheel * kTileZoomStep, kMinTileSize,
                                 kMaxTileSize),
                     ConsoleVariableSource::Console);
  m_bTileSizeChanged = true;
}

/*
 */
void
ContentAssetUI::renderAssetDisplayArea()
{
  if (m_needsFilterUpdate) {
    rebuildVisibleAssets();
  }

  // A group, so the count line goes under the area and not under the folder tree.
  ImGui::BeginGroup();
  // With Ctrl held the wheel zooms the tiles instead of scrolling them.
  const bool bZoom = !g_cvarListView.get() && ImGui::GetIO().KeyCtrl;
  // The arrow keys move the selection here (handleArrowKeys), not ImGui's focus.
  ImGui::BeginChild("AssetArea", ImVec2(0.0f, -ImGui::GetTextLineHeightWithSpacing()),
                    ImGuiChildFlags_None,
                    ImGuiWindowFlags_NoNavInputs |
                        (bZoom ? ImGuiWindowFlags_NoScrollWithMouse : ImGuiWindowFlags_None));
  m_bAreaFocused = ImGui::IsWindowFocused();
  m_gridColumns = 1;
  if (bZoom) {
    handleTileZoom();
  }

  const SIZE_T itemCount = getVisibleSubfolders().size() + m_visibleAssets.size();
  if (itemCount == 0) {
    renderEmptyState();
  }
  else if (g_cvarListView.get()) {
    renderListView();
  }
  else {
    renderGridView();
  }

  handleEmptyAreaContextMenu();

  renderEmptyAreaContextMenu();

  ImGui::EndChild();
  // A folder inside the area is a smaller target, so ImGui gives it the drop instead.
  acceptFolderDrop(getCurrentFolderPath());

  ImGui::TextDisabled("%u %s", static_cast<uint32>(itemCount),
                      itemCount == 1 ? "item" : "items");
  if (m_selectedAssets.size() > 1) {
    ImGui::SameLine();
    ImGui::TextDisabled("- %u selected", static_cast<uint32>(m_selectedAssets.size()));
  }
  ImGui::EndGroup();
}

/*
 * Said in the middle of the area, so an empty folder or a search that found nothing does
 * not look like a list that failed to load.
 */
void
ContentAssetUI::renderEmptyState()
{
  const bool bFiltered = m_searchBuffer[0] != '\0' || getTypeFilter() != 0;
  const ANSICHAR* text =
      bFiltered ? "Nothing matches the search or the type filter." : "This folder is empty.";
  const ANSICHAR* hint = bFiltered ? nullptr
                                   : "Right click to create an asset or a folder, or import "
                                     "one.";
  const ImVec2 available = ImGui::GetContentRegionAvail();
  const float lineHeight = ImGui::GetTextLineHeightWithSpacing();
  const float blockHeight = lineHeight * 2.0f + ImGui::GetFrameHeight();
  ImGui::SetCursorPosY(ImGui::GetCursorPosY() + Math::max((available.y - blockHeight) * 0.5f,
                                                          0.0f));
  const auto centered = [&available](const ANSICHAR* line) {
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                         Math::max((available.x - ImGui::CalcTextSize(line).x) * 0.5f, 0.0f));
  };
  centered(text);
  ImGui::TextDisabled("%s", text);
  if (hint) {
    centered(hint);
    ImGui::TextDisabled("%s", hint);
    return;
  }
  const ANSICHAR* clearLabel = ICON_FA_TIMES "  Clear Search and Filter";
  ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                       Math::max((available.x - getButtonWidth(clearLabel)) * 0.5f, 0.0f));
  if (ImGui::Button(clearLabel)) {
    m_searchBuffer[0] = '\0';
    setTypeFilter(0);
    m_needsFilterUpdate = true;
  }
}

/*
 */
void
ContentAssetUI::rebuildVisibleAssets()
{
  m_visibleAssets.clear();
  m_visibleAssets.reserve(m_assets.size());
  for (uint32 i = 0; i < static_cast<uint32>(m_assets.size()); ++i) {
    if (shouldShowAsset(m_assets[i])) {
      m_visibleAssets.push_back(i);
    }
  }

  // Ties fall back to the name, so the order never depends on the scan.
  const ContentSort sort = getSortColumn();
  const bool bDescending = g_cvarSortDescending.get();
  Algorithm::sort(m_visibleAssets, [this, sort, bDescending](uint32 aIndex, uint32 bIndex) {
    const IAsset& a = *m_assets[aIndex];
    const IAsset& b = *m_assets[bIndex];
    int32 order = 0;
    if (sort == ContentSort::Type) {
      order = StringUtils::compareIgnoreCase(a.getTypeName(), b.getTypeName());
    }
    else if (sort == ContentSort::Created) {
      const uint64 aTime = a.getEditorData().creationTime;
      const uint64 bTime = b.getEditorData().creationTime;
      order = aTime < bTime ? -1 : (aTime > bTime ? 1 : 0);
    }
    if (order == 0) {
      order = StringUtils::compareIgnoreCase(a.getName(), b.getName());
    }
    return bDescending ? order > 0 : order < 0;
  });
  m_needsFilterUpdate = false;
}

/*
 */
bool
ContentAssetUI::shouldShowAsset(const SPtr<IAsset>& asset) const
{
  return passesFolderFilter(asset) && passesSearchFilter(asset) && passesTypeFilter(asset);
}

/*
 */
bool
ContentAssetUI::passesFolderFilter(const SPtr<IAsset>& asset) const
{
  // A search looks in the subfolders too, as in Unreal.
  const StringView assetFolder = asset->getAssetPath();
  const String& folder = getCurrentFolderPath().toString();
  if (assetFolder == folder) {
    return true;
  }
  return m_searchBuffer[0] != '\0' && assetFolder.size() > folder.size() &&
         assetFolder.starts_with(folder) && assetFolder[folder.size()] == '/';
}

/*
 */
bool
ContentAssetUI::passesSearchFilter(const SPtr<IAsset>& asset) const
{
  return StringUtils::containsIgnoreCase(asset->getName(), m_searchBuffer);
}

/*
 */
bool
ContentAssetUI::passesTypeFilter(const SPtr<IAsset>& asset) const
{
  const uint32 filter = getTypeFilter();
  return filter == 0 || (filter & getTypeBit(UIHelpers::getIconFromAssetType(asset).type)) != 0;
}

/*
 */
void
ContentAssetUI::renderGridView()
{
  const float tileSize = getTileSize();
  int32 columns = static_cast<int32>(ImGui::GetContentRegionAvail().x / (tileSize + 10.0f));
  if (columns < 1) {
    columns = 1;
  }
  m_gridColumns = columns;

  // Subfolders come first. The clipper works on rows of the grid, which all have the same
  // height.
  const Vector<uint32>& folders = getVisibleSubfolders();
  const int32 folderCount = static_cast<int32>(folders.size());
  const int32 itemCount = folderCount + static_cast<int32>(m_visibleAssets.size());
  const int32 rowCount = (itemCount + columns - 1) / columns;

  ImGuiListClipper clipper;
  clipper.Begin(rowCount);
  if (const int32 renameItem = findRenameFocusItem(); renameItem >= 0) {
    clipper.IncludeItemByIndex(renameItem / columns);
  }
  if (m_scrollToVisible >= 0) {
    clipper.IncludeItemByIndex((folderCount + m_scrollToVisible) / columns);
  }
  while (clipper.Step()) {
    for (int32 row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
      const int32 first = row * columns;
      const int32 last = Math::min(first + columns, itemCount);
      for (int32 i = first; i < last; ++i) {
        if (i < folderCount) {
          renderGridFolderItem(folders[i], i - first);
        }
        else {
          renderGridAssetItem(m_assets[m_visibleAssets[i - folderCount]], i - first);
          if (i - folderCount == m_scrollToVisible) {
            if (!ImGui::IsItemVisible()) {
              ImGui::SetScrollHereY();
            }
            m_scrollToVisible = -1;
          }
        }
      }
    }
  }
}

/*
 */
void
ContentAssetUI::renderListView()
{
  // Not the name the table had with its icon column, so widths saved for those columns are
  // not given to these.
  if (!ImGui::BeginTable("AssetList", 3,
                         ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable |
                             ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
    return;
  }

  setupTableColumns();
  if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs();
      specs && specs->SpecsDirty && specs->SpecsCount > 0) {
    const ImGuiTableColumnSortSpecs& column = specs->Specs[0];
    const bool bDescending = column.SortDirection == ImGuiSortDirection_Descending;
    const ContentSort sort = static_cast<ContentSort>(column.ColumnIndex);
    if (sort != getSortColumn() || bDescending != g_cvarSortDescending.get()) {
      setSort(sort, bDescending);
      m_needsFilterUpdate = true;
    }
    specs->SpecsDirty = false;
  }

  const Vector<uint32>& folders = getVisibleSubfolders();
  const int32 folderCount = static_cast<int32>(folders.size());
  ImGuiListClipper clipper;
  clipper.Begin(folderCount + static_cast<int32>(m_visibleAssets.size()));
  if (const int32 renameItem = findRenameFocusItem(); renameItem >= 0) {
    clipper.IncludeItemByIndex(renameItem);
  }
  if (m_scrollToVisible >= 0) {
    clipper.IncludeItemByIndex(folderCount + m_scrollToVisible);
  }
  while (clipper.Step()) {
    for (int32 i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
      if (i < folderCount) {
        renderListFolderItem(folders[i]);
      }
      else {
        renderListAssetItem(m_assets[m_visibleAssets[i - folderCount]]);
        if (i - folderCount == m_scrollToVisible) {
          if (!ImGui::IsItemVisible()) {
            ImGui::SetScrollHereY();
          }
          m_scrollToVisible = -1;
        }
      }
    }
  }

  ImGui::EndTable();
}

/*
 */
void
ContentAssetUI::setupTableColumns()
{
  // In ContentSort order, so a column index is the sort it asks for. The one the setting
  // holds starts sorted, for when the table has nothing saved.
  const ContentSort sort = getSortColumn();
  const ImGuiTableColumnFlags direction = g_cvarSortDescending.get()
                                              ? ImGuiTableColumnFlags_PreferSortDescending
                                              : ImGuiTableColumnFlags_PreferSortAscending;
  const auto flagsFor = [sort, direction](ContentSort column) {
    return column == sort ? ImGuiTableColumnFlags_DefaultSort | direction
                          : ImGuiTableColumnFlags_None;
  };
  const float fontSize = ImGui::GetFontSize();
  ImGui::TableSetupColumn("Name",
                          ImGuiTableColumnFlags_WidthStretch | flagsFor(ContentSort::Name));
  ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed | flagsFor(ContentSort::Type),
                          fontSize * 8.0f);
  ImGui::TableSetupColumn("Date Created",
                          ImGuiTableColumnFlags_WidthFixed | flagsFor(ContentSort::Created),
                          fontSize * 7.0f);
  ImGui::TableHeadersRow();
}

/*
 */
void
ContentAssetUI::renderGridAssetItem(const SPtr<IAsset>& asset, int32 column)
{
  if (column > 0) {
    ImGui::SameLine();
  }

  // The asset pointer is unique and stable, so the widgets inside can use fixed labels.
  ImGui::PushID(asset.get());
  ImGui::BeginGroup();

  renderAssetIconButton(asset);
  renderAssetNameInGrid(asset);

  ImGui::EndGroup();

  handleAssetContextMenu(asset);
  renderAssetTooltip(asset);

  ImGui::PopID();
}

/*
 */
void
ContentAssetUI::renderListAssetItem(const SPtr<IAsset>& asset)
{
  ImGui::TableNextRow();
  ImGui::PushID(asset.get());

  ImGui::TableSetColumnIndex(0);
  // The thumbnail, or the type icon, in front of the name instead of a column of its own.
  const AssetIcon assetIcon = UIHelpers::getIconFromAssetType(asset);
  const uint64 thumbnail = AssetThumbnails::get(asset);
  const float side = ImGui::GetTextLineHeight();
  if (thumbnail != 0) {
    ImGui::Image(static_cast<ImTextureID>(thumbnail), ImVec2(side, side));
  }
  else {
    ImGui::PushStyleColor(ImGuiCol_Text, kTypeColors[static_cast<SIZE_T>(assetIcon.type)]);
    ImGui::TextUnformatted(assetIcon.icon);
    ImGui::PopStyleColor();
  }
  ImGui::SameLine();
  if (!renderInlineRename(asset)) {
    renderSelectableAssetName(asset);
    renderAssetTooltip(asset);
  }

  handleAssetContextMenu(asset);

  ImGui::TableSetColumnIndex(1);
  const StringView typeLabel = getTypeLabel(*asset);
  ImGui::TextUnformatted(typeLabel.data(), typeLabel.data() + typeLabel.size());

  ImGui::TableSetColumnIndex(2);
  ANSICHAR created[32];
  ImGui::TextDisabled("%s", formatCreationTime(asset->getEditorData().creationTime, false,
                                               created));

  ImGui::PopID();
}

/*
 */
void
ContentAssetUI::renderAssetIconButton(const SPtr<IAsset>& asset)
{
  const float tileSize = getTileSize();
  const AssetIcon assetIcon = UIHelpers::getIconFromAssetType(asset);
  const ImVec2 buttonSize(tileSize, tileSize);

  pushTileColors();

  const uint64 thumbnail = AssetThumbnails::get(asset);

  if (thumbnail != 0) {
    ImGui::ImageButton("##asset", static_cast<ImTextureID>(thumbnail), buttonSize);
  }
  else {
    ImGui::Button("##asset", buttonSize);
  }
  const bool bSelected = isAssetSelected(asset);
  AssetDragDrop::source(*asset, bSelected ? static_cast<uint32>(m_selectedAssets.size()) : 1);
  handleAssetClick(asset);
  if (bSelected) {
    ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                        ImGui::GetColorU32(ImGuiCol_HeaderActive),
                                        ImGui::GetStyle().FrameRounding, 0, 2.0f);
  }
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    openAsset(asset);
  }

  ImGui::PopStyleColor(3);

  const ImVec2 buttonMin = ImGui::GetItemRectMin();
  const ImVec2 buttonMax = ImGui::GetItemRectMax();
  ImDrawList* drawList = ImGui::GetWindowDrawList();
  const float bandHeight = Math::max(ImGui::GetFontSize() * 0.18f, 2.0f);
  drawList->AddRectFilled(ImVec2(buttonMin.x, buttonMax.y - bandHeight), buttonMax,
                          kTypeColors[static_cast<SIZE_T>(assetIcon.type)],
                          ImGui::GetStyle().FrameRounding, ImDrawFlags_RoundCornersBottom);

  // Over a thumbnail the type icon goes small in a corner, so it does not hide the picture.
  if (thumbnail != 0) {
    const float iconSize = ImGui::GetFontSize();
    const ImVec2 padding = ImGui::GetStyle().FramePadding;
    const ImVec2 iconPos(buttonMin.x + padding.x * 2.0f, buttonMin.y + padding.y * 2.0f);
    drawList->AddText(ImGui::GetFont(), iconSize, ImVec2(iconPos.x + 1.0f, iconPos.y + 1.0f),
                      IM_COL32(0, 0, 0, 200), assetIcon.icon);
    drawList->AddText(ImGui::GetFont(), iconSize, iconPos, IM_COL32(255, 255, 255, 230),
                      assetIcon.icon);
    return;
  }
  const ImVec2 iconPos =
      ImVec2(buttonMin.x + (tileSize - 32) * 0.5f, buttonMin.y + (tileSize - 32) * 0.5f - 10);
  drawList->AddText(ImGui::GetFont(), 32.0f, iconPos, IM_COL32(255, 255, 255, 255),
                    assetIcon.icon);
}

/*
 */
void
ContentAssetUI::renderAssetNameInGrid(const SPtr<IAsset>& asset)
{
  const float tileSize = getTileSize();
  if (renderInlineRename(asset)) {
    return;
  }

  FittedName fittedName;
  const float padding = ImGui::GetStyle().FramePadding.x * 2.0f;
  const ANSICHAR* displayName =
      fitName(asset->getName(), Math::max(tileSize - padding, 1.0f), fittedName);

  ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                       Math::max((tileSize - ImGui::CalcTextSize(displayName).x - padding) *
                                     0.5f,
                                 0.0f));

  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                        ImGui::GetStyleColorVec4(ImGuiCol_HeaderHovered));
  ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                        ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));

  // A click on the name selects like one on the tile and a double click opens; F2 renames.
  ImGui::Button(displayName);
  handleAssetClick(asset);
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    openAsset(asset);
  }

  ImGui::PopStyleColor(3);
}

/*
 */
void
ContentAssetUI::renderSelectableAssetName(const SPtr<IAsset>& asset)
{
  const bool bSelected = isAssetSelected(asset);
  ImGui::Selectable(asset->getName(), bSelected, ImGuiSelectableFlags_SpanAllColumns);
  AssetDragDrop::source(*asset, bSelected ? static_cast<uint32>(m_selectedAssets.size()) : 1);
  handleAssetClick(asset);

  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    openAsset(asset);
  }
}

/*
 */
void
ContentAssetUI::handleAssetContextMenu(const SPtr<IAsset>& asset)
{
  if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    ImGui::OpenPopup("AssetContext");
  }

  if (ImGui::BeginPopup("AssetContext")) {
    renderAssetContextMenu(asset);
    ImGui::EndPopup();
  }
}

/*
 */
void
ContentAssetUI::renderAssetTooltip(const SPtr<IAsset>& asset)
{
  if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal) || !ImGui::BeginTooltip()) {
    return;
  }
  const AssetEditorData& editorData = asset->getEditorData();
  ImGui::TextUnformatted(asset->getName());
  const StringView typeLabel = getTypeLabel(*asset);
  ImGui::TextDisabled("%.*s", static_cast<int32>(typeLabel.size()), typeLabel.data());
  ImGui::Separator();
  ImGui::Text("Path: %s/%s", asset->getAssetPath(), asset->getName());
  if (!editorData.sourceFile.empty()) {
    ImGui::Text("Source: %s%s%s", editorData.sourceFile.toString().c_str(),
                editorData.sourcePart.empty() ? "" : " # ", editorData.sourcePart.c_str());
  }
  // Read only while the tooltip shows; one file system call.
  const uint64 fileSize = FileSystem::getFileSize(asset->getFilePath());
  if (fileSize >= 1024 * 1024) {
    ImGui::Text("Size on disk: %.2f MB", static_cast<double>(fileSize) / (1024.0 * 1024.0));
  }
  else {
    ImGui::Text("Size on disk: %.1f KB", static_cast<double>(fileSize) / 1024.0);
  }
  ANSICHAR created[32];
  if (formatCreationTime(editorData.creationTime, true, created)[0] != '\0') {
    ImGui::Text("Created: %s", created);
  }
  ImGui::EndTooltip();
}

/*
 * Lists what goes and warns about the assets that reference it, which are left pointing at a
 * missing asset (a material without its texture).
 */
void
ContentAssetUI::renderDeleteConfirmationPopup()
{
  constexpr const ANSICHAR* kPopupName = "Delete Assets?###DeleteAssets";
  if (m_bOpenDeleteConfirmation) {
    ImGui::OpenPopup(kPopupName);
    m_bOpenDeleteConfirmation = false;
  }
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing,
                          ImVec2(0.5f, 0.5f));
  if (!ImGui::BeginPopupModal(kPopupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    return;
  }

  constexpr SIZE_T kMaxListed = 8;
  if (m_assetsToDelete.size() == 1) {
    const StringView typeLabel = getTypeLabel(*m_assetsToDelete[0]);
    ImGui::Text("Delete %s (%.*s)?", m_assetsToDelete[0]->getName(),
                static_cast<int32>(typeLabel.size()), typeLabel.data());
  }
  else {
    ImGui::Text("Delete %u assets?", static_cast<uint32>(m_assetsToDelete.size()));
    for (SIZE_T i = 0; i < m_assetsToDelete.size() && i < kMaxListed; ++i) {
      ImGui::BulletText("%s", m_assetsToDelete[i]->getName());
    }
    if (m_assetsToDelete.size() > kMaxListed) {
      ImGui::TextDisabled("and %u more",
                          static_cast<uint32>(m_assetsToDelete.size() - kMaxListed));
    }
  }
  if (m_deleteSkippedCount > 0) {
    ImGui::TextDisabled("%u selected assets are in use and stay.", m_deleteSkippedCount);
  }
  if (m_deleteReferencerCount > 0) {
    ImGui::TextColored(ImVec4(0.95f, 0.75f, 0.35f, 1.0f),
                       "%u other assets reference them and will miss them.",
                       m_deleteReferencerCount);
  }
  ImGui::TextDisabled("This cannot be undone.");
  ImGui::Separator();

  const float buttonWidth = ImGui::GetFontSize() * 7.0f;
  if (ImGui::Button("Delete", ImVec2(buttonWidth, 0.0f))) {
    deleteAssets();
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel", ImVec2(buttonWidth, 0.0f)) ||
      ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    m_assetsToDelete.clear();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

/*
 */
void
ContentAssetUI::renderAssetContextMenu(const SPtr<IAsset>& asset)
{
  if (!asset) {
    return;
  }

  if (asset->isTypeOf<SceneAsset>()) {
    if (ImGui::MenuItem(ICON_FA_FOLDER_OPEN "  Open")) {
      openAsset(asset);
    }
    ImGui::Separator();
  }

  if (asset->isTypeOf<PrefabAsset>()) {
    if (ImGui::MenuItem(ICON_FA_EDIT "  Edit Prefab")) {
      openAsset(asset);
    }
    ImGui::Separator();
  }
  else if (!asset->isTypeOf<SceneAsset>()) {
    if (AnimationGraphEditorUI::canOpen(*asset)) {
      if (ImGui::MenuItem(ICON_FA_PROJECT_DIAGRAM "  Edit Graph")) {
        openAsset(asset);
      }
    }
    else if (ImGui::MenuItem(ICON_FA_FILE_ALT "  Inspect")) {
      openAsset(asset);
    }
    if (AnimationPreviewUI::canOpen(*asset) &&
        ImGui::MenuItem(ICON_FA_RUNNING "  Animation Preview")) {
      AnimationPreviewUI::open(asset);
    }
    ImGui::Separator();
  }

  if (const SPtr<MaterialInterfaceAsset> material = MaterialInterfaceAsset::fromAsset(asset)) {
    if (ImGui::MenuItem(ICON_FA_FILL_DRIP "  Create Material Instance")) {
      const SPtr<IAsset> instance = createMaterialInstance(material);
      onAssetCreated(instance);
      if (instance) {
        AssetInspectorUI::open(instance);
      }
    }
    ImGui::Separator();
  }

  if (const SPtr<TextureAsset> texture = asset->as<TextureAsset>()) {
    if (ImGui::MenuItem(ICON_FA_TH "  Create Sprite Atlas")) {
      const SPtr<IAsset> atlas = createSpriteAtlas(texture);
      onAssetCreated(atlas);
      if (atlas) {
        AssetInspectorUI::open(atlas);
      }
    }
    ImGui::Separator();
  }

  if (AssetThumbnails::canHaveThumbnail(*asset) &&
      ImGui::MenuItem(ICON_FA_SYNC_ALT "  Regenerate Thumbnail")) {
    AssetThumbnails::regenerate(*asset);
  }

  if (ImGui::MenuItem(ICON_FA_I_CURSOR "  Rename",
                      EditorCommands::getShortcutLabel("ContentBrowser.Rename"))) {
    startInlineRename(asset);
    ImGui::CloseCurrentPopup();
  }

  const Vector<SPtr<IAsset>> targets = getActionTargets(asset);
  const bool bSeveral = targets.size() > 1;
  if (ImGui::MenuItem(ICON_FA_CLONE "  Duplicate",
                      EditorCommands::getShortcutLabel("ContentBrowser.Duplicate"))) {
    duplicateAssets(targets);
  }
  if (bSeveral) {
    ImGui::SetItemTooltip("Duplicates the %u selected assets.",
                          static_cast<uint32>(targets.size()));
  }

  const ANSICHAR* reimportReason = nullptr;
  const bool bCanReimport = ImportDialog::canReimport(*asset, reimportReason);
  if (ImGui::MenuItem(ICON_FA_FILE_IMPORT "  Reimport", nullptr, false, bCanReimport)) {
    for (const SPtr<IAsset>& target : targets) {
      const ANSICHAR* reason = nullptr;
      if (ImportDialog::canReimport(*target, reason)) {
        ImportDialog::reimport(target);
      }
    }
  }
  if (reimportReason) {
    ImGui::SetItemTooltip("%s", reimportReason);
  }
  else {
    ImGui::SetItemTooltip("Imports %s again with its options, keeping the asset.",
                          asset->getEditorData().sourceFile.getFileName().c_str());
  }

  ImGui::Separator();
  if (ImGui::MenuItem(ICON_FA_COPY "  Copy Path",
                      EditorCommands::getShortcutLabel("ContentBrowser.CopyPath"))) {
    copyPaths(targets);
  }
  if (ImGui::MenuItem(ICON_FA_EXTERNAL_LINK_ALT "  Show in Explorer")) {
    UIHelpers::openFileInSystem(Path(asset->getAssetPath()));
  }
  renderReferencedByMenu(asset);

  ImGui::Separator();

  bool bAnyUnloaded = false;
  for (const SPtr<IAsset>& target : targets) {
    bAnyUnloaded = bAnyUnloaded || target->isUnloaded();
  }
  if (ImGui::MenuItem(ICON_FA_TRASH_ALT "  Delete",
                      EditorCommands::getShortcutLabel("ContentBrowser.Delete"), false,
                      bAnyUnloaded)) {
    requestDelete(targets);
  }
  if (!bAnyUnloaded) {
    ImGui::SetItemTooltip("It is in use: close the scene or editor that shows it first.");
  }
  else if (bSeveral) {
    ImGui::SetItemTooltip("Deletes the %u selected assets.", static_cast<uint32>(targets.size()));
  }
}

/*
 */
void
ContentAssetUI::startInlineRename(const SPtr<IAsset>& asset)
{
  if (!asset) {
    return;
  }

  cancelInlineRename();
  m_isRenaming = true;
  m_renamingAsset = asset;
  m_renameFocusRequested = true;
  StringUtils::copyToBuffer(m_renameBuffer, asset->getName());
}

/*
 */
void
ContentAssetUI::startFolderRename(uint32 folderIndex)
{
  // /Game is the mount of the project's Assets folder, so it keeps its name.
  if (folderIndex == 0 || folderIndex >= m_folders.size()) {
    return;
  }

  cancelInlineRename();
  // A search hides the folders, and with them the tile that holds the field.
  if (m_searchBuffer[0] != '\0') {
    m_searchBuffer[0] = '\0';
    m_needsFilterUpdate = true;
  }
  m_isRenaming = true;
  m_renamingFolder = folderIndex;
  m_renameFocusRequested = true;
  StringUtils::copyToBuffer(m_renameBuffer, m_folders[folderIndex].name);
}

/*
 */
void
ContentAssetUI::finishInlineRename()
{
  if (!m_isRenaming) {
    return;
  }

  const String newName = StringUtils::trim(String(m_renameBuffer));
  if (m_renamingAsset && !newName.empty() && newName != m_renamingAsset->getName()) {
    if (!isValidFileName(newName)) {
      CH_LOG_ERROR(ContentAssetUILog, "{0} is not a valid asset name.", newName);
    }
    else if (AssetManager::instance().renameAsset(m_renamingAsset, newName.c_str())) {
      EditorScene::onAssetMoved(*m_renamingAsset);
      // Nothing was written in a script just made, so its class takes the new name.
      if (m_bRenameRewritesScript && m_renamingAsset->isTypeOf<ScriptAsset>() &&
          isLuaIdentifier(newName)) {
        const SPtr<ScriptAsset> script = std::static_pointer_cast<ScriptAsset>(m_renamingAsset);
        script->setSource(makeScriptTemplate(newName));
        if (!AssetManager::instance().saveAsset(script)) {
          CH_LOG_ERROR(ContentAssetUILog, "Failed to save the script {0}.", newName);
        }
      }
    }
    else {
      CH_LOG_ERROR(ContentAssetUILog, "Failed to rename asset to: {0}", newName);
    }
    // The new name may no longer match the search.
    m_needsFilterUpdate = true;
  }
  else if (m_renamingFolder != INVALID_FOLDER && !newName.empty() &&
           newName != m_folders[m_renamingFolder].name) {
    const FolderNode& folder = m_folders[m_renamingFolder];
    if (isValidFileName(newName)) {
      requestFolderMove(folder.path, m_folders[folder.parent].path.join(Path(newName)));
    }
    else {
      CH_LOG_ERROR(ContentAssetUILog, "{0} is not a valid folder name.", newName);
    }
  }

  cancelInlineRename();
}

/*
 */
void
ContentAssetUI::cancelInlineRename()
{
  m_isRenaming = false;
  m_renamingAsset = nullptr;
  m_renamingFolder = INVALID_FOLDER;
  m_renameFocusRequested = false;
  m_bRenameRewritesScript = false;
  std::memset(m_renameBuffer, 0, sizeof(m_renameBuffer));
}

/*
 */
bool
ContentAssetUI::renderInlineRename(const SPtr<IAsset>& asset)
{
  if (!m_isRenaming || m_renamingAsset != asset) {
    return false;
  }
  renderRenameField();
  return true;
}

/*
 */
bool
ContentAssetUI::renderFolderRename(uint32 folderIndex)
{
  if (!m_isRenaming || m_renamingFolder != folderIndex) {
    return false;
  }
  renderRenameField();
  return true;
}

/*
 */
void
ContentAssetUI::renderRenameField()
{
  const ImVec2 textSize = ImGui::CalcTextSize(m_renameBuffer);
  const float inputWidth = Math::max(textSize.x + 20.0f, 100.0f);

  // Styled to look close to the plain name it replaces.
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2, 2));
  ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);

  ImGui::SetNextItemWidth(inputWidth);

  if (m_renameFocusRequested) {
    ImGui::SetScrollHereY();
    ImGui::SetKeyboardFocusHere();
    m_renameFocusRequested = false;
  }

  const bool enterPressed =
      ImGui::InputText("##rename", m_renameBuffer, sizeof(m_renameBuffer),
                       ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);

  if (enterPressed) {
    finishInlineRename();
  }
  else if (ImGui::IsItemDeactivated()) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      cancelInlineRename();
    }
    else {
      finishInlineRename();
    }
  }

  if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
    cancelInlineRename();
  }

  ImGui::PopStyleVar(2);
}

/*
 */
int32
ContentAssetUI::findRenameFocusItem() const
{
  if (!m_renameFocusRequested) {
    return -1;
  }
  const Vector<uint32>& folders = getVisibleSubfolders();
  for (SIZE_T i = 0; i < folders.size(); ++i) {
    if (folders[i] == m_renamingFolder) {
      return static_cast<int32>(i);
    }
  }
  if (!m_renamingAsset) {
    return -1;
  }
  for (SIZE_T i = 0; i < m_visibleAssets.size(); ++i) {
    if (m_assets[m_visibleAssets[i]] == m_renamingAsset) {
      return static_cast<int32>(folders.size() + i);
    }
  }
  return -1;
}

/*
 */
void
ContentAssetUI::reportShortcutContext()
{
  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    EditorCommands::setContextActive(EditorCommandContext::ContentBrowser);
  }
}

/*
 */
void
ContentAssetUI::renameSelected()
{
  if (m_isRenaming) {
    return;
  }
  if (m_selectedFolder != INVALID_FOLDER) {
    startFolderRename(m_selectedFolder);
    return;
  }
  // Only an asset the browser shows, since the field is drawn in its tile.
  const SPtr<IAsset>& selected = EditorSelection::getSelectedAsset();
  if (selected && passesFolderFilter(selected)) {
    startInlineRename(selected);
  }
}

/*
 */
void
ContentAssetUI::folderDragSource(uint32 folderIndex)
{
  if (folderIndex == 0 || !ImGui::BeginDragDropSource()) {
    return;
  }
  AssetDragDrop::setFolderPayload(m_folders[folderIndex].path.toString());
  ImGui::Text("%s %s", UIHelpers::getFolderIcon(false), m_folders[folderIndex].name.c_str());
  ImGui::EndDragDropSource();
}

/*
 * Prefabs are made after the frame's UI, because saving refreshes the asset list.
 */
void
ContentAssetUI::acceptFolderDrop(const Path& folder)
{
  if (!ImGui::BeginDragDropTarget()) {
    return;
  }
  if (const SPtr<GameObject> gameObject = AssetDragDrop::acceptGameObject()) {
    // A drag selects its row when it starts, so this only matters if something changed the
    // selection during the drag.
    if (!EditorSelection::isSelected(*gameObject)) {
      EditorSelection::setSelectedGameObject(gameObject);
    }
    EditorScene::requestCreatePrefabs(folder);
  }
  else if (const SPtr<IAsset> asset = AssetDragDrop::acceptAnyAsset()) {
    requestAssetMove(asset, folder);
  }
  else if (String draggedFolder; AssetDragDrop::acceptFolder(draggedFolder)) {
    const Path dragged(std::move(draggedFolder));
    requestFolderMove(dragged, folder.join(Path(dragged.getFileName())));
  }
  ImGui::EndDragDropTarget();
}

/*
 */
void
ContentAssetUI::requestAssetMove(const SPtr<IAsset>& asset, const Path& folder)
{
  if (!asset) {
    return;
  }
  m_moveAssets.clear();
  if (m_selectedAssets.size() > 1 && isAssetSelected(asset)) {
    for (const SPtr<IAsset>& selected : m_selectedAssets) {
      if (folder.toString() != selected->getAssetPath()) {
        m_moveAssets.push_back(selected);
      }
    }
  }
  else if (folder.toString() != asset->getAssetPath()) {
    m_moveAssets.push_back(asset);
  }
  if (m_moveAssets.empty()) {
    return;
  }
  m_moveFolder = Path();
  m_moveTarget = folder;
  m_bMoveRequested = true;
  findBrokenPaths();
  m_bOpenMoveConfirmation = !m_moveWarnings.empty();
}

/*
 */
void
ContentAssetUI::requestFolderMove(const Path& folder, const Path& newFolder)
{
  if (folder.toString() == newFolder.toString()) {
    return;
  }
  m_moveAssets.clear();
  m_moveFolder = folder;
  m_moveTarget = newFolder;
  m_bMoveRequested = true;
  findBrokenPaths();
  m_bOpenMoveConfirmation = !m_moveWarnings.empty();
}

/*
 */
void
ContentAssetUI::findBrokenPaths()
{
  m_moveWarnings.clear();

  // Where each moved asset is now and will be, as settings name them.
  Vector<std::pair<String, String>> moves;
  Vector<String> movedScenes;
  const String target = m_moveTarget.toString();
  const auto addMove = [&](const IAsset& asset, String newFolder) {
    String oldPath = PackageRules::getAssetPath(asset);
    if (asset.isTypeOf<SceneAsset>()) {
      movedScenes.push_back(oldPath);
    }
    newFolder += '/';
    newFolder += asset.getName();
    moves.emplace_back(std::move(oldPath), std::move(newFolder));
  };
  if (m_moveFolder.empty()) {
    for (const SPtr<IAsset>& asset : m_moveAssets) {
      addMove(*asset, target);
    }
  }
  else {
    const String folder = m_moveFolder.toString();
    for (const SPtr<IAsset>& asset : m_assets) {
      const StringView assetFolder(asset->getAssetPath());
      if (isInsideFolder(assetFolder, folder)) {
        addMove(*asset, target + String(assetFolder.substr(folder.size())));
      }
    }
  }
  if (moves.empty()) {
    return;
  }

  // The editor's own startup scene follows the open scene (EditorScene::onAssetMoved).
  if (const String* startup =
          EngineConfig::getFile("Game").getValue("Game", "StartupScene")) {
    if (Algorithm::contains(movedScenes, *startup)) {
      m_moveWarnings.push_back(
          StringUtils::format("Game.ini [Game] StartupScene names {0}", *startup));
    }
  }

  for (const PackageContentSource& source : ProjectPackager::getContentSources()) {
    const PackageRules rules = PackageRules::load(source.rulesFile);
    for (const String& scene : rules.scenes) {
      if (Algorithm::contains(movedScenes, scene)) {
        m_moveWarnings.push_back(
            StringUtils::format("Package.ini [Package] Scenes lists {0}", scene));
      }
    }
    // An entry breaks when something it packages moves out of it.
    for (const String& entry : rules.alwaysInclude) {
      for (const std::pair<String, String>& move : moves) {
        if (PackageRules::matches(entry, move.first) &&
            !PackageRules::matches(entry, move.second)) {
          m_moveWarnings.push_back(
              StringUtils::format("Package.ini [Package] AlwaysInclude lists {0}", entry));
          break;
        }
      }
    }
  }
}

/*
 */
void
ContentAssetUI::renderMoveConfirmationPopup()
{
  if (m_bOpenMoveConfirmation) {
    ImGui::OpenPopup("Move Assets?");
    m_bOpenMoveConfirmation = false;
  }
  if (!ImGui::BeginPopupModal("Move Assets?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    return;
  }

  ImGui::TextUnformatted("These settings name what moves by its path and will not find it:");
  for (const String& warning : m_moveWarnings) {
    ImGui::BulletText("%s", warning.c_str());
  }
  ImGui::TextUnformatted("Assets that use it reference it by UUID and keep working.");
  ImGui::Separator();

  if (ImGui::Button("Move Anyway", ImVec2(120, 0))) {
    m_bMoveConfirmed = true;
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel", ImVec2(120, 0))) {
    m_bMoveRequested = false;
    m_moveAssets.clear();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

/*
 */
void
ContentAssetUI::applyPendingMove()
{
  // Waits for the question; Cancel clears the request.
  if (!m_moveWarnings.empty() && !m_bMoveConfirmed) {
    return;
  }
  m_bMoveRequested = false;
  m_bMoveConfirmed = false;
  m_moveWarnings.clear();

  AssetManager& assetManager = AssetManager::instance();
  if (m_moveFolder.empty()) {
    for (const SPtr<IAsset>& asset : m_moveAssets) {
      if (assetManager.moveAsset(asset, m_moveTarget)) {
        EditorScene::onAssetMoved(*asset);
      }
    }
    m_moveAssets.clear();
    refreshAssets();
    return;
  }

  // The current folder follows when it is the moved one or inside it.
  const String& oldText = m_moveFolder.toString();
  const String& currentText = getCurrentFolderPath().toString();
  String newCurrent;
  if (isInsideFolder(currentText, oldText)) {
    newCurrent = m_moveTarget.toString();
    newCurrent += StringView(currentText).substr(oldText.size());
  }

  if (!assetManager.moveFolder(m_moveFolder, m_moveTarget)) {
    return;
  }
  for (const SPtr<IAsset>& asset : m_assets) {
    if (isInsideFolder(asset->getAssetPath(), m_moveTarget.toString())) {
      EditorScene::onAssetMoved(*asset);
    }
  }
  refreshAssets();
  if (!newCurrent.empty()) {
    const uint32 found = findFolder(Path(newCurrent));
    if (found != INVALID_FOLDER) {
      m_currentFolder = found;
      m_bRevealCurrentFolder = true;
    }
  }
  m_selectedFolder = findFolder(m_moveTarget);
}

/*
 */
void
ContentAssetUI::syncAssetSelection()
{
  const SPtr<IAsset>& active = EditorSelection::getSelectedAsset();
  if (!active) {
    m_selectedAssets.clear();
  }
  else if (!Algorithm::contains(m_selectedAssets, active)) {
    m_selectedAssets.assign(1, active);
    m_selectionAnchor = active;
  }
}

/*
 */
bool
ContentAssetUI::isAssetSelected(const SPtr<IAsset>& asset) const
{
  return Algorithm::contains(m_selectedAssets, asset);
}

/*
 */
void
ContentAssetUI::selectOnlyAsset(const SPtr<IAsset>& asset)
{
  m_selectedAssets.assign(1, asset);
  m_selectionAnchor = asset;
  m_selectedFolder = INVALID_FOLDER;
  EditorSelection::setSelectedAsset(asset);
}

/*
 */
void
ContentAssetUI::handleAssetClick(const SPtr<IAsset>& asset)
{
  const ImGuiIO& io = ImGui::GetIO();
  const bool bPartOfSelection = m_selectedAssets.size() > 1 && isAssetSelected(asset);

  if (!ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
    if (bPartOfSelection && !io.KeyCtrl && !io.KeyShift && ImGui::IsItemHovered() &&
        ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
        io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] <
            io.MouseDragThreshold * io.MouseDragThreshold) {
      selectOnlyAsset(asset);
    }
    return;
  }

  m_selectedFolder = INVALID_FOLDER;
  if (io.KeyCtrl) {
    m_selectionAnchor = asset;
    if (isAssetSelected(asset)) {
      Algorithm::removeFirst(m_selectedAssets, asset);
      EditorSelection::setSelectedAsset(m_selectedAssets.empty() ? nullptr
                                                                 : m_selectedAssets.back());
    }
    else {
      m_selectedAssets.push_back(asset);
      EditorSelection::setSelectedAsset(asset);
    }
    return;
  }

  if (io.KeyShift && m_selectionAnchor) {
    int32 anchorIndex = -1;
    int32 clickedIndex = -1;
    for (SIZE_T i = 0; i < m_visibleAssets.size(); ++i) {
      const SPtr<IAsset>& visible = m_assets[m_visibleAssets[i]];
      if (visible == m_selectionAnchor) {
        anchorIndex = static_cast<int32>(i);
      }
      if (visible == asset) {
        clickedIndex = static_cast<int32>(i);
      }
    }
    if (anchorIndex >= 0 && clickedIndex >= 0) {
      m_selectedAssets.clear();
      const int32 first = Math::min(anchorIndex, clickedIndex);
      const int32 last = Math::max(anchorIndex, clickedIndex);
      for (int32 i = first; i <= last; ++i) {
        const SPtr<IAsset>& visible = m_assets[m_visibleAssets[i]];
        if (visible != asset) {
          m_selectedAssets.push_back(visible);
        }
      }
      // The clicked one goes last, as the active asset.
      m_selectedAssets.push_back(asset);
      EditorSelection::setSelectedAsset(asset);
      return;
    }
  }

  if (!bPartOfSelection) {
    selectOnlyAsset(asset);
  }
}

/*
 */
void
ContentAssetUI::renderDeleteFolderPopup()
{
  if (m_bOpenDeleteFolder) {
    ImGui::OpenPopup("Delete Folder?");
    m_bOpenDeleteFolder = false;
  }
  if (!ImGui::BeginPopupModal("Delete Folder?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
    return;
  }

  ImGui::Text("Delete %s and everything in it?", m_folderToDelete.toString().c_str());
  ImGui::Text("Assets inside: %u", m_folderToDeleteAssets);
  ImGui::TextUnformatted("Objects and assets that use them lose them. This cannot be undone!");
  ImGui::Separator();

  if (ImGui::Button("Delete", ImVec2(120, 0))) {
    Vector<SPtr<IAsset>> inside;
    for (const SPtr<IAsset>& asset : m_assets) {
      if (isInsideFolder(asset->getAssetPath(), m_folderToDelete.toString())) {
        inside.push_back(asset);
      }
    }
    const bool bCurrentInside =
        isInsideFolder(getCurrentFolderPath().toString(), m_folderToDelete.toString());
    const Path parent = m_folderToDelete.getDirectory();

    AssetManager& assetManager = AssetManager::instance();
    assetManager.removeFolder(m_folderToDelete);
    // Also after a partial failure: what the manager forgot is gone from disk.
    for (const SPtr<IAsset>& asset : inside) {
      if (assetManager.getAsset(asset->getUUID())) {
        continue;
      }
      AssetInspectorUI::close(*asset);
      SpriteAtlasEditorUI::close(*asset);
      AnimationPreviewUI::close(*asset);
      AnimationGraphEditorUI::close(*asset);
      AssetThumbnails::forget(*asset);
      if (EditorSelection::getSelectedAsset() == asset) {
        EditorSelection::setSelectedAsset(nullptr);
      }
    }
    refreshAssets();
    if (bCurrentInside) {
      const uint32 found = findFolder(parent);
      m_currentFolder = found == INVALID_FOLDER ? 0 : found;
      m_needsFilterUpdate = true;
    }
    m_folderToDelete = Path();
    ImGui::CloseCurrentPopup();
  }
  ImGui::SameLine();
  if (ImGui::Button("Cancel", ImVec2(120, 0))) {
    m_folderToDelete = Path();
    ImGui::CloseCurrentPopup();
  }
  ImGui::EndPopup();
}

/*
 */
void
ContentAssetUI::handleEmptyAreaContextMenu()
{
  if (ImGui::IsAnyItemHovered() || !ImGui::IsWindowHovered()) {
    return;
  }

  if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    ImGui::OpenPopup("EmptyAreaContextMenu");
  }
}

/*
 */
void
ContentAssetUI::rebuildFolderTree()
{
  const Path previous = m_folders.empty() ? EnginePaths::getGameAssetDirectory()
                                          : getCurrentFolderPath();
  const Path previousSelected =
      m_selectedFolder != INVALID_FOLDER ? m_folders[m_selectedFolder].path : Path();
  // The index it holds may point at another folder after the scan.
  if (m_renamingFolder != INVALID_FOLDER) {
    cancelInlineRename();
  }
  m_folders.clear();
  m_folders.push_back({.path = EnginePaths::getGameAssetDirectory(),
                       .name = "Game",
                       .parent = INVALID_FOLDER,
                       .children = {}});
  scanFolder(0);

  const uint32 found = findFolder(previous);
  m_currentFolder = found == INVALID_FOLDER ? 0 : found;
  m_requestedFolder = INVALID_FOLDER;
  m_selectedFolder = previousSelected.empty() ? INVALID_FOLDER : findFolder(previousSelected);
  m_needsFilterUpdate = true;
}

/*
 */
void
ContentAssetUI::scanFolder(uint32 folderIndex)
{
  Vector<Path> files;
  Vector<Path> directories;
  FileSystem::getChildren(m_folders[folderIndex].path, files, directories);
  Algorithm::sort(directories, [](const Path& a, const Path& b) {
    return a.toString() < b.toString();
  });

  for (const Path& directory : directories) {
    const uint32 childIndex = static_cast<uint32>(m_folders.size());
    m_folders.push_back({.path = directory,
                         .name = directory.getFileName(),
                         .parent = folderIndex,
                         .children = {}});
    m_folders[folderIndex].children.push_back(childIndex);
    scanFolder(childIndex);
  }
}

/*
 */
uint32
ContentAssetUI::findFolder(const Path& path) const
{
  for (uint32 i = 0; i < static_cast<uint32>(m_folders.size()); ++i) {
    if (m_folders[i].path.toString() == path.toString()) {
      return i;
    }
  }
  return INVALID_FOLDER;
}

/*
 */
const Vector<uint32>&
ContentAssetUI::getVisibleSubfolders() const
{
  // A search lists assets from every subfolder, so the folders themselves are hidden.
  static const Vector<uint32> kNoFolders;
  return m_searchBuffer[0] != '\0' ? kNoFolders : m_folders[m_currentFolder].children;
}

/*
 */
const Path&
ContentAssetUI::getCurrentFolderPath() const
{
  return m_folders[m_currentFolder].path;
}

/*
 */
void
ContentAssetUI::requestFolder(uint32 folderIndex)
{
  if (folderIndex >= m_folders.size() || folderIndex == m_currentFolder) {
    return;
  }
  pushHistory(m_backHistory);
  m_forwardHistory.clear();
  m_requestedFolder = folderIndex;
}

/*
 */
void
ContentAssetUI::renderFolderTree()
{
  // Resizable by its right edge; the width given is only the first one.
  ImGui::BeginChild("FolderTree", ImVec2(ImGui::GetFontSize() * 12.0f, 0.0f),
                    ImGuiChildFlags_Borders | ImGuiChildFlags_ResizeX);
  if (!m_folders.empty()) {
    renderFolderTreeNode(0);
  }
  m_bRevealCurrentFolder = false;
  ImGui::EndChild();
}

/*
 */
void
ContentAssetUI::renderFolderTreeNode(uint32 folderIndex)
{
  const FolderNode& folder = m_folders[folderIndex];

  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow |
                             ImGuiTreeNodeFlags_OpenOnDoubleClick |
                             ImGuiTreeNodeFlags_SpanAvailWidth;
  if (folder.children.empty()) {
    flags |= ImGuiTreeNodeFlags_Leaf;
  }
  if (folderIndex == m_currentFolder) {
    flags |= ImGuiTreeNodeFlags_Selected;
  }
  if (folderIndex == 0) {
    flags |= ImGuiTreeNodeFlags_DefaultOpen;
  }

  if (m_bRevealCurrentFolder) {
    for (uint32 i = m_folders[m_currentFolder].parent; i != INVALID_FOLDER;
         i = m_folders[i].parent) {
      if (i == folderIndex) {
        ImGui::SetNextItemOpen(true);
        break;
      }
    }
  }

  ImGui::PushID(static_cast<int32>(folderIndex));
  const bool bOpen = ImGui::TreeNodeEx("##folder", flags, "%s %s",
                                       UIHelpers::getFolderIcon(false), folder.name.c_str());
  if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
    requestFolder(folderIndex);
  }
  folderDragSource(folderIndex);
  acceptFolderDrop(folder.path);
  handleFolderContextMenu(folderIndex);
  if (bOpen) {
    for (const uint32 child : folder.children) {
      renderFolderTreeNode(child);
    }
    ImGui::TreePop();
  }
  ImGui::PopID();
}

/*
 */
void
ContentAssetUI::renderBreadcrumb(float maxWidth)
{
  // Folders from /Game down to the current one.
  constexpr uint32 kMaxDepth = 32;
  Array<uint32, kMaxDepth> chain{};
  uint32 depth = 0;
  for (uint32 i = m_currentFolder; i != INVALID_FOLDER && depth < kMaxDepth;
       i = m_folders[i].parent) {
    ++depth;
  }
  uint32 slot = depth;
  for (uint32 i = m_currentFolder; slot > 0; i = m_folders[i].parent) {
    chain[--slot] = i;
  }

  const ImGuiStyle& style = ImGui::GetStyle();
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                      ImVec2(style.FramePadding.x * 0.5f, style.FramePadding.y));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, style.ItemSpacing.y));

  // A folder's chevron lists its subfolders, so folders without any have none.
  const float chevronWidth = getButtonWidth(ICON_FA_CHEVRON_RIGHT);
  Array<float, kMaxDepth> widths{};
  float shownWidth = 0.0f;
  for (uint32 i = 0; i < depth; ++i) {
    const FolderNode& folder = m_folders[chain[i]];
    widths[i] = getButtonWidth(folder.name.c_str()) +
                (folder.children.empty() ? 0.0f : chevronWidth);
    shownWidth += widths[i];
  }
  // Folders at the start that do not fit go into the menu; the current one always shows.
  const float ellipsisWidth = getButtonWidth(ICON_FA_ELLIPSIS_H);
  uint32 firstShown = 0;
  while (firstShown + 1 < depth &&
         shownWidth + (firstShown > 0 ? ellipsisWidth : 0.0f) > maxWidth) {
    shownWidth -= widths[firstShown];
    ++firstShown;
  }

  if (firstShown > 0) {
    pushFlatButtonColors(true);
    if (ImGui::Button(ICON_FA_ELLIPSIS_H "##HiddenFolders")) {
      ImGui::OpenPopup("HiddenFolders");
    }
    ImGui::PopStyleColor(3);
    if (ImGui::BeginPopup("HiddenFolders")) {
      for (uint32 i = 0; i < firstShown; ++i) {
        ANSICHAR label[300];
        makeLabel(label, UIHelpers::getFolderIcon(false), m_folders[chain[i]].name);
        ImGui::PushID(static_cast<int32>(chain[i]));
        if (ImGui::MenuItem(label)) {
          requestFolder(chain[i]);
        }
        ImGui::PopID();
      }
      ImGui::EndPopup();
    }
    ImGui::SameLine();
  }

  for (uint32 i = firstShown; i < depth; ++i) {
    const uint32 folderIndex = chain[i];
    ImGui::PushID(static_cast<int32>(folderIndex));
    renderBreadcrumbSegment(folderIndex);
    if (!m_folders[folderIndex].children.empty()) {
      ImGui::SameLine();
      renderBreadcrumbChevron(folderIndex, i + 1 < depth ? chain[i + 1] : INVALID_FOLDER);
    }
    ImGui::PopID();
    if (i + 1 < depth) {
      ImGui::SameLine();
    }
  }

  ImGui::PopStyleVar(2);
}

/*
 */
void
ContentAssetUI::renderBreadcrumbSegment(uint32 folderIndex)
{
  const bool bCurrent = folderIndex == m_currentFolder;
  pushFlatButtonColors(!bCurrent);
  ImVec4 textColor = ImGui::GetStyleColorVec4(ImGuiCol_Text);
  if (!bCurrent) {
    textColor.w *= 0.7f;
  }
  ImGui::PushStyleColor(ImGuiCol_Text, textColor);
  if (ImGui::Button(m_folders[folderIndex].name.c_str()) && !bCurrent) {
    requestFolder(folderIndex);
  }
  ImGui::PopStyleColor(4);
  if (!bCurrent && ImGui::IsItemHovered()) {
    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
  }
  acceptFolderDrop(m_folders[folderIndex].path);
  handleFolderContextMenu(folderIndex);
}

/*
 */
void
ContentAssetUI::renderBreadcrumbChevron(uint32 folderIndex, uint32 shownChild)
{
  pushFlatButtonColors(true);
  ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  if (ImGui::Button(ICON_FA_CHEVRON_RIGHT "##Subfolders")) {
    ImGui::OpenPopup("Subfolders");
  }
  ImGui::PopStyleColor(4);

  if (!ImGui::BeginPopup("Subfolders")) {
    return;
  }
  for (const uint32 child : m_folders[folderIndex].children) {
    ANSICHAR label[300];
    makeLabel(label, UIHelpers::getFolderIcon(false), m_folders[child].name);
    ImGui::PushID(static_cast<int32>(child));
    if (ImGui::MenuItem(label, nullptr, child == shownChild)) {
      requestFolder(child);
    }
    ImGui::PopID();
  }
  ImGui::EndPopup();
}

/*
 */
void
ContentAssetUI::renderGridFolderItem(uint32 folderIndex, int32 column)
{
  const float tileSize = getTileSize();
  if (column > 0) {
    ImGui::SameLine();
  }

  const FolderNode& folder = m_folders[folderIndex];
  ImGui::PushID(static_cast<int32>(folderIndex));
  ImGui::BeginGroup();

  pushTileColors();
  ImGui::Button("##folder", ImVec2(tileSize, tileSize));
  ImGui::PopStyleColor(3);
  if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
    m_selectedFolder = folderIndex;
  }
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
    requestFolder(folderIndex);
    m_bRevealCurrentFolder = true;
  }
  folderDragSource(folderIndex);
  acceptFolderDrop(folder.path);
  handleFolderContextMenu(folderIndex);
  if (m_selectedFolder == folderIndex) {
    ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                        ImGui::GetColorU32(ImGuiCol_HeaderActive),
                                        ImGui::GetStyle().FrameRounding, 0, 2.0f);
  }

  const ImVec2 buttonMin = ImGui::GetItemRectMin();
  const ImVec2 iconPos =
      ImVec2(buttonMin.x + (tileSize - 32) * 0.5f, buttonMin.y + (tileSize - 32) * 0.5f - 10);
  ImGui::GetWindowDrawList()->AddText(ImGui::GetFont(), 32.0f, iconPos,
                                      IM_COL32(230, 190, 90, 255),
                                      UIHelpers::getFolderIcon(false));

  if (!renderFolderRename(folderIndex)) {
    FittedName fittedName;
    const ANSICHAR* displayName = fitName(folder.name.c_str(), tileSize, fittedName);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                         Math::max((tileSize - ImGui::CalcTextSize(displayName).x) * 0.5f,
                                   0.0f));
    ImGui::TextUnformatted(displayName);
  }

  ImGui::EndGroup();
  if (ImGui::IsItemHovered()) {
    ImGui::SetTooltip("%s", folder.path.toString().c_str());
  }
  ImGui::PopID();
}

/*
 */
void
ContentAssetUI::renderListFolderItem(uint32 folderIndex)
{
  const FolderNode& folder = m_folders[folderIndex];
  ImGui::TableNextRow();
  ImGui::PushID(static_cast<int32>(folderIndex));

  ImGui::TableSetColumnIndex(0);
  ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(230, 190, 90, 255));
  ImGui::TextUnformatted(UIHelpers::getFolderIcon(false));
  ImGui::PopStyleColor();
  ImGui::SameLine();
  if (!renderFolderRename(folderIndex)) {
    if (ImGui::Selectable(folder.name.c_str(), m_selectedFolder == folderIndex,
                          ImGuiSelectableFlags_SpanAllColumns)) {
      m_selectedFolder = folderIndex;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
      requestFolder(folderIndex);
      m_bRevealCurrentFolder = true;
    }
    folderDragSource(folderIndex);
    acceptFolderDrop(folder.path);
    handleFolderContextMenu(folderIndex);
  }

  ImGui::TableSetColumnIndex(1);
  ImGui::TextUnformatted("Folder");

  ImGui::PopID();
}

/*
 */
void
ContentAssetUI::handleFolderContextMenu(uint32 folderIndex)
{
  if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
    ImGui::OpenPopup("FolderContext");
  }
  if (!ImGui::BeginPopup("FolderContext")) {
    return;
  }

  if (ImGui::MenuItem(ICON_FA_FOLDER_OPEN "  Open")) {
    requestFolder(folderIndex);
    m_bRevealCurrentFolder = true;
  }
  if (ImGui::MenuItem(ICON_FA_I_CURSOR "  Rename",
                      EditorCommands::getShortcutLabel("ContentBrowser.Rename"), false,
                      folderIndex != 0)) {
    // The field is drawn in the folder's tile, so its parent must be the folder shown.
    const uint32 parent = m_folders[folderIndex].parent;
    if (parent != m_currentFolder) {
      requestFolder(parent);
      m_bRevealCurrentFolder = true;
    }
    startFolderRename(folderIndex);
    m_selectedFolder = folderIndex;
  }

  if (ImGui::MenuItem(ICON_FA_FOLDER_PLUS "  New Folder")) {
    createFolder(folderIndex);
  }

  ImGui::Separator();
  if (ImGui::MenuItem(ICON_FA_COPY "  Copy Path")) {
    ImGui::SetClipboardText(m_folders[folderIndex].path.toString().c_str());
  }
  ImGui::SetItemTooltip("%s", m_folders[folderIndex].path.toString().c_str());
  if (ImGui::MenuItem(ICON_FA_EXTERNAL_LINK_ALT "  Show in Explorer")) {
    UIHelpers::openFileInSystem(m_folders[folderIndex].path);
  }

  ImGui::Separator();
  // Like a single asset, a folder whose assets are loaded may still be in use.
  uint32 assetCount = 0;
  bool bInUse = false;
  const String& folderText = m_folders[folderIndex].path.toString();
  for (const SPtr<IAsset>& asset : m_assets) {
    if (isInsideFolder(asset->getAssetPath(), folderText)) {
      ++assetCount;
      bInUse = bInUse || !asset->isUnloaded();
    }
  }
  if (ImGui::MenuItem(ICON_FA_TRASH_ALT "  Delete", nullptr, false,
                      folderIndex != 0 && !bInUse)) {
    m_folderToDelete = m_folders[folderIndex].path;
    m_folderToDeleteAssets = assetCount;
    m_bOpenDeleteFolder = true;
  }
  if (bInUse) {
    ImGui::SetItemTooltip("An asset inside is loaded.");
  }
  ImGui::EndPopup();
}

/*
 */
void
ContentAssetUI::revealAsset(const SPtr<IAsset>& asset)
{
  g_assetToReveal = asset;
}

/*
 */
void
ContentAssetUI::openAsset(const SPtr<IAsset>& asset)
{
  if (asset->isTypeOf<SceneAsset>()) {
    EditorScene::requestOpen(std::static_pointer_cast<SceneAsset>(asset));
  }
  else if (asset->isTypeOf<PrefabAsset>()) {
    EditorScene::requestEditPrefab(std::static_pointer_cast<PrefabAsset>(asset));
  }
  else if (asset->isTypeOf<ScriptAsset>()) {
    // Scripts are edited outside the editor; Play reads them from disk again.
    UIHelpers::openScript(asset->getFilePath());
  }
  else if (AnimationGraphEditorUI::canOpen(*asset)) {
    AnimationGraphEditorUI::open(asset);
  }
  else {
    AssetInspectorUI::open(asset);
    // A clip is watched more than read, so it also starts playing.
    if (asset->isTypeOf<AnimationClipAsset>()) {
      AnimationPreviewUI::open(asset);
    }
  }
}

/*
 */
void
ContentAssetUI::createFolder(uint32 parentIndex)
{
  // Copied, because reading the tree again replaces the nodes.
  const Path parent = m_folders[parentIndex].path;
  String name = "NewFolder";
  for (uint32 suffix = 1; findFolder(parent.join(Path(name))) != INVALID_FOLDER; ++suffix) {
    name = StringUtils::format("NewFolder{0}", suffix);
  }

  const Path folder = parent.join(Path(name));
  if (!FileSystem::createDirectory(folder)) {
    CH_LOG_ERROR(ContentAssetUILog, "Failed to create the folder {0}", folder);
    return;
  }
  rebuildFolderTree();
  // The rename field is drawn in the folder's tile, so its parent must be the folder shown.
  requestFolder(findFolder(parent));
  const uint32 created = findFolder(folder);
  if (created != INVALID_FOLDER) {
    m_selectedFolder = created;
    startFolderRename(created);
  }
}

/*
 */
void
ContentAssetUI::onAssetCreated(const SPtr<IAsset>& asset)
{
  refreshAssets();
  if (asset) {
    selectOnlyAsset(asset);
    startInlineRename(asset);
    m_bRenameRewritesScript = asset->isTypeOf<ScriptAsset>();
  }
}

/*
 */
SPtr<IAsset>
ContentAssetUI::createScript()
{
  AssetManager& assetManager = AssetManager::instance();
  const Path& folder = getCurrentFolderPath();
  const String name = assetManager.makeUniqueAssetName(folder, "NewScript");
  const SPtr<ScriptAsset> script = assetManager.createAsset<ScriptAsset>(name, folder).lock();
  if (!script) {
    CH_LOG_ERROR(ContentAssetUILog, "Failed to create a script.");
    return nullptr;
  }
  script->setSource(makeScriptTemplate(name));
  if (!assetManager.saveAsset(script)) {
    CH_LOG_ERROR(ContentAssetUILog, "Failed to save the script {0}.", name);
    return nullptr;
  }
  return script;
}

/*
 * Saved at once, like a material, so an animator can take it before anything is edited. It
 * starts with one layer and no states, which the graph editor fills.
 */
SPtr<IAsset>
ContentAssetUI::createAnimationGraph()
{
  AssetManager& assetManager = AssetManager::instance();
  const Path& folder = getCurrentFolderPath();
  const String name = assetManager.makeUniqueAssetName(folder, "AG_New");
  const SPtr<AnimationGraphAsset> asset =
      assetManager.createAsset<AnimationGraphAsset>(name, folder).lock();
  if (!asset) {
    CH_LOG_ERROR(ContentAssetUILog, "Failed to create an animation graph.");
    return nullptr;
  }
  const SPtr<AnimationGraph> graph = chMakeShared<AnimationGraph>();
  graph->addLayer({.name = "Base"});
  asset->setGraph(graph);
  if (!assetManager.saveAsset(asset)) {
    CH_LOG_ERROR(ContentAssetUILog, "Failed to save the animation graph {0}.", name);
    return nullptr;
  }
  return asset;
}

/*
 * Saved at once, like a material, so a sprite can take it before anything is edited.
 */
SPtr<IAsset>
ContentAssetUI::createSpriteAtlas(const SPtr<TextureAsset>& texture)
{
  AssetManager& assetManager = AssetManager::instance();
  if (texture && !texture->isLoaded() && !assetManager.syncLoadAsset(texture)) {
    CH_LOG_ERROR(ContentAssetUILog, "Failed to load the texture {0}.", texture->getName());
    return nullptr;
  }
  const Path folder = texture ? Path(texture->getAssetPath()) : getCurrentFolderPath();
  const String baseName = texture ? StringUtils::format("SA_{0}", texture->getName())
                                  : String("SA_New");
  const String name = assetManager.makeUniqueAssetName(folder, baseName);
  const SPtr<SpriteAtlasAsset> asset =
      assetManager.createAsset<SpriteAtlasAsset>(name, folder).lock();
  if (!asset) {
    CH_LOG_ERROR(ContentAssetUILog, "Failed to create a sprite atlas.");
    return nullptr;
  }
  SpriteAtlas atlas;
  if (texture && texture->getWidth() > 0 && texture->getHeight() > 0) {
    atlas.getFrames().push_back(
        {.name = StringUtils::format("{0}_0", texture->getName()),
         .position = Vector2::ZERO,
         .size = Vector2(static_cast<float>(texture->getWidth()),
                         static_cast<float>(texture->getHeight()))});
  }
  asset->setAtlas(std::move(atlas), texture);
  if (!assetManager.saveAsset(asset)) {
    CH_LOG_ERROR(ContentAssetUILog, "Failed to save the sprite atlas {0}.", name);
    return nullptr;
  }
  return asset;
}

/*
 */
SPtr<IAsset>
ContentAssetUI::createMaterialInstance(const SPtr<MaterialInterfaceAsset>& parent)
{
  AssetManager& assetManager = AssetManager::instance();
  if (parent && !parent->isLoaded() && !assetManager.syncLoadAsset(parent)) {
    CH_LOG_ERROR(ContentAssetUILog, "Failed to load the material {0}.", parent->getName());
    return nullptr;
  }
  const Path folder = parent ? Path(parent->getAssetPath()) : getCurrentFolderPath();
  // An instance of an instance keeps the name of the material at the top of the chain.
  StringView parentName = parent ? StringView(parent->getName()) : StringView("New");
  if (parentName.starts_with("MI_") || parentName.starts_with("M_")) {
    parentName.remove_prefix(parentName.find('_') + 1);
  }
  const String name =
      assetManager.makeUniqueAssetName(folder, StringUtils::format("MI_{0}", parentName));
  const SPtr<MaterialInstanceAsset> instance =
      assetManager.createAsset<MaterialInstanceAsset>(name, folder).lock();
  if (!instance) {
    CH_LOG_ERROR(ContentAssetUILog, "Failed to create a material instance.");
    return nullptr;
  }
  instance->setParent(parent);
  if (!assetManager.saveAsset(instance)) {
    CH_LOG_ERROR(ContentAssetUILog, "Failed to save the material instance {0}.", name);
    return nullptr;
  }
  return instance;
}

/*
 */
void
ContentAssetUI::renderEmptyAreaContextMenu()
{
  if (!ImGui::BeginPopup("EmptyAreaContextMenu")) {
    return;
  }

  if (ImGui::MenuItem(ICON_FA_SYNC_ALT "  Refresh")) {
    refreshAssets();
    CH_LOG_INFO(ContentAssetUILog, "Refreshed asset list.");
  }
  if (ImGui::MenuItem(ICON_FA_IMAGES "  Regenerate Thumbnails")) {
    for (const uint32 index : m_visibleAssets) {
      AssetThumbnails::regenerate(*m_assets[index]);
    }
  }

#if USING(CH_CODECS)
  ImGui::Separator();
  if (ImGui::BeginMenu(ICON_FA_FILE_IMPORT "  Import Asset")) {
    renderImportMenuItems();
    ImGui::EndMenu();
  }
#endif // USING(CH_CODECS)

  ImGui::Separator();
  if (ImGui::BeginMenu(ICON_FA_PLUS "  Create")) {
    renderCreateMenuItems();
    ImGui::EndMenu();
  }

  ImGui::EndPopup();
}

/*
 */
void
ContentAssetUI::renderImportMenuItems()
{
#if USING(CH_CODECS)
  AssetCodecManager& codecManager = AssetCodecManager::instance();
  AssetManager& assetManager = AssetManager::instance();
  for (const auto& codec : codecManager.getAllCodecs()) {
    for (const auto& assetType : codec->getSupportedAssetTypes()) {
      const String& codecTypeName = assetManager.getAssetTypeName(assetType);
      if (ImGui::MenuItem(codecTypeName.c_str())) {
        ImportDialog::open(*codec, getCurrentFolderPath());
        return;
      }
    }
  }
#endif // USING(CH_CODECS)
}

/*
 */
void
ContentAssetUI::renderCreateMenuItems()
{
  if (ImGui::MenuItem(ICON_FA_FOLDER_PLUS "  Folder")) {
    createFolder(m_currentFolder);
  }
  ImGui::Separator();
  if (ImGui::MenuItem(ICON_FA_PALETTE "  Material")) {
    // Saved at once, so a model or object can reference it before "Save All".
    AssetManager& assetManager = AssetManager::instance();
    const Path& folder = getCurrentFolderPath();
    const SPtr<MaterialAsset> material =
        assetManager.createAsset<MaterialAsset>(
            assetManager.makeUniqueAssetName(folder, "M_New"), folder).lock();
    if (material && assetManager.saveAsset(material)) {
      onAssetCreated(material);
    }
    else {
      CH_LOG_ERROR(ContentAssetUILog, "Failed to create a material.");
      refreshAssets();
    }
  }
  if (ImGui::MenuItem(ICON_FA_FILL_DRIP "  Material Instance")) {
    const SPtr<IAsset> instance = createMaterialInstance(nullptr);
    onAssetCreated(instance);
    if (instance) {
      AssetInspectorUI::open(instance);
    }
  }
  if (ImGui::MenuItem(ICON_FA_FILE_CODE "  Script")) {
    onAssetCreated(createScript());
  }
  if (ImGui::MenuItem(ICON_FA_PROJECT_DIAGRAM "  Animation Graph")) {
    onAssetCreated(createAnimationGraph());
  }
  if (ImGui::MenuItem(ICON_FA_TH "  Sprite Atlas")) {
    const SPtr<IAsset> atlas = createSpriteAtlas(nullptr);
    onAssetCreated(atlas);
    if (atlas) {
      AssetInspectorUI::open(atlas);
    }
  }
  if (ImGui::MenuItem(ICON_FA_PAINT_BRUSH "  Sprite Material")) {
    // Saved at once, so a sprite can take it before anything is edited; the shader is
    // picked in the Asset Inspector.
    AssetManager& assetManager = AssetManager::instance();
    const Path& folder = getCurrentFolderPath();
    const SPtr<SpriteMaterialAsset> material =
        assetManager.createAsset<SpriteMaterialAsset>(
            assetManager.makeUniqueAssetName(folder, "SM_New"), folder).lock();
    if (material && assetManager.saveAsset(material)) {
      onAssetCreated(material);
      AssetInspectorUI::open(material);
    }
    else {
      CH_LOG_ERROR(ContentAssetUILog, "Failed to create a sprite material.");
      refreshAssets();
    }
  }
}
/*
 */
bool
ContentAssetUI::hasSelectedAssets() const
{
  return !m_selectedAssets.empty();
}

/*
 */
void
ContentAssetUI::deleteSelected()
{
  requestDelete(m_selectedAssets);
}

/*
 */
void
ContentAssetUI::openSelected()
{
  if (const SPtr<IAsset>& active = EditorSelection::getSelectedAsset()) {
    openAsset(active);
  }
}

/*
 */
void
ContentAssetUI::selectAllVisible()
{
  if (m_visibleAssets.empty()) {
    return;
  }
  m_selectedAssets.clear();
  m_selectedAssets.reserve(m_visibleAssets.size());
  for (const uint32 index : m_visibleAssets) {
    m_selectedAssets.push_back(m_assets[index]);
  }
  m_selectedFolder = INVALID_FOLDER;
  m_selectionAnchor = m_selectedAssets.front();
  EditorSelection::setSelectedAsset(m_selectedAssets.back());
}

/*
 */
void
ContentAssetUI::duplicateSelected()
{
  duplicateAssets(m_selectedAssets);
}

/*
 */
void
ContentAssetUI::copySelectedPaths() const
{
  copyPaths(m_selectedAssets);
}

/*
 */
Vector<SPtr<IAsset>>
ContentAssetUI::getActionTargets(const SPtr<IAsset>& asset) const
{
  if (m_selectedAssets.size() > 1 && isAssetSelected(asset)) {
    return m_selectedAssets;
  }
  return {asset};
}

/*
 */
void
ContentAssetUI::requestDelete(const Vector<SPtr<IAsset>>& assets)
{
  m_assetsToDelete.clear();
  m_deleteSkippedCount = 0;
  for (const SPtr<IAsset>& asset : assets) {
    if (asset->isUnloaded()) {
      m_assetsToDelete.push_back(asset);
    }
    else {
      ++m_deleteSkippedCount;
    }
  }
  if (m_assetsToDelete.empty()) {
    EditorNotifications::notify(NotificationLevel::Warning, "Nothing deleted",
                                "The selected assets are in use. Close the scene or editor "
                                "that shows them first.");
    return;
  }

  // Saved references are known without loading anything, so this only walks the list.
  m_deleteReferencerCount = 0;
  for (const SPtr<IAsset>& other : m_assets) {
    if (Algorithm::contains(m_assetsToDelete, other)) {
      continue;
    }
    for (const UUID& reference : other->getReferencedAssets()) {
      if (Algorithm::containsIf(m_assetsToDelete, [&reference](const SPtr<IAsset>& asset) {
            return asset->getUUID() == reference;
          })) {
        ++m_deleteReferencerCount;
        break;
      }
    }
  }
  m_bOpenDeleteConfirmation = true;
}

/*
 */
void
ContentAssetUI::deleteAssets()
{
  uint32 deleted = 0;
  for (const SPtr<IAsset>& asset : m_assetsToDelete) {
    if (!FileSystem::removeFile(asset->getFilePath())) {
      CH_LOG_ERROR(ContentAssetUILog, "Failed to delete asset file: {0}", asset->getFilePath());
      continue;
    }
    AssetInspectorUI::close(*asset);
    SpriteAtlasEditorUI::close(*asset);
    AnimationPreviewUI::close(*asset);
    AnimationGraphEditorUI::close(*asset);
    if (EditorSelection::getSelectedAsset() == asset) {
      EditorSelection::setSelectedAsset(nullptr);
    }
    AssetThumbnails::forget(*asset);
    static_cast<void>(AssetManager::instance().removeAsset(asset->getUUID()));
    CH_LOG_DEBUG(ContentAssetUILog, "Deleted asset: {0}", asset->getName());
    ++deleted;
  }
  if (deleted < m_assetsToDelete.size()) {
    EditorNotifications::notify(NotificationLevel::Error, "Some assets were not deleted",
                                "See the Output Log for the reason.");
  }
  else if (deleted > 1) {
    ANSICHAR text[StringUtils::MAX_INTEGER_CHARS];
    EditorNotifications::notifyBrief(NotificationLevel::Success, "Deleted assets",
                                     StringUtils::toChars(text, deleted));
  }
  m_assetsToDelete.clear();
  refreshAssets();
}

/*
 */
void
ContentAssetUI::duplicateAssets(const Vector<SPtr<IAsset>>& assets)
{
  Vector<SPtr<IAsset>> copies;
  AssetManager& assetManager = AssetManager::instance();
  for (const SPtr<IAsset>& asset : assets) {
    if (const SPtr<IAsset> copy = assetManager.duplicateAsset(asset)) {
      copies.push_back(copy);
    }
  }
  if (copies.size() < assets.size()) {
    EditorNotifications::notify(NotificationLevel::Error, "Some assets were not duplicated",
                                "See the Output Log for the reason.");
  }
  if (copies.empty()) {
    return;
  }
  refreshAssets();
  m_selectedAssets = copies;
  m_selectionAnchor = copies.front();
  m_selectedFolder = INVALID_FOLDER;
  EditorSelection::setSelectedAsset(copies.back());
  // One copy is renamed at once, as a new asset is.
  if (copies.size() == 1 && passesFolderFilter(copies[0])) {
    startInlineRename(copies[0]);
  }
}

/*
 */
void
ContentAssetUI::copyPaths(const Vector<SPtr<IAsset>>& assets) const
{
  String text;
  for (const SPtr<IAsset>& asset : assets) {
    if (!text.empty()) {
      text += '\n';
    }
    text += asset->getAssetPath();
    text += '/';
    text += asset->getName();
  }
  ImGui::SetClipboardText(text.c_str());
}

/*
 */
const Vector<SPtr<IAsset>>&
ContentAssetUI::findReferencers(const SPtr<IAsset>& asset)
{
  if (m_referencedAsset == asset) {
    return m_referencers;
  }
  m_referencedAsset = asset;
  m_referencers.clear();
  for (const SPtr<IAsset>& other : m_assets) {
    if (Algorithm::contains(other->getReferencedAssets(), asset->getUUID())) {
      m_referencers.push_back(other);
    }
  }
  Algorithm::sort(m_referencers, [](const SPtr<IAsset>& a, const SPtr<IAsset>& b) {
    return StringUtils::compareIgnoreCase(a->getName(), b->getName()) < 0;
  });
  return m_referencers;
}

/*
 * Only saved references: scripts and settings that name an asset by its path are not seen.
 */
void
ContentAssetUI::renderReferencedByMenu(const SPtr<IAsset>& asset)
{
  const Vector<SPtr<IAsset>>& referencers = findReferencers(asset);
  ANSICHAR label[64];
  std::snprintf(label, sizeof(label), ICON_FA_SITEMAP "  Referenced By (%u)",
                static_cast<uint32>(referencers.size()));
  if (!ImGui::BeginMenu(label, !referencers.empty())) {
    ImGui::SetItemTooltip("Assets that use this one. Scripts and settings that name it by its "
                          "path are not listed.");
    return;
  }
  for (const SPtr<IAsset>& referencer : referencers) {
    ImGui::PushID(referencer.get());
    const AssetIcon icon = UIHelpers::getIconFromAssetType(referencer);
    ANSICHAR itemLabel[300];
    std::snprintf(itemLabel, sizeof(itemLabel), "%s  %s", icon.icon, referencer->getName());
    if (ImGui::MenuItem(itemLabel)) {
      revealAsset(referencer);
    }
    ImGui::SetItemTooltip("%s/%s", referencer->getAssetPath(), referencer->getName());
    ImGui::PopID();
  }
  ImGui::EndMenu();
}

/*
 */
void
ContentAssetUI::handleArrowKeys()
{
  if (!m_bAreaFocused || m_isRenaming || ImGui::GetIO().WantTextInput ||
      m_visibleAssets.empty()) {
    return;
  }
  int32 step = 0;
  if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) {
    step = -1;
  }
  else if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) {
    step = 1;
  }
  else if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) {
    step = -m_gridColumns;
  }
  else if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) {
    step = m_gridColumns;
  }
  if (step == 0) {
    return;
  }

  const int32 count = static_cast<int32>(m_visibleAssets.size());
  int32 current = -1;
  const SPtr<IAsset>& active = EditorSelection::getSelectedAsset();
  for (int32 i = 0; i < count && active; ++i) {
    if (m_assets[m_visibleAssets[i]] == active) {
      current = i;
      break;
    }
  }
  // Nothing shown is selected yet: the keys start at the first or the last asset.
  const int32 target = current < 0 ? (step > 0 ? 0 : count - 1)
                                   : Math::clamp(current + step, 0, count - 1);
  const SPtr<IAsset>& asset = m_assets[m_visibleAssets[target]];
  m_scrollToVisible = target;

  if (!ImGui::GetIO().KeyShift || !m_selectionAnchor) {
    selectOnlyAsset(asset);
    return;
  }
  int32 anchor = target;
  for (int32 i = 0; i < count; ++i) {
    if (m_assets[m_visibleAssets[i]] == m_selectionAnchor) {
      anchor = i;
      break;
    }
  }
  m_selectedAssets.clear();
  for (int32 i = Math::min(anchor, target); i <= Math::max(anchor, target); ++i) {
    if (i != target) {
      m_selectedAssets.push_back(m_assets[m_visibleAssets[i]]);
    }
  }
  m_selectedAssets.push_back(asset);
  m_selectedFolder = INVALID_FOLDER;
  EditorSelection::setSelectedAsset(asset);
}

/*
 */
void
ContentAssetUI::importDroppedFiles()
{
  if (m_droppedFiles.empty()) {
    return;
  }
  Vector<Path> files;
  const AssetCodecManager& codecs = AssetCodecManager::instance();
  for (const Path& dropped : m_droppedFiles) {
    if (!FileSystem::isDirectory(dropped)) {
      files.push_back(dropped);
      continue;
    }
    // Files no importer reads are expected in a folder (notes, licenses), so they are skipped
    // without a word.
    FileSystem::forEachFileChildRecursive(dropped, [&files, &codecs](const Path& file) {
      if (codecs.getCodecForExtension(file.getExtension())) {
        files.push_back(file);
      }
    });
  }
  m_droppedFiles.clear();
  if (files.empty()) {
    EditorNotifications::notify(NotificationLevel::Warning, "Nothing to import",
                                "No importer reads the dropped files.");
    return;
  }
  ImportDialog::importFiles(files, getCurrentFolderPath());
}

} // namespace chEngineSDK
