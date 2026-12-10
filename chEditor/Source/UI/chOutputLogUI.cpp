/************************************************************************/
/**
 * @file chOutputLogUI.cpp
 * @author AccelMR
 * @date 2025/07/28
 * @brief Implementation of OutputLogUI class
 */
/************************************************************************/
#include "chOutputLogUI.h"

#include "chAlgorithm.h"
#include "chConsoleVariable.h"
#include "chEngineConfig.h"
#include "chHash.h"
#include "chMath.h"
#include "chPath.h"
#include "chStringUtils.h"
#include "chUIHelpers.h"

#if USING(CH_CONSOLE)
#include "chConsole.h"
#include "chInputManager.h"
#endif // USING(CH_CONSOLE)

#include "imgui.h"

#include "../../Content/Fonts/IconsFontAwsome5.h"

namespace chEngineSDK {
using namespace chEngineSDK::chUIHelpers;

CH_LOG_DECLARE_STATIC(OutputLogUILog, All);

namespace {

ConsoleVariable<int32> g_cvarMaxEntries(
    "Editor.OutputLogMaxEntries",
    10000,
    "Log entries the Output Log keeps, 100 to 100000; older ones leave it (the log file keeps "
    "them all).");
ConsoleVariable<int32> g_cvarLevels(
    "Editor.OutputLogLevels",
    63,
    "Verbosities the Output Log shows, one bit per level: 1 plain, 2 fatal, 4 error, "
    "8 warning, 16 info, 32 debug.");
ConsoleVariable<String> g_cvarHiddenCategories(
    "Editor.OutputLogHiddenCategories",
    "",
    "Log categories the Output Log hides, separated by commas.");
ConsoleVariable<bool> g_cvarCollapse(
    "Editor.OutputLogCollapse",
    false,
    "The Output Log shows repeated messages once, with how many times they came.");

constexpr int32 kMinEntries = 100;
constexpr int32 kMaxEntries = 100000;
constexpr uint32 kAllLevels = 0x3F;

NODISCARD constexpr uint32
getLevelBit(LogVerbosity verbosity) noexcept
{
  return 1u << static_cast<uint32>(verbosity);
}

constexpr uint32 kErrorBits = getLevelBit(LogVerbosity::Fatal) |
                              getLevelBit(LogVerbosity::Error);

NODISCARD ImVec4
getVerbosityColor(LogVerbosity verbosity) noexcept
{
  switch (verbosity) {
  case LogVerbosity::Fatal:
    return ImVec4(0.953f, 0.545f, 0.659f, 1.0f); // Red #f38ba8
  case LogVerbosity::Error:
    return ImVec4(0.980f, 0.702f, 0.529f, 1.0f); // Peach #fab387
  case LogVerbosity::Warning:
    return ImVec4(0.976f, 0.886f, 0.686f, 1.0f); // Yellow #f9e2af
  case LogVerbosity::Info:
    return ImVec4(0.651f, 0.890f, 0.631f, 1.0f); // Green #a6e3a1
  case LogVerbosity::Debug:
    return ImVec4(0.537f, 0.863f, 0.922f, 1.0f); // Sky #89dceb
  default:
    return ImVec4(0.804f, 0.839f, 0.957f, 1.0f); // Text #cdd6f4
  }
}

NODISCARD const ANSICHAR*
getVerbosityIcon(LogVerbosity verbosity) noexcept
{
  switch (verbosity) {
  case LogVerbosity::Fatal:
    return ICON_FA_SKULL;
  case LogVerbosity::Error:
    return ICON_FA_TIMES_CIRCLE;
  case LogVerbosity::Warning:
    return ICON_FA_EXCLAMATION_TRIANGLE;
  case LogVerbosity::Debug:
    return ICON_FA_BUG;
  default:
    return ICON_FA_INFO_CIRCLE;
  }
}

NODISCARD const ANSICHAR*
getLevelName(LogVerbosity verbosity) noexcept
{
  switch (verbosity) {
  case LogVerbosity::Fatal:
    return "Fatal";
  case LogVerbosity::Error:
    return "Error";
  case LogVerbosity::Warning:
    return "Warning";
  case LogVerbosity::Info:
    return "Info";
  case LogVerbosity::Debug:
    return "Debug";
  default:
    return "Log";
  }
}

// Only problems get a colored row, so they stand out of the rest of the log.
NODISCARD bool
isProblem(LogVerbosity verbosity) noexcept
{
  return verbosity == LogVerbosity::Fatal || verbosity == LogVerbosity::Error ||
         verbosity == LogVerbosity::Warning;
}

// The date is the same for the whole session, so rows show the time of day only.
NODISCARD const ANSICHAR*
getTimeOfDay(const ANSICHAR* timestamp) noexcept
{
  constexpr SIZE_T kDateLength = 11; // "YYYY-MM-DD "
  for (SIZE_T i = 0; i < kDateLength; ++i) {
    if (timestamp[i] == '\0') {
      return timestamp;
    }
  }
  return timestamp + kDateLength;
}

NODISCARD String
makeEntryLine(const LogBufferEntry& entry)
{
  String line = StringUtils::format("[{0}] [{1}] [{2}] {3}", entry.timestamp,
                                    getLevelName(entry.verbosity), entry.category,
                                    entry.message);
  if (!entry.sourceFile.empty()) {
    line += StringUtils::format(" ({0}:{1})", entry.sourceFile, entry.sourceLine);
  }
  return line;
}

NODISCARD uint64
hashGroup(const LogBufferEntry& entry) noexcept
{
  uint64 hash = HashUtils::hashBytes(reinterpret_cast<const uint8*>(entry.message.data()),
                                     entry.message.size());
  hash = HashUtils::hashBytes(reinterpret_cast<const uint8*>(entry.category.data()),
                              entry.category.size(), hash);
  return HashUtils::combine(hash, entry.verbosity);
}

// Labels built at run time go into stack buffers, so drawing them allocates nothing.
template<SIZE_T N>
void
appendText(ANSICHAR (&out)[N], SIZE_T& used, StringView text) noexcept
{
  for (const ANSICHAR c : text) {
    if (used + 1 < N) {
      out[used++] = c;
    }
  }
  out[used] = '\0';
}

NODISCARD float
getButtonWidth(const ANSICHAR* label)
{
  return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2.0f;
}

void
saveSetting(StringView key, StringView value)
{
  EngineConfig::setUserValue("Editor", "Editor", key, value);
}

} // namespace

/*
 */
OutputLogUI::OutputLogUI()
 : m_logWrittenEvent(Logger::instance().onLogWritten(
       [this](const SPtr<const LogBufferEntry>& entry) { addLogEntry(entry); },
       true))
{
  m_levelMask = static_cast<uint32>(g_cvarLevels.get()) & kAllLevels;
  for (const String& category : StringUtils::splitString(g_cvarHiddenCategories.get(), ',')) {
    String name = StringUtils::trim(category);
    if (!name.empty()) {
      m_hiddenCategories.insert(std::move(name));
    }
  }
  m_bCollapse = g_cvarCollapse.get();
  setMaxLogEntries(
      static_cast<uint32>(Math::clamp(g_cvarMaxEntries.get(), kMinEntries, kMaxEntries)));

#if USING(CH_CONSOLE)
  m_clearCommand = chMakeUnique<ConsoleCommand>(
      "clear", "", "Clears the lines of the console it is typed in.",
      [this](const ConsoleArguments&) { clearLog(); });
#endif // USING(CH_CONSOLE)
  CH_LOG_DEBUG(OutputLogUILog, "Creating OutputLogUI instance.");
}

/*
 */
OutputLogUI::~OutputLogUI()
{
  Logger::disconnectLogListener(m_logWrittenEvent);
}

/*
 */
void
OutputLogUI::renderOutputLogUI()
{
  const uint32 maxEntries =
      static_cast<uint32>(Math::clamp(g_cvarMaxEntries.get(), kMinEntries, kMaxEntries));
  if (maxEntries != m_maxLogEntries) {
    setMaxLogEntries(maxEntries);
  }
  // Flushed even while hidden so the queue does not keep growing.
  flushPendingEntries();

#if USING(CH_CONSOLE)
  // The backquote takes the user to the command line, unless the game has the keyboard.
  const bool bGameHasInput =
      InputManager::isStarted() && InputManager::instance().isGameInputEnabled();
  if (!bGameHasInput && !ImGui::GetIO().WantTextInput &&
      ImGui::IsKeyPressed(ImGuiKey_GraveAccent, false)) {
    m_isVisible = true;
    m_bFocusCommand = true;
    ImGui::SetWindowFocus("###OutputLog");
  }
#endif // USING(CH_CONSOLE)

  if (!m_isVisible) {
    return;
  }

  if (!ImGui::Begin(ICON_FA_TERMINAL "  Output Log###OutputLog", &m_isVisible)) {
    ImGui::End();
    return;
  }

  if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    m_unseenErrors = 0;
    m_unseenWarnings = 0;
  }

