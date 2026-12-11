/************************************************************************/
/**
 * @file chInspectorWidgetsUI.h
 * @author AccelMR
 * @date 2026/12/09
 * @brief Rows the Object Inspector sections share: labels in a column and asset slots.
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"

#include "chUUID.h"

#include "imgui.h"

namespace chEngineSDK {

/**
 * What an asset slot accepts and says while it is empty.
 */
struct AssetSlotDesc
{
  const ANSICHAR* label = "";
  // Types listed by the picker and taken from drops.
  Span<const UUID> typeIds{};
  const ANSICHAR* noneText = "None";
  const ANSICHAR* missingText = "Missing asset";
  const ANSICHAR* tooltip = nullptr;
  bool bCanClear = true;
  // Shows the asset without letting it change: no picker, clear or drops. A click opens it
  // and it still drags like the asset in the Content Browser.
  bool bReadOnly = false;
  // Room left at the right end of the row for buttons the caller draws after it.
  float trailingWidth = 0.0f;
};

/**
 * Exists so every section of the Object Inspector lays its rows out the same way: the label
 * in a left column and the widget filling the rest, and one kind of asset slot (thumbnail,
 * a picker with search, open, clear, and drops from the Content Browser) for every
 * reference to an asset.
 */
class InspectorWidgetsUI
{
 public:
  /**
   * Draws the label in the left column and makes the next widget fill the rest of the row.
   * Give that widget a hidden label ("##Radius"). The tooltip shows over the label.
   */
  static void
  label(const ANSICHAR* text, const ANSICHAR* tooltip = nullptr);

  NODISCARD static float
  getLabelWidth();

  /**
   * A row that only shows a value: the label in its column and the text after it.
   */
  static void
  valueRow(const ANSICHAR* text, const ANSICHAR* format, ...) IM_FMTARGS(2);

  /**
   * valueRow for text that is not a format, such as names from files.
   */
  static void
  valueRowText(const ANSICHAR* text, StringView value, const ANSICHAR* tooltip = nullptr);

  /**
   * Screen x where rows start, and the width rows have from there, whatever the indent.
   */
  NODISCARD static float
  getContentLeft();

  NODISCARD static float
  getContentWidth();

  /**
   * A row with the asset assetId names. True when the user picked, dropped or cleared one;
   * assetId then holds the new one (null when cleared).
   */
  static bool
  assetSlot(const AssetSlotDesc& desc, UUID& assetId);

  /**
   * The asset when it exists and loads; null otherwise.
   */
  NODISCARD static SPtr<IAsset>
  loadAsset(const UUID& assetId);

  /**
   * Opens the asset where it is edited: scripts in the code editor, animation graphs in
   * their editor, everything else in the Asset Inspector.
   */
  static void
  openAsset(const SPtr<IAsset>& asset);

  /**
   * A square button with an icon, the height of a field. True when clicked.
   */
  static bool
  iconButton(const ANSICHAR* icon, const ANSICHAR* tooltip);
};

} // namespace chEngineSDK
