/************************************************************************/
/**
 * @file chOutputLogUI.h
 * @author AccelMR
 * @date 2025/07/28
 * @brief Output log window with filtering, search and categorization
 */
/************************************************************************/
#pragma once

#include "chPrerequisitesCore.h"
#include "chLogger.h"
#include "chSTDThreading.h"

struct ImGuiInputTextCallbackData;
struct ImVec2;
struct ImVec4;

namespace chEngineSDK {

class ConsoleCommand;

/**
 * Editor window that shows the engine log, filtered by verbosity, category and text, with a
 * count per verbosity. The last entries are kept in a ring buffer and only the visible rows
 * are drawn, so the cost per frame does not grow with the size of the log. Repeated messages
 * can be collapsed into one row. With the console built in, a command line under the log runs
 * console commands and settings.
 */
class OutputLogUI
{
 public:
  OutputLogUI();
  ~OutputLogUI();

  void
  renderOutputLogUI();

  /**
   * Queues an entry to be shown on the next render. Safe to call from any thread.
   */
  void
  addLogEntry(const SPtr<const LogBufferEntry>& entry);

  void
  clearLog();

  FORCEINLINE void
  setVisible(bool visible) noexcept
  {
    m_isVisible = visible;
  }

  NODISCARD FORCEINLINE bool
  isVisible() const noexcept
  {
    return m_isVisible;
  }

  /**
   * Errors (and fatal errors) logged since the window last had the focus.
   */
  NODISCARD FORCEINLINE uint32
  getUnseenErrorCount() const noexcept
  {
    return m_unseenErrors;
  }

  NODISCARD FORCEINLINE uint32
  getUnseenWarningCount() const noexcept
  {
    return m_unseenWarnings;
  }

  /**
   * Brings the window forward showing only errors and warnings.
   */
  void
  showProblems();

  /**
   * Puts the keyboard in the search field.
   */
  void
  focusSearch();

#if USING(CH_CONSOLE)
  /**
   * Brings the window forward with the keyboard in the command line.
   */
  void
  focusCommandLine();
#endif // USING(CH_CONSOLE)

 private:
  // One row of the table; with collapsing on, the first entry of a group and its size.
  struct LogRow
  {
    uint64 sequence = 0;
    uint32 count = 0;
  };

  void
  setMaxLogEntries(uint32 maxEntries);

  /**
   * Moves the queued entries into the log. Main thread only.
   */
  void
  flushPendingEntries();

  /**
   * Adds an entry to the ring buffer, replacing the oldest one when it is full.
   */
  void
  pushEntry(SPtr<const LogBufferEntry> entry);

  void
  countEntry(const LogBufferEntry& entry, bool bAdded);

  /**
   * Entry with the given sequence number. It must still be in the ring buffer.
   */
  NODISCARD const LogBufferEntry&
  getEntry(uint64 sequence) const;

  NODISCARD bool
  passesFilter(const LogBufferEntry& entry) const;

  /**
   * Adds the entry as a row, or to the row of its group when collapsing.
   */
  void
  addRow(uint64 sequence);

  void
  rebuildRows();

  /**
   * Drops the rows and the selection that left the ring buffer.
   */
  void
  dropRemovedEntries();

  void
  reportShortcutContext();

  void
  renderToolbar();

  /**
   * A toggle for the verbosities in levelBits, showing how many kept entries have them.
   */
  void
  renderLevelButton(const ANSICHAR* icon,
                    uint32 levelBits,
                    uint32 count,
                    const ImVec4& color,
                    const ANSICHAR* tooltip);

  void
  renderCategoryFilter();

  void
  renderSettings();

  void
  setCategoryHidden(const String& category, bool bHidden);

  /**
   * Rebuilds the rows on the next render and goes to the last one.
   */
  void
  onFilterChanged();

  void
  saveFilters() const;

  void
  renderLogEntries();