  handleShortcuts();
  renderToolbar();
  renderLogEntries();

  ImGui::End();
}

/*
 */
void
OutputLogUI::showProblems()
{
  m_isVisible = true;
  m_unseenErrors = 0;
  m_unseenWarnings = 0;
  const uint32 problemBits = kErrorBits | getLevelBit(LogVerbosity::Warning);
  if (m_levelMask != problemBits) {
    m_levelMask = problemBits;
    onFilterChanged();
    saveFilters();
  }
  m_needsScrollToBottom = true;
  ImGui::SetWindowFocus("###OutputLog");
}

/*
 */
void
OutputLogUI::handleShortcuts()
{
  const ImGuiIO& io = ImGui::GetIO();
  if (!io.KeyCtrl || !ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
    return;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_F, false)) {
    m_bFocusSearch = true;
  }
  else if (ImGui::IsKeyPressed(ImGuiKey_L, false) && !io.WantTextInput) {
    clearLog();
  }
}

/*
 */
void
OutputLogUI::renderToolbar()
{
  const uint32 errorCount = m_levelCounts[static_cast<SIZE_T>(LogVerbosity::Fatal)] +
                            m_levelCounts[static_cast<SIZE_T>(LogVerbosity::Error)];
  renderLevelButton(ICON_FA_TIMES_CIRCLE, kErrorBits, errorCount,
                    getVerbosityColor(LogVerbosity::Fatal), "Errors");
  ImGui::SameLine();
  renderLevelButton(ICON_FA_EXCLAMATION_TRIANGLE, getLevelBit(LogVerbosity::Warning),
                    m_levelCounts[static_cast<SIZE_T>(LogVerbosity::Warning)],
                    getVerbosityColor(LogVerbosity::Warning), "Warnings");
  ImGui::SameLine();
  renderLevelButton(ICON_FA_INFO_CIRCLE, getLevelBit(LogVerbosity::Info),
                    m_levelCounts[static_cast<SIZE_T>(LogVerbosity::Info)],
                    getVerbosityColor(LogVerbosity::Info), "Info");
  ImGui::SameLine();
  renderLevelButton(ICON_FA_BUG, getLevelBit(LogVerbosity::Debug),
                    m_levelCounts[static_cast<SIZE_T>(LogVerbosity::Debug)],
                    getVerbosityColor(LogVerbosity::Debug), "Debug");

  const ImGuiStyle& style = ImGui::GetStyle();
  ImGui::SameLine(0.0f, style.ItemSpacing.x * 3.0f);
  renderCategoryFilter();

  // The search takes what the buttons on the right leave.
  ImGui::SameLine();
  const float rightWidth = getButtonWidth(ICON_FA_TRASH_ALT) + getButtonWidth(ICON_FA_COG) +
                           style.ItemSpacing.x * 2.0f;
  ImGui::SetNextItemWidth(
      Math::max(ImGui::GetContentRegionAvail().x - rightWidth, ImGui::GetFontSize() * 6.0f));
  if (m_bFocusSearch) {
    ImGui::SetKeyboardFocusHere();
    m_bFocusSearch = false;
  }
  if (ImGui::InputTextWithHint("##search", ICON_FA_SEARCH "  Search (Ctrl+F)", m_searchBuffer,
                               sizeof(m_searchBuffer), ImGuiInputTextFlags_EscapeClearsAll)) {
    onFilterChanged();
  }
  ImGui::SetItemTooltip("Messages and categories that contain the text; Esc clears it.");

  ImGui::SameLine();
  if (ImGui::Button(ICON_FA_TRASH_ALT)) {
    clearLog();
  }
  ImGui::SetItemTooltip("Clear (Ctrl+L)");

  ImGui::SameLine();
  renderSettings();
}

