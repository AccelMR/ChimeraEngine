/************************************************************************/
/**
 * @file chKeyboardShortcutsUI.h
 * @author AccelMR
 * @date 2026/12/10
 * @brief Window that lists the editor's commands and changes their shortcuts.
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"

namespace chEngineSDK {

/**
 * Exists so the user can see every keyboard shortcut of the editor in one place and change
 * them: a row per command with its two shortcuts (click one, then press the new keys), where
 * it works, a warning when another command uses the same keys there, and reset buttons.
 * Changes apply at once and are kept for every project.
 */
class KeyboardShortcutsUI
{
 public:
  static void
  open();

  static void
  render();
};

} // namespace chEngineSDK
