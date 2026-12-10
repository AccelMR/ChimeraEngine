/************************************************************************/
/**
 * @file chEditorNotifications.cpp
 * @author AccelMR
 * @date 2026/12/10
 * @brief Short messages and long tasks the editor shows over its panels.
 */
/************************************************************************/
#include "chEditorNotifications.h"

#include "chConsoleVariable.h"
#include "chMath.h"
#include "chStringUtils.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "../../Content/Fonts/IconsFontAwsome5.h"

namespace chEngineSDK {
namespace {
ConsoleVariable<float> g_cvarNotificationSeconds(
    "Editor.NotificationSeconds", 5.0f,
    "Seconds a notification stays in the corner (errors wait to be closed).");
ConsoleVariable<float> g_cvarBriefNotificationSeconds(
    "Editor.BriefNotificationSeconds", 2.0f,
    "Seconds a confirmation such as a script reload stays in the corner.");

constexpr ImVec4 kSuccessColor(0.5f, 0.9f, 0.5f, 1.0f);
constexpr ImVec4 kWarningColor(1.0f, 0.75f, 0.3f, 1.0f);
constexpr ImVec4 kErrorColor(1.0f, 0.4f, 0.4f, 1.0f);
constexpr double kFadeSeconds = 0.4;
// Time a notification keeps after the mouse leaves it, so it does not vanish under the cursor.
constexpr double kHoverGraceSeconds = 1.5;
constexpr float kToastWidthInFonts = 24.0f;
constexpr ANSICHAR kTasksPopup[] = "###EditorTasks";
constexpr ANSICHAR kHistoryPopup[] = "###NotificationHistory";

struct Notification
{
  NotificationDesc desc;
  uint64 id = 0;
  double createdTime = 0.0;
  double shownUntil = 0.0;
  bool bDismissed = false;
};

struct Task
{
  EditorNotifications::TaskId id = EditorNotifications::NO_TASK;
  ANSICHAR title[96] = {};
  ANSICHAR label[128] = {};
  float fraction = -1.0f;
  EditorNotifications::CancelFunction cancel = nullptr;
  void* userData = nullptr;
  bool bCancelRequested = false;
};

struct NotificationState
{
  // Ring buffer, oldest at nextSlot once it is full.
  Array<Notification, EditorNotifications::MAX_HISTORY> history;
  uint32 nextSlot = 0;
  uint32 count = 0;
  uint64 nextId = 1;
  uint32 unread = 0;

  Array<Task, EditorNotifications::MAX_TASKS> tasks;
  EditorNotifications::TaskId nextTaskId = 1;