/*
 */
void
OutputLogUI::renderLevelButton(const ANSICHAR* icon,
                               uint32 levelBits,
                               uint32 count,
                               const ImVec4& color,
                               const ANSICHAR* tooltip)
{
  const bool bShown = (m_levelMask & levelBits) == levelBits;

  ANSICHAR number[StringUtils::MAX_INTEGER_CHARS];
  ANSICHAR label[48];
  SIZE_T used = 0;
  appendText(label, used, icon);
  appendText(label, used, " ");
  appendText(label, used, StringUtils::toChars(number, count));
  appendText(label, used, "##");
  appendText(label, used, tooltip);

  // Shown levels look like buttons in their color; hidden ones fade into the bar.
  if (!bShown) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  }
  ImGui::PushStyleColor(ImGuiCol_Text, bShown && count > 0
                                           ? color
                                           : ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
  if (ImGui::Button(label)) {
    if (bShown) {
      m_levelMask &= ~levelBits;
    }
    else {
      m_levelMask |= levelBits;
    }
    onFilterChanged();
    saveFilters();
  }
  ImGui::PopStyleColor(bShown ? 1 : 2);
  ImGui::SetItemTooltip("%s: %s", tooltip, bShown ? "shown, click to hide" : "hidden");
}

/*
 */
void
OutputLogUI::renderCategoryFilter()
{
  const bool bAnyHidden = !m_hiddenCategories.empty();
  ANSICHAR label[64];
  SIZE_T used = 0;
  appendText(label, used, ICON_FA_TAGS "  Categories");
  if (bAnyHidden) {
    ANSICHAR number[StringUtils::MAX_INTEGER_CHARS];
    appendText(label, used, " (");
    appendText(label, used,
               StringUtils::toChars(number, static_cast<uint32>(m_hiddenCategories.size())));
    appendText(label, used, " hidden)");
  }
  appendText(label, used, "##Categories");

  if (bAnyHidden) {
    ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
  }
  if (ImGui::Button(label)) {
    ImGui::OpenPopup("CategoryFilter");
  }
  if (bAnyHidden) {
    ImGui::PopStyleColor();
  }

  if (!ImGui::BeginPopup("CategoryFilter")) {
    return;
  }
  const float fontSize = ImGui::GetFontSize();
  if (ImGui::IsWindowAppearing()) {
    ImGui::SetKeyboardFocusHere();
  }
  ImGui::SetNextItemWidth(fontSize * 16.0f);
  ImGui::InputTextWithHint("##CategorySearch", ICON_FA_SEARCH "  Find a category",
                           m_categorySearch, sizeof(m_categorySearch),
                           ImGuiInputTextFlags_EscapeClearsAll);
  if (ImGui::SmallButton("Show All")) {
    m_hiddenCategories.clear();
    onFilterChanged();
    saveFilters();
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Hide All")) {
    for (const auto& [category, count] : m_categoryCounts) {
      m_hiddenCategories.insert(category);
    }
    onFilterChanged();
    saveFilters();
  }
  ImGui::Separator();

  const float listHeight = Math::min(static_cast<float>(m_categoryCounts.size()) *
                                         ImGui::GetFrameHeightWithSpacing(),
                                     fontSize * 20.0f);
  ImGui::BeginChild("CategoryList", ImVec2(fontSize * 16.0f, listHeight));
  for (const auto& [category, count] : m_categoryCounts) {
    if (!StringUtils::containsIgnoreCase(category, m_categorySearch)) {
      continue;
    }
    bool bShown = m_hiddenCategories.find(category) == m_hiddenCategories.end();
    if (ImGui::Checkbox(category.c_str(), &bShown)) {
      setCategoryHidden(category, !bShown);
    }
    ImGui::SameLine(fontSize * 13.0f);
    ImGui::TextDisabled("%u", count);
  }
  ImGui::EndChild();
  ImGui::EndPopup();
}

/*
 */
