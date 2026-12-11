/************************************************************************/
/**
 * @file chEditorCommands.h
 * @author AccelMR
 * @date 2026/12/10
 * @brief Actions of the editor with their keyboard shortcuts.
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"

#include "chFlags.h"
#include "chInputKey.h"

namespace chEngineSDK {
struct KeyEvent;

/**
 * Where a command's shortcut works. A panel's commands run while that panel has the keyboard
 * focus (the viewport: while the mouse is over it) and win over Global ones with the same
 * keys, so a panel can give a key its own meaning.
 */
enum class EditorCommandContext : uint8 {
  None = 0,
  Global = 1 << 0,
  Viewport = 1 << 1,
  SceneGraph = 1 << 2,
  ContentBrowser = 1 << 3,
  OutputLog = 1 << 4,
  GraphEditor = 1 << 5
};
CH_FLAGS(EditorCommandContext);

enum class EditorCommandOption : uint8 {
  None = 0,
  // Also while a text field is being typed in (saving).
  WhileTyping = 1 << 0,
  OnlyWhilePlaying = 1 << 1,
  // Runs when the key goes up instead of down.
  OnRelease = 1 << 2
};
CH_FLAGS(EditorCommandOption);

struct KeyChord {
  InputKey key = InputKey::None;
  bool bControl = false;
  bool bShift = false;
  bool bAlt = false;

  NODISCARD constexpr bool
  isValid() const noexcept
  {
    return key != InputKey::None;
  }

  NODISCARD constexpr bool
  operator==(const KeyChord& other) const noexcept = default;

  /**
   * "Ctrl+Shift+S", with the key names Input.ini uses; empty for no key.
   */
  NODISCARD String
  toString() const;

  /**
   * Reads what toString writes, ignoring case and spaces; empty text is no key. False when
   * the text names no key.
   */
  NODISCARD static bool
  parse(StringView text, KeyChord& outChord);
};

struct EditorCommandDesc {
  // Stable, saved with the user's shortcuts: "Scene.Save".
  String id{};
  String name{};
  const ANSICHAR* icon = "";
  String category{};
  KeyChord shortcut{};
  KeyChord secondShortcut{};
  EditorCommandContextFlags contexts = EditorCommandContext::Global;
  EditorCommandOptionFlags flags = EditorCommandOption::None;
  Function<void()> execute{};
  // Null means always enabled.
  Function<bool()> isEnabled{};
  // Set for settings that are on or off; menus show a check and the palette "On".
  Function<bool()> isChecked{};
};

struct EditorCommand {
  static constexpr SIZE_T MAX_SHORTCUTS = 2;

  EditorCommandDesc desc;
  Array<KeyChord, MAX_SHORTCUTS> shortcuts;
  // Kept so menus drawn every frame build no text.
  String menuLabel;
  String shortcutLabel;
  String contextLabel;

  NODISCARD bool
  isDefault() const noexcept;
};

/**
 * Exists so every action of the editor is defined once: its name, its shortcut and where the
 * shortcut works. Menus show the shortcut the user has, a single place turns key presses into
 * commands, and the Keyboard Shortcuts window changes them. Shortcuts the user changes are
 * kept per user, for every project, in the editor's user folder. Main thread only.
 */
class EditorCommands
{
 public:
  static EditorCommand&
  add(EditorCommandDesc desc);

  /**
   * Reads the user's shortcuts; after every command was added.
   */
  static void
  loadUserShortcuts();

  static void
  shutDown();

  /**
   * A linear search; fine for menus, keep the pointer in code that runs often.
   */
  NODISCARD static EditorCommand*
  find(StringView id);

  NODISCARD static const Vector<UniquePtr<EditorCommand>>&
  getAll();

  NODISCARD static bool
  isEnabled(const EditorCommand& command);

  /**
   * Runs the command when it is enabled.
   */
  static bool
  execute(const EditorCommand& command);

  /**
   * The shortcut text for a menu item ("" when the command has none or does not exist).
   */
  NODISCARD static const ANSICHAR*
  getShortcutLabel(StringView id);

  /**
   * "Ctrl+Shift+S" with the key as the keyboard layout names it; empty for no key.
   */
  NODISCARD static String
  getChordLabel(const KeyChord& chord);

  /**
   * A menu item for the command with its icon, name and shortcut; runs it when clicked.
   */
  NODISCARD static bool
  isChecked(const EditorCommand& command);

  static bool
  menuItem(StringView id, bool bSelected = false);

  /**
   * Forgets which panels had the focus; called at the start of every editor update, before
   * the panels say so again.
   */
  static void
  beginFrame();

  static void
  setContextActive(EditorCommandContext context);

  /**
   * Runs the command whose shortcut the key completes, or gives the key to a capture.
   * True when it took the key.
   */
  static bool
  handleKey(const KeyEvent& event);

  static void
  setShortcut(EditorCommand& command, SIZE_T index, const KeyChord& chord);

  static void
  resetShortcuts(EditorCommand& command);

  static void
  resetAllShortcuts();

  /**
   * Another command the same keys would run in the same place, or null.
   */
  NODISCARD static const EditorCommand*
  findConflict(const EditorCommand& command, SIZE_T index);

  /**
   * The next key pressed (with its modifiers) becomes that shortcut; Escape cancels.
   */
  static void
  beginCapture(EditorCommand& command, SIZE_T index);

  static void
  cancelCapture();

  NODISCARD static bool
  isCapturing(const EditorCommand& command, SIZE_T index);
};

} // namespace chEngineSDK
