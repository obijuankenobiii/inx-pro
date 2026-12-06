/**
 * @file ScreenComponents.cpp
 * @brief Definitions for ScreenComponents.
 */

#include "system/ScreenComponents.h"

#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalGPIO.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

#include "state/SystemSetting.h"
#include "images/Back.h"
#include "images/ArrowLeft.h"
#include "images/Battery.h"
#include "images/BatteryLightning.h"
#include "images/Library.h"
#include "images/Recent.h"
#include "images/Setting.h"
#include "images/Stats.h"
#include "images/Sync.h"
#include "system/Fonts.h"
#include "system/UiLayout.h"

extern HalGPIO gpio;

namespace {
bool formatMenuClock(char* out, const size_t outSize) {
  if (!out || outSize == 0 || !SETTINGS.showMenuClock || SETTINGS.hideMenuClock) {
    return false;
  }

  HalGPIO::DateTime dt;
  if (!gpio.readDateTime(dt)) {
    return false;
  }

  uint8_t hour = dt.hour;
  if (SETTINGS.sleepClockTimeFormat == SystemSetting::CLOCK_12_HOUR) {
    const char* meridiem = hour >= 12 ? "PM" : "AM";
    hour %= 12;
    if (hour == 0) {
      hour = 12;
    }
    std::snprintf(out, outSize, "%02u:%02u %s", hour, dt.minute, meridiem);
    return true;
  }

  std::snprintf(out, outSize, "%02u:%02u", hour, dt.minute);
  return true;
}

int menuStatusTextTop(const GfxRenderer& renderer, const int top, const int font) {



  return top + ScreenComponents::BATTERY_ICON_TOP_OFFSET +
         (ScreenComponents::BATTERY_ICON_HEIGHT - renderer.text.getLineHeight(font)) / 2;
}

}

void ScreenComponents::drawBattery(const GfxRenderer& renderer, const int left, const int top,
                                   const bool showPercentage) {
#ifdef SIMULATOR
  const uint16_t percentage = 100;
  const bool charging = gpio.isUsbConnected();
#else
  const uint16_t percentage = gpio.getBatteryPercentage();
  const bool charging = gpio.isUsbConnected();
#endif
  // Metalio keeps the current percentage size; other devices scale it down so
  // three digits remain comfortably inside their compact battery body.
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  constexpr uint8_t percentageScale = 100;
#else
  constexpr uint8_t percentageScale = 80;
#endif
  const int font = systemFontIdForPointSize(4);
  const std::string percentageText = showPercentage ? std::to_string(percentage) : "";
  const int iconTop = top + BATTERY_ICON_TOP_OFFSET;
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Metalio keeps the larger battery geometry for its larger panel.
  constexpr int bodyLeft = 6;
  constexpr int bodyTop = 2;
  constexpr int bodyWidth = 43;
  constexpr int bodyHeight = 22;
  constexpr int terminalWidth = 5;
  constexpr int terminalHeight = 10;
#else
  // Other devices use a compact battery while keeping the percentage inside.
  constexpr int bodyLeft = 4;
  constexpr int bodyTop = 2;
  constexpr int bodyWidth = 29;
  constexpr int bodyHeight = 16;
  constexpr int terminalWidth = 4;
  constexpr int terminalHeight = 8;
#endif
  constexpr int terminalLeft = bodyLeft + bodyWidth;
  constexpr int terminalTop = bodyTop + (bodyHeight - terminalHeight) / 2;
  constexpr int innerPadding = 2;
  constexpr int innerLeft = bodyLeft + innerPadding;
  constexpr int innerTop = bodyTop + innerPadding;
  constexpr int innerWidth = bodyWidth - (innerPadding * 2);
  constexpr int innerHeight = bodyHeight - (innerPadding * 2);
  const int clampedPercentage = std::min(100, static_cast<int>(percentage));
  const int filledWidth = (innerWidth * clampedPercentage + 50) / 100;

  // Use a solid outer body plus a square paper cutout for a visibly thicker border.
  renderer.rectangle.fill(left + bodyLeft, iconTop + bodyTop, bodyWidth, bodyHeight, true, false);
  renderer.rectangle.fill(left + innerLeft, iconTop + innerTop, innerWidth, innerHeight, false, false);
  if (filledWidth > 0) {
    renderer.rectangle.fill(left + innerLeft, iconTop + innerTop, filledWidth, innerHeight, true, false);
  }
  renderer.rectangle.fill(left + terminalLeft, iconTop + terminalTop, terminalWidth, terminalHeight, true);

  if (showPercentage) {
    const int percentageFont = font;
    const int textWidth = (renderer.text.getWidth(percentageFont, percentageText.c_str()) * percentageScale + 99) / 100;
    const int textX = left + innerLeft + std::max(0, (innerWidth - textWidth) / 2);
    const int textHeight = (renderer.text.getLineHeight(percentageFont) * percentageScale + 99) / 100;
    // renderScaled() keeps the font's original ascender as its baseline
    // anchor. Compensate for the reduced ascender so the scaled percentage
    // remains centered inside the battery body on non-Metalio devices.
    const int ascender = renderer.text.getFontAscenderSize(percentageFont);
    const int scaledAscender = (ascender * percentageScale + 99) / 100;
    const int textY = iconTop + bodyTop + (bodyHeight - textHeight) / 2 + scaledAscender - ascender;
    const int textCenterX = textX + textWidth / 2;
    const int fillRight = left + innerLeft + filledWidth;
    const bool textOverInk = filledWidth > 0 && textCenterX < fillRight;
    renderer.text.renderScaled(percentageFont, textX, textY, percentageText.c_str(), percentageScale, !textOverInk);
  }

  if (charging && !showPercentage) {
    constexpr int lightningSourceSize = 20;
    constexpr int lightningSize = 14;
    const int lightningX = left + bodyLeft + (bodyWidth - lightningSize) / 2;
    const int lightningY = iconTop + (BATTERY_ICON_HEIGHT - lightningSize) / 2;
    const int lightningCenterX = lightningX + lightningSize / 2;
    const bool lightningOverInk = filledWidth > 0 && lightningCenterX < left + innerLeft + filledWidth;
    renderer.bitmap.iconScaled(BatteryLightning, lightningX, lightningY, lightningSourceSize, lightningSourceSize,
                               lightningSize, lightningSize, BitmapRender::Orientation::None, lightningOverInk);
  }
}