  ImVec2 corner{0.0f, 0.0f};
  bool bHistoryOpen = false;
  bool bCornerSet = false;
};

NotificationState&
getState()
{
  static NotificationState state;
  return state;
}

/*
 * i = 0 is the newest notification.
 */
Notification&
getNewest(NotificationState& state, const uint32 i)
{
  const uint32 slot = (state.nextSlot + static_cast<uint32>(EditorNotifications::MAX_HISTORY) -
                       1 - i) %
                      static_cast<uint32>(EditorNotifications::MAX_HISTORY);
  return state.history[slot];
}

const ANSICHAR*
getLevelIcon(const NotificationLevel level) noexcept
{
  switch (level) {
  case NotificationLevel::Success:
    return ICON_FA_CHECK_CIRCLE;
  case NotificationLevel::Warning:
    return ICON_FA_EXCLAMATION_TRIANGLE;
  case NotificationLevel::Error:
    return ICON_FA_TIMES_CIRCLE;
  case NotificationLevel::Info:
  default:
    return ICON_FA_INFO_CIRCLE;
  }
}

ImVec4
getLevelColor(const NotificationLevel level)
{
  switch (level) {
  case NotificationLevel::Success:
    return kSuccessColor;
  case NotificationLevel::Warning:
    return kWarningColor;
  case NotificationLevel::Error:
    return kErrorColor;
  case NotificationLevel::Info:
  default:
    return ImGui::GetStyleColorVec4(ImGuiCol_Text);
  }
}

Task*
findTask(NotificationState& state, const EditorNotifications::TaskId id)
{
  if (id == EditorNotifications::NO_TASK) {
    return nullptr;
  }
  for (Task& task : state.tasks) {
    if (task.id == id) {
      return &task;
    }
  }
  return nullptr;
}

void
copyText(ANSICHAR* out, const SIZE_T size, const StringView text) noexcept
{
  const SIZE_T length = Math::min(text.size(), size - 1);
  for (SIZE_T i = 0; i < length; ++i) {
    out[i] = text[i];
  }
  out[length] = '\0';
}

/*
 * Title, text and action of one notification; the toast and the history both draw it.
 */
void
renderNotificationBody(Notification& notification)
{
  const NotificationDesc& desc = notification.desc;
  ImGui::PushStyleColor(ImGuiCol_Text, getLevelColor(desc.level));
  ImGui::TextUnformatted(getLevelIcon(desc.level));
  ImGui::PopStyleColor();
  ImGui::SameLine();
  ImGui::TextWrapped("%s", desc.title.c_str());
  if (!desc.text.empty()) {
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", desc.text.c_str());
    ImGui::PopStyleColor();
  }
  if (!desc.actionLabel.empty() && desc.action) {
    if (ImGui::SmallButton(desc.actionLabel.c_str())) {
      desc.action();
    }
  }
}

void
renderTask(Task& task)
{
  ImGui::PushID(static_cast<int32>(task.id));
  ImGui::TextUnformatted(task.title);
  if (task.label[0] != '\0') {
    ImGui::TextDisabled("%s", task.label);
  }
  const ImVec2 barSize(ImGui::GetFontSize() * 20.0f, 0.0f);
  if (task.fraction < 0.0f) {
    ImGui::ProgressBar(-static_cast<float>(ImGui::GetTime()), barSize, "");
  }
  else {
    ImGui::ProgressBar(task.fraction, barSize);
  }
  if (task.cancel) {
    ImGui::SameLine();
    ImGui::BeginDisabled(task.bCancelRequested);
    if (ImGui::Button(task.bCancelRequested ? "Cancelling..." : "Cancel")) {
      task.bCancelRequested = true;
      task.cancel(task.userData);
    }
    ImGui::EndDisabled();
  }
  ImGui::PopID();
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

/*
 * Right edge of the content in window coordinates, wherever the cursor is on the line.
 */
float
getContentRight()
{
  return ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
}

void
writeAge(ANSICHAR (&out)[32], const double seconds) noexcept
{
  ANSICHAR number[StringUtils::MAX_INTEGER_CHARS];
  StringView unit = " s ago";
  uint32 value = static_cast<uint32>(Math::max(seconds, 0.0));
  if (value >= 3600) {
    value /= 3600;
    unit = " h ago";
  }
  else if (value >= 60) {
    value /= 60;
    unit = " min ago";
  }
  SIZE_T used = 0;
  appendText(out, used, StringUtils::toChars(number, value));
  appendText(out, used, unit);
}
} // namespace

/*
 */
void
EditorNotifications::notify(NotificationDesc desc)
{
  NotificationState& state = getState();
  Notification& notification = state.history[state.nextSlot];
  const double now = ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0;
  const double seconds =
      desc.seconds > 0.0f ? desc.seconds : Math::max(g_cvarNotificationSeconds.get(), 0.5f);
  notification.desc = std::move(desc);
  notification.id = state.nextId++;
  notification.createdTime = now;
  notification.shownUntil = now + seconds;
  notification.bDismissed = false;
  state.nextSlot = (state.nextSlot + 1) % static_cast<uint32>(MAX_HISTORY);
  state.count = Math::min(state.count + 1, static_cast<uint32>(MAX_HISTORY));
  state.unread = Math::min(state.unread + 1, static_cast<uint32>(MAX_HISTORY));
}

/*
 */
void
EditorNotifications::notify(const NotificationLevel level,
                            const StringView title,
                            const StringView text,
                            const float seconds)
{
  notify(NotificationDesc{
      .level = level, .title = String(title), .text = String(text), .seconds = seconds});
}

/*
 */
void
EditorNotifications::notifyBrief(const NotificationLevel level,
                                 const StringView title,
                                 const StringView text)
{
  notify(level, title, text, Math::max(g_cvarBriefNotificationSeconds.get(), 0.5f));
}

/*
 */
EditorNotifications::TaskId
EditorNotifications::beginTask(const StringView title,
                               const CancelFunction cancel,
                               void* userData)
{
  NotificationState& state = getState();
  for (Task& task : state.tasks) {
    if (task.id != NO_TASK) {
      continue;
    }
    task = Task{};
    task.id = state.nextTaskId++;
    if (state.nextTaskId == NO_TASK) {
      state.nextTaskId = 1;
    }
    copyText(task.title, sizeof(task.title), title);
    task.cancel = cancel;
    task.userData = userData;
    return task.id;
  }
  return NO_TASK;
}

/*
 */
void
EditorNotifications::setTaskProgress(const TaskId task,
                                     const float fraction,
                                     const StringView label)
{
  Task* found = findTask(getState(), task);
  if (!found) {
    return;
  }
  found->fraction = fraction < 0.0f ? -1.0f : Math::min(fraction, 1.0f);
  copyText(found->label, sizeof(found->label), label);
}

/*
 */
void
EditorNotifications::endTask(const TaskId task)
{
  Task* found = findTask(getState(), task);
  if (found) {
    *found = Task{};
  }
}

/*
 */
void
EditorNotifications::setCorner(const float x, const float y)
{
  NotificationState& state = getState();
  state.corner = ImVec2(x, y);
  state.bCornerSet = true;
}

/*
 */
uint32
EditorNotifications::getTaskCount()
{
  uint32 count = 0;
  for (const Task& task : getState().tasks) {
    count += task.id != NO_TASK ? 1 : 0;
  }
  return count;
}

/*
 */
void
EditorNotifications::render()
{
  NotificationState& state = getState();
  const double now = ImGui::GetTime();

  // Newest first, so the ones kept when there are too many are the latest.
  Array<Notification*, MAX_SHOWN> shown{};
  SIZE_T shownCount = 0;
  for (uint32 i = 0; i < state.count && shownCount < MAX_SHOWN; ++i) {
    Notification& notification = getNewest(state, i);
    const bool bWaits = notification.desc.level == NotificationLevel::Error;
    if (!notification.bDismissed && (bWaits || now < notification.shownUntil)) {
      shown[shownCount++] = &notification;
    }
  }
  // The history shows them all while it is open.
  if (shownCount == 0 || state.bHistoryOpen) {
    return;
  }

  const ImGuiViewport* viewport = ImGui::GetMainViewport();
  const float margin = ImGui::GetFontSize() * 0.5f;
  const ImVec2 corner = state.bCornerSet
                            ? state.corner
                            : ImVec2(viewport->WorkPos.x + viewport->WorkSize.x,
                                     viewport->WorkPos.y + viewport->WorkSize.y);
  ImGui::SetNextWindowPos(ImVec2(corner.x - margin, corner.y - margin), ImGuiCond_Always,
                          ImVec2(1.0f, 1.0f));
  ImGui::SetNextWindowViewport(viewport->ID);
  constexpr ImGuiWindowFlags kFlags =
      ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
      ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
      ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoBackground;
  // A little padding, or the window clips the outer edge of the toasts' borders.
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(2.0f, 2.0f));
  const bool bOpen = ImGui::Begin("###EditorNotifications", nullptr, kFlags);
  // Only the window takes it; the toasts keep the usual padding.
  ImGui::PopStyleVar();
  if (bOpen) {
    // Panels clicked after it appeared would cover it otherwise; the keyboard stays where it
    // was.
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    const float width = ImGui::GetFontSize() * kToastWidthInFonts;
    // Oldest at the top, so a new one appears next to the corner.
    for (SIZE_T i = shownCount; i-- > 0;) {
      Notification& notification = *shown[i];
      const bool bWaits = notification.desc.level == NotificationLevel::Error;
      const double remaining = notification.shownUntil - now;
      const float alpha =
          bWaits ? 1.0f
                 : static_cast<float>(Math::clamp(remaining / kFadeSeconds, 0.0, 1.0));
      ImGui::PushID(static_cast<int32>(notification.id));
      ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
      // Opaque whatever Editor.UIOpacity says, so text under it never shows through.
      ImVec4 background = ImGui::GetStyleColorVec4(ImGuiCol_PopupBg);
      background.w = 1.0f;
      ImGui::PushStyleColor(ImGuiCol_ChildBg, background);
      if (ImGui::BeginChild("Toast", ImVec2(width, 0.0f),
                            ImGuiChildFlags_Borders | ImGuiChildFlags_AutoResizeY |
                                ImGuiChildFlags_AlwaysUseWindowPadding)) {
        // The close button first, so the body is the last thing in the child, as ImGui
        // wants after the cursor moved back.
        const float closeWidth = ImGui::GetFrameHeight();
        const float right = getContentRight();
        const ImVec2 start = ImGui::GetCursorPos();
        ImGui::SetCursorPos(ImVec2(right - closeWidth, start.y));
        if (ImGui::SmallButton(ICON_FA_TIMES)) {
          notification.bDismissed = true;
        }
        ImGui::SetItemTooltip("Close (stays in the history)");
        ImGui::SetCursorPos(start);
        ImGui::PushTextWrapPos(right - closeWidth);
        renderNotificationBody(notification);
        ImGui::PopTextWrapPos();

        if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
          notification.shownUntil = Math::max(notification.shownUntil,
                                              now + kHoverGraceSeconds);
        }
      }
      ImGui::EndChild();
      ImGui::PopStyleColor();
      ImGui::PopStyleVar();
      ImGui::PopID();
    }
  }
  ImGui::End();
}

