/************************************************************************/
/**
 * @file chEditorNotifications.h
 * @author AccelMR
 * @date 2026/12/10
 * @brief Short messages and long tasks the editor shows over its panels.
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"

namespace chEngineSDK {

enum class NotificationLevel : uint8
{
  Info,
  Success,
  Warning,
  Error
};

struct NotificationDesc
{
  NotificationLevel level = NotificationLevel::Info;
  String title{};
  String text{};
  // 0 takes Editor.NotificationSeconds; errors ignore it and wait to be closed.
  float seconds = 0.0f;
  // A button under the text, such as "Open Folder"; none when the label is empty.
  String actionLabel{};
  Function<void()> action{};
};

/**
 * Exists so every system of the editor reports its results and its long work in one place
 * instead of opening its own window. A notification shows for a few seconds in the bottom
 * right corner, stays while the mouse is over it, and goes to a history the status bar opens.
 * A task (an import, a package) shows its progress in the status bar, where its popup can
 * cancel it. Main thread only; the owner of a task reads its own progress from its worker.
 */
class EditorNotifications
{
 public:
  using TaskId = uint32;
  using CancelFunction = void (*)(void* userData);

  static void
  notify(NotificationDesc desc);

  static void
  notify(NotificationLevel level, StringView title, StringView text = {}, float seconds = 0.0f);

  /**
   * For confirmations that need only a glance (a script reloaded): shown for
   * Editor.BriefNotificationSeconds.
   */
  static void
  notifyBrief(NotificationLevel level, StringView title, StringView text = {});

  /**
   * A task shown until endTask. cancel, when given, is called with userData from the task's
   * Cancel button. NO_TASK when every slot is taken (the task then simply does not show).
   */
  NODISCARD static TaskId
  beginTask(StringView title, CancelFunction cancel = nullptr, void* userData = nullptr);

  /**
   * fraction below 0 draws a moving bar, for work that cannot tell how far it is. Copies the
   * label without allocating, so it can be called every frame.
   */
  static void
  setTaskProgress(TaskId task, float fraction, StringView label);

  static void
  endTask(TaskId task);

  /**
   * The bottom right corner the notifications stack above, in ImGui screen coordinates;
   * the status bar sets it every frame.
   */
  static void
  setCorner(float x, float y);

  /**
   * Draws the notifications shown now; after every panel, so they stay on top.
   */
  static void
  render();

  /**
   * The tasks running now, for the status bar: a line with the first one and a popup with
   * all of them. Draws nothing without tasks.
   */
  static void
  renderTaskSummary();

  /**
   * The bell with the unread count and the popup with the history.
   */
  static void
  renderHistoryButton();

  NODISCARD static uint32
  getTaskCount();

  static void
  shutDown();

  static constexpr TaskId NO_TASK = 0;
  static constexpr SIZE_T MAX_TASKS = 8;
  static constexpr SIZE_T MAX_HISTORY = 64;
  static constexpr SIZE_T MAX_SHOWN = 5;
};

} // namespace chEngineSDK
