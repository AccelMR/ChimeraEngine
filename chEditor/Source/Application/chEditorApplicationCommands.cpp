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
#include "chContentAssetUI.h"
#include "chEditorCommands.h"
#include "chEditorScene.h"
#include "chEditorSelection.h"
#include "chInputManager.h"
#include "chOutputLogUI.h"
#include "chSceneGraphUI.h"
#include "chUIHelpers.h"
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
                       .execute = [] { EditorScene::setPaused(!EditorScene::isPaused()); }});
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
                       .execute = [] { EditorScene::setEjected(!EditorScene::isEjected()); }});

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
  ContentAssetUI* contentBrowser = m_contentAssetUI.get();
  EditorCommands::add({.id = "ContentBrowser.Rename",
                       .name = "Rename Asset or Folder",
                       .icon = ICON_FA_I_CURSOR,
                       .category = "Content Browser",
                       .shortcut = key(InputKey::F2),
                       .contexts = EditorCommandContext::ContentBrowser,
                       .execute = [contentBrowser] { contentBrowser->renameSelected(); }});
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

  EditorCommands::loadUserShortcuts();
}

} // namespace chEngineSDK