/*
 */
void
EditorNotifications::renderTaskSummary()
{
  NotificationState& state = getState();
  Task* first = nullptr;
  uint32 count = 0;
  for (Task& task : state.tasks) {
    if (task.id != NO_TASK) {
      first = first ? first : &task;
      ++count;
    }
  }

  ImVec2 anchor = ImGui::GetCursorScreenPos();
  if (first) {
    ImGui::BeginGroup();
    ImGui::TextUnformatted(ICON_FA_TASKS);
    ImGui::SameLine();
    ImGui::TextUnformatted(first->title);
    ImGui::SameLine();
    const float lineHeight = ImGui::GetTextLineHeight();
    const ImVec2 barSize(ImGui::GetFontSize() * 8.0f, lineHeight);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() +
                         (ImGui::GetTextLineHeight() - barSize.y) * 0.5f);
    if (first->fraction < 0.0f) {
      ImGui::ProgressBar(-static_cast<float>(ImGui::GetTime()), barSize, "");
    }
    else {
      ImGui::ProgressBar(first->fraction, barSize, "");
    }
    if (count > 1) {
      ImGui::SameLine();
      ImGui::TextDisabled("+%u", count - 1);
    }
    ImGui::EndGroup();
    anchor = ImGui::GetItemRectMin();
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("%s\nClick for every task", first->label[0] != '\0' ? first->label
                                                                              : first->title);
    }
    if (ImGui::IsItemClicked()) {
      ImGui::OpenPopup(kTasksPopup);
    }
  }

  // Begun every frame, so it closes itself once the last task ends.
  ImGui::SetNextWindowPos(ImVec2(anchor.x, anchor.y - ImGui::GetStyle().ItemSpacing.y),
                          ImGuiCond_Always, ImVec2(0.0f, 1.0f));
  if (ImGui::BeginPopup(kTasksPopup)) {
    if (count == 0) {
      ImGui::CloseCurrentPopup();
    }
    bool bFirst = true;
    for (Task& task : state.tasks) {
      if (task.id == NO_TASK) {
        continue;
      }
      if (!bFirst) {
        ImGui::Separator();
      }
      bFirst = false;
      renderTask(task);
    }
    ImGui::EndPopup();
  }
}

