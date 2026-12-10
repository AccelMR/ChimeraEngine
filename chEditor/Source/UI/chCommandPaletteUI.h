/************************************************************************/
/**
 * @file chCommandPaletteUI.h
 * @author AccelMR
 * @date 2026/12/10
 * @brief Search box that finds and runs anything in the editor from the keyboard.
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"

namespace chEngineSDK {

/**
 * Exists so anything in the editor can be reached by typing a few letters of its name:
 * assets (opened as a double click would) and scene objects (selected and framed) by default,
 * editor commands after '>', objects alone after '@', console commands and settings after
 * ':'. Letters only need to come in order, word starts count more, and what was picked
 * recently comes first. The recent picks are kept per project.
 */
class CommandPaletteUI
{
 public:
  static void
  open();

  static void
  toggle();

  NODISCARD static bool
  isOpen();

  static void
  render();
};

} // namespace chEngineSDK
