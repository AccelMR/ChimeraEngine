/************************************************************************/
/**
 * @file chStatusBarUI.cpp
 * @author AccelMR
 * @date 2026/12/10
 * @brief Bar along the bottom of the editor window.
 */
/************************************************************************/
#include "chStatusBarUI.h"

#include "chAssetManager.h"
#include "chConsoleVariable.h"
#include "chEditorNotifications.h"
#include "chEditorScene.h"
#include "chEngineConfig.h"
#include "chOutputLogUI.h"
#include "chStringUtils.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "../../Content/Fonts/IconsFontAwsome5.h"

namespace chEngineSDK {
namespace {
ConsoleVariable<bool> g_cvarShowStatusBar("Editor.ShowStatusBar",
                                          true,
                                          "Shows the bar along the bottom of the editor.",
                                          "ShowStatusBar");

constexpr ImVec4 kPlayingColor(0.5f, 0.9f, 0.5f, 1.0f);
constexpr ImVec4 kPausedColor(1.0f, 0.8f, 0.3f, 1.0f);
constexpr ImVec4 kErrorColor(1.0f, 0.4f, 0.4f, 1.0f);
constexpr ImVec4 kWarningColor(1.0f, 0.75f, 0.3f, 1.0f);
// The frame rate changes every frame; read this often it stays readable.
constexpr double kFrameRateInterval = 0.5;

struct StatusBarState
{
  uint32 sceneRevision = ~0u;
  String sceneName;
  double frameRateTime = -1.0;
  ANSICHAR frameRate[48] = {};
  // Measured on the last frame, to place the right side before drawing it.
  float rightWidth = 0.0f;
};

StatusBarState&
getState()
{
  static StatusBarState state;
  return state;
}

template<SIZE_T N>
void
appendText(ANSICHAR (&out)[N], SIZE_T& used, const StringView text) noexcept
{
  for (const ANSICHAR character : text) {
    if (used + 1 >= N) {
      break;
    }
    out[used++] = character;
  }
  out[used] = '\0';
}

void
renderScene(StatusBarState& state)
{
  const uint32 revision = EditorScene::getRevision();
  if (revision != state.sceneRevision) {
    state.sceneRevision = revision;
    state.sceneName = EditorScene::getDisplayName();
  }
  const bool bPlaying = EditorScene::isPlaying();
  if (bPlaying) {
    ImGui::PushStyleColor(ImGuiCol_Text,
                          EditorScene::isPaused() ? kPausedColor : kPlayingColor);
  }
  ImGui::TextUnformatted(bPlaying ? (EditorScene::isPaused() ? ICON_FA_PAUSE : ICON_FA_PLAY)
                                  : ICON_FA_MAP);
  ImGui::SameLine();
  ImGui::TextUnformatted(state.sceneName.c_str());
  if (bPlaying) {
    ImGui::PopStyleColor();
  }
  ImGui::SetItemTooltip(EditorScene::isDirty() ? "Open scene, with unsaved changes"
                                               : "Open scene");
}

void
renderLoading()
{
  if (!AssetManager::isStarted()) {
    return;
  }
  const SIZE_T pending = AssetManager::instance().getPendingLoadCount();
  if (pending == 0) {
    return;
  }
  ImGui::Separator();
  ImGui::TextDisabled(ICON_FA_SYNC " Loading %u assets", static_cast<uint32>(pending));
}

/*
 * A button without a frame showing an icon and a count; gray while the count is 0.
 */
bool
renderCounter(const ANSICHAR* icon,
              const uint32 count,
              const ImVec4& color,
              const ANSICHAR* tooltip)
{
  ANSICHAR label[32];
  SIZE_T used = 0;
  ANSICHAR number[StringUtils::MAX_INTEGER_CHARS];
  appendText(label, used, icon);
  appendText(label, used, " ");
  appendText(label, used, StringUtils::toChars(number, count));
  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  ImGui::PushStyleColor(ImGuiCol_Text,
                        count > 0 ? color : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  ImGui::PushID(icon);
  const bool bClicked = ImGui::SmallButton(label);
  ImGui::PopID();
  ImGui::PopStyleColor(2);
  ImGui::SetItemTooltip("%s", tooltip);
  return bClicked;
}

void
renderRightSide(StatusBarState& state, OutputLogUI& outputLog)
{
  const double now = ImGui::GetTime();
  if (now - state.frameRateTime >= kFrameRateInterval || state.frameRateTime < 0.0) {
    state.frameRateTime = now;
    const float framesPerSecond = ImGui::GetIO().Framerate;
    ANSICHAR number[StringUtils::MAX_FLOAT_CHARS];
    SIZE_T used = 0;
    appendText(state.frameRate, used,
               StringUtils::toChars(number, static_cast<uint32>(framesPerSecond + 0.5f)));
    appendText(state.frameRate, used, " FPS  ");
    const float milliseconds = framesPerSecond > 0.0f ? 1000.0f / framesPerSecond : 0.0f;
    // One decimal is enough to compare frames.
    const uint32 tenths = static_cast<uint32>(milliseconds * 10.0f + 0.5f);
    appendText(state.frameRate, used, StringUtils::toChars(number, tenths / 10));
    appendText(state.frameRate, used, ".");
    appendText(state.frameRate, used, StringUtils::toChars(number, tenths % 10));
    appendText(state.frameRate, used, " ms");
  }

  const float start =
      ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - state.rightWidth;
  if (start > ImGui::GetCursorPosX()) {
    ImGui::SetCursorPosX(start);
  }
  const float startX = ImGui::GetCursorScreenPos().x;

  bool bShowLog = renderCounter(ICON_FA_TIMES_CIRCLE, outputLog.getUnseenErrorCount(),
                                kErrorColor,
                                "Errors since the Output Log was last looked at; click to "
                                "show them");
  bShowLog = renderCounter(ICON_FA_EXCLAMATION_TRIANGLE, outputLog.getUnseenWarningCount(),
                           kWarningColor,
                           "Warnings since the Output Log was last looked at; click to "
                           "show them") ||
             bShowLog;
  if (bShowLog) {
    outputLog.showProblems();
  }
  ImGui::Separator();
  ImGui::TextDisabled("%s", state.frameRate);
  ImGui::Separator();
  EditorNotifications::renderHistoryButton();

  state.rightWidth = ImGui::GetItemRectMax().x - startX;
}
} // namespace

/*
 */
void
StatusBarUI::render(OutputLogUI& outputLog)
{
  ImGuiViewport* viewport = ImGui::GetMainViewport();
  if (!g_cvarShowStatusBar.get()) {
    EditorNotifications::setCorner(viewport->WorkPos.x + viewport->WorkSize.x,
                                   viewport->WorkPos.y + viewport->WorkSize.y);
    return;
  }

  StatusBarState& state = getState();
  constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoScrollbar
                                      | ImGuiWindowFlags_NoSavedSettings
                                      | ImGuiWindowFlags_MenuBar;
  const bool bOpen =
      ImGui::BeginViewportSideBar("###StatusBar", viewport, ImGuiDir_Down,
                                  ImGui::GetFrameHeight(), kFlags);
  const ImGuiWindow* window = ImGui::GetCurrentWindow();
  EditorNotifications::setCorner(window->Pos.x + window->Size.x, window->Pos.y);
  if (bOpen && ImGui::BeginMenuBar()) {
    renderScene(state);
    if (EditorNotifications::getTaskCount() > 0) {
      ImGui::Separator();
    }
    EditorNotifications::renderTaskSummary();
    renderLoading();
    renderRightSide(state, outputLog);
    ImGui::EndMenuBar();
  }
  ImGui::End();
}

/*
 */
bool
StatusBarUI::isVisible()
{
  return g_cvarShowStatusBar.get();
}

/*
 */
void
StatusBarUI::setVisible(const bool bVisible)
{
  g_cvarShowStatusBar.set(bVisible, ConsoleVariableSource::Console);
  EngineConfig::setUserValue("Editor", "Editor", "ShowStatusBar", bVisible ? "true" : "false");
}

} // namespace chEngineSDK