void
OutputLogUI::renderSettings()
{
  if (ImGui::Button(ICON_FA_COG "##LogSettings")) {
    ImGui::OpenPopup("LogSettings");
  }
  ImGui::SetItemTooltip("Output Log settings");
  if (!ImGui::BeginPopup("LogSettings")) {
    return;
  }

  if (ImGui::Checkbox("Collapse repeated messages", &m_bCollapse)) {
    g_cvarCollapse.set(m_bCollapse, ConsoleVariableSource::Console);
    saveSetting("OutputLogCollapse", m_bCollapse ? "true" : "false");
    onFilterChanged();
  }
  ImGui::SetItemTooltip("%s", g_cvarCollapse.getHelp().c_str());

  int32 maxEntries = static_cast<int32>(m_maxLogEntries);
  ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
  if (ImGui::DragInt("Kept entries", &maxEntries, 100.0f, kMinEntries, kMaxEntries, "%d",
                     ImGuiSliderFlags_AlwaysClamp)) {
    g_cvarMaxEntries.set(maxEntries, ConsoleVariableSource::Console);
  }
  ImGui::SetItemTooltip("%s", g_cvarMaxEntries.getHelp().c_str());
  if (ImGui::IsItemDeactivatedAfterEdit()) {
    ANSICHAR buffer[StringUtils::MAX_INTEGER_CHARS];
    saveSetting("OutputLogMaxEntries", StringUtils::toChars(buffer, g_cvarMaxEntries.get()));
  }

  ImGui::Separator();
  if (ImGui::MenuItem(ICON_FA_FILE_ALT "  Open Log File")) {
    UIHelpers::openFileInSystem(Path(Logger::instance().getLogFilePath()));
  }
  if (ImGui::MenuItem(ICON_FA_FILTER "  Reset Filters")) {
    m_levelMask = kAllLevels;
    m_hiddenCategories.clear();
    m_searchBuffer[0] = '\0';
    onFilterChanged();
    saveFilters();
  }
  ImGui::Separator();
  ImGui::TextDisabled("Right click the column headers to show or hide columns.");
  ImGui::EndPopup();
}

/*
 */
void
OutputLogUI::setCategoryHidden(const String& category, bool bHidden)
{
  if (bHidden) {
    m_hiddenCategories.insert(category);
  }
  else {
    m_hiddenCategories.erase(category);
  }
  onFilterChanged();
  saveFilters();
}

/*
 */
void
OutputLogUI::onFilterChanged()
{
  m_needsFilterUpdate = true;
  m_needsScrollToBottom = true;
}

/*
 */
void
OutputLogUI::saveFilters() const
{
  g_cvarLevels.set(static_cast<int32>(m_levelMask), ConsoleVariableSource::Console);
  ANSICHAR buffer[StringUtils::MAX_INTEGER_CHARS];
  saveSetting("OutputLogLevels", StringUtils::toChars(buffer, g_cvarLevels.get()));

  const Vector<String> hidden(m_hiddenCategories.begin(), m_hiddenCategories.end());
  g_cvarHiddenCategories.set(StringUtils::join(hidden, ","), ConsoleVariableSource::Console);
  saveSetting("OutputLogHiddenCategories", g_cvarHiddenCategories.get());
}

/*
 */
void
OutputLogUI::renderLogEntries()
{
  if (m_needsFilterUpdate) {
    rebuildRows();
  }

  const bool hasSelection = NO_SELECTION != m_selectedSequence;
  const float detailHeight =
      hasSelection ? ImGui::GetTextLineHeightWithSpacing() * 8.0f : 0.0f;
#if USING(CH_CONSOLE)
  const float commandHeight = ImGui::GetFrameHeightWithSpacing();
#else
  const float commandHeight = 0.0f;
#endif // USING(CH_CONSOLE)

  const float fontSize = ImGui::GetFontSize();
  const float cellPadding = ImGui::GetStyle().CellPadding.x * 2.0f;
  if (ImGui::BeginTable("LogEntries", 5,
                        ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg |
                            ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersV |
                            ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable |
                            ImGuiTableFlags_Hideable,
                        ImVec2(0.0f, -(detailHeight + commandHeight)))) {
    ImGui::TableSetupColumn("##Level",
                            ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_NoHide,
                            fontSize * 1.4f);
    ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed,
                            ImGui::CalcTextSize("00:00:00.000").x + cellPadding);
    ImGui::TableSetupColumn("Category", ImGuiTableColumnFlags_WidthFixed, fontSize * 8.0f);
    ImGui::TableSetupColumn("Message",
                            ImGuiTableColumnFlags_WidthStretch | ImGuiTableColumnFlags_NoHide);
    ImGui::TableSetupColumn("Source",
                            ImGuiTableColumnFlags_WidthFixed | ImGuiTableColumnFlags_DefaultHide,
                            fontSize * 10.0f);
    ImGui::TableSetupScrollFreeze(0, 1);
    ImGui::TableHeadersRow();

    // Only the visible rows are drawn. The clipper needs every row to have the same
    // height, which is why each row shows the first line of its message.
    ImGuiListClipper clipper;
    clipper.Begin(static_cast<int32>(m_rows.size()));
    while (clipper.Step()) {
      for (int32 row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
        renderLogEntryRow(m_rows[row]);
      }
    }

    // Follows new rows while the view is at the bottom, so scrolling up to read stops it.
    const bool bAtBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f;
    if (m_needsScrollToBottom || (bAtBottom && m_bRowsAdded)) {
      ImGui::SetScrollHereY(1.0f);
      m_needsScrollToBottom = false;
      m_unseenRows = 0;
    }
    m_bAtBottom = bAtBottom;
    if (bAtBottom) {
      m_unseenRows = 0;
    }
    m_bRowsAdded = false;

    ImGui::EndTable();
    renderJumpToLatest(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
  }

  if (hasSelection) {
    renderSelectedEntry();
  }
#if USING(CH_CONSOLE)
  renderCommandLine();
#endif // USING(CH_CONSOLE)
}

