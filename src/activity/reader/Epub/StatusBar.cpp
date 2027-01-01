/**
 * @file StatusBar.cpp
 * @brief Definitions for StatusBar.
 */

#include "StatusBar.h"

#include <HalGPIO.h>

#include <cstdio>

#include "system/Fonts.h"
#include "system/ScreenComponents.h"

extern HalGPIO gpio;

constexpr StatusBarItem StatusBar::kFullBarStyles[4];

static const int STATUS_BAR_LEFT = 0;
static const int STATUS_BAR_MIDDLE = 1;
static const int STATUS_BAR_RIGHT = 2;
static constexpr int kFullProgressBarThickness = 4;
static constexpr int kFullProgressBarWithPercentReserve = 12;
static constexpr int kFullPageBarsHeight = 5;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
static constexpr int kCombinedStatusBarGap = 5;
static constexpr int kStatusSectionGap = 10;
static constexpr int kMainBarFullGap = 5;
#else
static constexpr int kCombinedStatusBarGap = 2;
static constexpr int kStatusSectionGap = 0;
static constexpr int kMainBarFullGap = 2;
#endif
static constexpr int kMainBarMargin = 5;
static constexpr int kMainBarTopGap = 2;
static constexpr int kMainBarCombinedTopGap = 1;
static constexpr int kMainBarExtraPaddingMaxScreenMargin = 5;
static constexpr int kMainBarProgressMarginTop = 10;
static constexpr int kMetalioFullPercentExtraGap = 10;

/**
 * @brief Constructs a new StatusBar
 * @param renderer Reference to the graphics renderer
 * @param epub Reference to the EPUB document
 * @param settings Reference to the book settings
 */
StatusBar::StatusBar(GfxRenderer& renderer, const Epub& epub, const BookSettings& settings,
                     const EpubReadingStats* readingStats)
    : m_renderer(renderer), m_epub(epub), m_settings(settings), m_readingStats(readingStats), m_visible(true) {}

bool StatusBar::hasFullBarContent(const BookSettings& settings) {
  return static_cast<StatusBarItem>(settings.statusBarFullStyle) != StatusBarItem::NONE;
}

int StatusBar::reservedFullBarHeight(const BookSettings& settings) {
  switch (static_cast<StatusBarItem>(settings.statusBarFullStyle)) {
    case StatusBarItem::PROGRESS_BAR:
      return kFullProgressBarThickness;
    case StatusBarItem::PROGRESS_BAR_WITH_PERCENT:
      return kFullProgressBarWithPercentReserve;
    case StatusBarItem::PAGE_BARS:
      return kFullPageBarsHeight;
    default:
      return 0;
  }
}

int StatusBar::reservedBottomMargin(const GfxRenderer& renderer, const BookSettings& settings) {
  const bool hasMainBar = settings.statusBarLeft.item != StatusBarItem::NONE ||
                          settings.statusBarMiddle.item != StatusBarItem::NONE ||
                          settings.statusBarRight.item != StatusBarItem::NONE;
  const int fullBarHeight = reservedFullBarHeight(settings);
  if (!hasMainBar) {
    return fullBarHeight;
  }

  const bool hasMiddleProgressBar = settings.statusBarMiddle.item == StatusBarItem::PROGRESS_BAR ||
                                    settings.statusBarMiddle.item == StatusBarItem::PROGRESS_BAR_WITH_PERCENT;
  const int mainBarTopGap = settings.marginTop <= kMainBarExtraPaddingMaxScreenMargin
                                ? (fullBarHeight > 0 ? kMainBarCombinedTopGap : kMainBarTopGap)
                                : 0;
  const int mainBarHeight = renderer.text.getLineHeight(systemFontIdForPointSize(8)) + kMainBarMargin + mainBarTopGap;
  const int progressBarHeight = hasMiddleProgressBar ? ScreenComponents::BOOK_PROGRESS_BAR_HEIGHT + kMainBarProgressMarginTop
                                                       : 0;
  int fullBarGap = fullBarHeight > 0 ? kMainBarFullGap : 0;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (static_cast<StatusBarItem>(settings.statusBarFullStyle) == StatusBarItem::PROGRESS_BAR_WITH_PERCENT) {
    fullBarGap += kMetalioFullPercentExtraGap;
  }
#endif
  return mainBarHeight + progressBarHeight + fullBarGap + fullBarHeight;
}

