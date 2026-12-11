/************************************************************************/
/**
 * @file chEditorApplicationCommands.cpp
 * @author AccelMR
 * @date 2026/12/10
 * @brief The editor's commands and their default shortcuts.
 */
/************************************************************************/
#include "chEditorApplication.h"

#include "../../Content/Fonts/IconsFontAwsome5.h"
#include "chAnimationGraphEditorUI.h"
#include "chAnimationPreviewUI.h"
#include "chAssetInspectorUI.h"
#include "chCameraPreviewUI.h"
#include "chCommandPaletteUI.h"
#include "chContentAssetUI.h"
#include "chEditorCommands.h"
#include "chEditorScene.h"
#include "chEditorSelection.h"
#include "chEnginePaths.h"
#include "chGraphicsSettings.h"
#include "chIdeDebugSettingsUI.h"
#include "chInputManager.h"
#include "chKeyboardShortcutsUI.h"
#include "chLevelsUI.h"
#include "chOutputLogUI.h"
#include "chPackageDialog.h"
#include "chProfilerUI.h"
#include "chProjectBrowserUI.h"
#include "chProjectSettingsUI.h"
#include "chRenderSettings.h"
#include "chSceneGraphUI.h"
#include "chStatusBarUI.h"
#include "chUIHelpers.h"
#include "chViewportGrid.h"
#include "chViewportTools.h"
#include "imgui.h"

