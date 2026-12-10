/************************************************************************/
/**
 * @file chPlatformSystem.h
 * @author AccelMR
 * @date 2026/10/22
 * @brief
 *  Operating system services that are not about windows or input.
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"

#include "chPath.h"

namespace chEngineSDK {

/**
 * Exists so chCore can start programs and find the user's folders without naming the
 * platform layer; it is implemented next to the other SDL code.
 */
class PlatformSystem
{
 public:
  /**
   * Starts arguments[0] with the rest as its command line and returns without waiting for
   * it. The new process outlives this one. On failure outError (when given) gets the reason.
   */
  NODISCARD static bool
  launchProcess(const Vector<String>& arguments, String* outError = nullptr);

  /**
   * A message box with an error and a Close button. Works with no window and before or after
   * the platform starts, so it can report what happens around the application.
   */
  static void
  showErrorDialog(const String& title, const String& message);

  /**
   * Folder where this user's data for the application can be written (AppData on Windows,
   * ~/.local/share on Linux). It is created if missing; empty when it cannot be.
   */
  NODISCARD static Path
  getUserDataDirectory(StringView organization, StringView application);

  /**
   * The crash handler's dialog: says where the report went and can open the folder. Allocates
   * nothing of ours, since it runs on a crashed process.
   */
  static void
  showCrashDialog(const ANSICHAR* applicationName, const ANSICHAR* folder);
};

} // namespace chEngineSDK
