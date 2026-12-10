/************************************************************************/
/**
 * @file chStatusBarUI.h
 * @author AccelMR
 * @date 2026/12/10
 * @brief Bar along the bottom of the editor window.
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"

namespace chEngineSDK {
class OutputLogUI;

/**
 * Exists so what the editor is doing can be seen at a glance from any layout: the open scene
 * and whether it is saved or playing, the tasks running and the assets loading, the errors
 * and warnings the Output Log got since it was last looked at, the frame rate, and the
 * notification history. Drawn before the dock space, which takes the space above it.
 */
class StatusBarUI
{
 public:
  static void
  render(OutputLogUI& outputLog);

  NODISCARD static bool
  isVisible();

  static void
  setVisible(bool bVisible);
};

} // namespace chEngineSDK