void ScreenComponents::drawBatteryRightAligned(const GfxRenderer& renderer, const int right, const int top,
                                               const bool showPercentage) {
  drawBattery(renderer, right - BATTERY_ICON_WIDTH, top, showPercentage);
}

bool ScreenComponents::drawMenuClock(const GfxRenderer& renderer, const int left, const int top) {
  char clockText[10] = {};
  if (!formatMenuClock(clockText, sizeof(clockText))) {
    return false;
  }

  const int font = systemFontIdForPointSize(8);
  renderer.text.render(font, left, menuStatusTextTop(renderer, top, font), clockText, true);
  return true;
}

bool ScreenComponents::drawMenuClockRightAligned(const GfxRenderer& renderer, const int right, const int top,
                                                 int* outLeft) {
  char clockText[10] = {};
  if (!formatMenuClock(clockText, sizeof(clockText))) {
    return false;
  }

  const int font = systemFontIdForPointSize(8);
  const int width = renderer.text.getWidth(font, clockText);
  const int left = right - width;
  renderer.text.render(font, left, menuStatusTextTop(renderer, top, font), clockText, true);
  if (outLeft) *outLeft = left;
  return true;
}

void ScreenComponents::drawMenuClockAndBattery(const GfxRenderer& renderer, const int batteryLeft, const int top,
                                               const bool showBatteryPercentage) {
  constexpr int kClockBatteryGap = 12;

  char clockText[10] = {};
  if (formatMenuClock(clockText, sizeof(clockText))) {
    const int clockFont = systemFontIdForPointSize(8);
    const int clockW = renderer.text.getWidth(clockFont, clockText);
    renderer.text.render(clockFont, batteryLeft - kClockBatteryGap - clockW,
                         menuStatusTextTop(renderer, top, clockFont), clockText, true);
  }

  drawBattery(renderer, batteryLeft, top, showBatteryPercentage);
}

void ScreenComponents::drawWhiteOverlay(const GfxRenderer& renderer, const int startY) {
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight();
  const int firstY = std::max(0, std::min(startY, height));
  const bool whitePixel = renderer.isDarkMode() && !renderer.isImageRendering();



  for (int y = firstY; y < height; ++y) {
    for (int x = 0; x < width; ++x) {
      if ((x & 1) == (y & 1)) {
        renderer.drawPixel(x, y, whitePixel);
      }
    }
  }
}

