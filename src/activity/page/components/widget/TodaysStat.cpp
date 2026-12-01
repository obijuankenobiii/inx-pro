#include "TodaysStat.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>

#include "state/Statistics.h"
#include "system/Fonts.h"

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
  BookReadingStats stats;
  if (!loadBookStats(path.c_str(), stats) || stats.avgPageTimeMs == 0) return 0;
  return std::max<uint32_t>(1U, static_cast<uint32_t>((static_cast<uint64_t>(timeMs) + stats.avgPageTimeMs / 2) /
                                                       stats.avgPageTimeMs));
}

DaySummary summaryForDate(const uint32_t dateKey, const bool sample) {
  DaySummary result;
  result.dateKey = dateKey;
  if (sample) {
    result.readingTimeMs = 42U * 60U * 1000U;
    result.pagesRead = 12;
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
               const DaySummary& summary, const bool sample) {
  const int leftWidth = std::max(1, width * 20 / 100);
  const int chartStart = x + leftWidth;
  const int chartWidth = std::max(8, width * 60 / 100);
  const int valueX = chartStart + chartWidth;
  const int valueWidth = std::max(1, width - leftWidth - chartWidth);
  const int valueFont = systemFontIdForPointSize(20);
  const int labelFont = systemFontIdForPointSize(8);
  const std::string duration = durationText(summary.readingTimeMs);
  const int durationWidth = renderer.text.getWidth(valueFont, duration.c_str());
  const int valueLine = renderer.text.getLineHeight(valueFont);
  const int labelLine = renderer.text.getLineHeight(labelFont);
  const int metricHeight = valueLine + 4 + labelLine;
  const int metricY = y + std::max(0, (height - metricHeight) / 2);
  renderer.text.render(valueFont, x + std::max(0, (leftWidth - durationWidth) / 2), metricY, duration.c_str(), true,
                       EpdFontFamily::BOLD);
  const int hoursWidth = renderer.text.getWidth(labelFont, "Hours");
  renderer.text.renderGray(labelFont, x + std::max(0, (leftWidth - hoursWidth) / 2), metricY + valueLine + 4,
                           "Hours", true, EpdFontFamily::REGULAR);
  drawCurve(renderer, chartStart + 8, y + 12, std::max(4, chartWidth - 16), std::max(10, height - 24),
            chartForDate(summary.dateKey, sample));
  char pages[24];
  std::snprintf(pages, sizeof(pages), "%u", static_cast<unsigned>(summary.pagesRead));
  const int valueTextWidth = renderer.text.getWidth(valueFont, pages);
  renderer.text.render(valueFont, valueX + std::max(0, (valueWidth - valueTextWidth) / 2),
                       metricY, pages, true, EpdFontFamily::BOLD);
  const int pageLabelWidth = renderer.text.getWidth(labelFont, "pages");
  renderer.text.renderGray(labelFont, valueX + std::max(0, (valueWidth - pageLabelWidth) / 2),
                           metricY + valueLine + 4, "pages", true, EpdFontFamily::REGULAR);
}

}

void TodaysStat::render(const int x, const int y, const int width, const int height, const bool compact,
                           const bool compact20, const bool compact30) const {
  renderContent(x, y, width, height, false, compact, compact20, compact30);
}

void TodaysStat::preview(const int x, const int y, const int width, const int height, const bool compact,
                            const bool compact20, const bool compact30) const {
  renderContent(x, y, width, height, true, compact, compact20, compact30);
}

bool TodaysStat::buttonHitTest(const int tapX, const int tapY, const int areaX, const int areaY,
                                  const int areaWidth, const int areaHeight, const bool compact,
                                  const bool compact20) const {
  (void)compact;
  (void)compact20;
  return tapX >= areaX && tapX < areaX + areaWidth && tapY >= areaY && tapY < areaY + areaHeight;
}

void TodaysStat::renderContent(int x, int y, int width, int height, const bool sample,
                                  const bool compact, const bool compact20, const bool compact30) const {
  if (width <= 0 || height <= 0) return;
  renderer_.rectangle.fill(x, y, width, height, false);
  constexpr int kContentInset = 20;
  if (width <= kContentInset * 2 || height <= kContentInset * 2) return;
  x += kContentInset;
  y += kContentInset;
  width -= kContentInset * 2;
  height -= kContentInset * 2;
  const uint32_t today = sample ? 20261130U : todayKey();
  const DaySummary todaySummary = summaryForDate(today, sample);
  const DaySummary yesterdaySummary = summaryForDate(today == 0 ? 0 : readingDayToDate(readingDateToDay(today) - 1),
                                                     sample);
  (void)compact20;
  (void)compact30;
  if (compact) {
    renderRow(renderer_, x, y, width, height, todaySummary, sample);
    renderedKey_ = static_cast<unsigned long long>(today) * 100000ULL + todaySummary.readingTimeMs / 60000U;
    return;
  }

  const int rowTop = y + 6;
  const int rowHeight = std::max(40, (height - 16) / 2);
  renderRow(renderer_, x, rowTop, width, rowHeight, todaySummary, sample);
  const int secondY = rowTop + rowHeight + 4;
  renderRow(renderer_, x, secondY, width, std::max(30, y + height - secondY - 4), yesterdaySummary, sample);
  renderedKey_ = static_cast<unsigned long long>(today) * 100000ULL + todaySummary.readingTimeMs / 60000U;
}

bool TodaysStat::needsRefresh() const {
  const uint32_t today = todayKey();
  const DaySummary summary = summaryForDate(today, false);
  const unsigned long long key = static_cast<unsigned long long>(today) * 100000ULL + summary.readingTimeMs / 60000U;
  return key != renderedKey_;
}

