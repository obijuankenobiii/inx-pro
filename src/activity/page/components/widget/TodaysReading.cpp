#include "TodaysReading.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

#include "state/ReadingGoal.h"
#include "state/RecentBooks.h"
#include "images/LibraryFilterRight.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/UiLayout.h"

namespace {

constexpr float kPi = 3.14159265f;
constexpr int kDesignHeight = 300;

float normalizedAngle(float angle) {
  constexpr float twoPi = 2.0f * kPi;
  while (angle < 0.0f) angle += twoPi;
  while (angle >= twoPi) angle -= twoPi;
  return angle;
}

float angleDelta(const float angle, const float start) {
  constexpr float twoPi = 2.0f * kPi;
  float delta = normalizedAngle(angle) - normalizedAngle(start);
  if (delta < 0.0f) delta += twoPi;
  return delta;
}

bool insideSweep(const float angle, const float start, const float sweep) {
  constexpr float twoPi = 2.0f * kPi;
  if (sweep >= twoPi - 0.002f) return true;
  return angleDelta(angle, start) <= sweep + 0.008f;
}

void fillAnnulusWedge(const GfxRenderer& renderer, const int cx, const int cy, const int outerRadius,
                      const int innerRadius, const float startAngle, const float sweep) {
  if (innerRadius >= outerRadius || sweep <= 0.0f) return;
  constexpr float twoPi = 2.0f * kPi;
  const bool full = sweep >= twoPi - 0.002f;
  const long innerSquared = static_cast<long>(innerRadius) * innerRadius;
  const long outerSquared = static_cast<long>(outerRadius) * outerRadius;

  for (int py = cy - outerRadius; py <= cy + outerRadius; py++) {
    const long dy = py - cy;
    const long dySquared = dy * dy;
    for (int px = cx - outerRadius; px <= cx + outerRadius; px++) {
      const long dx = px - cx;
      const long distanceSquared = dx * dx + dySquared;
      if (distanceSquared <= innerSquared || distanceSquared > outerSquared) continue;
      if (!full && !insideSweep(std::atan2(static_cast<float>(py - cy), static_cast<float>(px - cx)), startAngle,
                                sweep))
        continue;
      renderer.drawPixel(px, py, true);
    }
  }
}

void fillAnnulusToneSweep(const GfxRenderer& renderer, const int cx, const int cy, const int outerRadius,
                          const int innerRadius, const float startAngle, const float sweep,
                          const GfxRenderer::FillTone tone) {
  if (innerRadius >= outerRadius || sweep <= 0.0f) return;
  const long innerSquared = static_cast<long>(innerRadius) * innerRadius;
  const long outerSquared = static_cast<long>(outerRadius) * outerRadius;
  const int screenWidth = renderer.getScreenWidth();
  const int screenHeight = renderer.getScreenHeight();
  for (int py = std::max(0, cy - outerRadius); py <= std::min(screenHeight - 1, cy + outerRadius); py++) {
    for (int px = std::max(0, cx - outerRadius); px <= std::min(screenWidth - 1, cx + outerRadius); px++) {
      const long dx = px - cx;
      const long dy = py - cy;
      const long distanceSquared = dx * dx + dy * dy;
      if (distanceSquared <= innerSquared || distanceSquared > outerSquared) continue;
      if (!insideSweep(std::atan2(static_cast<float>(py - cy), static_cast<float>(px - cx)), startAngle, sweep))
        continue;
      renderer.rectangle.fill(px, py, 1, 1, static_cast<int>(tone), false);
    }
  }
}

void drawArcOutlinePixels(const GfxRenderer& renderer, const int cx, const int cy, const int radius,
                          const float startAngle, const float sweep) {
  if (radius < 1 || sweep <= 0.0f) return;
  const int samples = std::max(120, radius * 8);
  for (int i = 0; i <= samples; i++) {
    const float angle = startAngle + sweep * static_cast<float>(i) / static_cast<float>(samples);
    const int px = cx + static_cast<int>(radius * std::cos(angle) + 0.5f);
    const int py = cy + static_cast<int>(radius * std::sin(angle) + 0.5f);
    renderer.drawPixel(px, py, true);
  }
}

void drawReadingGauge(const GfxRenderer& renderer, const int cx, const int baseY, const int outerRadius,
                      const int thickness, const float progress, const bool fullCircle = false) {
  const int usedThickness = std::max(6, std::min(outerRadius - 8, thickness));
  const int innerRadius = outerRadius - usedThickness;
  if (innerRadius <= 2) return;

  const int fillOuter = outerRadius - 1;
  const int fillInner = innerRadius + 1;
  if (fullCircle) {
    constexpr float startAngle = -kPi / 2.0f;
    constexpr float fullSweep = 2.0f * kPi;
    fillAnnulusToneSweep(renderer, cx, baseY, fillOuter, fillInner, startAngle, fullSweep,
                         GfxRenderer::FillTone::Gray);
    const float clampedProgress = std::min(1.0f, std::max(0.0f, progress));
    if (clampedProgress >= 0.999f) {
      fillAnnulusToneSweep(renderer, cx, baseY, fillOuter, fillInner, startAngle, fullSweep,
                           GfxRenderer::FillTone::Ink);
    } else if (clampedProgress > 0.004f) {
      fillAnnulusWedge(renderer, cx, baseY, fillOuter, fillInner, startAngle,
                       clampedProgress * fullSweep + 0.02f);
    }
    drawArcOutlinePixels(renderer, cx, baseY, outerRadius, startAngle, fullSweep);
    drawArcOutlinePixels(renderer, cx, baseY, innerRadius, startAngle, fullSweep);
    return;
  }

  constexpr float startAngle = kPi;
  constexpr float halfCircle = kPi;
  fillAnnulusToneSweep(renderer, cx, baseY, fillOuter, fillInner, startAngle, halfCircle,
                       GfxRenderer::FillTone::Gray);

  const float clampedProgress = std::min(1.0f, std::max(0.0f, progress));
  if (clampedProgress >= 0.999f) {
    fillAnnulusToneSweep(renderer, cx, baseY, fillOuter, fillInner, startAngle, halfCircle,
                         GfxRenderer::FillTone::Ink);
  } else if (clampedProgress > 0.004f) {
    fillAnnulusWedge(renderer, cx, baseY, fillOuter, fillInner, startAngle,
                     clampedProgress * halfCircle + 0.02f);
  }

  drawArcOutlinePixels(renderer, cx, baseY, outerRadius, startAngle, halfCircle);
  drawArcOutlinePixels(renderer, cx, baseY, innerRadius, startAngle, halfCircle);
}

std::string recentBookTitle() {
  if (RECENT_BOOKS.getBooks().empty()) return {};
  const RecentBook& book = RECENT_BOOKS.getBooks().front();
  if (!book.title.empty()) return book.title;
  const size_t slash = book.path.find_last_of('/');
  const size_t start = slash == std::string::npos ? 0 : slash + 1;
  const size_t dot = book.path.find_last_of('.');
  const size_t end = dot == std::string::npos || dot < start ? book.path.size() : dot;
  return book.path.substr(start, end - start);
}

int readingButtonHeight(const GfxRenderer& renderer) {
  const int actionLine = renderer.text.getLineHeight(systemFontIdForPointSize(10));
  const int subtitleLine = renderer.text.getLineHeight(systemFontIdForPointSize(8));
  constexpr int paddingY = 10;
  constexpr int lineGap = 1;
  return actionLine + lineGap + subtitleLine + paddingY * 2;
}

void drawReadingButton(const GfxRenderer& renderer, const int x, const int y, const int width, const int height,
                       const std::string& bookTitle) {
  const int actionFont = systemFontIdForPointSize(10);
  const int subtitleFont = systemFontIdForPointSize(8);
  constexpr int paddingY = 6;
  constexpr int lineGap = 1;
  const int radius = std::max(1, height / 2);
  if (width <= radius * 2) {
    renderer.circle.render(x + width / 2, y + height / 2, std::min(radius, width / 2), true);
  } else {
    renderer.rectangle.fill(x + radius, y, width - radius * 2, height, true, false);
    renderer.circle.render(x + radius, y + radius, radius, true);
    renderer.circle.render(x + width - radius - 1, y + radius, radius, true);
  }

  const char* action = bookTitle.empty() ? "Start Reading" : "Keep Reading";
  const int actionWidth = renderer.text.getWidth(actionFont, action, EpdFontFamily::BOLD);
  renderer.text.render(actionFont, x + (width - actionWidth) / 2, y + paddingY, action, false, EpdFontFamily::BOLD);

  const std::string subtitle = bookTitle.empty() ? "Open a book to begin" : bookTitle;
  const std::string truncated = renderer.text.truncate(subtitleFont, subtitle.c_str(), std::max(1, width - 24));
  const int textWidth = renderer.text.getWidth(subtitleFont, truncated.c_str());
  const int subtitleY = y + paddingY + renderer.text.getLineHeight(actionFont) + lineGap;
  renderer.text.render(subtitleFont, x + (width - textWidth) / 2, subtitleY, truncated.c_str(), false);
}

void renderReadingDuration(const GfxRenderer& renderer, const int fontId, const int centerX, const int topY,
                           const uint32_t elapsedSeconds) {
  const int lineHeight = renderer.text.getLineHeight(fontId);
  if (elapsedSeconds < 60U * 60U) {
    char duration[16];
    std::snprintf(duration, sizeof(duration), "%u:%02u", static_cast<unsigned>(elapsedSeconds / 60),
                  static_cast<unsigned>(elapsedSeconds % 60));
    const int durationWidth = renderer.text.getWidth(fontId, duration);
    renderer.text.render(fontId, centerX - durationWidth / 2, topY, duration, true);
    return;
  }

  const unsigned totalMinutes = static_cast<unsigned>(elapsedSeconds / 60U);
  char hours[12];
  char minutes[4];
  std::snprintf(hours, sizeof(hours), "%u", totalMinutes / 60U);
  std::snprintf(minutes, sizeof(minutes), "%u", totalMinutes % 60U);

  const int unitFont = systemFontIdForPointSize(10);
  const int unitLineHeight = renderer.text.getLineHeight(unitFont);
  const int hourWidth = renderer.text.getWidth(fontId, hours);
  const int hourUnitWidth = renderer.text.getWidth(unitFont, "h");
  const int minuteWidth = renderer.text.getWidth(fontId, minutes);
  const int minuteUnitWidth = renderer.text.getWidth(unitFont, "m");
  constexpr int unitGap = 2;
  constexpr int valueGap = 6;
  const int totalWidth = hourWidth + unitGap + hourUnitWidth + valueGap + minuteWidth + unitGap + minuteUnitWidth;
  const int startX = centerX - totalWidth / 2;
  const int unitY = topY + lineHeight - unitLineHeight;

  int x = startX;
  renderer.text.render(fontId, x, topY, hours, true);
  x += hourWidth + unitGap;
  renderer.text.renderGray(unitFont, x, unitY, "h", true);
  x += hourUnitWidth + valueGap;
  renderer.text.render(fontId, x, topY, minutes, true);
  x += minuteWidth + unitGap;
  renderer.text.renderGray(unitFont, x, unitY, "m", true);
}

}