/*
 */
void
OutputLogUI::renderLogEntryRow(const LogRow& row)
{
  const LogBufferEntry& entry = getEntry(row.sequence);

  ImGui::TableNextRow();

  const ImVec4 color = getVerbosityColor(entry.verbosity);
  if (isProblem(entry.verbosity)) {
    ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0,
                           ImGui::ColorConvertFloat4ToU32(
                               ImVec4(color.x, color.y, color.z, 0.18f)));
  }

  ImGui::TableSetColumnIndex(0);
  ImGui::PushID(static_cast<int32>(row.sequence));
  ImGui::PushStyleColor(ImGuiCol_Text, color);
  const bool isSelected = row.sequence == m_selectedSequence;
  if (ImGui::Selectable(getVerbosityIcon(entry.verbosity), isSelected,
                        ImGuiSelectableFlags_SpanAllColumns)) {
    m_selectedSequence = isSelected ? NO_SELECTION : row.sequence;
  }
  ImGui::PopStyleColor();
  const bool isRowHovered = ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip);
  if (ImGui::BeginPopupContextItem("RowContext")) {
    renderRowContextMenu(entry);
    ImGui::EndPopup();
  }
  ImGui::PopID();

  if (ImGui::TableSetColumnIndex(1)) {
    ImGui::TextUnformatted(getTimeOfDay(entry.timestamp));
  }

  if (ImGui::TableSetColumnIndex(2)) {
    ImGui::TextUnformatted(entry.category.data(),
                           entry.category.data() + entry.category.size());
  }

  ImGui::TableSetColumnIndex(3);
  if (row.count > 1) {
    ImGui::TextDisabled("%u" ICON_FA_TIMES, row.count);
    ImGui::SameLine();
  }
  const StringView message = entry.message;
  const SIZE_T lineEnd = message.find('\n');
  const StringView firstLine = message.substr(0, lineEnd);
  uint32 extraLines = 0;
  if (StringView::npos != lineEnd) {
    for (SIZE_T i = lineEnd; i < message.size(); ++i) {
      extraLines += message[i] == '\n' ? 1 : 0;
    }
  }
  const bool isCut = extraLines > 0 ||
                     ImGui::CalcTextSize(firstLine.data(),
                                         firstLine.data() + firstLine.size()).x >
                         ImGui::GetContentRegionAvail().x;
  ImGui::TextUnformatted(firstLine.data(), firstLine.data() + firstLine.size());
  if (extraLines > 0) {
    ImGui::SameLine();
    ImGui::TextDisabled("(+%u lines)", extraLines);
  }

  if (ImGui::TableSetColumnIndex(4) && !entry.sourceFile.empty()) {
    ImGui::Text("%s:%d", entry.sourceFile.c_str(), entry.sourceLine);
  }

  if (isRowHovered && isCut && ImGui::BeginTooltip()) {
    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 60.0f);
    ImGui::TextUnformatted(message.data(), message.data() + message.size());
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
  }
}

/*
 */
void
OutputLogUI::renderRowContextMenu(const LogBufferEntry& entry)
{
  if (ImGui::MenuItem(ICON_FA_COPY "  Copy Message")) {
    ImGui::SetClipboardText(entry.message.c_str());
  }
  if (ImGui::MenuItem(ICON_FA_COPY "  Copy Line")) {
    ImGui::SetClipboardText(makeEntryLine(entry).c_str());
  }
  ImGui::SetItemTooltip("Time, level, category, message and source.");

  ImGui::Separator();
  const String hideLabel = StringUtils::format("Hide \"{0}\"", entry.category);
  if (ImGui::MenuItem(hideLabel.c_str())) {
    setCategoryHidden(entry.category, true);
  }
  const String onlyLabel = StringUtils::format("Show Only \"{0}\"", entry.category);
  if (ImGui::MenuItem(onlyLabel.c_str())) {
    m_hiddenCategories.clear();
    for (const auto& [category, count] : m_categoryCounts) {
      if (category != entry.category) {
        m_hiddenCategories.insert(category);
      }
    }
    onFilterChanged();
    saveFilters();
  }
  if (ImGui::MenuItem("Show All Categories", nullptr, false, !m_hiddenCategories.empty())) {
    m_hiddenCategories.clear();
    onFilterChanged();
    saveFilters();
  }
}

/*
 */
void
OutputLogUI::renderJumpToLatest(const ImVec2& tableMin, const ImVec2& tableMax)
{
  if (m_bAtBottom || m_unseenRows == 0) {
    return;
  }

  ANSICHAR number[StringUtils::MAX_INTEGER_CHARS];
  ANSICHAR label[48];
  SIZE_T used = 0;
  appendText(label, used, ICON_FA_ARROW_DOWN "  ");
  appendText(label, used, StringUtils::toChars(number, m_unseenRows));
  appendText(label, used, " new##JumpToLatest");

  // Drawn over the table's bottom right corner, then the layout goes on where it was.
  const ImVec2 cursor = ImGui::GetCursorScreenPos();
  const ImGuiStyle& style = ImGui::GetStyle();
  ImGui::SetCursorScreenPos(ImVec2(
      Math::max(tableMin.x,
                tableMax.x - getButtonWidth(label) - style.ScrollbarSize - style.ItemSpacing.x),
      tableMax.y - ImGui::GetFrameHeight() - style.ItemSpacing.y));
  ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive));
  if (ImGui::Button(label)) {
    m_needsScrollToBottom = true;
  }
  ImGui::PopStyleColor();
  ImGui::SetItemTooltip("Go to the latest entry and follow new ones");
  ImGui::SetCursorScreenPos(cursor);
}