uint32_t StatusBar::layoutSignature(const BookSettings& settings) {
  return static_cast<uint32_t>(settings.statusBarLeft.item) |
         (static_cast<uint32_t>(settings.statusBarMiddle.item) << 8) |
         (static_cast<uint32_t>(settings.statusBarRight.item) << 16) |
         (static_cast<uint32_t>(settings.statusBarFullStyle) << 24);
}

bool StatusBar::LayoutState::changedSinceApplied(const BookSettings& settings) const {
  return StatusBar::layoutSignature(settings) != appliedSignature_;
}

void StatusBar::LayoutState::markApplied(const BookSettings& settings) {
  appliedSignature_ = StatusBar::layoutSignature(settings);
}

/**
 * @brief Renders the complete status bar with three configurable sections, plus the Full bar below
 * it if it has content.
 * @param section Current section being read
 * @param currentSpineIndex Current spine index
 * @param orientedMarginRight Right margin
 * @param orientedMarginBottom Bottom margin
 * @param orientedMarginLeft Left margin
 */
void StatusBar::render(const Section* section, int currentSpineIndex, int orientedMarginRight, int orientedMarginBottom,
                       int orientedMarginLeft) const {
  if (!m_visible || !section || section->pageCount == 0) {
    return;
  }
  (void)orientedMarginBottom;

  const int screenHeight = m_renderer.getScreenHeight();
  const int screenWidth = m_renderer.getScreenWidth();
  const int fullHeight = reservedFullBarHeight(m_settings);
  const int lineHeight = m_renderer.text.getLineHeight(systemFontIdForPointSize(8));
  int textY = screenHeight - lineHeight - kMainBarMargin;
  if (fullHeight > 0) {
    int oT, oR, oB, oL;
    m_renderer.getOrientedViewableTRBL(&oT, &oR, &oB, &oL);
    (void)oT;
    (void)oR;
    (void)oL;
    int mainFullGap = kCombinedStatusBarGap;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    if (static_cast<StatusBarItem>(m_settings.statusBarFullStyle) == StatusBarItem::PROGRESS_BAR_WITH_PERCENT) {
      mainFullGap += kMetalioFullPercentExtraGap;
    }
#endif
    textY = screenHeight - oB - fullHeight - mainFullGap - lineHeight;
  }

  const int availableWidth = screenWidth - orientedMarginLeft - orientedMarginRight;
  const int positions[] = {STATUS_BAR_LEFT, STATUS_BAR_MIDDLE, STATUS_BAR_RIGHT};
  int activePositions[3];
  int activeCount = 0;

  for (const int position : positions) {
    if (getConfig(position).item != StatusBarItem::NONE) {
      activePositions[activeCount++] = position;
    }
  }

  const int sectionGaps = std::max(0, activeCount - 1) * kStatusSectionGap;
  const int sectionsWidth = std::max(0, availableWidth - sectionGaps);
  const int sectionWidth = activeCount > 0 ? sectionsWidth / activeCount : 0;
  for (int index = 0; index < activeCount; ++index) {
    const int sectionStart = orientedMarginLeft + index * (sectionWidth + kStatusSectionGap);
    const int sectionCenter = sectionStart + (sectionWidth / 2);
    renderSection(activePositions[index], sectionStart, sectionCenter, sectionWidth, textY, section, currentSpineIndex);
  }

  if (fullHeight > 0) {
    renderFullBar(fullHeight, section, currentSpineIndex, orientedMarginRight, orientedMarginLeft);
  }
}

/**
 * @brief Renders the Full bar hugging the very bottom edge of the screen, full edge-to-edge width.
 */