namespace chEngineSDK {
namespace {
constexpr KeyChord
key(const InputKey inputKey) noexcept
{
  return KeyChord{.key = inputKey};
}

constexpr KeyChord
ctrl(const InputKey inputKey) noexcept
{
  return KeyChord{.key = inputKey, .bControl = true};
}

constexpr KeyChord
ctrlShift(const InputKey inputKey) noexcept
{
  return KeyChord{.key = inputKey, .bControl = true, .bShift = true};
}

constexpr KeyChord
alt(const InputKey inputKey) noexcept
{
  return KeyChord{.key = inputKey, .bAlt = true};
}

bool
hasScene()
{
  return EditorScene::getScene() != nullptr;
}

bool
hasSelection()
{
  return EditorSelection::getSelectedGameObject() != nullptr;
}

bool
isNoPopupOpen()
{
  return !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
}

void
toggleEditorUI()
{
  chUIHelpers::UIHelpers::bRenderImGui = !chUIHelpers::UIHelpers::bRenderImGui;
  if (chUIHelpers::UIHelpers::bRenderImGui) {
    // ImGui got no events while hidden, so keys and buttons released meanwhile would still
    // count as held.
    ImGuiIO& io = ImGui::GetIO();
    io.ClearInputKeys();
    io.ClearInputMouse();
  }
}
void
addToggle(const ANSICHAR* id, const ANSICHAR* name, const ANSICHAR* icon,
          Function<bool()> isOn, Function<void(bool)> setOn, const ANSICHAR* category = "View")
{
  EditorCommands::add({.id = id,
                       .name = name,
                       .icon = icon,
                       .category = category,
                       .execute = [isOn, setOn] { setOn(!isOn()); },
                       .isChecked = isOn});
}
} // namespace

/*
 */
void
EditorApplication::registerCommands()
{
  constexpr EditorCommandOptionFlags kTyping = EditorCommandOption::WhileTyping;
  constexpr EditorCommandOptionFlags kPlaying = EditorCommandOption::OnlyWhilePlaying;

  // File
  EditorCommands::add({.id = "Scene.New",
                       .name = "New Scene",
                       .icon = ICON_FA_FILE,
                       .category = "File",
                       .shortcut = ctrl(InputKey::N),
                       .flags = kTyping,
                       .execute = [] { EditorScene::requestNew(); }});
  EditorCommands::add({.id = "Scene.Save",
                       .name = "Save Scene",
                       .icon = ICON_FA_SAVE,
                       .category = "File",
                       .shortcut = ctrl(InputKey::S),
                       .flags = kTyping,
                       .execute = [] { EditorScene::requestSave(); },
                       .isEnabled = [] { return !EditorScene::isPlaying(); }});
  EditorCommands::add({.id = "Scene.SaveAs",
                       .name = "Save Scene As...",
                       .icon = ICON_FA_SAVE,
                       .category = "File",
                       .shortcut = ctrlShift(InputKey::S),
                       .flags = kTyping,
                       .execute = [] { EditorScene::requestSaveAs(); },
                       .isEnabled = [] { return !EditorScene::isPlaying(); }});

  // Edit
  EditorCommands::add({.id = "Edit.Undo",
                       .name = "Undo",
                       .icon = ICON_FA_UNDO,
                       .category = "Edit",
                       .shortcut = ctrl(InputKey::Z),
                       .execute = [] { EditorScene::requestUndo(); },
                       .isEnabled = [] { return EditorScene::canUndo(); }});
  EditorCommands::add({.id = "Edit.Redo",
                       .name = "Redo",
                       .icon = ICON_FA_REDO,
                       .category = "Edit",
                       .shortcut = ctrl(InputKey::Y),
                       .secondShortcut = ctrlShift(InputKey::Z),
                       .execute = [] { EditorScene::requestRedo(); },
                       .isEnabled = [] { return EditorScene::canRedo(); }});
  EditorCommands::add({.id = "Edit.Copy",
                       .name = "Copy",
                       .icon = ICON_FA_COPY,
                       .category = "Edit",
                       .shortcut = ctrl(InputKey::C),
                       .execute = [] { EditorScene::copySelection(); },
                       .isEnabled = hasSelection});
  EditorCommands::add({.id = "Edit.Paste",
                       .name = "Paste",
                       .icon = ICON_FA_PASTE,
                       .category = "Edit",
                       .shortcut = ctrl(InputKey::V),
                       .execute = [] { EditorScene::requestPaste(); },
                       .isEnabled = [] { return EditorScene::canPaste(); }});
  EditorCommands::add({.id = "Edit.Duplicate",
                       .name = "Duplicate",
                       .icon = ICON_FA_CLONE,
                       .category = "Edit",
                       .shortcut = ctrl(InputKey::D),
                       .execute = [] { EditorScene::requestDuplicate(); },
                       .isEnabled = hasSelection});
  EditorCommands::add(
      {.id = "Edit.Delete",
       .name = "Delete",
       .icon = ICON_FA_TRASH_ALT,
       .category = "Edit",
       .shortcut = key(InputKey::Delete),
       .contexts = EditorCommandContext::Viewport | EditorCommandContext::SceneGraph,
       .execute = [] { EditorScene::requestDelete(); },
       .isEnabled = hasSelection});
  EditorCommands::add({.id = "Edit.SelectAll",
                       .name = "Select All",
                       .icon = ICON_FA_CHECK_DOUBLE,
                       .category = "Edit",
                       .shortcut = ctrl(InputKey::A),
                       .execute =
                           [] {
                             EditorSelection::selectAll(*EditorScene::getScene(),
                                                        EditorScene::getPrefabRoot().get());
                           },
                       .isEnabled = hasScene});

  // Play
  EditorCommands::add(
      {.id = "Play.PlayStop",
       .name = "Play / Stop",
       .icon = ICON_FA_PLAY,
       .category = "Play",
       .shortcut = alt(InputKey::P),
       .execute =
           [] {
             if (EditorScene::isPlaying()) {
               EditorScene::requestStop();
             }
             else {
               EditorScene::requestPlay();
             }
           },
       .isEnabled = [] { return EditorScene::isPlaying() || EditorScene::canPlay(); }});
  EditorCommands::add({.id = "Play.Stop",
                       .name = "Stop",
                       .icon = ICON_FA_STOP,
                       .category = "Play",
                       .shortcut = key(InputKey::Escape),
                       .flags = kPlaying,
                       .execute = [] { EditorScene::requestStop(); },
                       // Escape belongs to an open popup first.
                       .isEnabled = isNoPopupOpen});
  EditorCommands::add({.id = "Play.Pause",
                       .name = "Pause / Resume",
                       .icon = ICON_FA_PAUSE,
                       .category = "Play",
                       .shortcut = key(InputKey::Pause),
                       .flags = kPlaying,
                       .execute = [] { EditorScene::setPaused(!EditorScene::isPaused()); },
                       .isChecked = [] { return EditorScene::isPaused(); }});
  EditorCommands::add({.id = "Play.Step",
                       .name = "Step One Frame",
                       .icon = ICON_FA_STEP_FORWARD,
                       .category = "Play",
                       .shortcut = key(InputKey::F10),
                       .flags = kPlaying,
                       .execute = [] { EditorScene::requestStep(); }});
  EditorCommands::add({.id = "Play.Eject",
                       .name = "Eject Camera",
                       .icon = ICON_FA_EJECT,
                       .category = "Play",
                       .shortcut = key(InputKey::F8),
                       .flags = kPlaying,
                       .execute = [] { EditorScene::setEjected(!EditorScene::isEjected()); },
                       .isChecked = [] { return EditorScene::isEjected(); }});

  // View
  EditorCommands::add({.id = "View.ToggleUI",
                       .name = "Hide or Show the Editor UI",
                       .icon = ICON_FA_EXPAND,
                       .category = "View",
                       .shortcut = key(InputKey::F11),
                       // On release, so ImGui never sees the key go down while hidden.
                       .flags = EditorCommandOption::OnRelease,
                       .execute = toggleEditorUI});

  // Viewport
  ViewportTools* viewport = m_viewportTools.get();
  EditorCommands::add({.id = "Viewport.Move",
                       .name = "Move Tool",
                       .icon = ICON_FA_ARROWS_ALT,
                       .category = "Viewport",
                       .shortcut = key(InputKey::W),
                       .contexts = EditorCommandContext::Viewport,
                       .execute = [viewport] {
                         viewport->setOperation(ViewportTools::Operation::Translate);
                       }});
  EditorCommands::add(
      {.id = "Viewport.Rotate",
       .name = "Rotate Tool",
       .icon = ICON_FA_SYNC_ALT,
       .category = "Viewport",
       .shortcut = key(InputKey::E),
       .contexts = EditorCommandContext::Viewport,
       .execute = [viewport] { viewport->setOperation(ViewportTools::Operation::Rotate); }});
  EditorCommands::add(
      {.id = "Viewport.Scale",
       .name = "Scale Tool",
       .icon = ICON_FA_EXPAND_ARROWS_ALT,
       .category = "Viewport",
       .shortcut = key(InputKey::R),
       .contexts = EditorCommandContext::Viewport,
       .execute = [viewport] { viewport->setOperation(ViewportTools::Operation::Scale); }});
  EditorCommands::add({.id = "Viewport.Frame",
                       .name = "Frame Selection",
                       .icon = ICON_FA_CROSSHAIRS,
                       .category = "Viewport",
                       .shortcut = key(InputKey::F),
                       .contexts = EditorCommandContext::Viewport,
                       .execute = [viewport] { viewport->focusSelection(); }});
  EditorCommands::add({.id = "Viewport.ClearSelection",
                       .name = "Clear Selection or Stop Piloting",
                       .icon = ICON_FA_TIMES,
                       .category = "Viewport",
                       .shortcut = key(InputKey::Escape),
                       .contexts = EditorCommandContext::Viewport,
                       .execute = [viewport] { viewport->clearSelectionOrStopPiloting(); },
                       // While playing, Escape stops the game instead.
                       .isEnabled = [] { return !EditorScene::isPlaying(); }});

  // Panels
  SceneGraphUI* sceneGraph = m_sceneGraphUI.get();
  EditorCommands::add({.id = "SceneGraph.Rename",
                       .name = "Rename Object",
                       .icon = ICON_FA_PEN,
                       .category = "Scene Graph",
                       .shortcut = key(InputKey::F2),
                       .contexts = EditorCommandContext::SceneGraph,
                       .execute = [sceneGraph] { sceneGraph->renameSelected(); }});
  // No default keys: they are for the command palette.
  const Vector<SceneGraphCreateEntry>& createEntries = SceneGraphUI::getCreateEntries();
  for (SIZE_T i = 0; i < createEntries.size(); ++i) {
    const SceneGraphCreateEntry& entry = createEntries[i];
    EditorCommands::add({.id = entry.id,
                         .name = entry.commandName,
                         .icon = entry.icon,
                         .category = "Create",
                         .execute = [sceneGraph, i] { sceneGraph->createObject(i, nullptr); },
                         .isEnabled = [] { return EditorScene::getScene() != nullptr; }});
  }
  ContentAssetUI* contentBrowser = m_contentAssetUI.get();
  EditorCommands::add({.id = "ContentBrowser.Rename",
                       .name = "Rename Asset or Folder",
                       .icon = ICON_FA_I_CURSOR,
                       .category = "Content Browser",
                       .shortcut = key(InputKey::F2),
                       .contexts = EditorCommandContext::ContentBrowser,
                       .execute = [contentBrowser] { contentBrowser->renameSelected(); }});
  const auto hasSelectedAssets = [contentBrowser] {
    return contentBrowser->hasSelectedAssets();
  };
  EditorCommands::add({.id = "ContentBrowser.Delete",
                       .name = "Delete Assets",
                       .icon = ICON_FA_TRASH_ALT,
                       .category = "Content Browser",
                       .shortcut = key(InputKey::Delete),
                       .contexts = EditorCommandContext::ContentBrowser,
                       .execute = [contentBrowser] { contentBrowser->deleteSelected(); },
                       .isEnabled = hasSelectedAssets});
  EditorCommands::add({.id = "ContentBrowser.Open",
                       .name = "Open Asset",
                       .icon = ICON_FA_FOLDER_OPEN,
                       .category = "Content Browser",
                       .shortcut = key(InputKey::Enter),
                       .secondShortcut = key(InputKey::NumpadEnter),
                       .contexts = EditorCommandContext::ContentBrowser,
                       .execute = [contentBrowser] { contentBrowser->openSelected(); },
                       .isEnabled = hasSelectedAssets});
  EditorCommands::add({.id = "ContentBrowser.SelectAll",
                       .name = "Select All Assets",
                       .icon = ICON_FA_CHECK_DOUBLE,
                       .category = "Content Browser",
                       .shortcut = ctrl(InputKey::A),
                       .contexts = EditorCommandContext::ContentBrowser,
                       .execute = [contentBrowser] { contentBrowser->selectAllVisible(); }});
  EditorCommands::add({.id = "ContentBrowser.Duplicate",
                       .name = "Duplicate Assets",
                       .icon = ICON_FA_CLONE,
                       .category = "Content Browser",
                       .shortcut = ctrl(InputKey::D),
                       .contexts = EditorCommandContext::ContentBrowser,
                       .execute = [contentBrowser] { contentBrowser->duplicateSelected(); },
                       .isEnabled = hasSelectedAssets});
  EditorCommands::add({.id = "ContentBrowser.CopyPath",
                       .name = "Copy Asset Paths",
                       .icon = ICON_FA_COPY,
                       .category = "Content Browser",
                       .shortcut = ctrlShift(InputKey::C),
                       .contexts = EditorCommandContext::ContentBrowser,
                       .execute = [contentBrowser] { contentBrowser->copySelectedPaths(); },
                       .isEnabled = hasSelectedAssets});
  OutputLogUI* outputLog = m_outputLogUI.get();
  EditorCommands::add({.id = "OutputLog.Search",
                       .name = "Search the Log",
                       .icon = ICON_FA_SEARCH,
                       .category = "Output Log",
                       .shortcut = ctrl(InputKey::F),
                       .contexts = EditorCommandContext::OutputLog,
                       .flags = kTyping,
                       .execute = [outputLog] { outputLog->focusSearch(); }});
  EditorCommands::add({.id = "OutputLog.Clear",
                       .name = "Clear the Log",
                       .icon = ICON_FA_TRASH,
                       .category = "Output Log",
                       .shortcut = ctrl(InputKey::L),
                       .contexts = EditorCommandContext::OutputLog,
                       .execute = [outputLog] { outputLog->clearLog(); }});
#if USING(CH_CONSOLE)
  EditorCommands::add({.id = "Console.Focus",
                       .name = "Type a Console Command",
                       .icon = ICON_FA_TERMINAL,
                       .category = "Output Log",
                       .shortcut = key(InputKey::Grave),
                       .execute = [outputLog] { outputLog->focusCommandLine(); },
                       // The game keeps the key while it has the input.
                       .isEnabled =
                           [] {
                             return !InputManager::isStarted()
                                    || !InputManager::instance().isGameInputEnabled();
                           }});
#endif // USING(CH_CONSOLE)

  // Animation Graph Editor: its own document and undo steps.
  constexpr EditorCommandContextFlags kGraph = EditorCommandContext::GraphEditor;
  EditorCommands::add({.id = "Graph.Save",
                       .name = "Save Graph",
                       .icon = ICON_FA_SAVE,
                       .category = "Animation Graph Editor",
                       .shortcut = ctrl(InputKey::S),
                       .contexts = kGraph,
                       .execute = [] { AnimationGraphEditorUI::save(); }});
  EditorCommands::add({.id = "Graph.Undo",
                       .name = "Undo in the Graph",
                       .icon = ICON_FA_UNDO,
                       .category = "Animation Graph Editor",
                       .shortcut = ctrl(InputKey::Z),
                       .contexts = kGraph,
                       .execute = [] { AnimationGraphEditorUI::undo(); }});
  EditorCommands::add({.id = "Graph.Redo",
                       .name = "Redo in the Graph",
                       .icon = ICON_FA_REDO,
                       .category = "Animation Graph Editor",
                       .shortcut = ctrl(InputKey::Y),
                       .secondShortcut = ctrlShift(InputKey::Z),
                       .contexts = kGraph,
                       .execute = [] { AnimationGraphEditorUI::redo(); }});

  // Menu entries without a default shortcut: the palette finds them and the user can give
  // them one.
  EditorCommands::add({.id = "Scene.BackToScene",
                       .name = "Back to Scene",
                       .icon = ICON_FA_ARROW_LEFT,
                       .category = "File",
                       .execute = [] { EditorScene::requestBackToScene(); },
                       .isEnabled = [] { return EditorScene::getPrefab() != nullptr; }});
  EditorCommands::add({.id = "File.OpenProject",
                       .name = "New or Open Project...",
                       .icon = ICON_FA_FOLDER_OPEN,
                       .category = "File",
                       .execute = [] { ProjectBrowserUI::open(); }});
  EditorCommands::add({.id = "File.Package",
                       .name = "Package Project...",
                       .icon = ICON_FA_BOX_OPEN,
                       .category = "File",
                       .execute = [] { PackageDialog::open(); },
                       .isEnabled =
                           [] {
                             return EditorScene::getPrefab() == nullptr
                                    && !PackageDialog::isPackaging();
                           }});
  EditorCommands::add({.id = "File.IdeDebugSettings",
                       .name = "Generate IDE Debug Settings...",
                       .icon = ICON_FA_BUG,
                       .category = "File",
                       .execute = [] { IdeDebugSettingsUI::open(); },
                       .isEnabled = [] { return EnginePaths::hasProject(); }});
  EditorCommands::add({.id = "File.Exit",
                       .name = "Exit",
                       .icon = ICON_FA_SIGN_OUT_ALT,
                       .category = "File",
                       // The editor closes once the unsaved changes are saved or discarded.
                       .execute = [] { CH_PARAMETER_UNUSED(EditorScene::requestQuit()); }});
  EditorCommands::add({.id = "Edit.ProjectSettings",
                       .name = "Project Settings...",
                       .icon = ICON_FA_COGS,
                       .category = "Edit",
                       .execute = [] { ProjectSettingsUI::setWindowVisible(true); }});
  EditorCommands::add({.id = "Edit.KeyboardShortcuts",
                       .name = "Keyboard Shortcuts...",
                       .icon = ICON_FA_KEYBOARD,
                       .category = "Edit",
                       .execute = [] { KeyboardShortcutsUI::open(); }});
  EditorCommands::add({.id = "Edit.CommandPalette",
                       .name = "Command Palette...",
                       .icon = ICON_FA_SEARCH,
                       .category = "Edit",
                       .shortcut = ctrl(InputKey::P),
                       .flags = kTyping,
                       .execute = [] { CommandPaletteUI::toggle(); }});

  EditorCommands::add({.id = "View.ResetLayout",
                       .name = "Reset Layout",
                       .icon = ICON_FA_COLUMNS,
                       .category = "View",
                       .execute = [] { chUIHelpers::UIHelpers::bResetLayout = true; }});
  addToggle("View.StatusBar", "Status Bar", ICON_FA_GRIP_LINES, StatusBarUI::isVisible,
            StatusBarUI::setVisible);
  addToggle("View.AssetInspector", "Asset Inspector", ICON_FA_FILE_ALT,
            AssetInspectorUI::isWindowVisible, AssetInspectorUI::setWindowVisible);
  addToggle("View.AnimationPreview", "Animation Preview", ICON_FA_RUNNING,
            AnimationPreviewUI::isWindowVisible, AnimationPreviewUI::setWindowVisible);
  addToggle("View.AnimationGraphEditor", "Animation Graph Editor", ICON_FA_PROJECT_DIAGRAM,
            AnimationGraphEditorUI::isWindowVisible, AnimationGraphEditorUI::setWindowVisible);
  addToggle("View.Levels", "Levels", ICON_FA_LAYER_GROUP, LevelsUI::isWindowVisible,
            LevelsUI::setWindowVisible);
  addToggle("View.CameraPreview", "Camera Preview", ICON_FA_VIDEO,
            CameraPreviewUI::isWindowVisible, CameraPreviewUI::setWindowVisible);
  addToggle("View.Profiler", "Profiler", ICON_FA_CHART_LINE, ProfilerUI::isWindowVisible,
            ProfilerUI::setWindowVisible);
  addToggle("View.StatsOverlay", "Stats Overlay", ICON_FA_TACHOMETER_ALT,
            ProfilerUI::isOverlayVisible, ProfilerUI::setOverlayVisible);
  addToggle("View.FullscreenFps", "FPS with F11", ICON_FA_TACHOMETER_ALT,
            ProfilerUI::isFullscreenFpsVisible, ProfilerUI::setFullscreenFpsVisible);
  addToggle("View.Grid", "Grid", ICON_FA_TH, ViewportGrid::isVisible,
            ViewportGrid::setVisible);
#if USING(CH_DEBUG_DRAW)
  addToggle("View.SelectionBounds", "Selection Bounds", ICON_FA_VECTOR_SQUARE,
            ViewportTools::areBoundsVisible, ViewportTools::setBoundsVisible);
  addToggle("View.SelectionSkeleton", "Selection Skeleton", ICON_FA_BONE,
            ViewportTools::areSkeletonsVisible, ViewportTools::setSkeletonsVisible);
  addToggle(
      "View.DebugLines", "Debug Lines", ICON_FA_DRAW_POLYGON,
      [] { return g_cvarDebugLines.get(); },
      [](const bool bOn) { g_cvarDebugLines.set(bOn, ConsoleVariableSource::Console); });
#endif // USING(CH_DEBUG_DRAW)
  addToggle(
      "View.ImGuiDemo", "ImGui Demo Window", ICON_FA_QUESTION_CIRCLE,
      [] { return chUIHelpers::UIHelpers::bShowDemoWindow; },
      [](const bool bOn) { chUIHelpers::UIHelpers::bShowDemoWindow = bOn; });

  // Render
  for (uint32 i = 0; i < static_cast<uint32>(ViewMode::COUNT); ++i) {
    const ViewMode mode = static_cast<ViewMode>(i);
    const String name(RenderSettingsUtils::getName(mode));
    EditorCommands::add(
        {.id = "Render.ViewMode." + name,
         .name = "View Mode: " + name,
         .icon = ICON_FA_EYE,
         .category = "Render",
         // Console wins over the command line and config files, as a choice made in the
         // editor should.
         .execute = [name] { g_cvarViewMode.set(name, ConsoleVariableSource::Console); },
         .isChecked =
             [mode] {
               return RenderSettingsUtils::viewModeFromName(g_cvarViewMode.get()) == mode;
             }});
  }
  for (uint32 i = 0; i < static_cast<uint32>(RenderPathType::COUNT); ++i) {
    const RenderPathType path = static_cast<RenderPathType>(i);
    const String name(RenderSettingsUtils::getName(path));
    EditorCommands::add(
        {.id = "Render.Path." + name,
         .name = "Render Path: " + name,
         .icon = ICON_FA_ROUTE,
         .category = "Render",
         .execute = [name] { g_cvarRenderPath.set(name, ConsoleVariableSource::Console); },
         .isChecked =
             [path] {
               return RenderSettingsUtils::renderPathFromName(g_cvarRenderPath.get()) == path;
             }});
  }
  addToggle(
      "Render.VSync", "VSync", ICON_FA_TV, [] { return g_cvarVSync.get(); },
      [](const bool bOn) { g_cvarVSync.set(bOn, ConsoleVariableSource::Console); }, "Render");

  EditorCommands::loadUserShortcuts();
}

} // namespace chEngineSDK