/*
 */
void
OutputLogUI::renderSelectedEntry()
{
  const LogBufferEntry& entry = getEntry(m_selectedSequence);

  ImGui::TextColored(getVerbosityColor(entry.verbosity), "%s",
                     getVerbosityIcon(entry.verbosity));
  ImGui::SameLine();
  ImGui::TextUnformatted(entry.timestamp);
  ImGui::SameLine();
  ImGui::TextUnformatted(entry.category.data(),
                         entry.category.data() + entry.category.size());
  if (!entry.sourceFile.empty()) {
    ImGui::SameLine();
    ImGui::Text("%s:%d", entry.sourceFile.c_str(), entry.sourceLine);
  }

  ImGui::SameLine();
  if (ImGui::SmallButton("Copy Message")) {
    ImGui::SetClipboardText(entry.message.c_str());
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Copy Line")) {
    ImGui::SetClipboardText(makeEntryLine(entry).c_str());
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Close")) {
    m_selectedSequence = NO_SELECTION;
  }

#if USING(CH_CONSOLE)
  // Room for the command line under it.
  const float childHeight = -ImGui::GetFrameHeightWithSpacing();
#else
  const float childHeight = 0.0f;
#endif // USING(CH_CONSOLE)
  if (ImGui::BeginChild("SelectedLogEntry", ImVec2(0.0f, childHeight),
                        ImGuiChildFlags_Borders)) {
    if (!entry.sourceFunctionName.empty()) {
      ImGui::TextDisabled("%s", entry.sourceFunctionName.c_str());
    }
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(entry.message.data(), entry.message.data() + entry.message.size());
    ImGui::PopTextWrapPos();
  }
  ImGui::EndChild();
}

/*
 */
void
OutputLogUI::addLogEntry(const SPtr<const LogBufferEntry>& entry)
{
  LockGuard<Mutex> lock(m_pendingMutex);
  m_pendingEntries.push_back(entry);
}

/*
 */
void
OutputLogUI::flushPendingEntries()
{
  // Swapping keeps the lock short and lets both vectors reuse their memory.
  {
    LockGuard<Mutex> lock(m_pendingMutex);
    m_pendingEntries.swap(m_flushEntries);
  }

  if (m_flushEntries.empty()) {
    return;
  }

  for (SPtr<const LogBufferEntry>& entry : m_flushEntries) {
    countEntry(*entry, true);
    const uint64 sequence = m_nextSequence;
    pushEntry(std::move(entry));

    // Only the new entry is checked; a full rebuild happens when the filter changes.
    if (!m_needsFilterUpdate && passesFilter(getEntry(sequence))) {
      const SIZE_T rowCount = m_rows.size();
      addRow(sequence);
      if (m_rows.size() > rowCount) {
        m_bRowsAdded = true;
        if (!m_bAtBottom) {
          ++m_unseenRows;
        }
      }
    }
  }
  m_flushEntries.clear();

  dropRemovedEntries();
}

/*
 */
void
OutputLogUI::pushEntry(SPtr<const LogBufferEntry> entry)
{
  if (m_entries.size() < m_maxLogEntries) {
    m_entries.push_back(std::move(entry));
  }
  else {
    countEntry(*m_entries[m_oldestIndex], false);
    m_entries[m_oldestIndex] = std::move(entry);
    ++m_oldestIndex;
    if (m_oldestIndex == m_entries.size()) {
      m_oldestIndex = 0;
    }
    ++m_oldestSequence;
  }
  ++m_nextSequence;
}

/*
 * Categories stay listed at zero, so one hidden in the menu can still be shown again.
 */
void
OutputLogUI::countEntry(const LogBufferEntry& entry, bool bAdded)
{
  const SIZE_T level = static_cast<SIZE_T>(entry.verbosity);
  if (bAdded) {
    if (level < LEVEL_COUNT) {
      ++m_levelCounts[level];
    }
    if ((getLevelBit(entry.verbosity) & kErrorBits) != 0) {
      ++m_unseenErrors;
    }
    else if (entry.verbosity == LogVerbosity::Warning) {
      ++m_unseenWarnings;
    }
    ++m_categoryCounts[entry.category];
    return;
  }

  if (level < LEVEL_COUNT && m_levelCounts[level] > 0) {
    --m_levelCounts[level];
  }
  const auto found = m_categoryCounts.find(entry.category);
  if (found != m_categoryCounts.end() && found->second > 0) {
    --found->second;
  }
}

/*
 */
const LogBufferEntry&
OutputLogUI::getEntry(uint64 sequence) const
{
  CH_ASSERT(sequence >= m_oldestSequence && sequence < m_nextSequence);
  SIZE_T index = m_oldestIndex + static_cast<SIZE_T>(sequence - m_oldestSequence);
  if (index >= m_entries.size()) {
    index -= m_entries.size();
  }
  return *m_entries[index];
}

/*
 */