/*
 */
void
EditorNotifications::renderHistoryButton()
{
  NotificationState& state = getState();
  ANSICHAR label[32];
  SIZE_T used = 0;
  appendText(label, used, ICON_FA_BELL);
  if (state.unread > 0) {
    ANSICHAR number[StringUtils::MAX_INTEGER_CHARS];
    appendText(label, used, " ");
    appendText(label, used, StringUtils::toChars(number, state.unread));
  }

  ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  const bool bClicked = ImGui::SmallButton(label);
  ImGui::PopStyleColor();
  ImGui::SetItemTooltip("Notifications");
  const ImVec2 anchor(ImGui::GetItemRectMax().x, ImGui::GetItemRectMin().y);
  if (bClicked) {
    ImGui::OpenPopup(kHistoryPopup);
    state.unread = 0;
  }

  ImGui::SetNextWindowPos(ImVec2(anchor.x, anchor.y - ImGui::GetStyle().ItemSpacing.y),
                          ImGuiCond_Always, ImVec2(1.0f, 1.0f));
  state.bHistoryOpen = ImGui::BeginPopup(kHistoryPopup);
  if (!state.bHistoryOpen) {
    return;
  }
  ImGui::TextUnformatted("Notifications");
  ImGui::SameLine();
  ImGui::SetCursorPosX(getContentRight() - ImGui::CalcTextSize("Clear").x -
                       ImGui::GetStyle().FramePadding.x * 2.0f);
  ImGui::BeginDisabled(state.count == 0);
  if (ImGui::SmallButton("Clear")) {
    state.count = 0;
    state.unread = 0;
  }
  ImGui::EndDisabled();
  ImGui::Separator();

  if (state.count == 0) {
    ImGui::TextDisabled("Nothing yet.");
  }
  else {
    const float width = ImGui::GetFontSize() * kToastWidthInFonts;
    const float maxHeight = ImGui::GetTextLineHeightWithSpacing() * 24.0f;
    ImGui::SetNextWindowSizeConstraints(ImVec2(width, 0.0f), ImVec2(width, maxHeight));
    if (ImGui::BeginChild("History", ImVec2(width, 0.0f), ImGuiChildFlags_AutoResizeY)) {
      const double now = ImGui::GetTime();
      for (uint32 i = 0; i < state.count; ++i) {
        Notification& notification = getNewest(state, i);
        if (i > 0) {
          ImGui::Separator();
        }
        ImGui::PushID(static_cast<int32>(notification.id));
        ANSICHAR age[32];
        writeAge(age, now - notification.createdTime);
        const float ageWidth = ImGui::CalcTextSize(age).x;
        const float right = getContentRight();
        const ImVec2 start = ImGui::GetCursorPos();
        ImGui::SetCursorPos(ImVec2(right - ageWidth, start.y));
        ImGui::TextDisabled("%s", age);
        ImGui::SetCursorPos(start);
        ImGui::PushTextWrapPos(right - ageWidth - ImGui::GetStyle().ItemSpacing.x);
        renderNotificationBody(notification);
        ImGui::PopTextWrapPos();
        ImGui::PopID();
      }
    }
    ImGui::EndChild();
  }
  ImGui::EndPopup();
}

/*
 */
void
EditorNotifications::shutDown()
{
  NotificationState& state = getState();
  for (Notification& notification : state.history) {
    notification = Notification{};
  }
  state.count = 0;
  state.unread = 0;
  for (Task& task : state.tasks) {
    task = Task{};
  }
}

} // namespace chEngineSDK
