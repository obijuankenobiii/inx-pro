#include "WeeklyStatistics.h"
#include "StatisticsChartData.h"
#include "StatisticsBookTitle.h"

#include <GfxRenderer.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

#include "state/ReadingGoal.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/UiLayout.h"

namespace {
const char* tr(const char* text) { return LanguageManager::translateText(text); }
std::string duration(uint64_t ms) {
  const unsigned long long minutes = (ms + 30000ULL) / 60000ULL;
  char text[80];
  // Real history totals can exceed the 32-bit millisecond range.
  if (minutes >= 60) {
    std::snprintf(text, sizeof(text), tr("%uh %um"), static_cast<unsigned>(minutes / 60), static_cast<unsigned>(minutes % 60));
  } else std::snprintf(text, sizeof(text), tr("%um"), static_cast<unsigned>(minutes));
  return text;
}
void textFit(GfxRenderer& g, int font, int x, int y, int width, const std::string& text,
             EpdFontFamily::Style style = EpdFontFamily::REGULAR) {
  if (width <= 0) return;
  const auto label = g.text.truncate(font, text.c_str(), width, style);
  g.text.render(font, x, y, label.c_str(), true, style);
}
void centered(GfxRenderer& g, int font, int cx, int y, const char* label, bool bold = false) {
  const auto style = bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  g.text.render(font, cx - g.text.getWidth(font, label, style) / 2, y, label, true, style);
}
void segment(GfxRenderer& g, int x1, int y1, int x2, int y2, int thickness = 1) {
  const int dx = std::abs(x2 - x1), sx = x1 < x2 ? 1 : -1;
  const int dy = -std::abs(y2 - y1), sy = y1 < y2 ? 1 : -1;
  int error = dx + dy;
  while (true) {
    g.drawPixel(x1, y1, true);
    if (thickness > 1) g.drawPixel(x1, y1 + 1, true);
    if (x1 == x2 && y1 == y2) break;
    const int twice = 2 * error;
    if (twice >= dy) { error += dy; x1 += sx; }
    if (twice <= dx) { error += dx; y1 += sy; }
  }
}
// Sparse paper-tone tracks remain distinguishable from both ink and 50% gray.
void track(GfxRenderer& g, int x, int y, int w, int h, int spacing = 4) {
  const int radius = std::min(w, h) / 2;
  for (int py = 0; py < h; ++py) {
    int inset = 0;
    const int edge = std::min(py, h - py - 1);
    if (edge < radius) {
      const int dy = radius - edge - 1;
      inset = radius - static_cast<int>(std::sqrt(std::max(0, radius * radius - dy * dy)));
    }
    for (int px = inset; px < w - inset; ++px)
      if ((x + px) % spacing == 0 && (y + py) % spacing == 0) g.drawPixel(x + px, y + py, true);
  }
}
}