ScreenComponents::PopupLayout ScreenComponents::drawPopup(const GfxRenderer& renderer, const char* message) {
  constexpr int margin = 15;

  renderer.syncWriteBufferFromActive();

  const int textWidth = renderer.text.getWidth(systemFontId(), message);
  const int textHeight = renderer.text.getLineHeight(systemFontId());
  const int w = textWidth + margin * 2;
  const int h = textHeight + margin * 2;
  const int y = std::max(0, renderer.getScreenHeight() * 2 / 5);
  const int x = (renderer.getScreenWidth() - w) / 2;

  renderer.rectangle.fill(x - 2, y - 2, w + 4, h + 4, true, true);
  renderer.rectangle.fill(x, y, w, h, true, true);

  const int textX = x + (w - textWidth) / 2;
  const int textY = y + margin - 2;
  renderer.text.render(systemFontId(), textX, textY, message, false);
  renderer.displayBuffer();
  return {x, y, w, h};
}

void ScreenComponents::drawThreeToneLoadingIndicator(const GfxRenderer& renderer, const int centerX,
                                                      const int centerY) {
  constexpr int radius = 12;
  constexpr int gap = 18;
  const int offset = radius * 2 + gap;
  const int whiteX = centerX - offset;
  const int grayX = centerX;
  const int blackX = centerX + offset;

  renderer.circle.render(whiteX, centerY, radius, true);
  renderer.circle.render(whiteX, centerY, radius - 2, false);
  for (int dy = -radius; dy <= radius; ++dy) {
    for (int dx = -radius; dx <= radius; ++dx) {
      if (dx * dx + dy * dy <= radius * radius) {
        renderer.drawPixel(grayX + dx, centerY + dy, ((dx + dy) & 1) == 0);
      }
    }
  }
  renderer.circle.render(blackX, centerY, radius, true);
}

ScreenComponents::PopupLayout ScreenComponents::drawLoadingPopup(const GfxRenderer& renderer) {
  constexpr int panelWidth = 128;
  constexpr int panelHeight = 76;
  constexpr int borderWidth = 2;
  constexpr int dotRadius = 10;
  constexpr int dotGap = 10;

  renderer.syncWriteBufferFromActive();

  const int x = (renderer.getScreenWidth() - panelWidth) / 2;
  const int y = std::max(0, (renderer.getScreenHeight() - panelHeight) / 2);




  renderer.rectangle.fill(x, y, panelWidth, panelHeight, true);
  renderer.rectangle.fill(x + borderWidth, y + borderWidth, panelWidth - borderWidth * 2,
                          panelHeight - borderWidth * 2, false);

  const int centerX = x + panelWidth / 2;
  const int centerY = y + panelHeight / 2;
  const int centerOffset = dotRadius * 2 + dotGap;
  const int dotXs[] = {centerX - centerOffset, centerX, centerX + centerOffset};



  renderer.circle.render(dotXs[0], centerY, dotRadius, true);
  renderer.circle.render(dotXs[0], centerY, dotRadius - 2, false);
  for (int dy = -dotRadius; dy <= dotRadius; ++dy) {
    for (int dx = -dotRadius; dx <= dotRadius; ++dx) {
      if (dx * dx + dy * dy <= dotRadius * dotRadius) {
        renderer.drawPixel(dotXs[1] + dx, centerY + dy, ((dx + dy) & 1) == 0);
      }
    }
  }
  renderer.circle.render(dotXs[2], centerY, dotRadius, true);

  renderer.displayBuffer();
  return {x, y, panelWidth, panelHeight};
}

