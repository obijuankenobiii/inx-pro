#include "TodaysStat.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "images/TodaysStatBook.h"
#include "images/TodaysStatClock.h"
#include "state/ReadingGoal.h"
#include "state/Statistics.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/UiLayout.h"

namespace {

struct DaySummary {
  uint32_t dateKey = 0;
  uint32_t readingTimeMs = 0;
  uint32_t pagesRead = 0;
};

void drawLine(const GfxRenderer& renderer, int x1, int y1, const int x2, const int y2) {
  const int dx = std::abs(x2 - x1);
  const int sx = x1 < x2 ? 1 : -1;
  const int dy = -std::abs(y2 - y1);
  const int sy = y1 < y2 ? 1 : -1;
  int error = dx + dy;
  while (true) {
    renderer.drawPixel(x1, y1, true);
    if (x1 == x2 && y1 == y2) return;
    const int doubled = 2 * error;
    if (doubled >= dy) {
      error += dy;
      x1 += sx;
    }
    if (doubled <= dx) {
      error += dx;
      y1 += sy;
    }
  }
}

using ChartValues = std::array<uint32_t, 7>;

struct CachedPageTime {
  std::string bookPath;
  uint32_t avgPageTimeMs = 0;
  unsigned long checkedAtMs = 0;
};

std::vector<CachedPageTime>& pageTimeCache() {
  static std::vector<CachedPageTime> cache;
  return cache;
}

void drawCurve(const GfxRenderer& renderer, const int x, const int y, const int width, const int height,
               const ChartValues& values) {
  if (width < 4 || height < 4) return;
  const uint32_t maximum = *std::max_element(values.begin(), values.end());
  if (maximum == 0) return;
  const auto peak = std::max_element(values.begin(), values.end());
  const size_t peakIndex = static_cast<size_t>(peak - values.begin());
  const auto pointY = [&](const int index) {
    const float ratio = static_cast<float>(values[static_cast<size_t>(std::clamp(index, 0, 6))]) /
                        static_cast<float>(maximum);
    return static_cast<float>(y + height - 2) - ratio * static_cast<float>(height - 4);
  };
  const int samplesPerSegment = 5;
  int previousX = x;
  int previousY = static_cast<int>(pointY(0) + 0.5f);
  for (int segment = 0; segment < 6; ++segment) {
    const float p0 = pointY(segment - 1);
    const float p1 = pointY(segment);
    const float p2 = pointY(segment + 1);
    const float p3 = pointY(segment + 2);
    for (int sample = 1; sample <= samplesPerSegment; ++sample) {
      const float t = static_cast<float>(sample) / static_cast<float>(samplesPerSegment);
      const float t2 = t * t;
      const float t3 = t2 * t;
      const float curve = 0.5f * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                                  (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
      const int pointX = x + ((segment * samplesPerSegment + sample) * (width - 1)) / (6 * samplesPerSegment);
      const int pointYInt = static_cast<int>(curve + 0.5f);
      drawLine(renderer, previousX, previousY, pointX, pointYInt);
      previousX = pointX;
      previousY = pointYInt;
    }
  }
  const int peakX = x + static_cast<int>((peakIndex * static_cast<size_t>(width - 1)) / 6U);
  const int peakY = static_cast<int>(pointY(static_cast<int>(peakIndex)) + 0.5f);
  renderer.circle.render(peakX, peakY, 10, true);
  renderer.circle.render(peakX, peakY, 7, false);
}

ChartValues chartForDate(const uint32_t dateKey, const bool sample) {
  ChartValues values{};
  if (sample) return {4, 9, 6, 13, 10, 16, 18};
  if (dateKey == 0) return values;
  const int64_t endDay = readingDateToDay(dateKey);
  for (const ReadingHistoryEntry& entry : getReadingHistory()) {
    const int64_t day = readingDateToDay(entry.dateKey);
    if (day < endDay - 6 || day > endDay) continue;
    values[static_cast<size_t>(day - (endDay - 6))] = entry.readingTimeMs;
  }
  return values;
}

uint32_t estimatedPages(const std::string& path, const uint32_t timeMs) {
  if (path.empty() || timeMs == 0) return 0;

  constexpr unsigned long kMissingStatsRetryMs = 5000;
  const unsigned long now = millis();
  for (CachedPageTime& cached : pageTimeCache()) {
    if (cached.bookPath != path) continue;
    if (cached.avgPageTimeMs != 0 || now - cached.checkedAtMs < kMissingStatsRetryMs) {
      if (cached.avgPageTimeMs == 0) return 0;
      return std::max<uint32_t>(1U, static_cast<uint32_t>((static_cast<uint64_t>(timeMs) +
                                                           cached.avgPageTimeMs / 2) /
                                                          cached.avgPageTimeMs));
    }
    cached.checkedAtMs = now;
    BookReadingStats stats;
    if (!loadBookStats(path.c_str(), stats) || stats.avgPageTimeMs == 0) {
      cached.avgPageTimeMs = 0;
      return 0;
    }
    cached.avgPageTimeMs = stats.avgPageTimeMs;
    return std::max<uint32_t>(1U, static_cast<uint32_t>((static_cast<uint64_t>(timeMs) +
                                                         cached.avgPageTimeMs / 2) /
                                                        cached.avgPageTimeMs));
  }

  BookReadingStats stats;
  const uint32_t avgPageTimeMs = loadBookStats(path.c_str(), stats) ? stats.avgPageTimeMs : 0;
  pageTimeCache().push_back({path, avgPageTimeMs, now});
  if (avgPageTimeMs == 0) return 0;
  return std::max<uint32_t>(1U, static_cast<uint32_t>((static_cast<uint64_t>(timeMs) + avgPageTimeMs / 2) /
                                                       avgPageTimeMs));
}

DaySummary summaryForDate(const uint32_t dateKey, const bool sample) {
  DaySummary result;
  result.dateKey = dateKey;
  if (sample) {
    result.readingTimeMs = 28U * 60U * 1000U;
    result.pagesRead = 31;
    return result;
  }
  for (const ReadingHistoryBookEntry& entry : getReadingHistoryBooks()) {
    if (entry.dateKey != dateKey) continue;
    result.readingTimeMs += entry.readingTimeMs;
    result.pagesRead += estimatedPages(entry.bookPath, entry.readingTimeMs);
  }
  return result;
}

uint32_t todayKey() {
  uint32_t result = 0;
  currentRtcDateKey(result);
  return result;
}

std::string durationText(const uint32_t timeMs) {
  const uint32_t minutes = (timeMs + 30000U) / 60000U;
  char buffer[24];
  if (minutes >= 60U) {
    std::snprintf(buffer, sizeof(buffer), "%uh %02um", static_cast<unsigned>(minutes / 60U),
                  static_cast<unsigned>(minutes % 60U));
  } else {
    std::snprintf(buffer, sizeof(buffer), "%um", static_cast<unsigned>(minutes));
  }
  return buffer;
}

void renderRow(GfxRenderer& renderer, const int x, const int y, const int width, const int height,
               const DaySummary& summary, const bool sample, const bool smallerValue) {
  const int leftWidth = std::max(1, width * 20 / 100);
  const int chartStart = x + leftWidth;
  const int chartWidth = std::max(8, width * 60 / 100);
  const int valueX = chartStart + chartWidth;
  const int valueWidth = std::max(1, width - leftWidth - chartWidth);
  int valuePointSize = 20;
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
  if (smallerValue) valuePointSize = 18;
#endif
  const int valueFont = systemFontIdForPointSize(valuePointSize);
  const int labelFont = systemFontIdForPointSize(8);
  const std::string duration = durationText(summary.readingTimeMs);
  const int durationWidth = renderer.text.getWidth(valueFont, duration.c_str());
  const int valueLine = renderer.text.getLineHeight(valueFont);
  const int labelLine = renderer.text.getLineHeight(labelFont);
  const int metricHeight = valueLine + 4 + labelLine;
  const int metricY = y + std::max(0, (height - metricHeight) / 2);
  renderer.text.render(valueFont, x + std::max(0, (leftWidth - durationWidth) / 2), metricY, duration.c_str(), true,
                       EpdFontFamily::BOLD);
  const char* hoursLabel = LanguageManager::translateText("Hours");
  const int hoursWidth = renderer.text.getWidth(labelFont, hoursLabel);
  renderer.text.renderGray(labelFont, x + std::max(0, (leftWidth - hoursWidth) / 2), metricY + valueLine + 4,
                           hoursLabel, true, EpdFontFamily::REGULAR);
  drawCurve(renderer, chartStart + 8, y + 12, std::max(4, chartWidth - 16), std::max(10, height - 24),
            chartForDate(summary.dateKey, sample));
  char pages[24];
  std::snprintf(pages, sizeof(pages), "%u", static_cast<unsigned>(summary.pagesRead));
  const int valueTextWidth = renderer.text.getWidth(valueFont, pages);
  renderer.text.render(valueFont, valueX + std::max(0, (valueWidth - valueTextWidth) / 2),
                       metricY, pages, true, EpdFontFamily::BOLD);
  const char* pageLabel = LanguageManager::translateText("pages");
  const int pageLabelWidth = renderer.text.getWidth(labelFont, pageLabel);
  renderer.text.renderGray(labelFont, valueX + std::max(0, (valueWidth - pageLabelWidth) / 2),
                           metricY + valueLine + 4, pageLabel, true, EpdFontFamily::REGULAR);
}

void renderGoalMetric(GfxRenderer& renderer, const int cardX, const int cardY, const int cardWidth,
                      const int cardHeight, const char* value, const char* label, const bool clock,
                      const bool compact, const int cardInset, const bool smallerValue) {
  renderer.rectangle.fill(cardX, cardY, cardWidth, cardHeight, false, true);
  renderer.rectangle.render(cardX, cardY, cardWidth, cardHeight, true, true, true);

  const int iconSize = std::min(compact ? 30 : 40, std::max(18, cardHeight - 4));
  const int iconX = cardX + cardInset;
  int valuePointSize = compact ? 18 : 26;
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
  if (smallerValue) valuePointSize = compact ? 16 : 24;
#endif
  const int valueFont = systemFontIdForPointSize(valuePointSize);
  const int labelFont = systemFontIdForPointSize(compact ? 7 : 9);
  const int valueLine = renderer.text.getLineHeight(valueFont);
  const int labelLine = renderer.text.getLineHeight(labelFont);
  const int valueX = iconX + iconSize + (compact ? 8 : 12);
  const int availableWidth = std::max(1, cardX + cardWidth - valueX - cardInset);
  const std::string valueDisplay = renderer.text.truncate(valueFont, value, availableWidth);
  const char* translatedLabel = LanguageManager::translateText(label);
  const std::string labelText(translatedLabel);
  const size_t labelBreak = !compact ? labelText.find(' ') : std::string::npos;
  const bool wrapLabel = labelBreak != std::string::npos &&
                         renderer.text.getWidth(labelFont, labelText.c_str()) > availableWidth;
  const std::string labelFirst = wrapLabel ? labelText.substr(0, labelBreak)
                                           : renderer.text.truncate(labelFont, translatedLabel, availableWidth);
  const std::string labelSecond = wrapLabel ? labelText.substr(labelBreak + 1) : std::string{};
  const int labelLineCount = labelSecond.empty() ? 1 : 2;
  const int stackHeight = valueLine + 2 + labelLine * labelLineCount;
  const int stackY = cardY + std::max(2, (cardHeight - stackHeight) / 2);

  const int iconY = stackY + valueLine / 2;
  const int iconTop = iconY - iconSize / 2;
  if (clock) {
    renderer.bitmap.iconScaled(TodaysStatClock, iconX, iconTop, TodaysStatClockWidth, TodaysStatClockHeight,
                               iconSize, iconSize);
  } else {
    renderer.bitmap.iconScaled(TodaysStatBook, iconX, iconTop, TodaysStatBookWidth, TodaysStatBookHeight,
                               iconSize, iconSize);
  }
  renderer.text.render(valueFont, valueX, stackY, valueDisplay.c_str(), true, EpdFontFamily::BOLD);
  renderer.text.renderGray(labelFont, valueX, stackY + valueLine + 2, labelFirst.c_str(), true,
                           EpdFontFamily::REGULAR);
  if (!labelSecond.empty()) {
    renderer.text.renderGray(labelFont, valueX, stackY + valueLine + 2 + labelLine, labelSecond.c_str(), true,
                             EpdFontFamily::REGULAR);
  }
}

void renderGoalSummary(GfxRenderer& renderer, const int x, const int y, const int width, const int height,
                       const DaySummary& summary, const bool sample, const bool compact,
                       const bool compact20, const bool compact30) {
  if (width <= 0 || height <= 0) return;

  ReadingGoal::Status goal = ReadingGoal::status();
  if (sample) goal.goalMinutes = 60;
  const float progress = goal.goalMinutes > 0
                             ? std::min(1.0f, summary.readingTimeMs /
                                                   (static_cast<float>(goal.goalMinutes) * 60000.0f))
                             : 0.0f;
  constexpr int cardGap = 20;
  constexpr int progressGap = 20;
  const int cardWidth = std::max(1, (width - cardGap) / 2);
  const int barHeight = compact ? 8 : 12;
  const int barY = y + std::max(0, height - barHeight);
  const int cardHeight = std::max(1, barY - y - progressGap);
  int cardInset = UiLayout::PAGE_INSET;
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
  if (compact20 || compact30) cardInset = 20;
#endif

  const std::string timeText = durationText(summary.readingTimeMs);
  char pagesText[24];
  std::snprintf(pagesText, sizeof(pagesText), "%u", static_cast<unsigned>(summary.pagesRead));
  const bool smallerValue = compact20 || compact30;
  renderGoalMetric(renderer, x, y, cardWidth, cardHeight, timeText.c_str(), "TODAY'S TIME", true, compact, cardInset,
                   smallerValue);
  renderGoalMetric(renderer, x + cardWidth + cardGap, y, cardWidth, cardHeight, pagesText, "PAGES READ", false,
                   compact, cardInset, smallerValue);

  const int percentFont = systemFontIdForPointSize(compact ? 8 : 10);
  const std::string percentText = std::to_string(static_cast<int>(progress * 100.0f + 0.5f)) + "%";
  const int percentWidth = renderer.text.getWidth(percentFont, percentText.c_str());
  const int percentGap = compact ? 4 : 6;
  const int barWidth = std::max(1, width - percentWidth - percentGap);
  renderer.rectangle.fill(x, barY, barWidth, barHeight, static_cast<int>(GfxRenderer::FillTone::Gray), true);
  const int filledWidth = static_cast<int>(static_cast<float>(barWidth) * progress + 0.5f);
  if (filledWidth > 0) {
    renderer.rectangle.fill(x, barY, filledWidth, barHeight, static_cast<int>(GfxRenderer::FillTone::Ink), true);
  }
  const int percentLine = renderer.text.getLineHeight(percentFont);
  renderer.text.render(percentFont, x + barWidth + percentGap,
                       barY + (barHeight - percentLine) / 2, percentText.c_str(), true,
                       EpdFontFamily::REGULAR);
}

}

void TodaysStat::render(const int x, const int y, const int width, const int height, const bool compact,
                           const bool compact20, const bool compact30,
                           const HomeTheme::TodaysReadingStyle style) const {
  renderContent(x, y, width, height, false, compact, compact20, compact30, style);
}

void TodaysStat::preview(const int x, const int y, const int width, const int height, const bool compact,
                            const bool compact20, const bool compact30,
                            const HomeTheme::TodaysReadingStyle style) const {
  renderContent(x, y, width, height, true, compact, compact20, compact30, style);
}

bool TodaysStat::buttonHitTest(const int tapX, const int tapY, const int areaX, const int areaY,
                                  const int areaWidth, const int areaHeight, const bool compact,
                                  const bool compact20) const {
  (void)compact;
  (void)compact20;
  return tapX >= areaX && tapX < areaX + areaWidth && tapY >= areaY && tapY < areaY + areaHeight;
}

void TodaysStat::renderContent(int x, int y, int width, int height, const bool sample,
                                  const bool compact, const bool compact20, const bool compact30,
                                  const HomeTheme::TodaysReadingStyle style) const {
  if (width <= 0 || height <= 0) return;
  renderer_.rectangle.fill(x, y, width, height, false);
  constexpr int kContentInset = UiLayout::PAGE_INSET;
  int verticalInset = UiLayout::WIDGET_VERTICAL_INSET;
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
  if (compact30) {
    verticalInset = 20;
  } else if (compact20) {
    verticalInset = 10;
  }
#endif
  if (width <= kContentInset * 2 || height <= verticalInset * 2) return;
  x += kContentInset;
  y += verticalInset;
  width -= kContentInset * 2;
  height -= verticalInset * 2;
  const uint32_t today = sample ? 20261130U : todayKey();
  const DaySummary todaySummary = summaryForDate(today, sample);
  const DaySummary yesterdaySummary = summaryForDate(today == 0 ? 0 : readingDayToDate(readingDateToDay(today) - 1),
                                                     sample);
  const uint8_t goalMinutes = sample ? 60 : ReadingGoal::status().goalMinutes;
  if (style == HomeTheme::TodaysReadingStyle::GoalSummary) {
    renderGoalSummary(renderer_, x, y, width, height, todaySummary, sample, compact, compact20, compact30);
    renderedKey_ = static_cast<unsigned long long>(today) * 1000000ULL +
                   static_cast<unsigned long long>(todaySummary.readingTimeMs / 60000U) * 10ULL + goalMinutes;
    return;
  }
  if (compact) {
    renderRow(renderer_, x, y, width, height, todaySummary, sample, compact20 || compact30);
    renderedKey_ = static_cast<unsigned long long>(today) * 1000000ULL +
                   static_cast<unsigned long long>(todaySummary.readingTimeMs / 60000U) * 10ULL + goalMinutes;
    return;
  }

  const int rowTop = y + 6;
  const int rowHeight = std::max(40, (height - 16) / 2);
  renderRow(renderer_, x, rowTop, width, rowHeight, todaySummary, sample, compact20 || compact30);
  const int secondY = rowTop + rowHeight + 4;
  renderRow(renderer_, x, secondY, width, std::max(30, y + height - secondY - 4), yesterdaySummary, sample,
            compact20 || compact30);
  renderedKey_ = static_cast<unsigned long long>(today) * 1000000ULL +
                 static_cast<unsigned long long>(todaySummary.readingTimeMs / 60000U) * 10ULL + goalMinutes;
}

bool TodaysStat::needsRefresh() const {
  const uint32_t today = todayKey();
  const DaySummary summary = summaryForDate(today, false);
  const uint8_t goalMinutes = ReadingGoal::status().goalMinutes;
  const unsigned long long key = static_cast<unsigned long long>(today) * 1000000ULL +
                                 static_cast<unsigned long long>(summary.readingTimeMs / 60000U) * 10ULL + goalMinutes;
  return key != renderedKey_;
}