bool
OutputLogUI::passesFilter(const LogBufferEntry& entry) const
{
  if ((m_levelMask & getLevelBit(entry.verbosity)) == 0) {
    return false;
  }
  if (!m_hiddenCategories.empty() &&
      m_hiddenCategories.find(entry.category) != m_hiddenCategories.end()) {
    return false;
  }
  return m_searchBuffer[0] == '\0' ||
         StringUtils::containsIgnoreCase(entry.message, m_searchBuffer) ||
         StringUtils::containsIgnoreCase(entry.category, m_searchBuffer);
}

/*
 * A hash collision between different messages only gives the new one its own row.
 */
void
OutputLogUI::addRow(uint64 sequence)
{
  if (!m_bCollapse) {
    m_rows.push_back({.sequence = sequence, .count = 1});
    return;
  }

  const LogBufferEntry& entry = getEntry(sequence);
  const uint64 hash = hashGroup(entry);
  const auto found = m_groupRows.find(hash);
  if (found != m_groupRows.end()) {
    LogRow& row = m_rows[found->second];
    const LogBufferEntry& first = getEntry(row.sequence);
    if (first.verbosity == entry.verbosity && first.category == entry.category &&
        first.message == entry.message) {
      ++row.count;
      return;
    }
  }
  else {
    m_groupRows.emplace(hash, static_cast<uint32>(m_rows.size()));
  }
  m_rows.push_back({.sequence = sequence, .count = 1});
}

/*
 */
void
OutputLogUI::rebuildRows()
{
  m_rows.clear();
  m_groupRows.clear();
  for (uint64 sequence = m_oldestSequence; sequence < m_nextSequence; ++sequence) {
    if (passesFilter(getEntry(sequence))) {
      addRow(sequence);
    }
  }
  m_needsFilterUpdate = false;
}

/*
 * Collapsed rows are found by their place, which erasing the first ones changes, so they are
 * built again instead; that only happens while the log is full.
 */
void
OutputLogUI::dropRemovedEntries()
{
  if (!m_rows.empty() && m_rows.front().sequence < m_oldestSequence) {
    if (m_bCollapse) {
      m_needsFilterUpdate = true;
    }
    else {
      SIZE_T firstKept = 0;
      while (firstKept < m_rows.size() && m_rows[firstKept].sequence < m_oldestSequence) {
        ++firstKept;
      }
      m_rows.erase(m_rows.begin(), m_rows.begin() + firstKept);
    }
  }

  if (NO_SELECTION != m_selectedSequence && m_selectedSequence < m_oldestSequence) {
    m_selectedSequence = NO_SELECTION;
  }
}

/*
 * Hidden categories stay hidden, so a noisy one does not come back after a clear.
 */
void
OutputLogUI::clearLog()
{
  CH_LOG_DEBUG(OutputLogUILog, "Log cleared.");

  m_entries.clear();
  m_oldestIndex = 0;
  m_oldestSequence = m_nextSequence;
  m_levelCounts = {};
  m_categoryCounts.clear();
  m_unseenErrors = 0;
  m_unseenWarnings = 0;
  m_rows.clear();
  m_groupRows.clear();
  m_selectedSequence = NO_SELECTION;
  m_unseenRows = 0;
  m_needsFilterUpdate = true;
}

/*
 */
void
OutputLogUI::setMaxLogEntries(uint32 maxEntries)
{
  maxEntries = Math::max<uint32>(maxEntries, 1);

  // Puts the entries back in order, so the ring starts at index 0 again.
  Algorithm::rotateToFront(m_entries, m_oldestIndex);
  m_oldestIndex = 0;

  if (m_entries.size() > maxEntries) {
    const SIZE_T toRemove = m_entries.size() - maxEntries;
    for (SIZE_T i = 0; i < toRemove; ++i) {
      countEntry(*m_entries[i], false);
    }
    m_entries.erase(m_entries.begin(), m_entries.begin() + toRemove);
    m_oldestSequence += toRemove;
  }

  m_maxLogEntries = maxEntries;
  m_entries.reserve(maxEntries);
  m_rows.reserve(maxEntries);
  dropRemovedEntries();
}

#if USING(CH_CONSOLE)
namespace {
NODISCARD constexpr ANSICHAR
toLowerAscii(const ANSICHAR character) noexcept
{
  return character >= 'A' && character <= 'Z'
             ? static_cast<ANSICHAR>(character - 'A' + 'a')
             : character;
}
} // namespace

/*
 */
void
OutputLogUI::renderCommandLine()
{
  if (m_bFocusCommand) {
    ImGui::SetKeyboardFocusHere();
    m_bFocusCommand = false;
  }
  ImGui::SetNextItemWidth(-FLT_MIN);
  const ImGuiInputTextFlags flags =
      ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_EscapeClearsAll |
      ImGuiInputTextFlags_CallbackHistory | ImGuiInputTextFlags_CallbackCompletion |
      ImGuiInputTextFlags_CallbackEdit | ImGuiInputTextFlags_CallbackCharFilter;
  const bool bEntered = ImGui::InputTextWithHint(
      "##ConsoleCommand", ICON_FA_CHEVRON_RIGHT "  Command: help, find <text>, or a setting",
      m_commandBuffer, sizeof(m_commandBuffer), flags, &OutputLogUI::onCommandInput, this);
  const bool bActive = ImGui::IsItemActive();
  const ImVec2 fieldPosition = ImGui::GetItemRectMin();

  if (bEntered) {
    if (m_commandBuffer[0] != '\0') {
      Console::execute(m_commandBuffer);
      m_commandBuffer[0] = '\0';
      m_historyIndex = NO_HISTORY;
      m_needsScrollToBottom = true;
    }
    // Enter leaves the field; the user keeps typing commands.
    ImGui::SetKeyboardFocusHere(-1);
  }

  if (bActive && m_commandBuffer[0] != '\0') {
    updateSuggestions();
    renderSuggestions(fieldPosition);
  }
}