void StatusBar::renderFullBar(const int barHeight, const Section* section, const int currentSpineIndex,
                              const int orientedMarginRight, const int orientedMarginLeft) const {
  const StatusBarItem style = static_cast<StatusBarItem>(m_settings.statusBarFullStyle);
  if (style == StatusBarItem::NONE) {
    return;
  }

  const int screenWidth = m_renderer.getScreenWidth();
  const int screenHeight = m_renderer.getScreenHeight();
  int oT, oR, oB, oL;
  m_renderer.getOrientedViewableTRBL(&oT, &oR, &oB, &oL);
  (void)oT;

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Keep Metalio's Full bar aligned with the same content margins as the
  // three-section footer instead of spanning the whole panel.
  const int x0 = orientedMarginLeft;
  const int x1 = screenWidth - orientedMarginRight;
#else
  const int x0 = oL;
  const int x1 = screenWidth - oR;
#endif
  const int barBottom = screenHeight - oB;

  if (style == StatusBarItem::PAGE_BARS) {
    constexpr int kPageBarsYOffset = 10;
    const int textY = barBottom - kFullPageBarsHeight - kPageBarsYOffset;
    renderPageBars(x0, (x0 + x1) / 2, x1 - x0, textY, section);
    return;
  }

  const float bookProgress = calculateBookProgress(section, currentSpineIndex);
  const bool withPercent = style == StatusBarItem::PROGRESS_BAR_WITH_PERCENT;
  const std::string percentStr = withPercent ? getPercentString(bookProgress) : std::string();
  const int percentWidth =
      withPercent ? m_renderer.text.getWidth(systemFontIdForPointSize(8), percentStr.c_str()) : 0;

  constexpr int barThickness = kFullProgressBarThickness;
  const int barY = barBottom - barThickness;
  const int barX0 = x0 + 2;
  const int barX1 = x1 - 2 - (withPercent ? percentWidth + 8 : 0);
  const int barWidth = std::max(4, barX1 - barX0);

  m_renderer.rectangle.render(barX0, barY, barWidth, barThickness, true);
  const int fillWidth = static_cast<int>((bookProgress / 100.0f) * (barWidth - 2));
  if (fillWidth > 0) {
    m_renderer.rectangle.fill(barX0 + 1, barY + 1, fillWidth, barThickness - 2, true);
  }

  if (withPercent) {
    const int lineHeight = m_renderer.text.getLineHeight(systemFontIdForPointSize(8));
    const int textY = barBottom - lineHeight + barThickness;
    m_renderer.text.render(systemFontIdForPointSize(8), x1 - 2 - percentWidth, textY, percentStr.c_str());
  }
}

/**
 * @brief Renders a single status bar section based on its configuration
 * @param position Section position (0=left, 1=middle, 2=right)
 * @param sectionStart Starting X coordinate of the section
 * @param sectionCenter Center X coordinate of the section
 * @param sectionWidth Width of the section
 * @param textY Y coordinate for text rendering
 * @param section Current section
 * @param currentSpineIndex Current spine index
 */