void TodaysReading::render(const int x, const int y, const int width, const int height, const bool compact,
                           const bool compact20, const bool compact30, const int verticalInset) const {
  renderContent(x, y, width, height, false, compact, compact20, compact30, verticalInset);
}

void TodaysReading::preview(const int x, const int y, const int width, const int height, const bool compact,
                            const bool compact20, const bool compact30, const int verticalInset) const {
  renderContent(x, y, width, height, true, compact, compact20, compact30, verticalInset);
}

bool TodaysReading::buttonHitTest(const int tapX, const int tapY, const int areaX, const int areaY,
                                  const int areaWidth, const int areaHeight, const bool compact,
                                  const bool compact20, const int verticalInset) const {
  if (areaWidth <= 0 || areaHeight <= 0) return false;
  if (compact20) return false;
  if (compact) {
    constexpr int inset = UiLayout::PAGE_INSET;
    const int horizontalInset = std::min(inset, areaWidth / 2);
    const int contentInsetY = std::min(verticalInset >= 0 ? verticalInset : UiLayout::WIDGET_VERTICAL_INSET, areaHeight / 2);
    const int contentX = areaX + horizontalInset;
    const int contentY = areaY + contentInsetY;
    const int contentWidth = std::max(1, areaWidth - horizontalInset * 2);
    const int contentHeight = std::max(1, areaHeight - contentInsetY * 2);
    const int leftWidth = std::max(1, contentWidth * 44 / 100);
    const int detailX = contentX + leftWidth + 6;
    const int detailWidth = std::max(1, contentX + contentWidth - detailX);
    const int buttonHeight = readingButtonHeight(renderer_);
    const int buttonY = contentY + contentHeight - buttonHeight;
    return tapX >= detailX && tapX < detailX + detailWidth && tapY >= buttonY && tapY < buttonY + buttonHeight;
  }
  const int designHeight = std::min(areaHeight, kDesignHeight);
  const int designY = areaY + (areaHeight - designHeight) / 2;
  const int buttonHeight = readingButtonHeight(renderer_);
  const int buttonY = designY + designHeight - buttonHeight - 5;
  const int buttonWidth = std::max(1, areaWidth * 40 / 100);
  const int buttonX = areaX + (areaWidth - buttonWidth) / 2;
  return tapX >= buttonX && tapX < buttonX + buttonWidth && tapY >= buttonY && tapY < buttonY + buttonHeight;
}