void WeeklyStatistics::renderCard(int x, int y, int width, int height, bool sample, bool compact,
                                  HomeTheme::StatisticsStyle style, bool showSummary) const {
  if (width <= 0 || height <= 0) return;
  auto& g = renderer_;
  g.rectangle.fill(x, y, width, height, false);
  const int padding = std::min(UiLayout::PAGE_INSET, width / 12);
  const int insetY = compact ? 5 : UiLayout::WIDGET_VERTICAL_INSET;
  const int left = x + padding, right = x + width - padding;
  const int top = y + insetY, bottom = y + height - insetY;
  const int font = systemFontIdForPointSize(10), small = systemFontIdForPointSize(8);
  const int big = systemFontIdForPointSize(18);
  const int line = g.text.getLineHeight(font), smallLine = g.text.getLineHeight(small);
  if (right - left < 80 || bottom - top < line + smallLine + 20) return;
  static const std::vector<ReadingHistoryBookEntry> noBooks;
  const auto goal = sample ? ReadingGoal::Status{} : ReadingGoal::status();
  const auto& bookHistory = !sample && style == HomeTheme::StatisticsStyle::TopBooks ? getReadingHistoryBooks() : noBooks;
  const auto data = sample ? StatisticsChartData::preview() : StatisticsChartData::build(
      getReadingHistory(), bookHistory, goal.rtcAvailable ? goal.dateKey : 0, goal.goalMinutes);
  int plotTop = top + line + 8;
  const bool goals = style == HomeTheme::StatisticsStyle::WeeklyGoals;
  const bool books = style == HomeTheme::StatisticsStyle::TopBooks;
  constexpr int bookCount = StatisticsChartData::kTopBookCount;
  const int bookColumns = right - left >= 380 ? 2 : 1;
  const int bookRows = (bookCount + bookColumns - 1) / bookColumns;
  const bool trend = style == HomeTheme::StatisticsStyle::ReadingTrend;
  const int window = trend ? 1 : books ? 2 : 0;
  const char* heading = goals ? "Weekly Goals" : books ? "Top Books" : trend ? "Reading Trend" : "Daily Reading";
  textFit(g, font, left, top, right - left, tr(heading));
  if (!data.referenceDate) {
    textFit(g, small, left, plotTop, right - left, tr("Statistics unavailable"));
    return;
  }
  if (goals && showSummary) {
    const std::string caption = data.dailyGoalMs ? std::string(tr("Current daily goal")) + " · " + duration(data.dailyGoalMs)
                                               : tr("Set a daily reading goal");
    const int captionWidth = g.text.getWidth(small, caption.c_str());
    const int titleWidth = g.text.getWidth(font, tr(heading));
    if (captionWidth + titleWidth + 20 <= right - left) {
      textFit(g, small, right - captionWidth, top, captionWidth, caption);
    } else if (bottom - plotTop >= smallLine + 45) {
      textFit(g, small, left, plotTop, right - left, caption);
      plotTop += smallLine + 5;
    }
  } else if (!goals && showSummary && bottom - plotTop >= g.text.getLineHeight(big) + smallLine + 50 &&
             (!books || bottom - plotTop >= g.text.getLineHeight(big) + 2 + smallLine + 10 +
                 bookRows * (smallLine + 10))) {
    const uint64_t current = books ? data.bookTotalMs : data.totals[window];
    const uint64_t previous = books ? data.bookPreviousMs : data.previous[window];
    const auto total = duration(current);
    textFit(g, big, left, plotTop, right - left, total, EpdFontFamily::BOLD);
    const int metricWidth = g.text.getWidth(big, total.c_str(), EpdFontFamily::BOLD);
    char change[64];
    if (previous) {
      const double percent = (static_cast<double>(current) / previous - 1.0) * 100.0;
      std::snprintf(change, sizeof(change), tr("%+.0f%%"), percent);
      const int changeWidth = g.text.getWidth(font, change);
      if (metricWidth + changeWidth + 20 < right - left)
        g.text.render(font, right - changeWidth, plotTop + 4, change, true, EpdFontFamily::BOLD);
    }
    plotTop += g.text.getLineHeight(big) + 2;
    const char* period = trend ? "Last 14 days" : books ? "Last 7 days" : "Last 28 days";
    textFit(g, small, left, plotTop, right - left, tr(period));
    const char* compare = tr("vs previous period");
    const int compareWidth = g.text.getWidth(small, compare);
    if (previous && compareWidth + g.text.getWidth(small, tr(period)) + 20 < right - left)
      g.text.render(small, right - compareWidth, plotTop, compare, true);
    plotTop += smallLine + 10;
  }
  const int plotBottom = bottom - (books ? 0 : smallLine + 8);
  const int plotHeight = plotBottom - plotTop;
  if (plotHeight < 15) return;
  if (books) {
    const int columns = bookColumns;
    const int rows = bookRows;
    if (plotHeight < rows * (smallLine + 6)) {
      textFit(g, small, left, plotTop, right - left, tr("More space needed"));
      return;
    }
    const int gap = 16, rowGap = std::min(16, plotHeight / (rows * 5));
    const int cellW = (right - left - (columns - 1) * gap) / columns;
    const int cellH = std::min(line + 20, (plotHeight - (rows - 1) * rowGap) / rows);
    bool any = false;
    const unsigned long now = millis();
    const bool expired = now - titleLoadedAt_ >= 60000UL;
    for (int i = 0; i < bookCount; ++i) {
      const auto& book = data.books[i];
      if (book.cachePath.empty()) continue;
      any = true;
      if (!sample && (titlePaths_[i] != book.cachePath || expired)) {
        titles_[i] = statisticsBookTitle(book.cachePath);
        titlePaths_[i] = book.cachePath;
      }
      char fallback[48];
      std::snprintf(fallback, sizeof(fallback), tr("Book %u"), static_cast<unsigned>(i + 1));
      const std::string title = sample ? fallback : titles_[i].empty() ? tr("Untitled book") : titles_[i];
      const int bx = left + (i % columns) * (cellW + gap);
      const int by = plotTop + (i / columns) * (cellH + rowGap);
      track(g, bx, by, cellW, cellH);
      const int filled = std::max(1, static_cast<int>(book.timeMs * cellW / data.books[0].timeMs));
      track(g, bx, by, filled, cellH, 2);
      const std::string value = duration(book.timeMs);
      const int valueW = g.text.getWidth(small, value.c_str(), EpdFontFamily::BOLD);
      const int ty = by + (cellH - smallLine) / 2;
      const auto shownTitle = g.text.truncateUntranslated(small, title.c_str(), std::max(0, cellW - valueW - 28));
      g.text.renderUntranslated(small, bx + 8, ty, shownTitle.c_str(), true);
      g.text.render(small, bx + cellW - valueW - 8, ty, value.c_str(), true, EpdFontFamily::BOLD);
    }
    if (expired) titleLoadedAt_ = now;
    if (!any) textFit(g, small, left, plotTop, right - left, tr("No book reading recorded"));
    return;
  }
  if (goals) {
    constexpr const char* days[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
    const int step = (right - left) / 7;
    const int pillW = std::clamp(step / 3, 8, 26);
    const int checkSpace = plotHeight >= 50 ? 18 : 0;
    const int trackTop = plotTop + checkSpace;
    const int trackH = plotBottom - trackTop;
    if (trackH <= 0) return;
    for (int i = 0; i < 7; ++i) {
      const int cx = left + step * i + step / 2;
      track(g, cx - pillW / 2, trackTop, pillW, trackH);
      const bool reached = data.dailyGoalMs && data.week[i] >= data.dailyGoalMs;
      const int filled = !data.dailyGoalMs ? 0 : static_cast<int>(std::min(data.week[i], data.dailyGoalMs) * trackH / data.dailyGoalMs);
      if (filled > 0) g.rectangle.fill(cx - pillW / 2, plotBottom - filled, pillW, filled,
                                      static_cast<int>(reached ? GfxRenderer::FillTone::Ink : GfxRenderer::FillTone::Gray), true);
      if (reached && checkSpace) {
        segment(g, cx - 5, plotTop + 7, cx - 1, plotTop + 11, 2);
        segment(g, cx - 1, plotTop + 11, cx + 6, plotTop + 3, 2);
      }
      const bool today = data.rtcAvailable && readingDayToDate(data.weekStart + i) == data.referenceDate;
      std::string label = tr(days[i]);
      if (g.text.getWidth(small, label.c_str(), EpdFontFamily::BOLD) + 10 > step && !label.empty()) {
        // Keep one complete UTF-8 character when abbreviated weekday labels cannot fit.
        size_t end = 1;
        while (end < label.size() && (static_cast<unsigned char>(label[end]) & 0xc0) == 0x80) ++end;
        label.resize(end);
      }
      if (today) {
        const int labelW = g.text.getWidth(small, label.c_str(), EpdFontFamily::BOLD) + 10;
        g.rectangle.fill(cx - labelW / 2, plotBottom + 5, labelW, smallLine + 3, true, true);
        g.text.render(small, cx - (labelW - 10) / 2, plotBottom + 6, label.c_str(), false, EpdFontFamily::BOLD);
      } else centered(g, small, cx, plotBottom + 6, label.c_str());
    }
    return;
  }
  const int count = trend ? 14 : 28;
  const int first = 28 - count;
  uint64_t maximum = 1;
  for (int i = first; i < 28; ++i) maximum = std::max(maximum, data.daily[i]);
  const int plotLeft = left + 8, plotRight = right - 8;
  const int plotWidth = plotRight - plotLeft;
  for (int i = 0; i <= 4; ++i) {
    if (!trend) g.line.render(plotLeft, plotTop + plotHeight * i / 4, plotRight, plotTop + plotHeight * i / 4,
                              true, LineRender::Style::Dotted);
  }
  if (trend) {
    for (int i = 0; i < count; ++i) {
      const int px = plotLeft + i * plotWidth / (count - 1);
      g.line.render(px, plotTop, px, plotBottom, true, LineRender::Style::Dotted);
    }
    // Cubic Hermite interpolation with monotone slopes: smooth without inventing peaks.
    std::array<double, 14> values{}, slopes{};
    for (int i = 0; i < count; ++i) values[i] = static_cast<double>(data.daily[first + i]) / maximum;
    slopes[0] = values[1] - values[0];
    slopes[count - 1] = values[count - 1] - values[count - 2];
    for (int i = 1; i < count - 1; ++i) {
      const double a = values[i] - values[i - 1], b = values[i + 1] - values[i];
      slopes[i] = a * b <= 0 ? 0 : 2 * a * b / (a + b);
    }
    int lastX = plotLeft, lastY = plotBottom - static_cast<int>(values[0] * (plotHeight - 2));
    for (int i = 0; i < count - 1; ++i) {
      const int startX = plotLeft + i * plotWidth / (count - 1);
      const int endX = plotLeft + (i + 1) * plotWidth / (count - 1);
      for (int px = startX + 1; px <= endX; ++px) {
        const double t = static_cast<double>(px - startX) / (endX - startX), t2 = t * t, t3 = t2 * t;
        const double v = (2*t3-3*t2+1)*values[i] + (t3-2*t2+t)*slopes[i] +
                         (-2*t3+3*t2)*values[i+1] + (t3-t2)*slopes[i+1];
        const int py = plotBottom - static_cast<int>(std::clamp(v, 0.0, 1.0) * (plotHeight - 2));
        segment(g, lastX, lastY, px, py, 2);
        lastX = px; lastY = py;
      }
    }
    g.rectangle.fill(lastX - 3, lastY - 3, 7, 7, true, true);
  } else {
    const double step = static_cast<double>(plotWidth) / count;
    const int barW = std::max(2, static_cast<int>(step * .42));
    for (int i = 0; i < count; ++i) {
      const int bx = plotLeft + static_cast<int>((i + .5) * step) - barW / 2;
      const int h = data.daily[i] ? std::max(2, static_cast<int>(data.daily[i] * plotHeight / maximum)) : 0;
      if (h) g.rectangle.fill(bx, plotBottom - h, barW, h, true, true);
    }
  }
  const int labelCount = std::min(5, std::max(2, plotWidth / 65));
  for (int i = 0; i < labelCount; ++i) {
    const int index = i * (count - 1) / (labelCount - 1);
    const uint32_t date = readingDayToDate(data.referenceDay - (count - 1) + index);
    char label[64];
    std::snprintf(label, sizeof(label), tr("%02u/%02u"), static_cast<unsigned>((date / 100) % 100), static_cast<unsigned>(date % 100));
    const int px = trend ? plotLeft + index * plotWidth / (count - 1)
                         : plotLeft + static_cast<int>((index + .5) * plotWidth / count);
    const int labelW = g.text.getWidth(small, label);
    const int labelX = std::clamp(px - labelW / 2, left, std::max(left, right - labelW));
    g.text.render(small, labelX, plotBottom + 6, label, true);
  }
}
