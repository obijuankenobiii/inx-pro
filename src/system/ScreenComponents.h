#pragma once

/**
 * @file ScreenComponents.h
 * @brief Public interface and types for ScreenComponents.
 */

#include <cstddef>
#include <cstdint>
#include <vector>

#include "system/UiLayout.h"

class GfxRenderer;

struct TabInfo {
  const char* label;
  bool selected;
};

class ScreenComponents {
 public:
  static const int BOOK_PROGRESS_BAR_HEIGHT = 4;

  /** Draws the page-header back icon and records its hit box. */
  static void drawPageHeaderBackButton(const GfxRenderer& renderer, int startY, int headerHeight);
  /** Draws the reader link-return button in the bottom-right corner and records its hit box. */
  static void drawReaderLinkBackButton(const GfxRenderer& renderer);
  /** Registers the reader link-return hit box before a cached page is presented. */
  static void setReaderLinkBackButtonActive(const GfxRenderer& renderer);
  /** True if the most recently rendered frame drew that icon. */
  static bool pageHeaderBackButtonVisible();
  /** True while the reader link-return control owns the shared hit target. */
  static bool readerLinkBackButtonVisible();
  /** Hit-tests the reader link-return control, including its forgiving touch target. */
  static bool readerLinkBackButtonHit(const GfxRenderer& renderer, int x, int y);
  /** Draws the search navigation back/next controls in the reader footer. */
  static void drawReaderSearchButtons(const GfxRenderer& renderer);
  static bool readerSearchBackButtonHit(const GfxRenderer& renderer, int x, int y);
  static bool readerSearchNextButtonHit(const GfxRenderer& renderer, int x, int y);
  static bool readerSearchOriginalPageButtonHit(const GfxRenderer& renderer, int x, int y);
  static bool readerSearchAcceptButtonHit(const GfxRenderer& renderer, int x, int y);
  static void resetReaderSearchButtons();
  /** Clears the recorded icon; call on activity transitions so a stale box is not hit. */
  static void resetPageHeaderBackButton();
  /** Hit-test a tap against the recorded icon (with a small touch margin). */
  static bool pageHeaderBackButtonHit(int x, int y);

  /** Draws a transient curved back-gesture guide anchored at the touch origin. */
  static constexpr int BATTERY_ICON_WIDTH = 28;
  static constexpr int BATTERY_ICON_HEIGHT = 14;
  static constexpr int BATTERY_TEXT_GAP = 5;
  static constexpr int BATTERY_ICON_TOP_OFFSET = 8;
  static constexpr int BATTERY_RIGHT_MARGIN = UiLayout::PAGE_INSET;

  struct PopupLayout {
    int x;
    int y;
    int width;
    int height;
  };

  static void drawBattery(const GfxRenderer& renderer, int left, int top, bool showPercentage = true);
  static void drawBatteryRightAligned(const GfxRenderer& renderer, int right, int top,
                                      bool showPercentage = true);
  static bool drawMenuClock(const GfxRenderer& renderer, int left, int top);
  static bool drawMenuClockRightAligned(const GfxRenderer& renderer, int right, int top, int* outLeft = nullptr);
  static void drawMenuClockAndBattery(const GfxRenderer& renderer, int batteryLeft, int top,
                                      bool showBatteryPercentage = true);
  static void drawBookProgressBar(const GfxRenderer& renderer, size_t bookProgress);

  /** Draws a subtle white dither over existing content for modal overlays. */
  static void drawWhiteOverlay(const GfxRenderer& renderer, int startY = 0);

  static PopupLayout drawPopup(const GfxRenderer& renderer, const char* message);

  /** Draws the library-style white, gray-dithered, and black loading circles. */
  static void drawThreeToneLoadingIndicator(const GfxRenderer& renderer, int centerX, int centerY);

  /** Draws the chapter-loading popup with three centered progress dots. */
  static PopupLayout drawLoadingPopup(const GfxRenderer& renderer);

  static void fillPopupProgress(const GfxRenderer& renderer, const PopupLayout& layout, int progress);

  /** Geometry for {@link LoadingProgress}: label on top, full-width progress bar below. */
  struct LoadingProgressLayout {
    int panelX = 0;
    int panelY = 0;
    int panelW = 0;
    int panelH = 0;
    int barX = 0;
    int barY = 0;
    int barW = 0;
    int barH = 0;
  };

  /**
   * Bottom popup: text label and progress bar below.
   */
  struct LoadingProgress {
    static LoadingProgressLayout show(const GfxRenderer& renderer, const char* message, int progressPercent0to100);
    static void setProgress(const GfxRenderer& renderer, const LoadingProgressLayout& layout,
                            int progressPercent0to100);
  };

  static int drawTabBar(const GfxRenderer& renderer, int y, const std::vector<TabInfo>& tabs);

  static void drawScrollIndicator(const GfxRenderer& renderer, int currentPage, int totalPages, int contentTop,
                                  int contentHeight);

  /**
   * Draw a progress bar with percentage text.
   * @param renderer The graphics renderer
   * @param x Left position of the bar
   * @param y Top position of the bar
   * @param width Width of the bar
   * @param height Height of the bar
   * @param current Current progress value
   * @param total Total value for 100% progress
   */
  static void drawProgressBar(const GfxRenderer& renderer, int x, int y, int width, int height, size_t current,
                              size_t total);
};