/*
 */
void
OutputLogUI::updateSuggestions()
{
  const StringView text = m_commandBuffer;
  if (m_suggestionsFor == text) {
    return;
  }
  m_suggestionsFor = text;
  m_suggestions.clear();
  m_suggestionCount = 0;

  const SIZE_T space = text.find_first_of(" \t");
  if (space != StringView::npos) {
    // A name is typed: tell what it takes.
    const StringView name = text.substr(0, space);
    if (const ConsoleCommand* command = Console::findCommand(name)) {
      m_suggestions.push_back({.name = command->getName(),
                               .detail = command->getUsage() + "  " + command->getHelp()});
    }
    else if (const IConsoleVariable* variable = ConsoleVariables::find(name)) {
      m_suggestions.push_back({.name = variable->getName(),
                               .detail = "= " + variable->toString() + "  " +
                                         variable->getHelp()});
    }
    m_suggestionCount = m_suggestions.size();
    return;
  }

  Console::complete(text, m_completionNames);
  m_suggestionCount = m_completionNames.size();
  const SIZE_T shown = Math::min(m_completionNames.size(), MAX_SHOWN_SUGGESTIONS);
  for (SIZE_T i = 0; i < shown; ++i) {
    const String& name = m_completionNames[i];
    if (const ConsoleCommand* command = Console::findCommand(name)) {
      m_suggestions.push_back({.name = name, .detail = command->getUsage()});
    }
    else if (const IConsoleVariable* variable = ConsoleVariables::find(name)) {
      m_suggestions.push_back({.name = name, .detail = "= " + variable->toString()});
    }
  }
}

/*
 */
void
OutputLogUI::renderSuggestions(const ImVec2& fieldPosition) const
{
  if (m_suggestions.empty()) {
    return;
  }
  // Above the field, which sits at the bottom of the panel.
  ImGui::SetNextWindowPos(fieldPosition, ImGuiCond_Always, ImVec2(0.0f, 1.0f));
  if (!ImGui::BeginTooltip()) {
    return;
  }
  for (const Suggestion& suggestion : m_suggestions) {
    ImGui::TextUnformatted(suggestion.name.c_str());
    if (!suggestion.detail.empty()) {
      ImGui::SameLine();
      ImGui::TextDisabled("%s", suggestion.detail.c_str());
    }
  }
  if (m_suggestionCount > m_suggestions.size()) {
    ImGui::TextDisabled("%d more; type more of the name.",
                        static_cast<int32>(m_suggestionCount - m_suggestions.size()));
  }
  else if (m_suggestionCount > 1) {
    ImGui::TextDisabled("Tab completes what they share.");
  }
  ImGui::EndTooltip();
}

/*
 */
int32
OutputLogUI::onCommandInput(ImGuiInputTextCallbackData* data)
{
  OutputLogUI& self = *static_cast<OutputLogUI*>(data->UserData);
  const auto replaceText = [data](StringView text) {
    data->DeleteChars(0, data->BufTextLen);
    data->InsertChars(0, text.data(), text.data() + text.size());
  };

  switch (data->EventFlag) {
    case ImGuiInputTextFlags_CallbackCharFilter:
      // The backquote opens the command line; it never belongs in a command.
      return data->EventChar == '`' ? 1 : 0;

    case ImGuiInputTextFlags_CallbackEdit:
      // Typing leaves the history.
      self.m_historyIndex = NO_HISTORY;
      return 0;

    case ImGuiInputTextFlags_CallbackHistory: {
      const Vector<String>& history = Console::getHistory();
      if (history.empty()) {
        return 0;
      }
      const int32 last = static_cast<int32>(history.size()) - 1;
      if (data->EventKey == ImGuiKey_UpArrow) {
        self.m_historyIndex =
            self.m_historyIndex == NO_HISTORY ? last : Math::max(self.m_historyIndex - 1, 0);
      }
      else if (data->EventKey == ImGuiKey_DownArrow) {
        if (self.m_historyIndex == NO_HISTORY) {
          return 0;
        }
        ++self.m_historyIndex;
        if (self.m_historyIndex > last) {
          self.m_historyIndex = NO_HISTORY;
        }
      }
      replaceText(self.m_historyIndex == NO_HISTORY
                      ? StringView()
                      : StringView(history[static_cast<SIZE_T>(self.m_historyIndex)]));
      return 0;
    }

    case ImGuiInputTextFlags_CallbackCompletion: {
      const StringView text(data->Buf, static_cast<SIZE_T>(data->BufTextLen));
      // Only the name is completed.
      if (text.empty() || text.find_first_of(" \t") != StringView::npos) {
        return 0;
      }
      Console::complete(text, self.m_completionNames);
      const Vector<String>& names = self.m_completionNames;
      if (names.empty()) {
        return 0;
      }
      if (names.size() == 1) {
        replaceText(names[0] + " ");
        return 0;
      }
      // What every match starts with, ignoring case, written as the first match writes it.
      SIZE_T shared = names[0].size();
      for (const String& name : names) {
        SIZE_T length = 0;
        while (length < shared && length < name.size() &&
               toLowerAscii(name[length]) == toLowerAscii(names[0][length])) {
          ++length;
        }
        shared = length;
      }
      if (shared > text.size()) {
        replaceText(StringView(names[0]).substr(0, shared));
      }
      return 0;
    }

    default:
      return 0;
  }
}
#endif // USING(CH_CONSOLE)

} // namespace chEngineSDK