void StatusBar::renderSection(int position, int sectionStart, int sectionCenter, int sectionWidth, int textY,
                              const Section* section, int currentSpineIndex) const {
  StatusBarSectionConfig config = getConfig(position);

  if (config.item == StatusBarItem::NONE) {
    return;
  }

  const float bookProgress = calculateBookProgress(section, currentSpineIndex);
  const std::string pageStr = getPageString(section);
  const std::string percentStr = getPercentString(bookProgress);
  const std::string chapterTitle = getChapterTitle(currentSpineIndex);
  const std::string batteryPercentStr = getBatteryPercentString();

  auto getRightAlignedX = [&](const char* text) -> int {
    int textWidth = m_renderer.text.getUntranslatedWidth(systemFontIdForPointSize(8), text);
    return sectionStart + sectionWidth - textWidth - 5;
  };

  auto getCenteredX = [&](const char* text) -> int {
    int textWidth = m_renderer.text.getUntranslatedWidth(systemFontIdForPointSize(8), text);
    return sectionCenter - (textWidth / 2);
  };

  auto getPositionX = [&](const char* text) -> int {
    switch (position) {
      case STATUS_BAR_LEFT:
        return sectionStart + 5;
      case STATUS_BAR_MIDDLE:
        return getCenteredX(text);
      case STATUS_BAR_RIGHT:
        return getRightAlignedX(text);
      default:
        return sectionStart + 5;
    }
  };

  switch (config.item) {
    case StatusBarItem::PAGE_NUMBERS: {
      int xPos = getPositionX(pageStr.c_str());
      m_renderer.text.render(systemFontIdForPointSize(8), xPos, textY, pageStr.c_str());
      break;
    }

    case StatusBarItem::PERCENTAGE: {
      int xPos = getPositionX(percentStr.c_str());
      m_renderer.text.render(systemFontIdForPointSize(8), xPos, textY, percentStr.c_str());
      break;
    }

    case StatusBarItem::CHAPTER_TITLE: {
      int maxWidth = sectionWidth - 10;
      std::string truncated = m_renderer.text.truncateUntranslated(systemFontIdForPointSize(8), chapterTitle.c_str(), maxWidth);
      int xPos = getPositionX(truncated.c_str());
      m_renderer.text.renderUntranslated(systemFontIdForPointSize(8), xPos, textY, truncated.c_str());
      break;
    }

    case StatusBarItem::BATTERY_ICON: {
      int xPos;
      if (position == STATUS_BAR_RIGHT) {
        xPos = sectionStart + sectionWidth - ScreenComponents::BATTERY_ICON_WIDTH - 5;
      } else if (position == STATUS_BAR_MIDDLE) {
        xPos = sectionCenter - ScreenComponents::BATTERY_ICON_WIDTH / 2;
      } else {
        xPos = sectionStart + 5;
      }
      ScreenComponents::drawBattery(m_renderer, xPos, textY, false);
      break;
    }

    case StatusBarItem::BATTERY_PERCENTAGE: {
      int xPos = getPositionX(batteryPercentStr.c_str());
      m_renderer.text.render(systemFontIdForPointSize(8), xPos, textY, batteryPercentStr.c_str());
      break;
    }

    case StatusBarItem::BATTERY_ICON_WITH_PERCENT: {
      int xPos;
      if (position == STATUS_BAR_RIGHT) {
        xPos = sectionStart + sectionWidth - ScreenComponents::BATTERY_ICON_WIDTH - 5;
      } else if (position == STATUS_BAR_MIDDLE) {
        xPos = sectionCenter - ScreenComponents::BATTERY_ICON_WIDTH / 2;
      } else {
        xPos = sectionStart + 5;
      }
      ScreenComponents::drawBattery(m_renderer, xPos, textY, true);
      break;
    }

    case StatusBarItem::PROGRESS_BAR: {
      int barWidth = std::min(100, sectionWidth - 20);
      int barX = sectionCenter - (barWidth / 2);
      int barY = textY + 10;

      m_renderer.rectangle.render(barX, barY, barWidth, 6, true);
      int fillWidth = static_cast<int>((bookProgress / 100.0f) * (barWidth - 2));
      if (fillWidth > 0) {
        m_renderer.rectangle.fill(barX + 1, barY + 1, fillWidth, 4, true);
      }
      break;
    }

    case StatusBarItem::PROGRESS_BAR_WITH_PERCENT: {
      int percentWidth = m_renderer.text.getWidth(systemFontIdForPointSize(8), percentStr.c_str());
      int barWidth = std::min(80, sectionWidth - percentWidth - 20);

      int barX, percentX;
      int barY = textY + 8;

      if (position == STATUS_BAR_RIGHT) {
        percentX = getRightAlignedX(percentStr.c_str());
        barX = percentX - barWidth - 5;
      } else {
        barX = sectionCenter - (barWidth + percentWidth + 10) / 2;
        percentX = barX + barWidth + 5;
      }

      m_renderer.rectangle.render(barX, barY, barWidth, 6, true);
      int fillWidth = static_cast<int>((bookProgress / 100.0f) * (barWidth - 2));
      if (fillWidth > 0) {
        m_renderer.rectangle.fill(barX + 1, barY + 1, fillWidth, 4, true);
      }
      m_renderer.text.render(systemFontIdForPointSize(8), percentX, textY, percentStr.c_str());
      break;
    }

    case StatusBarItem::PAGE_BARS:
      renderPageBars(sectionStart, sectionCenter, sectionWidth, textY, section);
      break;

    case StatusBarItem::BOOK_TITLE: {
      std::string bookTitle = m_epub.getTitle();
      int maxWidth = sectionWidth - 10;
      std::string truncated = m_renderer.text.truncateUntranslated(systemFontIdForPointSize(8), bookTitle.c_str(), maxWidth);
      int xPos = getPositionX(truncated.c_str());
      m_renderer.text.renderUntranslated(systemFontIdForPointSize(8), xPos, textY, truncated.c_str());
      break;
    }

    case StatusBarItem::AUTHOR_NAME: {
      std::string author = m_epub.getAuthor();
      int maxWidth = sectionWidth - 10;
      std::string truncated = m_renderer.text.truncateUntranslated(systemFontIdForPointSize(8), author.c_str(), maxWidth);
      int xPos = getPositionX(truncated.c_str());
      m_renderer.text.renderUntranslated(systemFontIdForPointSize(8), xPos, textY, truncated.c_str());
      break;
    }

    case StatusBarItem::PAGE_NUMBERS_WITH_PERCENT: {
      std::string combined = pageStr + " " + percentStr;
      int maxWidth = sectionWidth - 10;
      std::string truncated = m_renderer.text.truncate(systemFontIdForPointSize(8), combined.c_str(), maxWidth);
      int xPos = getPositionX(truncated.c_str());
      m_renderer.text.render(systemFontIdForPointSize(8), xPos, textY, truncated.c_str());
      break;
    }

    case StatusBarItem::TIME_LEFT_CHAPTER: {
      const std::string timeLeft = m_readingStats ? m_readingStats->chapterTimeLeftString(section) : "-";
      int xPos = getPositionX(timeLeft.c_str());
      m_renderer.text.render(systemFontIdForPointSize(8), xPos, textY, timeLeft.c_str());
      break;
    }

    case StatusBarItem::TIME_LEFT_BOOK: {
      const std::string timeLeft = m_readingStats ? m_readingStats->bookTimeLeftString() : "-";
      int xPos = getPositionX(timeLeft.c_str());
      m_renderer.text.render(systemFontIdForPointSize(8), xPos, textY, timeLeft.c_str());
      break;
    }

    case StatusBarItem::CLOCK: {
      const std::string clock = getClockString();
      int xPos = getPositionX(clock.c_str());
      m_renderer.text.render(systemFontIdForPointSize(8), xPos, textY, clock.c_str());
      break;
    }

    default:
      break;
  }
}