void ScreenComponents::fillPopupProgress(const GfxRenderer& renderer, const PopupLayout& layout, const int progress) {
  constexpr int barHeight = 4;
  const int barWidth = layout.width - 30;
  const int barX = layout.x + (layout.width - barWidth) / 2;
  const int barY = layout.y + layout.height - 10;

  const int clamped = std::max(0, std::min(100, progress));
  int fillWidth = barWidth * clamped / 100;

  renderer.syncWriteBufferFromActive();
  renderer.rectangle.fill(barX, barY, fillWidth, barHeight, true);

  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

namespace {

constexpr int kLoadProgSideMargin = 20;
constexpr int kLoadProgInnerPad = 12;
constexpr int kLoadProgBarH = 6;
constexpr int kLoadProgGapLabelToBar = 10;

void paintLoadingProgressBarRow(const GfxRenderer& renderer, const ScreenComponents::LoadingProgressLayout& L,
                                const int progressPercent0to100) {
  const int clamped = std::max(0, std::min(100, progressPercent0to100));
  const int innerW = std::max(1, L.barW - 2);
  const int fillW = innerW * clamped / 100;

  renderer.rectangle.fill(L.barX + 1, L.barY + 1, innerW, L.barH - 2, false);
  if (fillW > 0) {
    renderer.rectangle.fill(L.barX + 1, L.barY + 1, fillW, L.barH - 2, true);
  }
  renderer.rectangle.render(L.barX, L.barY, L.barW, L.barH, false);
}

}

ScreenComponents::LoadingProgressLayout ScreenComponents::LoadingProgress::show(const GfxRenderer& renderer,
                                                                                const char* message,
                                                                                const int progressPercent0to100) {
  renderer.syncWriteBufferFromActive();
  const int clamped = std::max(0, std::min(100, progressPercent0to100));
  const int screenW = renderer.getScreenWidth();
  const int labelFontId = systemFontId();
  const int lhLabel = renderer.text.getLineHeight(labelFontId);

  constexpr int kMinBarW = 40;
  const int labelMaxForMeasure = std::max(8, screenW - 2 * kLoadProgSideMargin - 2 * kLoadProgInnerPad);
  const std::string msgShown = renderer.text.truncate(labelFontId, message ? message : "", labelMaxForMeasure);
  const int labelW = renderer.text.getWidth(labelFontId, msgShown.c_str());

  const int innerContentW = std::max(labelW, kMinBarW);
  const int panelW = std::min(screenW - 4, innerContentW + 2 * kLoadProgInnerPad);
  const int panelX = (screenW - panelW) / 2;
  const int innerW = panelW - 2 * kLoadProgInnerPad;
  const int barW = std::max(kMinBarW, innerW);
  const int panelH = kLoadProgInnerPad + lhLabel + kLoadProgGapLabelToBar + kLoadProgBarH + kLoadProgInnerPad;
  const int panelY = std::max(0, renderer.getScreenHeight() * 2 / 5 - panelH);
  const int labelX = panelX + (panelW - labelW) / 2;
  const int labelY = panelY + kLoadProgInnerPad;
  const int barX = panelX + kLoadProgInnerPad;
  const int barY = labelY + lhLabel + kLoadProgGapLabelToBar;

  renderer.rectangle.fill(panelX - 2, panelY - 2, panelW + 4, panelH + 4, true, true);
  renderer.rectangle.fill(panelX, panelY, panelW, panelH, true, true);
  renderer.text.render(labelFontId, labelX, labelY, msgShown.c_str(), false);

  LoadingProgressLayout L;
  L.panelX = panelX;
  L.panelY = panelY;
  L.panelW = panelW;
  L.panelH = panelH;
  L.barX = barX;
  L.barY = barY;
  L.barW = barW;
  L.barH = kLoadProgBarH;

  paintLoadingProgressBarRow(renderer, L, clamped);
  renderer.displayBuffer();

  return L;
}

void ScreenComponents::LoadingProgress::setProgress(const GfxRenderer& renderer, const LoadingProgressLayout& layout,
                                                    const int progressPercent0to100) {
  renderer.syncWriteBufferFromActive();
  paintLoadingProgressBarRow(renderer, layout, progressPercent0to100);
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

void ScreenComponents::drawBookProgressBar(const GfxRenderer& renderer, const size_t bookProgress) {
  int vieweableMarginTop, vieweableMarginRight, vieweableMarginBottom, vieweableMarginLeft;
  renderer.getOrientedViewableTRBL(&vieweableMarginTop, &vieweableMarginRight, &vieweableMarginBottom,
                                   &vieweableMarginLeft);

  const int progressBarMaxWidth = renderer.getScreenWidth() - vieweableMarginLeft - vieweableMarginRight;
  const int progressBarY = renderer.getScreenHeight() - vieweableMarginBottom - BOOK_PROGRESS_BAR_HEIGHT;
  const int barWidth = progressBarMaxWidth * bookProgress / 100;
  renderer.rectangle.fill(vieweableMarginLeft, progressBarY, barWidth, BOOK_PROGRESS_BAR_HEIGHT, true);
}

int ScreenComponents::drawTabBar(const GfxRenderer& renderer, const int y, const std::vector<TabInfo>& tabs) {
  constexpr int tabPadding = 20;
  constexpr int leftMargin = 20;
  constexpr int underlineHeight = 2;
  constexpr int underlineGap = 4;

  const int lineHeight = renderer.text.getLineHeight(systemFontId());
  const int tabBarHeight = lineHeight + underlineGap + underlineHeight;

  int currentX = leftMargin;

  for (const auto& tab : tabs) {
    const EpdFontFamily::Style style = tab.selected ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
    const int baseWidth = std::max(renderer.text.getUntranslatedWidth(systemFontId(), tab.label),
                                   renderer.text.getUntranslatedWidth(systemFontId(), tab.label,
                                                                      EpdFontFamily::BOLD));
    const std::string shown = renderer.text.truncate(systemFontId(), tab.label, baseWidth, style);
    const int textWidth = renderer.text.getUntranslatedWidth(systemFontId(), shown.c_str(), style);

    renderer.text.renderUntranslated(systemFontId(), currentX + (baseWidth - textWidth) / 2, y, shown.c_str(), true,
                                     style);

    if (tab.selected) {
      renderer.rectangle.fill(currentX + (baseWidth - textWidth) / 2, y + lineHeight + underlineGap, textWidth,
                              underlineHeight);
    }

    currentX += baseWidth + tabPadding;
  }

  return tabBarHeight;
}

void ScreenComponents::drawScrollIndicator(const GfxRenderer& renderer, const int currentPage, const int totalPages,
                                           const int contentTop, const int contentHeight) {
  if (totalPages <= 1) {
    return;
  }

  const int screenWidth = renderer.getScreenWidth();
  constexpr int indicatorWidth = 20;
  constexpr int arrowSize = 6;
  constexpr int margin = 15;

  const int centerX = screenWidth - indicatorWidth / 2 - margin;
  const int indicatorTop = contentTop + 60;
  const int indicatorBottom = contentTop + contentHeight - 30;

  for (int i = 0; i < arrowSize; ++i) {
    const int lineWidth = 1 + i * 2;
    const int startX = centerX - i;
    renderer.line.render(startX, indicatorTop + i, startX + lineWidth - 1, indicatorTop + i);
  }

  for (int i = 0; i < arrowSize; ++i) {
    const int lineWidth = 1 + (arrowSize - 1 - i) * 2;
    const int startX = centerX - (arrowSize - 1 - i);
    renderer.line.render(startX, indicatorBottom - arrowSize + 1 + i, startX + lineWidth - 1,
                         indicatorBottom - arrowSize + 1 + i);
  }

  const std::string pageText = std::to_string(currentPage) + "/" + std::to_string(totalPages);
  const int textWidth = renderer.text.getWidth(systemFontIdForPointSize(8), pageText.c_str());
  const int textX = centerX - textWidth / 2;
  const int textY =
      (indicatorTop + indicatorBottom) / 2 - renderer.text.getLineHeight(systemFontIdForPointSize(8)) / 2;

  renderer.text.render(systemFontIdForPointSize(8), textX, textY, pageText.c_str());
}

void ScreenComponents::drawProgressBar(const GfxRenderer& renderer, const int x, const int y, const int width,
                                       const int height, const size_t current, const size_t total) {
  if (total == 0) {
    return;
  }

  const int percent = static_cast<int>((static_cast<uint64_t>(current) * 100) / total);

  renderer.rectangle.render(x, y, width, height);

  const int fillWidth = (width - 4) * percent / 100;
  if (fillWidth > 0) {
    renderer.rectangle.fill(x + 2, y + 2, fillWidth, height - 4);
  }

  const std::string percentText = std::to_string(percent) + "%";
  renderer.text.centered(systemFontId(), y + height + 15, percentText.c_str());
}

namespace {
constexpr int kMainTabCount = 5;
constexpr int kMainTabIconSize = 38;
constexpr int kSelectedBorderWidth = 38;
constexpr int kSelectedBorderHeight = 5;
constexpr int kBottomTabIconNudgeY = -3;
constexpr int kPageHeaderBackIconSize = UiLayout::ICON_SIZE;
constexpr int kPageHeaderBackRightMargin = UiLayout::PAGE_INSET;
constexpr int kMenuBatteryRightMargin = 70;
constexpr int kBottomMenuClockLeftMargin = 20;

bool gBackVisible = false;
bool gReaderLinkBackVisible = false;
int gBackX = 0;
int gBackY = 0;
int gBackSize = 0;
}

void ScreenComponents::drawPageHeaderBackButton(const GfxRenderer& renderer, const int startY,
                                                const int headerHeight) {
  const int backX = renderer.getScreenWidth() - kPageHeaderBackRightMargin - kPageHeaderBackIconSize;
  const int backY = startY + (headerHeight - kPageHeaderBackIconSize) / 2;
  renderer.bitmap.iconScaled(Back, backX, backY, 40, 40, kPageHeaderBackIconSize, kPageHeaderBackIconSize,
                             BitmapRender::Orientation::None, false);
  gBackX = backX;
  gBackY = backY;
  gBackSize = kPageHeaderBackIconSize;
  gBackVisible = true;
  gReaderLinkBackVisible = false;
}

void ScreenComponents::drawReaderLinkBackButton(const GfxRenderer& renderer) {
  constexpr int radius = 35;
  setReaderLinkBackButtonActive(renderer);
  const int centerX = gBackX + radius;
  const int centerY = gBackY + radius;
  INX_SERIAL.printf("[%lu] [EPUB-LINK][BUTTON] render orientation=%d screen=%dx%d center=%d,%d rect=%d,%d %dx%d\n",
                    millis(), static_cast<int>(renderer.getOrientation()), renderer.getScreenWidth(),
                    renderer.getScreenHeight(), centerX, centerY, gBackX, gBackY, gBackSize, gBackSize);
  renderer.circle.render(centerX, centerY, radius, true);
  renderer.circle.render(centerX, centerY, radius - 2, false);
  renderer.bitmap.icon(ArrowLeft, centerX - 20, centerY - 20, 40, 40);
}

void ScreenComponents::setReaderLinkBackButtonActive(const GfxRenderer& renderer) {
  constexpr int radius = 35;
  constexpr int rightMargin = 20;
  constexpr int bottomMargin = 20;
  const int centerX = renderer.getScreenWidth() - rightMargin - radius;
  const int centerY = renderer.getScreenHeight() - bottomMargin - radius;
  gBackX = centerX - radius;
  gBackY = centerY - radius;
  gBackSize = radius * 2;
  gBackVisible = true;
  gReaderLinkBackVisible = true;
  INX_SERIAL.printf("[%lu] [EPUB-LINK][BUTTON] hit-register orientation=%d screen=%dx%d rect=%d,%d %dx%d\n",
                    millis(), static_cast<int>(renderer.getOrientation()), renderer.getScreenWidth(),
                    renderer.getScreenHeight(), gBackX, gBackY, gBackSize, gBackSize);
}

bool ScreenComponents::pageHeaderBackButtonVisible() { return gBackVisible; }

bool ScreenComponents::readerLinkBackButtonVisible() { return gReaderLinkBackVisible; }

bool ScreenComponents::readerLinkBackButtonHit(const GfxRenderer& renderer, const int x, const int y) {
  if (!gBackVisible || !gReaderLinkBackVisible) return false;
  constexpr int radius = 35;
  constexpr int rightMargin = 20;
  constexpr int bottomMargin = 20;
  constexpr int touchPadding = 120;
  const int centerX = renderer.getScreenWidth() - rightMargin - radius;
  const int centerY = renderer.getScreenHeight() - bottomMargin - radius;
  return x >= centerX - radius - touchPadding && x < centerX + radius + touchPadding &&
         y >= centerY - radius - touchPadding && y < centerY + radius + touchPadding;
}

void ScreenComponents::resetPageHeaderBackButton() {
  if (gReaderLinkBackVisible) {
    INX_SERIAL.printf("[%lu] [EPUB-LINK][BUTTON] reset visible=1\n", millis());
  }
  gBackVisible = false;
  gReaderLinkBackVisible = false;
}

bool ScreenComponents::pageHeaderBackButtonHit(const int x, const int y) {
  return gBackVisible && x >= gBackX - 16 && x < gBackX + gBackSize + 16 && y >= gBackY - 12 &&
         y < gBackY + gBackSize + 12;
}