  void
  renderLogEntryRow(const LogRow& row);

  void
  renderRowContextMenu(const LogBufferEntry& entry);

  /**
   * A button over the bottom of the table while new rows arrived out of view.
   */
  void
  renderJumpToLatest(const ImVec2& tableMin, const ImVec2& tableMax);

  void
  renderSelectedEntry();

#if USING(CH_CONSOLE)
  void
  renderCommandLine();

  /**
   * Remakes the suggestions when the typed text changed since the last time.
   */
  void
  updateSuggestions();

  void
  renderSuggestions(const ImVec2& fieldPosition) const;

  static int32
  onCommandInput(ImGuiInputTextCallbackData* data);
#endif // USING(CH_CONSOLE)

 private:
  static constexpr uint64 NO_SELECTION = ~0ull;
  // One per LogVerbosity value, NoLogging to Debug.
  static constexpr SIZE_T LEVEL_COUNT = 6;

  bool m_isVisible = true;
  uint32 m_maxLogEntries = 0;

  // Ring buffer. Every entry gets a sequence number that never changes, so the rows stay
  // valid when the oldest entries are replaced.
  Vector<SPtr<const LogBufferEntry>> m_entries;
  uint32 m_oldestIndex = 0;
  uint64 m_oldestSequence = 0;
  uint64 m_nextSequence = 0;

  // Kept entries per verbosity and per category, updated as entries come and go.
  Array<uint32, LEVEL_COUNT> m_levelCounts{};
  Map<String, uint32> m_categoryCounts;
  uint32 m_unseenErrors = 0;
  uint32 m_unseenWarnings = 0;

  // Rows of the entries that pass the filter, oldest first.
  Vector<LogRow> m_rows;
  // Row of each group of equal messages, by their hash, while collapsing.
  UnorderedMap<uint64, uint32> m_groupRows;
  uint64 m_selectedSequence = NO_SELECTION;

  // Bit per LogVerbosity value.
  uint32 m_levelMask = 0;
  // Hidden rather than shown, so categories that log for the first time show.
  Set<String> m_hiddenCategories;
  bool m_bCollapse = false;
  ANSICHAR m_searchBuffer[256] = {0};
  ANSICHAR m_categorySearch[64] = {0};
  bool m_bFocusSearch = false;
  // Asked between frames; applied when the window is drawn.
  bool m_bFocusWindowRequested = false;

  bool m_needsFilterUpdate = true;
  // Jumps to the last row once, also when the view was not following it.
  bool m_needsScrollToBottom = true;
  bool m_bAtBottom = true;
  bool m_bRowsAdded = false;
  uint32 m_unseenRows = 0;

  // Logs can come from any thread, so they wait here until the main thread renders.
  Mutex m_pendingMutex;
  Vector<SPtr<const LogBufferEntry>> m_pendingEntries;
  Vector<SPtr<const LogBufferEntry>> m_flushEntries;

  HEvent m_logWrittenEvent;

#if USING(CH_CONSOLE)
  // "clear" typed in the editor clears this log.
  UniquePtr<ConsoleCommand> m_clearCommand;

  struct Suggestion
  {
    String name{};
    // Usage and help of a command, or the value of a setting.
    String detail{};
  };

  static constexpr SIZE_T MAX_SHOWN_SUGGESTIONS = 12;

  ANSICHAR m_commandBuffer[512] = {0};
  // Place in the console history while browsing it with the arrows; NO_HISTORY otherwise.
  static constexpr int32 NO_HISTORY = -1;
  int32 m_historyIndex = NO_HISTORY;
  bool m_bFocusCommand = false;
  // Kept until the text changes, so nothing is searched or formatted every frame.
  String m_suggestionsFor;
  Vector<Suggestion> m_suggestions;
  SIZE_T m_suggestionCount = 0;
  Vector<String> m_completionNames;
#endif // USING(CH_CONSOLE)
};

} // namespace chEngineSDK