/**
 * @brief Renders page position bars visualization within a section
 * @param sectionStart Starting X coordinate of the section
 * @param sectionCenter Center X coordinate of the section
 * @param sectionWidth Width of the section
 * @param textY Y coordinate for text rendering
 * @param section Current section
 */
void StatusBar::renderPageBars(int sectionStart, int sectionCenter, int sectionWidth, int textY,
                               const Section* section) const {
  if (!section) return;

  const int maxBars = 30;
  const int barHeight = 5;
  const int minBarWidth = 2;

  int pageCount = static_cast<int>(section->reportedPageCount());
  int barCount = (pageCount < maxBars) ? pageCount : maxBars;
  int pagesPerBar = pageCount / barCount;
  if (pagesPerBar < 1) pagesPerBar = 1;

  int barWidth = (sectionWidth - 20) / barCount;
  if (barWidth < minBarWidth) barWidth = minBarWidth;

  int totalWidth = barCount * barWidth;
  int barStartX = sectionCenter - (totalWidth / 2);

  int currentPage = section->currentPage;
  int barY = textY + 10;

  for (int i = 0; i < barCount; i++) {
    int barEndPage = (i == barCount - 1) ? pageCount - 1 : (i + 1) * pagesPerBar - 1;
    int x = barStartX + i * barWidth;

    if (x + barWidth > sectionStart + sectionWidth - 5) {
      barWidth = sectionStart + sectionWidth - 5 - x;
      if (barWidth < 1) break;
    }

    if (barEndPage < currentPage) {
      m_renderer.rectangle.fill(x, barY, barWidth - 1, barHeight, true);
    } else if (i * pagesPerBar > currentPage) {
      m_renderer.rectangle.render(x, barY, barWidth - 1, barHeight, true);
    } else {
      m_renderer.rectangle.render(x, barY + (barHeight / 2), barWidth - 1, barHeight / 2, true);
    }
  }
}