void TodaysReading::renderContent(const int x, const int y, const int width, const int height, const bool sample,
                                  const bool compact, const bool compact20, const bool compact30, const int verticalInset) const {
  if (width <= 0 || height <= 0) return;
  renderer_.rectangle.fill(x, y, width, height, false);

  ReadingGoal::Status status = ReadingGoal::status();
  if (sample) {
    status.rtcAvailable = true;
    status.readingTimeMs = 0;
    status.goalMinutes = 5;
  }
  if (!status.rtcAvailable) {
    renderer_.text.render(systemFontIdForPointSize(8), x + 12, y + height / 2 - 5, "Today's Reading unavailable", true,
                          EpdFontFamily::BOLD);
    return;
  }

  const int designHeight = std::min(height, kDesignHeight);
  const int designY = y + (height - designHeight) / 2;
  const int titleFont = systemFontIdForPointSize(10);
  const int goalFont = systemFontIdForPointSize(8);
  const int titleLine = renderer_.text.getLineHeight(titleFont);
  const int goalLine = renderer_.text.getLineHeight(goalFont);

  const int buttonHeight = readingButtonHeight(renderer_);
  const int buttonY = designY + designHeight - buttonHeight - 5;
  const int gaugeTop = designY + 8;
  const int gaugeBottomLimit = buttonY - 34;
  const int availableGaugeRadius = std::max(20, std::min(width / 2 - 8, gaugeBottomLimit - gaugeTop));
  const int gaugeRadius = std::max(20, availableGaugeRadius + 10);
  const int gaugeBaseY = gaugeTop + availableGaugeRadius;
  const int gaugeCenterX = x + width / 2;

  const uint32_t elapsedSeconds = status.readingTimeMs / 1000;
  const float progress = status.goalMinutes > 0
                             ? std::min(1.0f, status.readingTimeMs / (static_cast<float>(status.goalMinutes) * 60000.0f))
                             : 0.0f;

  char goalText[64];
  if (status.goalMinutes > 0) {
    std::snprintf(goalText, sizeof(goalText), LanguageManager::translateText("of your %u-minute goal"),
                  static_cast<unsigned>(status.goalMinutes));
  } else {
    std::snprintf(goalText, sizeof(goalText), "%s",
                  LanguageManager::translateText("Set a reading goal in Reader settings  >"));
  }

  if (compact) {
    constexpr int inset = UiLayout::PAGE_INSET;
    const int horizontalInset = std::min(inset, width / 2);
    const int contentInsetY = std::min(compact30 ? 20
                                                 : (verticalInset >= 0 ? verticalInset : UiLayout::WIDGET_VERTICAL_INSET),
                                       height / 2);
    const int contentX = x + horizontalInset;
    const int contentY = y + contentInsetY;
    const int contentWidth = std::max(1, width - horizontalInset * 2);
    const int contentHeight = std::max(1, height - contentInsetY * 2);
    const int leftWidth = std::max(1, contentWidth * (compact20 ? 40 : 44) / 100);
    const int detailX = contentX + leftWidth + (compact30 ? horizontalInset : (compact20 ? 12 : 6));
    constexpr int caretSize = 30;
    constexpr int caretGap = 8;
    const int detailWidth = std::max(1, contentX + contentWidth - detailX - (compact20 ? caretSize + caretGap : 0));
    const int baseOuterRadius = compact20
                                    ? std::max(20, std::min(leftWidth / 2, contentHeight / 2 + 10) - 10)
                                    : std::max(20, std::min(leftWidth / 2 + 10, contentHeight / 2 + 10));
    const int outerRadius = compact30 ? std::max(20, baseOuterRadius - 10) : baseOuterRadius;
    const int centerX = compact20 ? contentX + outerRadius + 4 : contentX + leftWidth / 2;
    const int centerY = contentY + contentHeight / 2;
    drawReadingGauge(renderer_, centerX, centerY, outerRadius, std::max(8, outerRadius / 8), progress, true);



#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
    constexpr bool eegoCompactFont = true;
#else
    constexpr bool eegoCompactFont = false;
#endif
#if defined(FREEINK_DEVICE_METALIO_EINK4) && FREEINK_DEVICE_METALIO_EINK4
    constexpr bool keepMetalioCompactFont = true;
#elif defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
    constexpr bool keepMetalioCompactFont = true;
#else
    constexpr bool keepMetalioCompactFont = false;
#endif
    const int compactTimeFont = systemFontIdForPointSize(eegoCompactFont && compact20 ? 14
                                                                                       : (keepMetalioCompactFont ? 18 : 16));
    const int compactTimeLine = renderer_.text.getLineHeight(compactTimeFont);
    renderReadingDuration(renderer_, compactTimeFont, centerX, centerY - compactTimeLine / 2, elapsedSeconds);

    const int compactTitleFont = systemFontIdForPointSize(keepMetalioCompactFont ? 12 : 10);
    const int compactGoalFont = systemFontIdForPointSize(keepMetalioCompactFont ? 10 : 8);
    const int compactTitleLine = renderer_.text.getLineHeight(compactTitleFont);
    const int compactGoalLine = renderer_.text.getLineHeight(compactGoalFont);
    const int detailButtonHeight = compact20 ? 0 : readingButtonHeight(renderer_);
    const int titleGoalGap = compact30 ? 4 : 8;
    const int goalButtonGap = compact30 ? UiLayout::PAGE_INSET : 12;
    const int detailStackHeight = compactTitleLine + titleGoalGap + compactGoalLine +
                                  (compact20 ? 0 : goalButtonGap + detailButtonHeight);
    const int detailTop = contentY + std::max(0, (contentHeight - detailStackHeight) / 2);
    renderer_.text.render(compactTitleFont, detailX, detailTop, "Today's Reading", true, EpdFontFamily::BOLD);
    const int goalY = detailTop + compactTitleLine + titleGoalGap;
    const std::string goalDisplay = renderer_.text.truncate(compactGoalFont, goalText, detailWidth);
    renderer_.text.renderGray(compactGoalFont, detailX, goalY, goalDisplay.c_str(), true,
                              EpdFontFamily::REGULAR);

    if (compact20) {
      const int caretX = x + width - horizontalInset - caretSize;
      const int caretY = contentY + (contentHeight - caretSize) / 2;
      renderer_.bitmap.iconScaled(LibraryFilterRight, caretX, caretY, 32, 30, caretSize, caretSize);
    }

    if (!compact20) {
      const std::string bookTitle = sample ? std::string{} : recentBookTitle();
      const int buttonY = compact30 ? goalY + compactGoalLine + goalButtonGap
                                    : contentY + contentHeight - detailButtonHeight;
      drawReadingButton(renderer_, detailX, buttonY, detailWidth, detailButtonHeight, bookTitle);
    }
    renderedKey_ = static_cast<uint64_t>(status.dateKey) * 100000ULL +
                   static_cast<uint64_t>(status.readingTimeMs / 60000ULL) * 10ULL + status.goalMinutes;
    return;
  }

  const int timeFont = systemFontIdForPointSize(18);
  const int timeLine = renderer_.text.getLineHeight(timeFont);
  const int stackGap = 5;
  const int stackHeight = titleLine + stackGap + timeLine + stackGap + goalLine;
  const int stackTop = gaugeBaseY - stackHeight;
  const int titleY = stackTop;
  const int timeY = titleY + titleLine + stackGap;
  const int goalY = timeY + timeLine + stackGap;

  drawReadingGauge(renderer_, gaugeCenterX, gaugeBaseY, gaugeRadius, std::max(4, gaugeRadius / 12), progress);

  const int titleWidth = renderer_.text.getWidth(titleFont, "Today's Reading", EpdFontFamily::BOLD);
  renderer_.text.render(titleFont, x + std::max(0, (width - titleWidth) / 2), titleY, "Today's Reading", true,
                        EpdFontFamily::BOLD);
  renderReadingDuration(renderer_, timeFont, x + width / 2, timeY, elapsedSeconds);
  const std::string goalDisplay = renderer_.text.truncate(goalFont, goalText, std::max(1, width - 24));
  const int goalWidth = renderer_.text.getWidth(goalFont, goalDisplay.c_str());
  renderer_.text.render(goalFont, x + std::max(0, (width - goalWidth) / 2), goalY, goalDisplay.c_str(), true);

  const std::string bookTitle = sample ? std::string{} : recentBookTitle();
  const int buttonWidth = std::max(1, width * 60 / 100);
  const int buttonX = x + (width - buttonWidth) / 2;
  drawReadingButton(renderer_, buttonX, buttonY, buttonWidth, buttonHeight, bookTitle);

  renderedKey_ = static_cast<uint64_t>(status.dateKey) * 100000ULL +
                 static_cast<uint64_t>(status.readingTimeMs / 60000ULL) * 10ULL + status.goalMinutes;
}

bool TodaysReading::needsRefresh() const {
  const ReadingGoal::Status status = ReadingGoal::status();
  if (!status.rtcAvailable) return false;
  const uint64_t key = static_cast<uint64_t>(status.dateKey) * 100000ULL +
                       static_cast<uint64_t>(status.readingTimeMs / 60000ULL) * 10ULL + status.goalMinutes;
  return key != renderedKey_;
}

