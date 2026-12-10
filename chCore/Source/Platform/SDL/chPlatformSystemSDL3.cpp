/************************************************************************/
/**
 * @file chPlatformSystemSDL3.cpp
 * @author AccelMR
 * @date 2026/10/22
 * @brief
 *  SDL3 implementation of PlatformSystem.
 */
/************************************************************************/
#include "chPlatformSystem.h"

#if USING(CH_DISPLAY_SDL3)

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_messagebox.h>
#include <SDL3/SDL_misc.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_stdinc.h>

#if USING(CH_PLATFORM_WIN32)
#include <cstdio>
#include <io.h>
#endif // USING(CH_PLATFORM_WIN32)

#include "chLogger.h"

namespace chEngineSDK {

CH_LOG_DECLARE_STATIC(PlatformSystemLog, All);

namespace {

/*
 * A windowed program started from a shortcut or a debugger has no standard handles, and SDL
 * refuses to start a process told to pass on a handle that does not exist, so those streams
 * go to NUL instead.
 */
SDL_ProcessIO
getInheritedIO(FILE* stream)
{
#if USING(CH_PLATFORM_WIN32)
  const int32 descriptor = _fileno(stream);
  // _get_osfhandle reports a negative descriptor to the invalid parameter handler.
  if (descriptor < 0) {
    return SDL_PROCESS_STDIO_NULL;
  }
  const auto handle = _get_osfhandle(descriptor);
  return handle == -1 || handle == -2 || handle == 0 ? SDL_PROCESS_STDIO_NULL
                                                     : SDL_PROCESS_STDIO_INHERITED;
#else
  CH_PARAMETER_UNUSED(stream);
  return SDL_PROCESS_STDIO_INHERITED;
#endif // USING(CH_PLATFORM_WIN32)
}

} // namespace

/*
 */
bool
PlatformSystem::launchProcess(const Vector<String>& arguments, String* outError)
{
  if (arguments.empty()) {
    if (outError) {
      *outError = "There is no program to start.";
    }
    return false;
  }

  Vector<const ANSICHAR*> argumentPointers;
  argumentPointers.reserve(arguments.size() + 1);
  for (const String& argument : arguments) {
    argumentPointers.push_back(argument.c_str());
  }
  argumentPointers.push_back(nullptr);

  const SDL_PropertiesID properties = SDL_CreateProperties();
  SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER,
                         argumentPointers.data());
  SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDIN_NUMBER,
                        getInheritedIO(stdin));
  SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDOUT_NUMBER,
                        getInheritedIO(stdout));
  SDL_SetNumberProperty(properties, SDL_PROP_PROCESS_CREATE_STDERR_NUMBER,
                        getInheritedIO(stderr));
  SDL_Process* process = SDL_CreateProcessWithProperties(properties);
  SDL_DestroyProperties(properties);
  if (!process) {
    CH_LOG_ERROR(PlatformSystemLog, "Could not start {0}: {1}", arguments[0], SDL_GetError());
    if (outError) {
      *outError = SDL_GetError();
    }
    return false;
  }
  // Only the handle goes; the process keeps running.
  SDL_DestroyProcess(process);
  return true;
}

/*
 */
Path
PlatformSystem::getUserDataDirectory(StringView organization, StringView application)
{
  const String organizationText(organization);
  const String applicationText(application);
  ANSICHAR* folder = SDL_GetPrefPath(organizationText.c_str(), applicationText.c_str());
  if (!folder) {
    CH_LOG_ERROR(PlatformSystemLog, "Could not find the user data folder: {0}",
                 SDL_GetError());
    return Path();
  }
  String text(folder);
  SDL_free(folder);
  // SDL ends the folder with a separator, which joined paths would double.
  while (text.size() > 1 && (text.back() == '/' || text.back() == '\\')) {
    text.pop_back();
  }
  return Path(std::move(text));
}

/*
 */
void
PlatformSystem::showErrorDialog(const String& title, const String& message)
{
  if (!SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title.c_str(), message.c_str(), nullptr)) {
    CH_LOG_ERROR(PlatformSystemLog, "Could not show the message \"{0}\": {1}", title,
                 SDL_GetError());
  }
}

/*
 */
void
PlatformSystem::showCrashDialog(const ANSICHAR* applicationName, const ANSICHAR* folder)
{
  ANSICHAR title[128];
  CrashReportWriter titleWriter(title, sizeof(title) - 1);
  titleWriter.append(applicationName);
  titleWriter.append(" crashed");
  title[titleWriter.getText().size()] = '\0';

  ANSICHAR message[2048];
  CrashReportWriter messageWriter(message, sizeof(message) - 1);
  messageWriter.append("The program stopped because of an error.\n\n"
                       "A crash report was saved in:\n");
  messageWriter.append(folder);
  messageWriter.append("\n\nPlease send this folder with a few words about what you were "
                       "doing.");
  message[messageWriter.getText().size()] = '\0';

  static constexpr int32 kOpenFolder = 1;
  const SDL_MessageBoxButtonData buttons[] = {
      {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT,
       0,
       "Close"},
      {0, kOpenFolder, "Open Folder"},
  };
  SDL_MessageBoxData data{};
  data.flags = SDL_MESSAGEBOX_ERROR;
  data.title = title;
  data.message = message;
  data.numbuttons = static_cast<int32>(sizeof(buttons) / sizeof(buttons[0]));
  data.buttons = buttons;

  int32 pressed = 0;
  if (!SDL_ShowMessageBox(&data, &pressed) || pressed != kOpenFolder) {
    return;
  }

  ANSICHAR url[1100];
  CrashReportWriter urlWriter(url, sizeof(url) - 1);
  urlWriter.append(folder[0] == '/' ? "file://" : "file:///");
  urlWriter.append(folder);
  url[urlWriter.getText().size()] = '\0';
  for (SIZE_T i = 0; url[i] != '\0'; ++i) {
    if (url[i] == '\\') {
      url[i] = '/';
    }
  }
  SDL_OpenURL(url);
}

} // namespace chEngineSDK

#endif // USING(CH_DISPLAY_SDL3)