/**
 * @brief Gets the configuration for a specific status bar position
 * @param position Section position (0=left, 1=middle, 2=right)
 * @return Status bar section configuration
 */
StatusBarSectionConfig StatusBar::getConfig(int position) const {
  StatusBarSectionConfig cfg;
  switch (position) {
    case STATUS_BAR_LEFT:
      cfg = m_settings.statusBarLeft;
      break;
    case STATUS_BAR_MIDDLE:
      cfg = m_settings.statusBarMiddle;
      break;
    case STATUS_BAR_RIGHT:
      cfg = m_settings.statusBarRight;
      break;
    default:
      break;
  }
  return cfg;
}

/**
 * @brief Gets formatted page string
 * @param section Current section
 * @return Formatted page string (e.g., "42/100")
 */
std::string StatusBar::getPageString(const Section* section) const {
  if (!section) return "0/0";
  char buffer[16];
  if (section->progressiveActive()) {
    snprintf(buffer, sizeof(buffer), "%d/~", section->currentPage + 1);
  } else {
    snprintf(buffer, sizeof(buffer), "%d/%d", section->currentPage + 1, section->reportedPageCount());
  }
  return std::string(buffer);
}

/**
 * @brief Gets formatted percentage string
 * @param bookProgress Book progress as percentage
 * @return Formatted percentage string (e.g., "42%")
 */
std::string StatusBar::getPercentString(float bookProgress) const {
  char buffer[16];
  snprintf(buffer, sizeof(buffer), "%.0f%%", bookProgress);
  return std::string(buffer);
}

/**
 * @brief Gets formatted battery percentage string
 * @return Battery percentage string
 */
std::string StatusBar::getBatteryPercentString() const {
  char buffer[16];
#ifdef SIMULATOR
  snprintf(buffer, sizeof(buffer), "100%%");
#else
  snprintf(buffer, sizeof(buffer), "%d%%", gpio.getBatteryPercentage());
#endif
  return std::string(buffer);
}

std::string StatusBar::getClockString() const {
  HalGPIO::DateTime dateTime;
  if (!gpio.readDateTime(dateTime)) {
    return "--:--";
  }

  uint8_t hour = dateTime.hour;
  char buffer[12];
  if (SETTINGS.sleepClockTimeFormat == SystemSetting::CLOCK_12_HOUR) {
    const char* meridiem = hour >= 12 ? "PM" : "AM";
    hour %= 12;
    if (hour == 0) {
      hour = 12;
    }
    std::snprintf(buffer, sizeof(buffer), "%02u:%02u %s", hour, dateTime.minute, meridiem);
  } else {
    std::snprintf(buffer, sizeof(buffer), "%02u:%02u", hour, dateTime.minute);
  }
  return std::string(buffer);
}

/**
 * @brief Gets the current chapter title
 * @param currentSpineIndex Current spine index
 * @return Chapter title
 */
std::string StatusBar::getChapterTitle(int currentSpineIndex) const {
  int tocIndex = m_epub.getTocIndexForSpineIndex(currentSpineIndex);
  if (tocIndex != -1) {
    return m_epub.getTocItem(tocIndex).title;
  }
  return "Chapter " + std::to_string(currentSpineIndex + 1);
}

/**
 * @brief Calculates overall book progress
 * @param section Current section
 * @param currentSpineIndex Current spine index
 * @return Book progress as percentage (0-100)
 */
float StatusBar::calculateBookProgress(const Section* section, int currentSpineIndex) const {
  if (!section || section->pageCount == 0) return 0;
  float spineProgress = static_cast<float>(section->currentPage) / section->reportedPageCount();
  return m_epub.calculateProgress(currentSpineIndex, spineProgress) * 100;
}
