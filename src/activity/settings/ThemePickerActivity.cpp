#include "ThemePickerActivity.h"
#include "activity/page/components/widget/SlideCarouselLayout.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "activity/page/SubPage.h"
#include "activity/page/components/global/Paginator.h"
#include "activity/page/components/global/PopUp.h"
#include "activity/page/components/global/Toggle.h"
#include "activity/settings/BaseCarouselActivity.h"
#include "activity/settings/BaseHeatmapActivity.h"
#include "activity/settings/BaseLibraryActivity.h"
#include "activity/settings/BaseDescriptionActivity.h"
#include "activity/settings/BaseTemperatureActivity.h"
#include "activity/settings/SettingsListLayout.h"
#include "activity/util/KeyboardEntryActivity.h"
#include "images/LibraryFilterLeft.h"
#include "images/LibraryFilterRight.h"
#include "images/ThemeBorder.h"
#include "images/Setting.h"
#include "state/HomeTheme.h"
#include "state/SystemSetting.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"
#include "system/TemperaturePreferences.h"

namespace {


constexpr int kRowHeight = SettingsListLayout::kRowHeight;
constexpr int kModeItemGap = 0;
constexpr int kModeSideMargin = UiLayout::PAGE_INSET;
constexpr int kModeCaretSize = 30;
constexpr int kModeCaretGap = 8;
constexpr int kHomeThemesPerPage = 6;

constexpr int kThemeModeListGap = 0;

int modeTextTopPadding(const GfxRenderer& renderer, const int font) {
  return std::max(0, (SettingsListLayout::kRowHeight - renderer.text.getLineHeight(font)) / 2);
}

int themeListTop(const GfxRenderer& renderer, const int titleFont) {

  return SettingsListLayout::tabTextTop(renderer) - modeTextTopPadding(renderer, titleFont);
}

struct PreviewBounds {
  int x;
  int y;
  int width;
  int height;
};

PreviewBounds widgetPreviewBounds(const GfxRenderer& renderer, const int contentTop) {
  const int previewHeight = std::max(1, renderer.getScreenHeight() - contentTop - 20);
  return {0, contentTop, renderer.getScreenWidth(), previewHeight};
}

int layoutIndex(const HomeTheme::Layout layout) {
  switch (layout) {
    case HomeTheme::Layout::OneByOne:
      return 0;
    case HomeTheme::Layout::OneByTwo:
      return 1;
    case HomeTheme::Layout::OneByThree:
      return 2;
    case HomeTheme::Layout::HalfTop:
    case HomeTheme::Layout::HalfMiddle:
    case HomeTheme::Layout::HalfBottom:
    case HomeTheme::Layout::HalfTop50:
    case HomeTheme::Layout::HalfMiddle50:
    case HomeTheme::Layout::HalfBottom50:
    case HomeTheme::Layout::HalfTopMiddle40:
    case HomeTheme::Layout::HalfTopBottom40:
    case HomeTheme::Layout::HalfMiddleBottom40:
    case HomeTheme::Layout::HalfTop50Middle30:
    case HomeTheme::Layout::HalfTop50Bottom30:
    case HomeTheme::Layout::HalfMiddle50Top30:
    case HomeTheme::Layout::HalfMiddle50Bottom30:
    case HomeTheme::Layout::HalfBottom50Top30:
    case HomeTheme::Layout::HalfBottom50Middle30:
      return 2;
    case HomeTheme::Layout::OneByFour:
    case HomeTheme::Layout::OneByFourTop40:
    case HomeTheme::Layout::OneByFourSecond40:
    case HomeTheme::Layout::OneByFourThird40:
    case HomeTheme::Layout::OneByFourBottom40:
    case HomeTheme::Layout::OneByFourFirstSecond30:
    case HomeTheme::Layout::OneByFourFirstThird30:
    case HomeTheme::Layout::OneByFourFirstBottom30:
    case HomeTheme::Layout::OneByFourSecondThird30:
    case HomeTheme::Layout::OneByFourSecondBottom30:
    case HomeTheme::Layout::OneByFourThirdBottom30:
      return 3;
    default:
      return 1;
  }
}

HomeTheme::Layout layoutAtIndex(const int index) {
  switch (index) {
    case 0:
      return HomeTheme::Layout::OneByOne;
    case 2:
      return HomeTheme::Layout::OneByThree;
    case 3:
      return HomeTheme::Layout::OneByFour;
    case 1:
    default:
      return HomeTheme::Layout::OneByTwo;
  }
}

bool supportsCarouselSettings(const HomeTheme::Widget widget) {
  return widget == HomeTheme::Widget::Carousel || widget == HomeTheme::Widget::Recent ||
         widget == HomeTheme::Widget::Favorites;
}

bool supportsHeatmapSettings(const HomeTheme::Widget widget) {
  (void)widget;
  return false;
}

bool supportsLibrarySettings(const HomeTheme::Widget widget) { return widget == HomeTheme::Widget::Library; }

bool supportsDescriptionSettings(const HomeTheme::Widget widget) {
  return widget == HomeTheme::Widget::Description;
}

bool supportsStatisticsSettings(const HomeTheme::Widget widget) {
  return widget == HomeTheme::Widget::Statistics;
}

bool supportsTodaysReadingSettings(const HomeTheme::Widget widget) {
  return widget == HomeTheme::Widget::TodaysReading || widget == HomeTheme::Widget::TodaysStat;
}

bool supportsStreaksSettings(const HomeTheme::Widget widget) {
  return widget == HomeTheme::Widget::Streaks;
}

bool supportsImageSettings(const HomeTheme::Widget widget) { return widget == HomeTheme::Widget::Image; }

bool supportsShortcutSettings(const HomeTheme::Widget widget) { return widget == HomeTheme::Widget::Shortcuts; }

#if FREEINK_DEVICE_STICKY
bool supportsTemperatureSettings(const HomeTheme::Widget widget) {
  return widget == HomeTheme::Widget::Temperature;
}
#endif

struct CarouselSettingsBounds {
  int x;
  int y;
  int size;
};

CarouselSettingsBounds carouselSettingsBounds(const int cellX, const int cellY, const int cellW, const int cellH) {
  constexpr int size = 40;
  (void)cellW;
  return {cellX + 8, cellY + std::max(0, cellH - size - 8), size};
}

bool isHalfStackLayout(const HomeTheme::Layout layout) {
  return layout == HomeTheme::Layout::HalfTop || layout == HomeTheme::Layout::HalfMiddle ||
         layout == HomeTheme::Layout::HalfBottom || layout == HomeTheme::Layout::HalfTop50 ||
         layout == HomeTheme::Layout::HalfMiddle50 || layout == HomeTheme::Layout::HalfBottom50 ||
         layout == HomeTheme::Layout::HalfTopMiddle40 || layout == HomeTheme::Layout::HalfTopBottom40 ||
         layout == HomeTheme::Layout::HalfMiddleBottom40 ||
         layout == HomeTheme::Layout::HalfTop50Middle30 || layout == HomeTheme::Layout::HalfTop50Bottom30 ||
         layout == HomeTheme::Layout::HalfMiddle50Top30 || layout == HomeTheme::Layout::HalfMiddle50Bottom30 ||
         layout == HomeTheme::Layout::HalfBottom50Top30 || layout == HomeTheme::Layout::HalfBottom50Middle30;
}

bool isFourStackLayout(const HomeTheme::Layout layout) {
  return layout == HomeTheme::Layout::OneByFour || layout == HomeTheme::Layout::OneByFourTop40 ||
         layout == HomeTheme::Layout::OneByFourSecond40 || layout == HomeTheme::Layout::OneByFourThird40 ||
         layout == HomeTheme::Layout::OneByFourBottom40 || layout == HomeTheme::Layout::OneByFourFirstSecond30 ||
         layout == HomeTheme::Layout::OneByFourFirstThird30 || layout == HomeTheme::Layout::OneByFourFirstBottom30 ||
         layout == HomeTheme::Layout::OneByFourSecondThird30 || layout == HomeTheme::Layout::OneByFourSecondBottom30 ||
         layout == HomeTheme::Layout::OneByFourThirdBottom30;
}

int halfStackRowPercent(const HomeTheme::Layout layout, const int row) {
  if (layout == HomeTheme::Layout::HalfTop50) return row == 0 ? 50 : 25;
  if (layout == HomeTheme::Layout::HalfMiddle50) return row == 1 ? 50 : 25;
  if (layout == HomeTheme::Layout::HalfBottom50) return row == 2 ? 50 : 25;
  if (layout == HomeTheme::Layout::HalfTop50Middle30) return row == 0 ? 50 : row == 1 ? 30 : 20;
  if (layout == HomeTheme::Layout::HalfTop50Bottom30) return row == 0 ? 50 : row == 1 ? 20 : 30;
  if (layout == HomeTheme::Layout::HalfMiddle50Top30) return row == 0 ? 30 : row == 1 ? 50 : 20;
  if (layout == HomeTheme::Layout::HalfMiddle50Bottom30) return row == 0 ? 20 : row == 1 ? 50 : 30;
  if (layout == HomeTheme::Layout::HalfBottom50Top30) return row == 0 ? 30 : row == 1 ? 20 : 50;
  if (layout == HomeTheme::Layout::HalfBottom50Middle30) return row == 0 ? 20 : row == 1 ? 30 : 50;
  if (layout == HomeTheme::Layout::HalfTopMiddle40) return row < 2 ? 40 : 20;
  if (layout == HomeTheme::Layout::HalfTopBottom40) return row == 1 ? 20 : 40;
  if (layout == HomeTheme::Layout::HalfMiddleBottom40) return row == 0 ? 20 : 40;
  if (layout == HomeTheme::Layout::HalfTop) return row == 0 ? 40 : 30;
  if (layout == HomeTheme::Layout::HalfMiddle) return row == 1 ? 40 : 30;
  if (layout == HomeTheme::Layout::HalfBottom) return row == 2 ? 40 : 30;
  return 0;
}

int fourStackRowPercent(const HomeTheme::Layout layout, const int row) {
  if (layout == HomeTheme::Layout::OneByFourTop40) return row == 0 ? 40 : 20;
  if (layout == HomeTheme::Layout::OneByFourSecond40) return row == 1 ? 40 : 20;
  if (layout == HomeTheme::Layout::OneByFourThird40) return row == 2 ? 40 : 20;
  if (layout == HomeTheme::Layout::OneByFourBottom40) return row == 3 ? 40 : 20;
  if (layout == HomeTheme::Layout::OneByFourFirstSecond30) return row < 2 ? 30 : 20;
  if (layout == HomeTheme::Layout::OneByFourFirstThird30) return row == 0 || row == 2 ? 30 : 20;
  if (layout == HomeTheme::Layout::OneByFourFirstBottom30) return row == 0 || row == 3 ? 30 : 20;
  if (layout == HomeTheme::Layout::OneByFourSecondThird30) return row == 1 || row == 2 ? 30 : 20;
  if (layout == HomeTheme::Layout::OneByFourSecondBottom30) return row == 1 || row == 3 ? 30 : 20;
  if (layout == HomeTheme::Layout::OneByFourThirdBottom30) return row >= 2 ? 30 : 20;
  return 25;
}

int stackRowPercent(const HomeTheme::Layout layout, const int row) {
  return isFourStackLayout(layout) ? fourStackRowPercent(layout, row) : halfStackRowPercent(layout, row);
}

HomeTheme::Layout halfStackLayoutFor40Pair(const int first, const int second) {
  const int low = std::min(first, second);
  const int high = std::max(first, second);
  if (low == 0 && high == 1) return HomeTheme::Layout::HalfTopMiddle40;
  if (low == 0 && high == 2) return HomeTheme::Layout::HalfTopBottom40;
  return HomeTheme::Layout::HalfMiddleBottom40;
}

HomeTheme::Layout halfStackLayoutFor50And30(const int fifty, const int thirty) {
  if (fifty == 0 && thirty == 1) return HomeTheme::Layout::HalfTop50Middle30;
  if (fifty == 0 && thirty == 2) return HomeTheme::Layout::HalfTop50Bottom30;
  if (fifty == 1 && thirty == 0) return HomeTheme::Layout::HalfMiddle50Top30;
  if (fifty == 1 && thirty == 2) return HomeTheme::Layout::HalfMiddle50Bottom30;
  if (fifty == 2 && thirty == 0) return HomeTheme::Layout::HalfBottom50Top30;
  return HomeTheme::Layout::HalfBottom50Middle30;
}

HomeTheme::Layout fourStackLayoutFor40(const int row) {
  switch (row) {
    case 0:
      return HomeTheme::Layout::OneByFourTop40;
    case 1:
      return HomeTheme::Layout::OneByFourSecond40;
    case 2:
      return HomeTheme::Layout::OneByFourThird40;
    default:
      return HomeTheme::Layout::OneByFourBottom40;
  }
}

HomeTheme::Layout fourStackLayoutFor30Pair(const int pair) {
  switch (pair) {
    case 0:
      return HomeTheme::Layout::OneByFourFirstSecond30;
    case 1:
      return HomeTheme::Layout::OneByFourFirstThird30;
    case 2:
      return HomeTheme::Layout::OneByFourFirstBottom30;
    case 3:
      return HomeTheme::Layout::OneByFourSecondThird30;
    case 4:
      return HomeTheme::Layout::OneByFourSecondBottom30;
    default:
      return HomeTheme::Layout::OneByFourThirdBottom30;
  }
}

int fourStackThirtyPairIndexForRows(const int first, const int second) {
  const int low = std::min(first, second);
  const int high = std::max(first, second);
  if (low == 0 && high == 1) return 0;
  if (low == 0 && high == 2) return 1;
  if (low == 0 && high == 3) return 2;
  if (low == 1 && high == 2) return 3;
  if (low == 1 && high == 3) return 4;
  return 5;
}

HomeTheme::Layout fourStackLayoutFor30Selection(const HomeTheme::Layout layout, const int selectedSlot) {
  int partner = -1;
  int bestDistance = 5;
  for (int slot = 0; slot < 4; ++slot) {
    if (slot == selectedSlot || fourStackRowPercent(layout, slot) != 30) continue;
    const int distance = std::abs(slot - selectedSlot);
    if (distance < bestDistance) {
      partner = slot;
      bestDistance = distance;
    }
  }
  if (partner < 0) partner = (selectedSlot + 1) % 4;
  return fourStackLayoutFor30Pair(fourStackThirtyPairIndexForRows(selectedSlot, partner));
}

int fourStackThirtyPairIndex(const HomeTheme::Layout layout) {
  switch (layout) {
    case HomeTheme::Layout::OneByFourFirstSecond30:
      return 0;
    case HomeTheme::Layout::OneByFourFirstThird30:
      return 1;
    case HomeTheme::Layout::OneByFourFirstBottom30:
      return 2;
    case HomeTheme::Layout::OneByFourSecondThird30:
      return 3;
    case HomeTheme::Layout::OneByFourSecondBottom30:
      return 4;
    case HomeTheme::Layout::OneByFourThirdBottom30:
      return 5;
    default:
      return -1;
  }
}

bool hasDifferentFiftyRow(const HomeTheme::Layout layout, const int slot) {
  for (int row = 0; row < 3; ++row) {
    if (row != slot && halfStackRowPercent(layout, row) == 50) return true;
  }
  return false;
}

int ratioOptionCount(const HomeTheme::Layout layout, const int slot) {
  if (isFourStackLayout(layout)) return 3;
  return 1 + (hasDifferentFiftyRow(layout, slot) ? 3 : 2);
}

int layoutColumns(const HomeTheme::Layout layout) { return layout == HomeTheme::Layout::TwoByTwo ? 2 : 1; }

int layoutRows(const HomeTheme::Layout layout) {
  if (layout == HomeTheme::Layout::OneByOne) return 1;
  if (isFourStackLayout(layout)) return 4;
  if (layout == HomeTheme::Layout::OneByThree || isHalfStackLayout(layout)) return 3;
  return 2;
}

struct LayoutCellBounds {
  int x;
  int y;
  int width;
  int height;
};

LayoutCellBounds layoutCellBounds(const HomeTheme::Layout layout, const int x, const int y, const int width,
                                  const int height, const int slot, const int gap = 0) {
  if (isHalfStackLayout(layout) || isFourStackLayout(layout)) {
    const int rows = isFourStackLayout(layout) ? 4 : 3;
    const int availableHeight = std::max(0, height - gap * (rows - 1));
    int cellY = y;
    for (int row = 0; row < slot; ++row) {
      int rowHeight = 0;
      if (row == rows - 1) {
        rowHeight = availableHeight;
        for (int previous = 0; previous < row; ++previous) {
          rowHeight -= availableHeight * stackRowPercent(layout, previous) / 100;
        }
      } else {
        rowHeight = availableHeight * stackRowPercent(layout, row) / 100;
      }
      cellY += rowHeight + gap;
    }
    int cellHeight = 0;
    if (slot == rows - 1) {
      cellHeight = availableHeight;
      for (int previous = 0; previous < slot; ++previous) {
        cellHeight -= availableHeight * stackRowPercent(layout, previous) / 100;
      }
    } else {
      cellHeight = availableHeight * stackRowPercent(layout, slot) / 100;
    }
    return {x, cellY, width, cellHeight};
  }

  const int columns = layoutColumns(layout);
  const int rows = layoutRows(layout);
  const int cellWidth = (width - gap * (columns - 1)) / columns;
  const int cellHeight = (height - gap * (rows - 1)) / rows;
  return {x + (slot % columns) * (cellWidth + gap), y + (slot / columns) * (cellHeight + gap), cellWidth,
          cellHeight};
}

int layoutCount() { return 4; }

int layoutSelectionIndex(const HomeTheme::Layout layout) { return layoutIndex(layout); }
constexpr int kLayoutsPerPage = 3;
constexpr int kSleepFixedOptionCount = 2;

int themePageCapacity(const GfxRenderer& renderer, const bool sleepMode) {
  const int row = SettingsListLayout::describedRowHeight(renderer, systemFontIdForPointSize(8));
  const int fixedRows = (sleepMode ? kSleepFixedOptionCount : 0) + 1;
  const int top = themeListTop(renderer, systemFontId()) + kThemeModeListGap + fixedRows * (row + kModeItemGap);
  return std::max(1, std::min(kHomeThemesPerPage,
      (renderer.getScreenHeight() - top - UiLayout::PAGE_INSET + kModeItemGap) / (row + kModeItemGap)));
}


int sleepThemeListCursor(const int themeIndex) { return themeIndex + 1 + kSleepFixedOptionCount; }

bool isCompactLayout(const HomeTheme::Layout layout) {
  return layout == HomeTheme::Layout::OneByThree || isHalfStackLayout(layout) || isFourStackLayout(layout);
}

bool isMostCompactRow(const HomeTheme::Layout layout, const int slot) {
  return (isHalfStackLayout(layout) || isFourStackLayout(layout)) && stackRowPercent(layout, slot) <= 25;
}


int compactWidgetVerticalInset(const HomeTheme::Layout layout, const int slot) {
  if (isHalfStackLayout(layout) || isFourStackLayout(layout)) {
    const int percent = stackRowPercent(layout, slot);
    if (percent == 20 || percent == 25 || percent == 30) return 10;
  }
  return -1;
}

bool isHalfStack50Row(const HomeTheme::Layout layout, const int slot) {
  return isHalfStackLayout(layout) && halfStackRowPercent(layout, slot) == 50;
}

bool metalioRecentFitsRowHeight(const HomeTheme::Layout layout, const int slot) {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (layout == HomeTheme::Layout::OneByThree) return true;
  if (!isHalfStackLayout(layout) && !isFourStackLayout(layout)) return false;
  const int percent = isFourStackLayout(layout) ? fourStackRowPercent(layout, slot)
                                                : halfStackRowPercent(layout, slot);
  return percent == 50 || percent == 20 || percent == 25 || percent == 30 || percent == 40;
#else
  (void)layout;
  (void)slot;
  return false;
#endif
}

bool metalioCarouselFitsRowHeight(const HomeTheme::Layout layout, const int slot) {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (layout == HomeTheme::Layout::OneByThree) return true;
  if (!isHalfStackLayout(layout)) return false;
  const int percent = halfStackRowPercent(layout, slot);
  return percent == 30 || percent == 40;
#else
  (void)layout;
  (void)slot;
  return false;
#endif
}




bool useOneByTwoWidgetLayout(const HomeTheme::Layout layout, const int slot) {
  return isCompactLayout(layout) && !isHalfStack50Row(layout, slot);
}

void setDefaultLibraryFolders(char (&folders)[3][128]) {
  for (char (&folder)[128] : folders) {
    std::strncpy(folder, "/", sizeof(folder) - 1);
    folder[sizeof(folder) - 1] = '\0';
  }
}

int widgetOptionCount(const HomeTheme::Layout layout, const bool sleepTheme) {
  if (layout == HomeTheme::Layout::Classic) return 1;
  if (layout == HomeTheme::Layout::OneByOne && !sleepTheme) {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
    return 3;
#else
    return 4;
#endif
  }
  if (sleepTheme) {
#if FREEINK_DEVICE_STICKY
    return 9;
#else
    return 7;
#endif
  }
  static constexpr HomeTheme::Widget homeOptions[] = {
      HomeTheme::Widget::Empty, HomeTheme::Widget::RecentGrid, HomeTheme::Widget::Flow,
      HomeTheme::Widget::VerticalBookshelf, HomeTheme::Widget::Carousel, HomeTheme::Widget::Shortcuts,
      HomeTheme::Widget::Clock, HomeTheme::Widget::Recent, HomeTheme::Widget::Description,
#if FREEINK_DEVICE_STICKY
      HomeTheme::Widget::Temperature,
#endif
      HomeTheme::Widget::Calendar,
#if FREEINK_DEVICE_STICKY
      HomeTheme::Widget::Humidity,
#endif
      HomeTheme::Widget::TodaysReading, HomeTheme::Widget::TodaysStat, HomeTheme::Widget::Favorites, HomeTheme::Widget::Heatmap,
      HomeTheme::Widget::Library, HomeTheme::Widget::Statistics, HomeTheme::Widget::Streaks,
      HomeTheme::Widget::Image,
  };
  int count = 0;
  for (const HomeTheme::Widget widget : homeOptions) {
    if (layout != HomeTheme::Layout::OneByOne &&
        (widget == HomeTheme::Widget::RecentGrid || widget == HomeTheme::Widget::Flow ||
         widget == HomeTheme::Widget::VerticalBookshelf)) {
      continue;
    }
    ++count;
  }
  return count;
}

HomeTheme::Widget widgetOptionAt(const HomeTheme::Layout layout, const bool sleepTheme, const int index) {
  static constexpr HomeTheme::Widget oneByOneOptions[] = {
      HomeTheme::Widget::RecentGrid,
      HomeTheme::Widget::Flow,
      HomeTheme::Widget::VerticalBookshelf,
#if !defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) || !FREEINK_DEVICE_METALIO_EINK4_PLUS
      HomeTheme::Widget::Image,
#endif
  };
  static constexpr HomeTheme::Widget homeOptions[] = {
      HomeTheme::Widget::Empty,
      HomeTheme::Widget::RecentGrid,
      HomeTheme::Widget::Flow,
      HomeTheme::Widget::VerticalBookshelf,
      HomeTheme::Widget::Carousel,
      HomeTheme::Widget::Shortcuts,
      HomeTheme::Widget::Clock,
      HomeTheme::Widget::Recent,
      HomeTheme::Widget::Description,
#if FREEINK_DEVICE_STICKY
      HomeTheme::Widget::Temperature,
#endif
      HomeTheme::Widget::Calendar,
#if FREEINK_DEVICE_STICKY
      HomeTheme::Widget::Humidity,
#endif
    HomeTheme::Widget::TodaysReading,
    HomeTheme::Widget::TodaysStat,
    HomeTheme::Widget::Favorites,
    HomeTheme::Widget::Heatmap,
    HomeTheme::Widget::Library,
    HomeTheme::Widget::Statistics,
    HomeTheme::Widget::Streaks,
    HomeTheme::Widget::Image,
  };
  if (layout == HomeTheme::Layout::OneByOne && !sleepTheme) {
    if (index < 0 || index >= static_cast<int>(sizeof(oneByOneOptions) / sizeof(oneByOneOptions[0]))) {
      return HomeTheme::Widget::Empty;
    }
    return oneByOneOptions[index];
  }
  static constexpr HomeTheme::Widget sleepOptions[] = {
      HomeTheme::Widget::Empty,
      HomeTheme::Widget::Clock,
      HomeTheme::Widget::Calendar,
#if FREEINK_DEVICE_STICKY
      HomeTheme::Widget::Temperature,
      HomeTheme::Widget::Humidity,
#endif
      HomeTheme::Widget::Heatmap,
      HomeTheme::Widget::Statistics,
      HomeTheme::Widget::Streaks,
      HomeTheme::Widget::Image,
  };
  const HomeTheme::Widget* options = sleepTheme ? sleepOptions : homeOptions;
  const int optionCount = sleepTheme ? static_cast<int>(sizeof(sleepOptions) / sizeof(sleepOptions[0]))
                                     : static_cast<int>(sizeof(homeOptions) / sizeof(homeOptions[0]));
  if (index < 0 || index >= widgetOptionCount(layout, sleepTheme)) return HomeTheme::Widget::Empty;
  int visible = 0;
  for (int option = 0; option < optionCount; ++option) {
    if (layout != HomeTheme::Layout::OneByOne &&
        (options[option] == HomeTheme::Widget::RecentGrid || options[option] == HomeTheme::Widget::Flow ||
         options[option] == HomeTheme::Widget::VerticalBookshelf)) {
      continue;
    }
    if (visible++ == index) return options[option];
  }
  return HomeTheme::Widget::Empty;
}

int widgetOptionIndex(const HomeTheme::Layout layout, const bool sleepTheme, const HomeTheme::Widget widget) {
  const int count = widgetOptionCount(layout, sleepTheme);
  for (int i = 0; i < count; ++i) {
    if (widgetOptionAt(layout, sleepTheme, i) == widget) return i;
  }
  return 0;
}

int oneByOneWidgetCount(const HomeTheme::Widget* widgets) {
  int count = 0;
  for (int slot = 0; slot < HomeTheme::slotCount(HomeTheme::Layout::OneByOne); ++slot) {
    if (widgets[slot] != HomeTheme::Widget::Empty) ++count;
  }
  return count;
}

int oneByOneSlotAtPage(const HomeTheme::Widget* widgets, int page) {
  const int count = oneByOneWidgetCount(widgets);
  if (count <= 0) return 0;
  page = (page % count + count) % count;
  for (int slot = 0; slot < HomeTheme::slotCount(HomeTheme::Layout::OneByOne); ++slot) {
    if (widgets[slot] == HomeTheme::Widget::Empty) continue;
    if (page-- == 0) return slot;
  }
  return 0;
}

struct BorderIconBounds {
  int x;
  int y;
  int size;
};

BorderIconBounds borderIconBounds(const int cellX, const int cellY, const int cellW, const int cellH) {
  constexpr int size = 40;
  const int dividerY = cellY + cellH;
  return {cellX + std::max(0, cellW - size - 6), dividerY - size / 2, size};
}

bool inside(const int x, const int y, const int left, const int top, const int width, const int height) {
  return x >= left && x < left + width && y >= top && y < top + height;
}

constexpr int kWidgetGridColumns = 1;
constexpr int kWidgetGridRows = 2;
constexpr int kWidgetGridPageSize = kWidgetGridColumns * kWidgetGridRows;

struct WidgetGridBounds {
  int x;
  int y;
  int width;
  int height;
  int header;
  int gridX;
  int gridY;
  int cellWidth;
  int cellHeight;
};

WidgetGridBounds widgetGridBounds(const GfxRenderer& renderer) {
  constexpr int padding = 20;
  constexpr int gap = 12;
  const int screenWidth = renderer.getScreenWidth();
  const int screenHeight = renderer.getScreenHeight();
  const int width = screenWidth;
  const int height = screenHeight;
  const int header = navigation::Menu::headerContentTop + navigation::Menu::iconSize;
  const int x = 0;
  const int y = 0;
  const int gridX = 0;
  const int gridY = y + header + padding;
  const int gridWidth = std::max(kWidgetGridColumns, width);
  const int gridHeight = std::max(kWidgetGridRows, height - header - padding * 2);
  const int horizontalGap = kWidgetGridColumns > 1 ? gap : 0;
  const int cellWidth = std::max(1, (gridWidth - horizontalGap) / kWidgetGridColumns);
  const int cellHeight = std::max(1, (gridHeight - gap) / kWidgetGridRows);
  return {x, y, width, height, header, gridX, gridY, cellWidth, cellHeight};
}

void drawLibraryPreviewPlaceholders(GfxRenderer& renderer, const int x, const int y, const int width, const int height,
                                    const bool background, const bool showLabel, const bool oneByThree) {
  constexpr int padding = 20;
  constexpr int gap = 20;
  constexpr int layerStep = 7;
  constexpr int count = LibraryWidget::kVisibleFolderCount;
  if (background) {
    for (int py = (y + 1) & ~1; py < y + height; py += 2) {
      for (int px = (x + 1) & ~1; px < x + width; px += 2) renderer.drawPixel(px, py, true);
    }
  } else {
    renderer.rectangle.fill(x, y, width, height, false);
  }
  const int contentX = x + padding;
  const int contentY = y + padding;
  const int contentWidth = std::max(8, width - padding * 2);
  const int contentHeight = std::max(8, height - padding * 2);
  const int cellWidth = std::max(8, (contentWidth - gap) / count);
  const int labelFont = systemFontId();
  const int labelHeight = showLabel ? renderer.text.getLineHeight(labelFont) : 0;
  const int labelSpacing = showLabel ? 14 : 0;
  const int availableImageHeight = std::max(8, contentHeight - labelHeight - 10 - labelSpacing);
  const int imageHeight = std::max(8, availableImageHeight * 2 / 3);
  const int cellInset = oneByThree ? 0 : 5;
  for (int index = 0; index < count; ++index) {
    const int cellX = contentX + index * (cellWidth + gap);
    const int availableWidth = std::max(24, cellWidth - cellInset * 2);
    const int frontWidth = std::max(12, std::min(availableWidth - layerStep * 3, imageHeight * 2 / 3));
    const int frontHeight = imageHeight;
    const int stackWidth = frontWidth + layerStep * 3;
    const int stackX = cellX + std::max(cellInset, (cellWidth - stackWidth) / 2);
    const int frontX = stackX + layerStep * 3;
    const int frontY = contentY + cellInset + (availableImageHeight - imageHeight) / 2;
    const int backingHeight = std::max(8, imageHeight - 18);
    const int thirdHeight = std::max(8, imageHeight - 12);
    const int secondHeight = std::max(8, imageHeight - 6);
    const int backingY = frontY + (imageHeight - backingHeight) / 2;
    const int thirdY = frontY + (imageHeight - thirdHeight) / 2;
    const int secondY = frontY + (imageHeight - secondHeight) / 2;
    renderer.rectangle.fill(frontX - layerStep * 2, backingY, frontWidth, backingHeight, false);
    renderer.rectangle.render(frontX - layerStep * 2, backingY, frontWidth, backingHeight, true);
    renderer.rectangle.fill(frontX - layerStep * 2, thirdY, layerStep * 2, thirdHeight, false);
    renderer.rectangle.render(frontX - layerStep * 2, thirdY, layerStep * 2, thirdHeight, true);
    renderer.rectangle.fill(frontX - layerStep, secondY, layerStep, secondHeight, false);
    renderer.rectangle.render(frontX - layerStep, secondY, layerStep, secondHeight, true);
    renderer.rectangle.fill(frontX, frontY, frontWidth, frontHeight, false);
    renderer.rectangle.render(frontX, frontY, frontWidth, frontHeight, true);
    if (showLabel) {
      const std::string label = "Folder " + std::to_string(index + 1);
      const std::string shown = renderer.text.truncate(labelFont, label.c_str(), frontWidth);
      renderer.text.render(labelFont, frontX, contentY + contentHeight - labelHeight - 10, shown.c_str(), true,
                           EpdFontFamily::REGULAR);
    }
  }
}

}

void ThemePickerActivity::onEnter() {
  const unsigned long enteredAt = millis();
  ActivityWithSubactivity::onEnter();
  if (!quickLaunch_) HomeTheme::load();
  sleepMode_ = openSleepTheme_;
  selected_ = sleepMode_ ? HomeTheme::sleepActiveIndex() : HomeTheme::activeIndex();
  applySelectedSleepScreenMode();
  listCursor_ = sleepMode_ ? sleepThemeListCursor(selected_) : selected_ + 1;
  quickIgnoreRelease_ = quickLaunch_ && mappedInput.isTouchPressed();
  screen_ = quickLaunch_ ? Screen::Quick : sleepMode_ ? Screen::List : Screen::Mode;
  if (quickLaunch_) {
    quickOpening_ = true;
    prepareQuickPreviewSize();
    renderer.syncWriteBufferFromActive();
    captureQuickPreview(selected_, true);
  }
  render();
  quickOpening_ = false;
  quickWarmupAt_ = millis() + 80;
  if (quickLaunch_)
    INX_SERIAL.printf("[%lu] [THEME-QUICK][TIMING] first-frame_ms=%lu\n", millis(), millis() - enteredAt);
}

void ThemePickerActivity::onExit() {
  if (screen_ == Screen::Widgets && !widgetPopup_ && !borderPopup_ && !ratioPopup_) {
    commitEditor();
  }
  ActivityWithSubactivity::onExit();
}

void ThemePickerActivity::close() {
  quickWarmupPending_ = false;
  if (onBack_) onBack_();
}

void ThemePickerActivity::render() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const unsigned long renderStarted = millis();
#endif
  renderer.clearScreen();
  if (screen_ == Screen::Quick) {
    renderQuickSwitcher();
  } else if (screen_ == Screen::Mode) {
    renderMode();
  } else if (screen_ == Screen::List) {
    renderList();
  } else if (screen_ == Screen::Layouts) {
    renderLayoutPicker();
  } else if (!widgetPopup_) {
    renderWidgetPicker();
  }
  if (widgetPopup_) {
    renderWidgetPopup();
  }
  if (borderPopup_) {
    renderBorderPopup();
  }
  if (ratioPopup_) {
    renderRatioPopup();
  }
  if (themeActionPopup_) {
    renderThemeActionPopup();
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const unsigned long submitStarted = millis();
#endif
  renderer.displayBuffer();
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [THEME][TIMING] screen=%d render_ms=%lu submit_ms=%lu total_ms=%lu\n", millis(),
                    static_cast<int>(screen_), submitStarted - renderStarted, millis() - submitStarted,
                    millis() - renderStarted);
#endif
}

void ThemePickerActivity::renderMode() {
  const int width = renderer.getScreenWidth();
  const int titleFont = systemFontId();
  const int subtitleFont = systemFontIdForPointSize(8);
  SubPage::header(renderer, "Theme");
  const int listTop = themeListTop(renderer, titleFont) + kThemeModeListGap;
  const int titleHeight = renderer.text.getLineHeight(titleFont);
  const int itemContentTopPadding = modeTextTopPadding(renderer, titleFont);
  const int listItemHeight = SettingsListLayout::describedRowHeight(renderer, systemFontIdForPointSize(8));
  const int textWidth = std::max(8, width - 2 * kModeSideMargin - kModeCaretSize - kModeCaretGap);
  const char* labels[] = {"Home", "Sleep"};
  const char* descriptions[] = {"Home screen theme", "Sleep screen theme"};
  for (int index = 0; index < 2; ++index) {
    const int y = listTop + index * (listItemHeight + kModeItemGap);
    renderer.rectangle.fill(0, y, width, listItemHeight, static_cast<int>(GfxRenderer::FillTone::Paper));
    const char* translatedTitle = LanguageManager::translateText(labels[index]);
    const char* translatedDescription = LanguageManager::translateText(descriptions[index]);
    const std::string shownTitle = renderer.text.truncate(
        titleFont, translatedTitle ? translatedTitle : "", textWidth, EpdFontFamily::REGULAR);
    const std::string shownDescription = renderer.text.truncate(
        subtitleFont, translatedDescription ? translatedDescription : "", textWidth, EpdFontFamily::REGULAR);
    const int titleY = y + itemContentTopPadding;
    renderer.text.render(titleFont, kModeSideMargin, titleY, shownTitle.c_str(), true, EpdFontFamily::REGULAR);
    renderer.text.renderGray(subtitleFont, kModeSideMargin, titleY + titleHeight + 4, shownDescription.c_str(), true,
                             EpdFontFamily::REGULAR);
    renderer.bitmap.icon(LibraryFilterRight, width - kModeSideMargin - kModeCaretSize,
                         y + (listItemHeight - kModeCaretSize) / 2, kModeCaretSize, kModeCaretSize);
    if (index == 0) {
      const int dividerY = y + listItemHeight - 1;
      renderer.line.render(SettingsListLayout::kDividerInset, dividerY, width - SettingsListLayout::kDividerInset,
                           dividerY, true, LineRender::Style::Dotted);
    }
  }
}

void ThemePickerActivity::renderList() {
  const int themesPerPage = themePageCapacity(renderer, sleepMode_);
  const char* subtitle = sleepMode_ ? "Sleep" : "Home";
  const int titleFont = systemFontIdForPointSize(16);
  const int font = systemFontId();
  const int subtitleFont = systemFontIdForPointSize(8);
  SubPage::header(renderer, "Theme", subtitle);
  const int contentTop = themeListTop(renderer, font) + kThemeModeListGap;
  const int width = renderer.getScreenWidth();
  const int itemContentTopPadding = modeTextTopPadding(renderer, font);
  const int listItemHeight = SettingsListLayout::describedRowHeight(renderer, systemFontIdForPointSize(8));
  const int listItemGap = kModeItemGap;
  const int themeCount = sleepMode_ ? HomeTheme::sleepCount() : HomeTheme::count();
  const int themeTitleHeight = renderer.text.getLineHeight(font);
  const int themeTextWidth = std::max(8, width - 2 * kModeSideMargin - 40);

  const int fixedOptionCount = sleepMode_ ? kSleepFixedOptionCount : 0;
  if (sleepMode_) {
    const char* fixedLabels[] = {"Wallpaper", "Book Cover"};
    const char* fixedDescriptions[] = {"Tap to edit settings", "Tap to edit settings"};
    const int textWidth = std::max(8, width - 2 * kModeSideMargin - kModeCaretSize - kModeCaretGap);
    const int titleHeight = renderer.text.getLineHeight(font);
    for (int index = 0; index < fixedOptionCount; ++index) {
      const int y = contentTop + index * (listItemHeight + listItemGap);
      renderer.rectangle.fill(0, y, width, listItemHeight, static_cast<int>(GfxRenderer::FillTone::Paper));
      const char* translatedTitle = LanguageManager::translateText(fixedLabels[index]);
      const char* translatedDescription = LanguageManager::translateText(fixedDescriptions[index]);
      const std::string shownTitle = renderer.text.truncate(
          font, translatedTitle ? translatedTitle : "", textWidth, EpdFontFamily::REGULAR);
      const std::string shownDescription = renderer.text.truncate(
          subtitleFont, translatedDescription ? translatedDescription : "", textWidth, EpdFontFamily::REGULAR);
      const int titleY = y + itemContentTopPadding;
      renderer.text.render(font, kModeSideMargin, titleY, shownTitle.c_str(), true, EpdFontFamily::REGULAR);
      renderer.text.renderGray(subtitleFont, kModeSideMargin, titleY + titleHeight + 4, shownDescription.c_str(), true,
                               EpdFontFamily::REGULAR);
      const bool active = index == 0
                              ? SETTINGS.sleepScreen == SystemSetting::CUSTOM ||
                                    SETTINGS.sleepScreen == SystemSetting::TRANSPARENT
                              : SETTINGS.sleepScreen == SystemSetting::COVER;
      Toggle::render(renderer, width - 24, y, listItemHeight, active, false);
    }
  }

  const int fixedOptionsHeight = fixedOptionCount * listItemHeight + std::max(0, fixedOptionCount - 1) * listItemGap;
  const int newThemeY = contentTop + fixedOptionsHeight;
  const int themeListTop = newThemeY + listItemHeight + listItemGap;
  const int newThemeTitleFont = systemFontId();
  const int newThemeSubtitleFont = systemFontIdForPointSize(8);
  const char* newThemeTitle = LanguageManager::translateText("New theme +");
  const char* newThemeSubtitle = LanguageManager::translateText("Create a new theme");
  const int newThemeTitleY = newThemeY + itemContentTopPadding;
  const int newThemeSubtitleY = newThemeTitleY + renderer.text.getLineHeight(newThemeTitleFont) + 4;
  renderer.rectangle.fill(0, newThemeY, width, listItemHeight, static_cast<int>(GfxRenderer::FillTone::Paper));
  renderer.text.render(newThemeTitleFont, kModeSideMargin, newThemeTitleY,
                       newThemeTitle ? newThemeTitle : "", true, EpdFontFamily::REGULAR);
  renderer.text.renderGray(newThemeSubtitleFont, kModeSideMargin, newThemeSubtitleY,
                           newThemeSubtitle ? newThemeSubtitle : "", true, EpdFontFamily::REGULAR);
  renderer.bitmap.icon(LibraryFilterRight, width - kModeSideMargin - kModeCaretSize,
                       newThemeY + (listItemHeight - kModeCaretSize) / 2, kModeCaretSize, kModeCaretSize);
  const int themeRowHeight = listItemHeight;
  const int themeRowGap = listItemGap;
  const int themePageCount = std::max(1, (themeCount + themesPerPage - 1) / themesPerPage);
  const int themeCursor = sleepMode_ ? listCursor_ - fixedOptionCount - 1 : listCursor_ - 1;
  const int themePage = std::min(themePageCount - 1, std::max(0, themeCursor) / themesPerPage);
  const int pageStart = themePage * themesPerPage;
  const int pageEnd = std::min(themeCount, pageStart + themesPerPage);
  for (int i = pageStart; i < pageEnd; ++i) {
    const int visibleIndex = i - pageStart;
    const int y = themeListTop + visibleIndex * (themeRowHeight + themeRowGap);
    const HomeTheme::Theme& theme = sleepMode_ ? HomeTheme::sleepAt(i) : HomeTheme::at(i);
    renderer.rectangle.fill(0, y, width, themeRowHeight, static_cast<int>(GfxRenderer::FillTone::Paper));
    const char* translatedName = LanguageManager::translateText(theme.name);
    const std::string shownName = renderer.text.truncate(
        font, translatedName ? translatedName : "", themeTextWidth, EpdFontFamily::REGULAR);
    const int titleY = y + itemContentTopPadding;
    renderer.text.render(font, kModeSideMargin, titleY, shownName.c_str(), true, EpdFontFamily::REGULAR);
    const bool imageSleepTheme = sleepMode_ &&
                                 (theme.sleepScreenMode == SystemSetting::CUSTOM ||
                                  theme.sleepScreenMode == SystemSetting::COVER ||
                                  theme.sleepScreenMode == SystemSetting::TRANSPARENT);
    if (!imageSleepTheme) {
      const char* layout = LanguageManager::translateText(HomeTheme::layoutLabel(theme.layout));
      const std::string shownLayout = renderer.text.truncate(
          subtitleFont, layout ? layout : "", themeTextWidth, EpdFontFamily::REGULAR);
      renderer.text.renderGray(subtitleFont, kModeSideMargin, titleY + themeTitleHeight + 4, shownLayout.c_str(), true,
                               EpdFontFamily::REGULAR);
    }
    const int activeIndex = sleepMode_ ? HomeTheme::sleepActiveIndex() : HomeTheme::activeIndex();
    const bool layoutActive = !sleepMode_ || SETTINGS.sleepScreen == SystemSetting::WIDGET;
    Toggle::render(renderer, width - 24, y, themeRowHeight, layoutActive && activeIndex == i, false);
  }
  if (sleepMode_) {
    for (int index = 0; index + 1 < fixedOptionCount; ++index) {
      const int y = contentTop + index * (listItemHeight + listItemGap);
      const int dividerY = y + listItemHeight - 1;
      renderer.line.render(SettingsListLayout::kDividerInset, dividerY,
                           width - SettingsListLayout::kDividerInset, dividerY, true,
                           LineRender::Style::Dotted);
    }
    renderer.line.render(SettingsListLayout::kDividerInset, newThemeY - 1,
                         width - SettingsListLayout::kDividerInset, newThemeY - 1, true,
                         LineRender::Style::Dotted);
  }
  const int newThemeDividerY = newThemeY + listItemHeight - 1;
  renderer.line.render(SettingsListLayout::kDividerInset, newThemeDividerY,
                       width - SettingsListLayout::kDividerInset, newThemeDividerY, true,
                       LineRender::Style::Dotted);
  for (int i = pageStart; i + 1 < pageEnd; ++i) {
    const int visibleIndex = i - pageStart;
    const int y = themeListTop + visibleIndex * (themeRowHeight + themeRowGap);
    const int dividerY = y + themeRowHeight - 1;
    renderer.line.render(SettingsListLayout::kDividerInset, dividerY,
                         width - SettingsListLayout::kDividerInset, dividerY, true,
                         LineRender::Style::Dotted);
  }
  if (themePageCount > 1) {
    const int indicatorHeight = themesPerPage * themeRowHeight + (themesPerPage - 1) * themeRowGap;
    Paginator::render(renderer, themePage, themePageCount, width - 10, themeListTop, indicatorHeight);
  }
}

void ThemePickerActivity::openSleepWallpaperSettings(const bool bookCover, const bool fixedOption) {
  enterNewActivity(new SleepWallpaperActivity(
      renderer, mappedInput,
      [this, bookCover, fixedOption] {
        sleepScreenMode_ = bookCover ? SystemSetting::COVER : SETTINGS.sleepScreen;
        sleepWallpaperSettingsBookCover_ = bookCover;
        sleepWallpaperSettingsFixedOption_ = fixedOption;
        sleepWallpaperSettingsFinished_ = true;
      },
      bookCover));
}

void ThemePickerActivity::saveSleepSpecialTheme(const char* name, const uint8_t mode) {
  if (!creatingTheme_ || !editingSleep_) return;

  layout_ = HomeTheme::Layout::OneByTwo;
  initializeNewThemeEditor();
  sleepScreenMode_ = mode;
  SETTINGS.sleepScreen = mode;
  SETTINGS.saveToFile();

  const int index = HomeTheme::addSleep(
      layout_, widgets_, borders_, backgrounds_, carouselStyles_, carouselLabels_, carouselLabelColors_,
      carouselShadowStyles_, heatmapViews_, descriptionTitles_, descriptionAuthors_, descriptionProgress_,
      descriptionRatings_, recentTitles_, recentAuthors_, recentProgress_, recentRatings_, carouselProgress_,
      carouselFullHeight_, statisticsSummary_, libraryFolders_, HomeTheme::slotCount(layout_));
  if (index < 0) return;

  HomeTheme::renameSleep(index, name);
  HomeTheme::setImageSettings(index, true, imagePaths_, imageCropToFill_, imagePadding_, imageCropAnchorX_,
                              imageCropAnchorY_);
  const char* imagePath = mode == SystemSetting::COVER ? "" : SETTINGS.sleepCustomBmp;
  HomeTheme::setSleepSettings(index, mode, imagePath, SETTINGS.sleepImageQuality);
  selected_ = index;
  listCursor_ = index + 1;
  creatingTheme_ = false;
  editingExisting_ = false;
  screen_ = Screen::List;
  render();
}

void ThemePickerActivity::applySelectedSleepScreenMode() {
  if (!sleepMode_) return;
  const uint8_t mode = HomeTheme::sleepScreenMode(selected_);
  if (mode == SystemSetting::CUSTOM || mode == SystemSetting::COVER || mode == SystemSetting::TRANSPARENT) {
    SETTINGS.sleepScreen = mode;
    SETTINGS.setSleepCustomBmpFromInput(HomeTheme::sleepAt(selected_).sleepCustomBmp);
    SETTINGS.sleepImageQuality = HomeTheme::sleepAt(selected_).sleepImageQuality;
    SETTINGS.saveToFile();
  } else {
    SETTINGS.sleepScreen = SystemSetting::WIDGET;
    SETTINGS.saveToFile();
  }
}

void ThemePickerActivity::activateSleepTheme(const int index) {
  if (!sleepMode_) return;
  selected_ = index;
  HomeTheme::activateSleep(index);
  applySelectedSleepScreenMode();
}

void ThemePickerActivity::renderLayoutPicker() {
  const int contentTop = SubPage::header(renderer, "Choose layout") + kThemeModeListGap;
  const int font = systemFontId();
  const int width = renderer.getScreenWidth();
  const int availableHeight = std::max(1, renderer.getScreenHeight() - contentTop);
  const int sectionHeight = availableHeight / kLayoutsPerPage;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS

  const int previewWidth = width / 3;
#else
  const int previewWidth = std::min(150, width / 3);
#endif
  const int optionCount = layoutCount();
  const int pageStart = (layoutSelection_ / kLayoutsPerPage) * kLayoutsPerPage;
  for (int pageIndex = 0; pageIndex < kLayoutsPerPage; ++pageIndex) {
    const int index = pageStart + pageIndex;
    if (index >= optionCount) continue;
    const int y = contentTop + pageIndex * sectionHeight;
    renderer.rectangle.fill(0, y, width, sectionHeight, static_cast<int>(GfxRenderer::FillTone::Paper));
    const int previewHeight = std::max(40, sectionHeight - 28);
    const int previewX = UiLayout::PAGE_INSET;
    const int previewY = y + (sectionHeight - previewHeight) / 2;
    const int gap = 6;
    const HomeTheme::Layout layout = layoutAtIndex(index);
    const int previewSlots = layout == HomeTheme::Layout::OneByOne ? 1 : HomeTheme::slotCount(layout);
    for (int slot = 0; slot < previewSlots; ++slot) {
      const LayoutCellBounds cell = layoutCellBounds(layout, previewX, previewY, previewWidth, previewHeight, slot, gap);
      renderer.rectangle.fill(cell.x, cell.y, cell.width, cell.height,
                              static_cast<int>(GfxRenderer::FillTone::Paper));
      renderer.rectangle.render(cell.x, cell.y, cell.width, cell.height, true);
    }
    const char* label = HomeTheme::layoutLabel(layout);
    const int labelAvailableWidth = std::max(8, width - UiLayout::PAGE_INSET * 2 - previewWidth - 20);
    const std::string shownLabel = renderer.text.truncate(font, label, labelAvailableWidth, EpdFontFamily::REGULAR);
    const int labelWidth = renderer.text.getWidth(font, shownLabel.c_str());
    renderer.text.render(font, width - labelWidth - SettingsListLayout::kDividerInset,
                         y + (sectionHeight - renderer.text.getLineHeight(font)) / 2, shownLabel.c_str(), true,
                         EpdFontFamily::REGULAR);
    if (pageIndex + 1 < kLayoutsPerPage) {
      renderer.line.render(SettingsListLayout::kDividerInset, y + sectionHeight - 1,
                           width - SettingsListLayout::kDividerInset, y + sectionHeight - 1, true,
                           LineRender::Style::Dotted);
    }
  }
}

void ThemePickerActivity::renderThemeActionPopup() {
  std::vector<std::string> values;
  if (sleepFixedOptionPopup_) {
    values.emplace_back("Edit");
  } else {
    static const char* const labels[] = {"Rename", "Edit", "Delete"};
    for (const char* label : labels) values.emplace_back(label);
  }
  const PopUpBounds box = PopUp::bounds(renderer, static_cast<int>(values.size()));
  PopUp::background(renderer, box);
  const char* title = sleepFixedOptionPopup_
                          ? LanguageManager::translateText(sleepFixedOption_ == 1 ? "Book Cover" : "Wallpaper")
                          : LanguageManager::translateText("Theme");
  PopUp::title(renderer, box, title);
  PopUp::list(renderer, box, values, themeActionSelected_, 0);
  PopUp::border(renderer, box);
}

void ThemePickerActivity::renderWidgetPicker() {
  const int contentTop = SubPage::header(renderer, "Layout Builder") + kThemeModeListGap;
  const PreviewBounds preview = widgetPreviewBounds(renderer, contentTop);
  const int previewX = preview.x;
  const int previewY = preview.y;
  const int previewW = preview.width;
  const int previewH = preview.height;
  renderer.rectangle.fill(previewX, previewY, previewW, previewH, false);

  const int layoutX = previewX;
  const int layoutY = previewY;
  const int layoutW = previewW;
  const int layoutH = previewH;
  const int columns = layoutColumns(layout_);
  const int rows = layoutRows(layout_);
  const int cellW = layoutW / columns;
  const int cellH = layoutH / rows;
  const int widgetPageCount = layout_ == HomeTheme::Layout::OneByOne ? oneByOneWidgetCount(widgets_) : 0;
  const int widgetPage = widgetPageCount <= 0 ? 0 : std::min(widgetPageCount - 1, std::max(0, widgetPageIndex_));
  const int firstSlot = layout_ == HomeTheme::Layout::OneByOne
                            ? oneByOneSlotAtPage(widgets_, widgetPage)
                            : 0;
  const int pageCount = layout_ == HomeTheme::Layout::OneByOne ? widgetOptionCount(layout_, editingSleep_) : 0;
  const int page = pageCount <= 0 ? 0 : std::min(pageCount - 1,
                                                  std::max(0, widgetOptionIndex(layout_, editingSleep_, widgets_[firstSlot])));
  const int lastSlot = layout_ == HomeTheme::Layout::OneByOne ? firstSlot + 1 : HomeTheme::slotCount(layout_);
  if (layout_ == HomeTheme::Layout::OneByOne) {

    renderWidgetPreview(widgets_[firstSlot], layoutX, layoutY, cellW, cellH, backgrounds_[firstSlot] != 0,
                        carouselStyles_[firstSlot], carouselLabels_[firstSlot] != 0,
                        carouselLabelColors_[firstSlot], carouselShadowStyles_[firstSlot],
                        heatmapViews_[firstSlot], libraryFolders_[firstSlot], imagePaths_[firstSlot],
                        imageCropToFill_[firstSlot] != 0,
                        imagePadding_[firstSlot] != 0,
                        imageCropAnchorX_[firstSlot] / 255.0f, imageCropAnchorY_[firstSlot] / 255.0f,
                        descriptionTitles_[firstSlot] != 0, descriptionAuthors_[firstSlot] != 0,
                        descriptionProgress_[firstSlot] != 0, descriptionRatings_[firstSlot] != 0,
                        recentTitles_[firstSlot] != 0, recentAuthors_[firstSlot] != 0,
                        recentProgress_[firstSlot] != 0, recentRatings_[firstSlot] != 0,
                        carouselProgress_[firstSlot] != 0, carouselFullHeight_[firstSlot] != 0,
                        statisticsSummary_[firstSlot] != 0, streakCompact_[firstSlot] != 0, false, false, false, true,
                        firstSlot);
  } else {


    for (int slot = 0; slot < HomeTheme::slotCount(layout_); ++slot) {
      const LayoutCellBounds cell = layoutCellBounds(layout_, layoutX, layoutY, layoutW, layoutH, slot);
      renderWidgetPreview(widgets_[slot], cell.x, cell.y, cell.width, cell.height, backgrounds_[slot] != 0,
                          carouselStyles_[slot], carouselLabels_[slot] != 0, carouselLabelColors_[slot],
                          carouselShadowStyles_[slot], heatmapViews_[slot], libraryFolders_[slot], imagePaths_[slot],
                          imageCropToFill_[slot] != 0,
                          imagePadding_[slot] != 0,
                          imageCropAnchorX_[slot] / 255.0f, imageCropAnchorY_[slot] / 255.0f,
                          descriptionTitles_[slot] != 0, descriptionAuthors_[slot] != 0,
                          descriptionProgress_[slot] != 0, descriptionRatings_[slot] != 0,
                          recentTitles_[slot] != 0, recentAuthors_[slot] != 0,
                          recentProgress_[slot] != 0, recentRatings_[slot] != 0, carouselProgress_[slot] != 0,
                          carouselFullHeight_[slot] != 0, statisticsSummary_[slot] != 0, streakCompact_[slot] != 0,
                          isMostCompactRow(layout_, slot),
                          layout_ == HomeTheme::Layout::OneByThree ||
                              (isHalfStackLayout(layout_) && halfStackRowPercent(layout_, slot) < 40) ||
                              (isFourStackLayout(layout_) && fourStackRowPercent(layout_, slot) < 40),
                          false, true,
                          slot);
    }
  }

  if (layout_ == HomeTheme::Layout::OneByOne) {
    if (pageCount > 1) {
      constexpr int containerRadius = 22;
      constexpr int iconSize = 26;
      constexpr int edgeMargin = 10;
      const int centerY = layoutY + layoutH / 2;
      const auto drawCaret = [&](const int centerX, const uint8_t* icon) {
        renderer.circle.render(centerX, centerY, containerRadius, true);
        renderer.circle.render(centerX, centerY, containerRadius - 2, false);
        renderer.bitmap.icon(icon, centerX - iconSize / 2, centerY - iconSize / 2, iconSize, iconSize);
      };
      if (page > 0) drawCaret(edgeMargin + containerRadius, LibraryFilterLeft);
      if (page + 1 < pageCount) {
        drawCaret(renderer.getScreenWidth() - edgeMargin - containerRadius, LibraryFilterRight);
      }

      constexpr int bottomMargin = 12;
      constexpr int dotRadius = 6;
      constexpr int dotGap = 10;
      const int totalWidth = pageCount * dotRadius * 2 + (pageCount - 1) * dotGap;
      const int left = (renderer.getScreenWidth() - totalWidth) / 2;
      const int centerYBottom = layoutY + layoutH - bottomMargin - dotRadius;
      int cursorX = left;
      for (int index = 0; index < pageCount; ++index) {
        if (index == page) {
          renderer.circle.render(cursorX + dotRadius, centerYBottom, dotRadius, true);
        } else {
          renderer.circle.render(cursorX + dotRadius, centerYBottom, dotRadius, true);
          renderer.circle.render(cursorX + dotRadius, centerYBottom, dotRadius - 2, false);
        }
        cursorX += dotRadius * 2;
        if (index + 1 < pageCount) cursorX += dotGap;
      }
    }
  }

  if (layout_ == HomeTheme::Layout::OneByThree || isHalfStackLayout(layout_) || isFourStackLayout(layout_)) {
    const int dividerCount = isFourStackLayout(layout_) ? 3 : 2;
    for (int divider = 0; divider < dividerCount; ++divider) {
      const LayoutCellBounds cell = layoutCellBounds(layout_, layoutX, layoutY, layoutW, layoutH, divider);
      renderDividerBorder(borders_[divider], layoutX, cell.y + cell.height, layoutW);
    }
  } else {
    renderBorder(borders_[firstSlot], layoutX, layoutY, layoutW, layoutH);
  }
  if (layout_ != HomeTheme::Layout::OneByOne) {
    const int dividerCount = isFourStackLayout(layout_) ? 3
                             : layout_ == HomeTheme::Layout::OneByThree || isHalfStackLayout(layout_) ? 2 : 1;
    for (int divider = 0; divider < dividerCount; ++divider) {
      const LayoutCellBounds cell = layoutCellBounds(layout_, layoutX, layoutY, layoutW, layoutH, divider);
      const BorderIconBounds icon = borderIconBounds(cell.x, cell.y, cell.width, cell.height);
      renderer.rectangle.fill(icon.x - 3, icon.y - 3, icon.size + 6, icon.size + 6, false);
      renderer.rectangle.render(icon.x - 3, icon.y - 3, icon.size + 6, icon.size + 6, true);
      renderer.icon.render(ThemeBorder, icon.x, icon.y, icon.size, icon.size);
    }
  }

  for (int slot = firstSlot; slot < lastSlot; ++slot) {
    const int visualSlot = layout_ == HomeTheme::Layout::OneByOne ? 0 : slot;
    const LayoutCellBounds cell = layoutCellBounds(layout_, layoutX, layoutY, layoutW, layoutH, visualSlot);
    const int cellX = cell.x;
    const int cellY = cell.y;
    const int cellW = cell.width;
    const int cellH = cell.height;
    if (supportsCarouselSettings(widgets_[slot])) {
      const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
      renderer.rectangle.fill(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, false);
      renderer.rectangle.render(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, true);
      renderer.bitmap.icon(Setting, settings.x, settings.y, settings.size, settings.size);
    }
    if (supportsShortcutSettings(widgets_[slot])) {
      const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
      renderer.rectangle.fill(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, false);
      renderer.rectangle.render(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, true);
      renderer.bitmap.icon(Setting, settings.x, settings.y, settings.size, settings.size);
    }
    if (supportsHeatmapSettings(widgets_[slot])) {
      const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
      renderer.rectangle.fill(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, false);
      renderer.rectangle.render(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, true);
      renderer.bitmap.icon(Setting, settings.x, settings.y, settings.size, settings.size);
    }
#if FREEINK_DEVICE_STICKY
    if (supportsTemperatureSettings(widgets_[slot])) {
      const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
      renderer.rectangle.fill(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, false);
      renderer.rectangle.render(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, true);
      renderer.bitmap.icon(Setting, settings.x, settings.y, settings.size, settings.size);
    }
#endif
    if (supportsLibrarySettings(widgets_[slot])) {
      const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
      renderer.rectangle.fill(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, false);
      renderer.rectangle.render(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, true);
      renderer.bitmap.icon(Setting, settings.x, settings.y, settings.size, settings.size);
    }
    if (supportsDescriptionSettings(widgets_[slot])) {
      const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
      renderer.rectangle.fill(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, false);
      renderer.rectangle.render(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, true);
      renderer.bitmap.icon(Setting, settings.x, settings.y, settings.size, settings.size);
    }
    if (supportsImageSettings(widgets_[slot])) {
      const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
      renderer.rectangle.fill(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, false);
      renderer.rectangle.render(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, true);
      renderer.bitmap.icon(Setting, settings.x, settings.y, settings.size, settings.size);
    }
    if (supportsStatisticsSettings(widgets_[slot])) {
      const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
      renderer.rectangle.fill(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, false);
      renderer.rectangle.render(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, true);
      renderer.bitmap.icon(Setting, settings.x, settings.y, settings.size, settings.size);
    }
    if (supportsTodaysReadingSettings(widgets_[slot])) {
      const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
      renderer.rectangle.fill(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, false);
      renderer.rectangle.render(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, true);
      renderer.bitmap.icon(Setting, settings.x, settings.y, settings.size, settings.size);
    }
    if (supportsStreaksSettings(widgets_[slot])) {
      const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
      renderer.rectangle.fill(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, false);
      renderer.rectangle.render(settings.x - 4, settings.y - 4, settings.size + 8, settings.size + 8, true);
      renderer.bitmap.icon(Setting, settings.x, settings.y, settings.size, settings.size);
    }
  }
}

void ThemePickerActivity::renderDividerBorder(const HomeTheme::Border border, const int x, const int y,
                                              const int width) {
  if (width <= 0) return;
  switch (border) {
    case HomeTheme::Border::Subtle:
      renderer.line.render(x, y, x + width, y, true, LineRender::Style::Dotted);
      break;
    case HomeTheme::Border::Normal:
      renderer.line.render(x, y, x + width, y, true);
      break;
    case HomeTheme::Border::Thick:
      for (int offset = -1; offset <= 1; ++offset) {
        renderer.line.render(x, y + offset, x + width, y + offset, true);
      }
      break;
    case HomeTheme::Border::None:
    default:
      break;
  }
}

void ThemePickerActivity::renderBorder(const HomeTheme::Border border, const int x, const int y, const int width,
                                       const int height) {
  if (width <= 0 || height <= 0) return;
  if (isHalfStackLayout(layout_)) {
    for (int row = 1; row < 3; ++row) {
      const LayoutCellBounds cell = layoutCellBounds(layout_, x, y, width, height, row - 1);
      const int dividerY = cell.y + cell.height;
      switch (border) {
        case HomeTheme::Border::Subtle:
          renderer.line.render(x, dividerY, x + width, dividerY, true, LineRender::Style::Dotted);
          break;
        case HomeTheme::Border::Normal:
          renderer.line.render(x, dividerY, x + width, dividerY, true);
          break;
        case HomeTheme::Border::Thick:
          for (int offset = -1; offset <= 1; ++offset) {
            renderer.line.render(x, dividerY + offset, x + width, dividerY + offset, true);
          }
          break;
        case HomeTheme::Border::None:
        default:
          break;
      }
    }
    return;
  }
  if (layout_ == HomeTheme::Layout::OneByOne) {
    if (border == HomeTheme::Border::None) return;
    const int thickness = border == HomeTheme::Border::Thick ? 3 : 1;
    for (int offset = 0; offset < thickness; ++offset) {
      renderer.rectangle.render(x + offset, y + offset, width - offset * 2, height - offset * 2, true,
                                false, false);
    }
    return;
  }
  const int columns = layoutColumns(layout_);
  const int cellW = width / columns;
  const int rows = layoutRows(layout_);
  const int cellH = height / rows;
  switch (border) {
    case HomeTheme::Border::Subtle:
      for (int row = 1; row < rows; ++row) {
        renderer.line.render(x, y + row * cellH, x + width, y + row * cellH, true, LineRender::Style::Dotted);
      }
      if (columns == 2) renderer.line.render(x + cellW, y, x + cellW, y + height, true, LineRender::Style::Dotted);
      break;
    case HomeTheme::Border::Normal:
      for (int row = 1; row < rows; ++row) {
        renderer.line.render(x, y + row * cellH, x + width, y + row * cellH, true);
      }
      if (columns == 2) renderer.line.render(x + cellW, y, x + cellW, y + height, true);
      break;
    case HomeTheme::Border::Thick:
      for (int offset = -1; offset <= 1; ++offset) {
        for (int row = 1; row < rows; ++row) {
          renderer.line.render(x, y + row * cellH + offset, x + width, y + row * cellH + offset, true);
        }
        if (columns == 2) renderer.line.render(x + cellW + offset, y, x + cellW + offset, y + height, true);
      }
      break;
    case HomeTheme::Border::None:
    default:
      break;
  }
}

void ThemePickerActivity::renderWidgetPreview(const HomeTheme::Widget widget, int x, int y,
                                              int width, int height, const bool background,
                                              const HomeTheme::CarouselStyle style, const bool showLabel,
                                              const HomeTheme::CarouselLabelColor labelColor,
                                              const HomeTheme::CarouselShadowStyle shadowStyle,
                                              const HomeTheme::HeatmapView heatmapView,
                                              const char (*libraryFolders)[128], const char* imagePath,
                                              const bool imageCropToFill, const bool imagePadding,
                                              const float imageCropAnchorX, const float imageCropAnchorY,
                                              const bool descriptionShowTitle,
                                              const bool descriptionShowAuthor, const bool descriptionShowProgress,
                                              const bool descriptionShowRating,
                                              const bool recentShowTitle, const bool recentShowAuthor,
                                              const bool recentShowProgress, const bool recentShowRating,
                                              const bool carouselShowProgress, const bool carouselFullHeight,
                                              const bool statisticsSummary, const bool streakCompact,
                                              const bool compact20, const bool sideBySideStats,
                                              const bool stackedHeatmapPreview, const bool showEmptyAddLabel,
                                              const int layoutSlot, const bool widgetSelectorPreview) {
  if (width <= 0 || height <= 0) return;
  const bool slide = HomeTheme::isProjectedCarouselStyle(style) &&
                     (widget == HomeTheme::Widget::Carousel || widget == HomeTheme::Widget::Favorites);
  int previewInset = compactWidgetVerticalInset(layout_, layoutSlot);
  const bool carousel40 = widget == HomeTheme::Widget::Carousel &&
                          (isHalfStackLayout(layout_) || isFourStackLayout(layout_)) &&
                          (isFourStackLayout(layout_) ? fourStackRowPercent(layout_, layoutSlot)
                                                       : halfStackRowPercent(layout_, layoutSlot)) == 40;
  const bool carouselCompactRow = metalioCarouselFitsRowHeight(layout_, layoutSlot);
  if (carousel40 || carouselCompactRow) {
    previewInset = 10;
  }
  const bool carouselKeepsInternalInset =
      widget == HomeTheme::Widget::Carousel &&
      ((style == HomeTheme::CarouselStyle::Centered && isHalfStack50Row(layout_, layoutSlot)) || carousel40 ||
       carouselCompactRow);
  const bool widgetKeepsInternalInset = widget == HomeTheme::Widget::TodaysReading ||
                                       widget == HomeTheme::Widget::TodaysStat ||
                                       widget == HomeTheme::Widget::Heatmap ||
                                       (widget == HomeTheme::Widget::Recent &&
                                        metalioRecentFitsRowHeight(layout_, layoutSlot)) ||
                                       carouselKeepsInternalInset;
  if (previewInset >= 0 && !widgetKeepsInternalInset && !slide) {
    y += previewInset;
    height = std::max(1, height - previewInset * 2);
  }
  const bool compactWidgetLayout = useOneByTwoWidgetLayout(layout_, layoutSlot);

  switch (widget) {
    case HomeTheme::Widget::Carousel:
      {
        const bool largeCenterPreview =
            style == HomeTheme::CarouselStyle::Centered &&
            ((layoutSlot >= 0 && isHalfStackLayout(layout_) && halfStackRowPercent(layout_, layoutSlot) == 50) ||
             (layout_ == HomeTheme::Layout::OneByTwo && SETTINGS.hiddenMenu != 0));
      carousel_.preview(x, y, width, height, background, style, showLabel, labelColor, shadowStyle,
                        carouselShowProgress, carouselFullHeight,
                        isCompactLayout(layout_) && !largeCenterPreview,
                        largeCenterPreview,
                        (!slide && (carousel40 || carouselCompactRow)) ? (carouselFullHeight ? 10 : 20) : -1,
                        projectedCarouselCardCount(layout_, layoutSlot, style));
      }
      break;
    case HomeTheme::Widget::Recent:
      recent_.preview(x, y, width, height, background, style, showLabel, labelColor, shadowStyle, recentShowTitle,
                      recentShowAuthor, recentShowProgress, recentShowRating, carouselFullHeight,
                      metalioRecentFitsRowHeight(layout_, layoutSlot));
      break;
    case HomeTheme::Widget::RecentGrid:
      recentGrid_.preview(x, y, width, height);
      break;
    case HomeTheme::Widget::Flow:
      flow_.preview(x, y, width, height, layout_ == HomeTheme::Layout::OneByOne);
      break;
    case HomeTheme::Widget::VerticalBookshelf:
      verticalBookshelf_.preview(renderer, x, y, width, height);
      break;
    case HomeTheme::Widget::Shortcuts:
      shortcut_.render(x, y, width, height, compactWidgetLayout, shortcutItems_);
      break;
    case HomeTheme::Widget::Clock:
      clock_.render(x, y, width, height, compactWidgetLayout, compact20);
      break;
    case HomeTheme::Widget::Calendar:
      calendar_.render(x, y, width, height, compactWidgetLayout);
      break;
#if FREEINK_DEVICE_STICKY
    case HomeTheme::Widget::Temperature:
      temperature_.preview(x, y, width, height);
      break;
    case HomeTheme::Widget::Humidity:
      humidity_.preview(x, y, width, height);
      break;
#endif
    case HomeTheme::Widget::TodaysReading:
      todaysReading_.preview(x, y, width, height,
                             layout_ == HomeTheme::Layout::OneByThree ||
                                 (isHalfStackLayout(layout_) && halfStackRowPercent(layout_, layoutSlot) < 40) ||
                                 (isFourStackLayout(layout_) && fourStackRowPercent(layout_, layoutSlot) < 40),
                             compact20,
                             layout_ == HomeTheme::Layout::OneByThree ||
                                 (isHalfStackLayout(layout_) && halfStackRowPercent(layout_, layoutSlot) == 30) ||
                                 (isFourStackLayout(layout_) && fourStackRowPercent(layout_, layoutSlot) == 30),
                             compactWidgetVerticalInset(layout_, layoutSlot));
      break;
    case HomeTheme::Widget::TodaysStat:
      todaysStat_.preview(x, y, width, height,
                          layout_ == HomeTheme::Layout::OneByThree ||
                              (isHalfStackLayout(layout_) && halfStackRowPercent(layout_, layoutSlot) < 40) ||
                              (isFourStackLayout(layout_) && fourStackRowPercent(layout_, layoutSlot) < 40),
                          compact20,
                          layout_ == HomeTheme::Layout::OneByThree ||
                              (isHalfStackLayout(layout_) && halfStackRowPercent(layout_, layoutSlot) == 30) ||
                              (isFourStackLayout(layout_) && fourStackRowPercent(layout_, layoutSlot) == 30),
                          todaysReadingStyles_[layoutSlot],
                          layoutSlot < 0 || todaysStatProgress_[layoutSlot] != 0);
      break;
    case HomeTheme::Widget::Statistics:
      weeklyStatistics_.preview(x, y, width, height, compactWidgetLayout,
                                layoutSlot >= 0 ? statisticsStyles_[layoutSlot] : HomeTheme::StatisticsStyle::BarChart,
                                statisticsSummary && !(layoutSlot >= 0 &&
                                    statisticsStyles_[layoutSlot] == HomeTheme::StatisticsStyle::TopBooks &&
                                    (isHalfStackLayout(layout_) || isFourStackLayout(layout_)) &&
                                    stackRowPercent(layout_, layoutSlot) < 40));
      break;
    case HomeTheme::Widget::Streaks:
      {
        const bool compact = isHalfStack50Row(layout_, layoutSlot)
                                 ? false
                                 : compactWidgetLayout || streakCompact;
        const bool monthly = !compact &&
                             (layout_ == HomeTheme::Layout::OneByTwo ||
                              isHalfStack50Row(layout_, layoutSlot));
        streaks_.preview(x, y, width, height, monthly, compact, compact20);
      }
      break;
    case HomeTheme::Widget::Image:
      if (widgetSelectorPreview) {
        renderer.rectangle.fill(x, y, width, height, false);
        const int titleFont = systemFontId();
        const int descriptionFont = systemFontIdForPointSize(8);
        const bool hasImage = imagePath != nullptr && imagePath[0] != '\0';
        const char* title = LanguageManager::translateText("Add image");
        const char* description = hasImage ? "" : LanguageManager::translateText("Save image on \"widgets\" folder.");
        const int titleHeight = renderer.text.getLineHeight(titleFont);
        const int descriptionHeight = hasImage ? 0 : renderer.text.getLineHeight(descriptionFont);
        const int contentHeight = titleHeight + (hasImage ? 0 : 4 + descriptionHeight);
        const int titleY = y + std::max(0, (height - contentHeight) / 2);
        const int descriptionY = titleY + titleHeight + 4;
        const int textWidth = std::max(8, width - 20);
        const std::string shownTitle = renderer.text.truncate(
            titleFont, title ? title : "", textWidth, EpdFontFamily::REGULAR);
        const std::string shownDescription = renderer.text.truncate(
            descriptionFont, description ? description : "", textWidth, EpdFontFamily::REGULAR);
        const int titleWidth = renderer.text.getWidth(titleFont, shownTitle.c_str(), EpdFontFamily::REGULAR);
        const int descriptionWidth = hasImage
                                         ? 0
                                         : renderer.text.getWidth(descriptionFont, shownDescription.c_str(),
                                                                   EpdFontFamily::REGULAR);
        renderer.text.render(titleFont, x + std::max(0, (width - titleWidth) / 2), titleY, shownTitle.c_str(), true,
                             EpdFontFamily::REGULAR);
        if (!hasImage) {
          renderer.text.renderGray(descriptionFont, x + std::max(0, (width - descriptionWidth) / 2), descriptionY,
                                   shownDescription.c_str(), true, EpdFontFamily::REGULAR);
        }
      } else {
        imageWidget_.render(x, y, width, height, imagePath, imageCropToFill, imagePadding, imageCropAnchorX,
                            imageCropAnchorY);
      }
      break;
    case HomeTheme::Widget::Favorites:
      favorites_.preview(x, y, width, height, background, style, showLabel, labelColor, shadowStyle,
                         carouselFullHeight, compactWidgetLayout, projectedCarouselCardCount(layout_, layoutSlot, style));
      break;
    case HomeTheme::Widget::Heatmap:
      {
        const bool heatmapOneByTwo = layout_ == HomeTheme::Layout::OneByTwo ||
                                     isHalfStack50Row(layout_, layoutSlot);
        const bool heatmapCompact = compactWidgetLayout || heatmapOneByTwo;
        const bool heatmapThirtyPercent =
            (isHalfStackLayout(layout_) && halfStackRowPercent(layout_, layoutSlot) == 30) ||
            (isFourStackLayout(layout_) && fourStackRowPercent(layout_, layoutSlot) == 30);
        const int heatmapVerticalInset =
            heatmapThirtyPercent
                ? 10
                : layout_ == HomeTheme::Layout::OneByThree
                ? UiLayout::WIDGET_VERTICAL_INSET
                : compactWidgetVerticalInset(layout_, layoutSlot);
      heatmap_.preview(x, y, width, height, HomeTheme::HeatmapView::Monthly, false, labelColor,
                       stackedHeatmapPreview || heatmapCompact,
                       compactWidgetLayout && !compact20, compact20,
                       layout_ == HomeTheme::Layout::OneByThree,
                       sideBySideStats, compact20, heatmapVerticalInset);
      }
      break;
    case HomeTheme::Widget::Library:
      drawLibraryPreviewPlaceholders(renderer, x, y, width, height, background, showLabel,
                                     compactWidgetLayout);
      break;
    case HomeTheme::Widget::Description:
      description_.render(0, x, y, width, height, background, showLabel, labelColor, shadowStyle,
                          descriptionShowTitle, descriptionShowAuthor, descriptionShowProgress,
                          descriptionShowRating, compactWidgetLayout, true);
      break;
    case HomeTheme::Widget::Empty:
    default:
      renderer.rectangle.fill(x, y, width, height, false);
      {
        const int labelFont = systemFontId();
        const char* label = showEmptyAddLabel ? LanguageManager::translateText("Add widget +")
                                              : LanguageManager::translateText("Empty");
        const int labelWidth = renderer.text.getWidth(labelFont, label);
        const int labelY = y + (height - renderer.text.getLineHeight(labelFont)) / 2;
        renderer.text.render(labelFont, x + std::max(0, (width - labelWidth) / 2), labelY, label, true,
                             EpdFontFamily::REGULAR);
      }
      break;
  }
}

void ThemePickerActivity::renderWidgetPopup() {
  const int options = widgetOptionCount(layout_, editingSleep_);
  SubPage::header(renderer, "Choose widget");
  const WidgetGridBounds box = widgetGridBounds(renderer);
  const int font = systemFontId();

  const int previewLabelHeight = renderer.text.getLineHeight(font);
  const int pageEnd = std::min(options, widgetPopupScroll_ + kWidgetGridPageSize);
  for (int index = widgetPopupScroll_; index < pageEnd; ++index) {
    const int pageIndex = index - widgetPopupScroll_;
    const int row = pageIndex / kWidgetGridColumns;
    const int column = pageIndex % kWidgetGridColumns;
    const int cellX = box.gridX + column * (box.cellWidth + 12);
    const int cellY = box.gridY + row * (box.cellHeight + 12);
    renderer.rectangle.fill(cellX, cellY, box.cellWidth, box.cellHeight, false);



    const int previewX = cellX;
    const int previewY = cellY + 8;
    const int previewW = std::max(8, box.cellWidth);
    const int previewH = std::max(8, box.cellHeight - previewLabelHeight - 18);
    const HomeTheme::Widget widget = widgetOptionAt(layout_, editingSleep_, index);
    renderWidgetPreview(widget, previewX, previewY, previewW, previewH, false,
                        HomeTheme::defaultCarouselStyle(widget), false,
                        HomeTheme::CarouselLabelColor::Black, HomeTheme::CarouselShadowStyle::None,
                        HomeTheme::HeatmapView::Monthly, libraryFolders_[widgetSlot_], imagePaths_[widgetSlot_],
                        imageCropToFill_[widgetSlot_] != 0,
                        imagePadding_[widgetSlot_] != 0,
                        imageCropAnchorX_[widgetSlot_] / 255.0f, imageCropAnchorY_[widgetSlot_] / 255.0f,
                        true, true, true, true,
                        true, true, true, true, true, false, true, false, false, false, true, widgetSlot_, true);



    if (widget != HomeTheme::Widget::Empty) {
      const char* label = LanguageManager::translateText(HomeTheme::widgetLabel(widget));
      const std::string shown = renderer.text.truncate(font, label ? label : "", box.cellWidth);
      const int labelY = cellY + box.cellHeight - previewLabelHeight - 7;
      const int labelWidth = renderer.text.getWidth(font, shown.c_str());
      renderer.text.render(font, cellX + (box.cellWidth - labelWidth) / 2, labelY, shown.c_str(), true,
                           EpdFontFamily::REGULAR);
    }
    if (index + kWidgetGridColumns < pageEnd) {
      renderer.line.render(cellX, cellY + box.cellHeight + 6, cellX + box.cellWidth, cellY + box.cellHeight + 6,
                           true, LineRender::Style::Dotted);
    }
  }

  const int totalRows = (options + kWidgetGridColumns - 1) / kWidgetGridColumns;
  const int visibleRows = kWidgetGridRows;
  const int pageCount = std::max(1, (totalRows + visibleRows - 1) / visibleRows);
  const int activePage = std::min(pageCount - 1, widgetPopupScroll_ / kWidgetGridPageSize);
  constexpr int indicatorRightPadding = 20;
  const int indicatorX = box.x + box.width - indicatorRightPadding;
  Paginator::render(renderer, activePage, pageCount, indicatorX, box.gridY, box.cellHeight * visibleRows);
}

void ThemePickerActivity::renderBorderPopup() {
  static const char* const labels[] = {"None", "Subtle", "Normal", "Thick"};
  std::vector<std::string> values;
  for (const char* label : labels) values.emplace_back(label);
  const PopUpBounds box = PopUp::bounds(renderer, static_cast<int>(values.size()));
  PopUp::background(renderer, box);
  PopUp::title(renderer, box, "Border");
  PopUp::list(renderer, box, values, borderPopupSelected_, 0);
  PopUp::border(renderer, box);
}

void ThemePickerActivity::renderRatioPopup() {
  std::vector<std::string> values;
  values.emplace_back("Original");
  values.emplace_back("40%");
  if (isFourStackLayout(layout_)) {
    values.emplace_back("30%");
  } else {
    values.emplace_back("50%");
    if (hasDifferentFiftyRow(layout_, widgetSlot_)) values.emplace_back("30%");
  }
  const PopUpBounds box = PopUp::bounds(renderer, static_cast<int>(values.size()));
  PopUp::background(renderer, box);
  PopUp::title(renderer, box, "Section size");
  PopUp::list(renderer, box, values, ratioPopupSelected_, 0);
  PopUp::border(renderer, box);
}

void ThemePickerActivity::renderQuickPreview(const HomeTheme::Theme& theme) {
  renderer.clearScreen();
  const int headingFont = systemFontIdForPointSize(16);
  renderer.text.render(headingFont, navigation::Menu::leftMargin, navigation::Menu::headerContentTop,
                       "Home", true, EpdFontFamily::BOLD);
  homeWidgetLayout_.render(theme, 0, 0, 0, 0, 0);
}

void ThemePickerActivity::editTheme(const bool chooseLayout) {
  editingSleep_ = sleepMode_;
  const HomeTheme::Theme& theme = editingSleep_ ? HomeTheme::sleepAt(selected_) : HomeTheme::at(selected_);
  layout_ = theme.layout;
  sleepScreenMode_ = editingSleep_ ? HomeTheme::sleepScreenMode(selected_) : 0;
  for (int slot = 0; slot < HomeTheme::kShortcutSlotCount; ++slot) {
    shortcutItems_[slot] = theme.shortcutItems[slot];
  }
  if (editingSleep_) applySelectedSleepScreenMode();
  for (int i = 0; i < 4; ++i) {
    widgets_[i] = theme.widgets[i];
    borders_[i] = theme.borders[i];
    backgrounds_[i] = theme.backgrounds[i];
    carouselStyles_[i] = theme.carouselStyles[i];
    carouselLabels_[i] = theme.carouselLabels[i];
    descriptionTitles_[i] = theme.descriptionTitles[i];
    descriptionAuthors_[i] = theme.descriptionAuthors[i];
    descriptionProgress_[i] = theme.descriptionProgress[i];
    descriptionRatings_[i] = theme.descriptionRatings[i];
    recentTitles_[i] = theme.recentTitles[i];
    recentAuthors_[i] = theme.recentAuthors[i];
    recentProgress_[i] = theme.recentProgress[i];
    recentRatings_[i] = theme.recentRatings[i];
    carouselProgress_[i] = theme.carouselProgress[i];
    carouselFullHeight_[i] = theme.carouselFullHeight[i];
    statisticsSummary_[i] = theme.statisticsSummary[i];
    statisticsStyles_[i] = theme.statisticsStyles[i];
    streakCompact_[i] = theme.streakCompact[i];
    todaysStatProgress_[i] = theme.todaysStatProgress[i] != 0 ? 1 : 0;
    todaysReadingStyles_[i] = theme.todaysReadingStyles[i];
    carouselLabelColors_[i] = theme.carouselLabelColors[i];
    carouselShadowStyles_[i] = theme.carouselShadowStyles[i];
    heatmapViews_[i] = theme.heatmapViews[i];
    std::strncpy(imagePaths_[i], theme.imagePaths[i], sizeof(imagePaths_[i]) - 1);
    imagePaths_[i][sizeof(imagePaths_[i]) - 1] = '\0';
    imageCropToFill_[i] = theme.imageCropToFill[i] != 0 ? 1 : 0;
    imagePadding_[i] = theme.imagePadding[i] != 0 ? 1 : 0;
    imageCropAnchorX_[i] = theme.imageCropAnchorX[i];
    imageCropAnchorY_[i] = theme.imageCropAnchorY[i];
    for (int folder = 0; folder < LibraryWidget::kFolderCount; ++folder) {
      std::strncpy(libraryFolders_[i][folder], theme.libraryFolders[i][folder],
                   sizeof(libraryFolders_[i][folder]) - 1);
      libraryFolders_[i][folder][sizeof(libraryFolders_[i][folder]) - 1] = '\0';
      if (libraryFolders_[i][folder][0] != '/') setDefaultLibraryFolders(libraryFolders_[i]);
    }
#if !FREEINK_DEVICE_STICKY
    if (widgets_[i] == HomeTheme::Widget::Temperature || widgets_[i] == HomeTheme::Widget::Humidity) {
      widgets_[i] = HomeTheme::Widget::Empty;
      borders_[i] = HomeTheme::Border::None;
      carouselStyles_[i] = HomeTheme::CarouselStyle::Centered;
      carouselLabels_[i] = 0;
      carouselLabelColors_[i] = HomeTheme::CarouselLabelColor::Black;
      carouselShadowStyles_[i] = HomeTheme::CarouselShadowStyle::None;
      heatmapViews_[i] = HomeTheme::HeatmapView::Weekly;
    }
#endif
  }
  if (layout_ == HomeTheme::Layout::OneByOne) {
    bool hasFlow = false;
    for (const HomeTheme::Widget widget : widgets_) hasFlow = hasFlow || widget == HomeTheme::Widget::Flow;
    if (!hasFlow && widgets_[1] == HomeTheme::Widget::Empty) widgets_[1] = HomeTheme::Widget::Flow;
  }
  if (layout_ == HomeTheme::Layout::Classic) {
    for (HomeTheme::Widget& widget : widgets_) widget = HomeTheme::Widget::Empty;
    for (HomeTheme::Border& border : borders_) border = HomeTheme::Border::None;
    for (HomeTheme::CarouselStyle& style : carouselStyles_) style = HomeTheme::CarouselStyle::Centered;
    for (uint8_t& label : carouselLabels_) label = 0;
    for (uint8_t& value : descriptionTitles_) value = 1;
    for (uint8_t& value : descriptionAuthors_) value = 1;
    for (uint8_t& value : descriptionProgress_) value = 1;
    for (uint8_t& value : descriptionRatings_) value = 1;
    for (uint8_t& value : recentTitles_) value = 1;
    for (uint8_t& value : recentAuthors_) value = 1;
    for (uint8_t& value : recentProgress_) value = 1;
    for (uint8_t& value : recentRatings_) value = 1;
    for (uint8_t& value : carouselProgress_) value = 1;
    for (uint8_t& value : carouselFullHeight_) value = 0;
    for (uint8_t& value : statisticsSummary_) value = 1;
    for (auto& style : statisticsStyles_) style = HomeTheme::StatisticsStyle::BarChart;
    for (uint8_t& value : streakCompact_) value = 0;
    for (uint8_t& value : todaysStatProgress_) value = 1;
    for (HomeTheme::TodaysReadingStyle& style : todaysReadingStyles_) {
      style = HomeTheme::TodaysReadingStyle::Activity;
    }
    for (HomeTheme::CarouselLabelColor& color : carouselLabelColors_) color = HomeTheme::CarouselLabelColor::Black;
    for (HomeTheme::CarouselShadowStyle& style : carouselShadowStyles_) {
      style = HomeTheme::CarouselShadowStyle::None;
    }
    for (HomeTheme::HeatmapView& view : heatmapViews_) view = HomeTheme::HeatmapView::Weekly;
    for (char (&imagePath)[128] : imagePaths_) imagePath[0] = '\0';
    for (uint8_t& value : imageCropToFill_) value = 0;
    for (uint8_t& value : imagePadding_) value = 0;
    for (uint8_t& value : imageCropAnchorX_) value = 128;
    for (uint8_t& value : imageCropAnchorY_) value = 128;
  }
  widgetSlot_ = 0;
  widgetPageIndex_ = 0;
  editingExisting_ = true;
  creatingTheme_ = false;
  if (editingSleep_ && (sleepScreenMode_ == SystemSetting::CUSTOM || sleepScreenMode_ == SystemSetting::COVER ||
                        sleepScreenMode_ == SystemSetting::TRANSPARENT)) {
    openSleepWallpaperSettings(sleepScreenMode_ == SystemSetting::COVER);
    return;
  }
  layoutSelection_ = layoutSelectionIndex(layout_);
  screen_ = chooseLayout ? Screen::Layouts : Screen::Widgets;
  render();
}

void ThemePickerActivity::beginEditTheme() { editTheme(); }

void ThemePickerActivity::initializeNewThemeEditor() {
  for (int slot = 0; slot < HomeTheme::kShortcutSlotCount; ++slot) {
    shortcutItems_[slot] = static_cast<uint8_t>(slot);
  }
  for (int i = 0; i < 4; ++i) {
    widgets_[i] = HomeTheme::Widget::Empty;
    borders_[i] = HomeTheme::Border::None;
    backgrounds_[i] = 0;
    carouselStyles_[i] = HomeTheme::CarouselStyle::Centered;
    carouselLabels_[i] = 0;
    carouselLabelColors_[i] = HomeTheme::CarouselLabelColor::Black;
    carouselShadowStyles_[i] = HomeTheme::CarouselShadowStyle::None;
    descriptionTitles_[i] = 1;
    descriptionAuthors_[i] = 1;
    descriptionProgress_[i] = 1;
    descriptionRatings_[i] = 1;
    recentTitles_[i] = 1;
    recentAuthors_[i] = 1;
    recentProgress_[i] = 1;
    recentRatings_[i] = 1;
    carouselProgress_[i] = 1;
    carouselFullHeight_[i] = 0;
    statisticsSummary_[i] = 1;
    statisticsStyles_[i] = HomeTheme::StatisticsStyle::BarChart;
    streakCompact_[i] = 0;
    todaysReadingStyles_[i] = HomeTheme::TodaysReadingStyle::Activity;
    todaysStatProgress_[i] = 1;
    heatmapViews_[i] = HomeTheme::HeatmapView::Weekly;
    imagePaths_[i][0] = '\0';
    imageCropToFill_[i] = 0;
    imagePadding_[i] = 0;
    imageCropAnchorX_[i] = 128;
    imageCropAnchorY_[i] = 128;
    setDefaultLibraryFolders(libraryFolders_[i]);
  }
}

void ThemePickerActivity::applySelectedLayout() {
  const int selectedLayoutIndex = layoutSelection_;
  const HomeTheme::Layout nextLayout = !creatingTheme_ &&
                                               (isHalfStackLayout(layout_) || isFourStackLayout(layout_)) &&
                                               selectedLayoutIndex == layoutIndex(layout_)
                                           ? layout_
                                           : layoutAtIndex(selectedLayoutIndex);
  if (creatingTheme_) {
    layout_ = nextLayout;
    initializeNewThemeEditor();
  } else {
    const HomeTheme::Layout previousLayout = layout_;
    layout_ = nextLayout;
    if (editingSleep_) {
      for (int slot = 0; slot < 4; ++slot) {
        widgets_[slot] = HomeTheme::Widget::Empty;
        borders_[slot] = HomeTheme::Border::None;
      }
      widgets_[0] = HomeTheme::Widget::Clock;
      if (HomeTheme::slotCount(layout_) > 1) widgets_[1] = HomeTheme::Widget::Streaks;
    } else if (layout_ == HomeTheme::Layout::OneByOne) {
      widgets_[0] = HomeTheme::Widget::RecentGrid;
      widgets_[1] = HomeTheme::Widget::Flow;
      borders_[0] = HomeTheme::Border::None;
      borders_[1] = HomeTheme::Border::None;
      for (int slot = 2; slot < 4; ++slot) {
        widgets_[slot] = HomeTheme::Widget::Empty;
        borders_[slot] = HomeTheme::Border::None;
      }
    } else if (previousLayout == HomeTheme::Layout::OneByOne) {
      widgets_[0] = HomeTheme::Widget::Carousel;
      widgets_[1] = HomeTheme::Widget::Description;
      widgets_[2] = HomeTheme::Widget::Empty;
      widgets_[3] = HomeTheme::Widget::Empty;
      borders_[2] = HomeTheme::Border::None;
      borders_[3] = HomeTheme::Border::None;
    }
    const int slots = HomeTheme::slotCount(layout_);
    for (int slot = slots; slot < 4; ++slot) {
      widgets_[slot] = HomeTheme::Widget::Empty;
      borders_[slot] = HomeTheme::Border::None;
    }
  }
  widgetSlot_ = 0;
  widgetPageIndex_ = 0;
  widgetPopup_ = false;
  borderPopup_ = false;
  ratioPopup_ = false;
  screen_ = Screen::Widgets;
  render();
}

void ThemePickerActivity::beginNewTheme() {
  creatingTheme_ = true;
  editingExisting_ = false;
  editingSleep_ = sleepMode_;
  selected_ = sleepMode_ ? HomeTheme::sleepCount() : HomeTheme::count();
  layout_ = HomeTheme::Layout::OneByTwo;
  sleepScreenMode_ = 0;
  layoutSelection_ = layoutSelectionIndex(layout_);
  screen_ = Screen::Layouts;
  render();
}

void ThemePickerActivity::returnToThemeList() {
  // saveEditorAndClose() already committed all editor fields in one batch.
  screen_ = quickLaunch_ ? Screen::Quick : Screen::List;
  if (quickLaunch_) invalidateQuickPreviews();
  widgetPopup_ = false;
  borderPopup_ = false;
  ratioPopup_ = false;
  themeActionPopup_ = false;
  sleepFixedOptionPopup_ = false;
  const int themeCount = sleepMode_ ? HomeTheme::sleepCount() : HomeTheme::count();
  if (quickLaunch_ && creatingTheme_ && selected_ >= themeCount && quickNewOrigin_ >= 0)
    selected_ = quickNewOrigin_;
  quickNewOrigin_ = -1;
  listCursor_ = creatingTheme_ ? themeCount + (sleepMode_ ? kSleepFixedOptionCount : 0)
                               : (sleepMode_ ? sleepThemeListCursor(selected_) : selected_ + 1);
  creatingTheme_ = false;
  render();
}

void ThemePickerActivity::renameSelectedTheme() {
  const bool sleepTheme = sleepMode_;
  const std::string current = sleepTheme ? HomeTheme::sleepAt(selected_).name : HomeTheme::at(selected_).name;
  enterNewActivity(new KeyboardEntryActivity(
      renderer, mappedInput, "Rename theme", current, 10, 31, false,
      [this, sleepTheme](const std::string& value) {
        exitActivity();
        if (!value.empty()) {
          if (sleepTheme) {
            HomeTheme::renameSleep(selected_, value.c_str());
          } else {
            HomeTheme::rename(selected_, value.c_str());
          }
        }
        themeActionPopup_ = false;
        render();
      },
      [this] {
        exitActivity();
        render();
      }));
}

void ThemePickerActivity::handleThemeAction(const int action) {
  themeActionSelected_ = action;
  if (sleepFixedOptionPopup_) {
    if (action != 0) return;
    themeActionPopup_ = false;
    sleepFixedOptionPopup_ = false;
    openSleepWallpaperSettings(sleepFixedOption_ == 1, true);
    return;
  }
  if (action == 0) {
    themeActionPopup_ = false;
    renameSelectedTheme();
    return;
  }
  if (action == 1) {
    themeActionPopup_ = false;
    beginEditTheme();
    return;
  }
  if (action == 2) {
    themeActionPopup_ = false;
    const bool removed = sleepMode_ ? HomeTheme::removeSleep(selected_) : HomeTheme::remove(selected_);
    if (removed) {
      const int count = sleepMode_ ? HomeTheme::sleepCount() : HomeTheme::count();
      selected_ = count > 0 ? std::min(selected_, count - 1) : 0;
      listCursor_ = sleepMode_ ? sleepThemeListCursor(selected_) : selected_ + 1;
    }
    render();
  }
}

void ThemePickerActivity::moveThemeActionSelection(const int delta) {
  if (sleepFixedOptionPopup_) {
    themeActionSelected_ = 0;
    return;
  }
  themeActionSelected_ = (themeActionSelected_ + 3 + delta) % 3;
}

void ThemePickerActivity::pageThemeList(const int delta) {
  const int themesPerPage = themePageCapacity(renderer, sleepMode_);
  const int themeCount = sleepMode_ ? HomeTheme::sleepCount() : HomeTheme::count();
  const int pageCount = std::max(1, (themeCount + themesPerPage - 1) / themesPerPage);
  const int fixedOptionCount = sleepMode_ ? kSleepFixedOptionCount : 0;
  const int themeCursor = sleepMode_ ? listCursor_ - fixedOptionCount - 1 : listCursor_ - 1;
  const int currentPage = std::min(pageCount - 1, std::max(0, themeCursor) / themesPerPage);
  const int nextPage = std::max(0, std::min(pageCount - 1, currentPage + delta));
  if (nextPage != currentPage) {
    listCursor_ = fixedOptionCount + 1 + nextPage * themesPerPage;
    render();
  }
}

void ThemePickerActivity::promoteSelectedOneByOneWidget() {
  if (layout_ != HomeTheme::Layout::OneByOne || widgetPageIndex_ <= 0) return;
  const int selectedSlot = oneByOneSlotAtPage(widgets_, widgetPageIndex_);
  if (selectedSlot <= 0 || selectedSlot >= 4) return;
  std::swap(widgets_[0], widgets_[selectedSlot]);
  std::swap(borders_[0], borders_[selectedSlot]);
  std::swap(backgrounds_[0], backgrounds_[selectedSlot]);
  std::swap(carouselStyles_[0], carouselStyles_[selectedSlot]);
  std::swap(carouselLabels_[0], carouselLabels_[selectedSlot]);
  std::swap(descriptionTitles_[0], descriptionTitles_[selectedSlot]);
  std::swap(descriptionAuthors_[0], descriptionAuthors_[selectedSlot]);
  std::swap(descriptionProgress_[0], descriptionProgress_[selectedSlot]);
  std::swap(descriptionRatings_[0], descriptionRatings_[selectedSlot]);
  std::swap(recentTitles_[0], recentTitles_[selectedSlot]);
  std::swap(recentAuthors_[0], recentAuthors_[selectedSlot]);
  std::swap(recentProgress_[0], recentProgress_[selectedSlot]);
  std::swap(recentRatings_[0], recentRatings_[selectedSlot]);
  std::swap(carouselProgress_[0], carouselProgress_[selectedSlot]);
  std::swap(carouselFullHeight_[0], carouselFullHeight_[selectedSlot]);
  std::swap(statisticsSummary_[0], statisticsSummary_[selectedSlot]);
  std::swap(statisticsStyles_[0], statisticsStyles_[selectedSlot]);
  std::swap(streakCompact_[0], streakCompact_[selectedSlot]);
  std::swap(todaysStatProgress_[0], todaysStatProgress_[selectedSlot]);
  std::swap(todaysReadingStyles_[0], todaysReadingStyles_[selectedSlot]);
  std::swap(carouselLabelColors_[0], carouselLabelColors_[selectedSlot]);
  std::swap(carouselShadowStyles_[0], carouselShadowStyles_[selectedSlot]);
  std::swap(heatmapViews_[0], heatmapViews_[selectedSlot]);
  std::swap(imagePaths_[0], imagePaths_[selectedSlot]);
  std::swap(imageCropToFill_[0], imageCropToFill_[selectedSlot]);
  std::swap(imagePadding_[0], imagePadding_[selectedSlot]);
  std::swap(imageCropAnchorX_[0], imageCropAnchorX_[selectedSlot]);
  std::swap(imageCropAnchorY_[0], imageCropAnchorY_[selectedSlot]);
  for (int folder = 0; folder < LibraryWidget::kFolderCount; ++folder) {
    std::swap(libraryFolders_[0][folder], libraryFolders_[selectedSlot][folder]);
  }
  widgetSlot_ = 0;
  widgetPageIndex_ = 0;
}

void ThemePickerActivity::saveEditorState() {
  if (screen_ == Screen::Widgets && editingExisting_ && !widgetPopup_ && !borderPopup_ && !ratioPopup_) {
    const HomeTheme::SaveBatch batch;
    promoteSelectedOneByOneWidget();
    if (editingSleep_) {
      HomeTheme::updateSleepAt(selected_, layout_, widgets_, borders_, backgrounds_, carouselStyles_, carouselLabels_,
                             carouselLabelColors_, carouselShadowStyles_, heatmapViews_, descriptionTitles_,
                             descriptionAuthors_, descriptionProgress_, descriptionRatings_,
                             recentTitles_, recentAuthors_, recentProgress_,
                             recentRatings_, carouselProgress_, carouselFullHeight_, statisticsSummary_, libraryFolders_,
                             HomeTheme::slotCount(layout_));
      HomeTheme::updateStreakCompact(selected_, true, streakCompact_);
      HomeTheme::setTodaysReadingStyles(selected_, true, todaysReadingStyles_);
      HomeTheme::setTodaysStatProgress(selected_, true, todaysStatProgress_);
      HomeTheme::setStatisticsStyles(selected_, true, statisticsStyles_);
      HomeTheme::setImageSettings(selected_, true, imagePaths_, imageCropToFill_, imagePadding_, imageCropAnchorX_,
                                  imageCropAnchorY_);
      HomeTheme::setSleepSettings(selected_, sleepScreenMode_, SETTINGS.sleepCustomBmp, SETTINGS.sleepImageQuality);
      HomeTheme::setShortcutItems(selected_, true, shortcutItems_);
    } else {
        HomeTheme::update(selected_, layout_, widgets_, borders_, backgrounds_, carouselStyles_, carouselLabels_,
                        carouselLabelColors_, carouselShadowStyles_, heatmapViews_, descriptionTitles_,
                        descriptionAuthors_, descriptionProgress_, descriptionRatings_,
                        recentTitles_, recentAuthors_, recentProgress_,
                        recentRatings_, carouselProgress_, carouselFullHeight_, statisticsSummary_, libraryFolders_,
                        HomeTheme::slotCount(layout_));
      HomeTheme::updateStreakCompact(selected_, false, streakCompact_);
      HomeTheme::setTodaysReadingStyles(selected_, false, todaysReadingStyles_);
      HomeTheme::setTodaysStatProgress(selected_, false, todaysStatProgress_);
      HomeTheme::setStatisticsStyles(selected_, false, statisticsStyles_);
      HomeTheme::setImageSettings(selected_, false, imagePaths_, imageCropToFill_, imagePadding_, imageCropAnchorX_,
                                  imageCropAnchorY_);
      HomeTheme::setShortcutItems(selected_, false, shortcutItems_);
    }
  }
}

void ThemePickerActivity::commitEditor() {
  if (screen_ != Screen::Widgets || widgetPopup_ || borderPopup_ || ratioPopup_) return;
  const HomeTheme::SaveBatch batch;
  promoteSelectedOneByOneWidget();
  if (creatingTheme_) {
    const int index = editingSleep_
                          ? HomeTheme::addSleep(layout_, widgets_, borders_, backgrounds_, carouselStyles_, carouselLabels_,
                                                carouselLabelColors_, carouselShadowStyles_, heatmapViews_,
                                                descriptionTitles_, descriptionAuthors_, descriptionProgress_,
                                                descriptionRatings_, recentTitles_, recentAuthors_, recentProgress_,
                                                recentRatings_, carouselProgress_, carouselFullHeight_,
                                                statisticsSummary_, libraryFolders_, HomeTheme::slotCount(layout_))
                          : HomeTheme::add(layout_, widgets_, borders_, backgrounds_, carouselStyles_, carouselLabels_,
                                     carouselLabelColors_, carouselShadowStyles_, heatmapViews_, descriptionTitles_,
                                     descriptionAuthors_, descriptionProgress_, descriptionRatings_, recentTitles_,
                                     recentAuthors_, recentProgress_, recentRatings_, carouselProgress_,
                                     carouselFullHeight_, statisticsSummary_, libraryFolders_,
                                     HomeTheme::slotCount(layout_));
    if (index >= 0) {
      selected_ = index;
      HomeTheme::updateStreakCompact(selected_, editingSleep_, streakCompact_);
      HomeTheme::setTodaysReadingStyles(selected_, editingSleep_, todaysReadingStyles_);
      HomeTheme::setTodaysStatProgress(selected_, editingSleep_, todaysStatProgress_);
      HomeTheme::setStatisticsStyles(selected_, editingSleep_, statisticsStyles_);
      HomeTheme::setImageSettings(selected_, editingSleep_, imagePaths_, imageCropToFill_, imagePadding_,
                                  imageCropAnchorX_, imageCropAnchorY_);
      if (editingSleep_) {
        HomeTheme::setSleepSettings(selected_, sleepScreenMode_, SETTINGS.sleepCustomBmp, SETTINGS.sleepImageQuality);
      }
      HomeTheme::setShortcutItems(selected_, editingSleep_, shortcutItems_);
    }
  } else if (editingSleep_) {
    HomeTheme::updateSleepAt(selected_, layout_, widgets_, borders_, backgrounds_, carouselStyles_, carouselLabels_,
                           carouselLabelColors_, carouselShadowStyles_, heatmapViews_, descriptionTitles_,
                           descriptionAuthors_, descriptionProgress_, descriptionRatings_, recentTitles_,
                           recentAuthors_, recentProgress_, recentRatings_, carouselProgress_, carouselFullHeight_,
                           statisticsSummary_, libraryFolders_, HomeTheme::slotCount(layout_));
    HomeTheme::updateStreakCompact(selected_, true, streakCompact_);
    HomeTheme::setTodaysReadingStyles(selected_, true, todaysReadingStyles_);
    HomeTheme::setTodaysStatProgress(selected_, true, todaysStatProgress_);
    HomeTheme::setStatisticsStyles(selected_, true, statisticsStyles_);
    HomeTheme::setImageSettings(selected_, true, imagePaths_, imageCropToFill_, imagePadding_, imageCropAnchorX_,
                                imageCropAnchorY_);
    HomeTheme::setSleepSettings(selected_, sleepScreenMode_, SETTINGS.sleepCustomBmp, SETTINGS.sleepImageQuality);
    HomeTheme::setShortcutItems(selected_, true, shortcutItems_);
  } else {
    HomeTheme::update(selected_, layout_, widgets_, borders_, backgrounds_, carouselStyles_, carouselLabels_,
                     carouselLabelColors_, carouselShadowStyles_, heatmapViews_, descriptionTitles_,
                     descriptionAuthors_, descriptionProgress_, descriptionRatings_, recentTitles_, recentAuthors_,
                     recentProgress_, recentRatings_, carouselProgress_, carouselFullHeight_, statisticsSummary_,
                     libraryFolders_, HomeTheme::slotCount(layout_));
    HomeTheme::updateStreakCompact(selected_, false, streakCompact_);
    HomeTheme::setTodaysReadingStyles(selected_, false, todaysReadingStyles_);
    HomeTheme::setTodaysStatProgress(selected_, false, todaysStatProgress_);
    HomeTheme::setStatisticsStyles(selected_, false, statisticsStyles_);
    HomeTheme::setImageSettings(selected_, false, imagePaths_, imageCropToFill_, imagePadding_, imageCropAnchorX_,
                                imageCropAnchorY_);
    HomeTheme::setShortcutItems(selected_, false, shortcutItems_);
  }
}

void ThemePickerActivity::saveEditorAndClose() {
  if (screen_ != Screen::Widgets || widgetPopup_ || borderPopup_ || ratioPopup_) return;
  commitEditor();
  returnToThemeList();
}

void ThemePickerActivity::openWidgetPopup(const int slot) {
  widgetSlot_ = slot;
  popupSelected_ = widgetOptionIndex(layout_, editingSleep_, widgets_[slot]);
  const int options = widgetOptionCount(layout_, editingSleep_);
  const int pageStart = (popupSelected_ / kWidgetGridPageSize) * kWidgetGridPageSize;
  widgetPopupScroll_ = std::max(0, std::min(pageStart, std::max(0, options - 1)));
  widgetPopup_ = true;
  render();
}

void ThemePickerActivity::openBorderPopup(const int slot) {
  widgetSlot_ = slot;
  borderPopupSelected_ = static_cast<int>(borders_[slot]);
  borderPopup_ = true;
  render();
}

void ThemePickerActivity::openRatioPopup(const int slot) {
  if ((!isHalfStackLayout(layout_) && !isFourStackLayout(layout_) && layout_ != HomeTheme::Layout::OneByThree) ||
      slot < 0 || slot >= HomeTheme::slotCount(layout_))
    return;
  widgetSlot_ = slot;
  ratioPopupSelected_ = 0;
  if (isFourStackLayout(layout_)) {
    if (fourStackRowPercent(layout_, slot) == 40) ratioPopupSelected_ = 1;
    const int pair = fourStackThirtyPairIndex(layout_);
    if (pair >= 0) ratioPopupSelected_ = pair + 2;
  } else if (halfStackRowPercent(layout_, slot) == 50) {
    ratioPopupSelected_ = 2;
  } else if (halfStackRowPercent(layout_, slot) == 40) {
    ratioPopupSelected_ = 1;
  } else if (halfStackRowPercent(layout_, slot) == 30 && hasDifferentFiftyRow(layout_, slot)) {
    ratioPopupSelected_ = 3;
  }
  ratioPopup_ = true;
  render();
}

void ThemePickerActivity::applyRatioSelection(const int selection) {
  if (widgetSlot_ < 0 || widgetSlot_ >= HomeTheme::slotCount(layout_)) return;
  if (isFourStackLayout(layout_)) {
    if (selection == 0) {
      layout_ = HomeTheme::Layout::OneByFour;
    } else if (selection == 1) {
      layout_ = fourStackLayoutFor40(widgetSlot_);
    } else if (selection == 2) {
      layout_ = fourStackLayoutFor30Selection(layout_, widgetSlot_);
    }
  } else if (selection == 0) {
    layout_ = HomeTheme::Layout::OneByThree;
  } else if (selection == 2) {
    layout_ = widgetSlot_ == 0 ? HomeTheme::Layout::HalfTop50
                               : widgetSlot_ == 1 ? HomeTheme::Layout::HalfMiddle50
                                                  : HomeTheme::Layout::HalfBottom50;
  } else if (selection == 3) {
    int fifty = -1;
    for (int slot = 0; slot < 3; ++slot) {
      if (slot != widgetSlot_ && halfStackRowPercent(layout_, slot) == 50) {
        fifty = slot;
        break;
      }
    }
    if (fifty < 0) return;
    layout_ = halfStackLayoutFor50And30(fifty, widgetSlot_);
  } else {
    int other40 = -1;
    for (int slot = 0; slot < 3; ++slot) {
      if (slot != widgetSlot_ && halfStackRowPercent(layout_, slot) == 40) {
        other40 = slot;
        break;
      }
    }
    if (other40 >= 0) {
      layout_ = halfStackLayoutFor40Pair(widgetSlot_, other40);
    } else {
      layout_ = widgetSlot_ == 0 ? HomeTheme::Layout::HalfTop
                                 : widgetSlot_ == 1 ? HomeTheme::Layout::HalfMiddle
                                                    : HomeTheme::Layout::HalfBottom;
    }
  }
  layoutSelection_ = layoutSelectionIndex(layout_);
  ratioPopup_ = false;
  render();
}

void ThemePickerActivity::openCarouselSettings(const int slot) {
  widgetSlot_ = slot;
  carouselSettingsFinished_ = false;
  enterNewActivity(new BaseCarouselActivity(
      renderer, mappedInput, carouselStyles_[slot], backgrounds_[slot], carouselLabels_[slot] != 0,
      carouselLabelColors_[slot], carouselShadowStyles_[slot],
      [this, slot](const HomeTheme::CarouselStyle style, const bool background, const bool showLabel,
                   const HomeTheme::CarouselLabelColor labelColor,
                   const HomeTheme::CarouselShadowStyle shadowStyle, const bool showTitle, const bool showAuthor,
                   const bool showProgress, const bool showRating, const bool fullHeight) {
        carouselStyles_[slot] = style;
        backgrounds_[slot] = background ? 1 : 0;
        carouselLabels_[slot] = showLabel ? 1 : 0;
        carouselLabelColors_[slot] = labelColor;
        carouselShadowStyles_[slot] = shadowStyle;
        carouselFullHeight_[slot] = fullHeight ? 1 : 0;
        if (widgets_[slot] == HomeTheme::Widget::Recent) {
          recentTitles_[slot] = showTitle ? 1 : 0;
          recentAuthors_[slot] = showAuthor ? 1 : 0;
          recentProgress_[slot] = showProgress ? 1 : 0;
          recentRatings_[slot] = showRating ? 1 : 0;
        } else if (widgets_[slot] == HomeTheme::Widget::Carousel) {
          carouselProgress_[slot] = showProgress ? 1 : 0;
        }
        carouselSettingsFinished_ = true;
      },
      [] {}, widgets_[slot] == HomeTheme::Widget::Recent,
      widgets_[slot] == HomeTheme::Widget::Recent ? recentTitles_[slot] != 0 : true,
      widgets_[slot] == HomeTheme::Widget::Recent ? recentAuthors_[slot] != 0 : true,
      widgets_[slot] == HomeTheme::Widget::Recent ? recentProgress_[slot] != 0 : carouselProgress_[slot] != 0,
      widgets_[slot] == HomeTheme::Widget::Recent ? recentRatings_[slot] != 0 : true,
      carouselFullHeight_[slot] != 0));
}

void ThemePickerActivity::openHeatmapSettings(const int slot) {
  widgetSlot_ = slot;
  heatmapSettingsFinished_ = false;
  enterNewActivity(new BaseHeatmapActivity(
      renderer, mappedInput, heatmapViews_[slot], carouselLabels_[slot] != 0, carouselLabelColors_[slot],
      [this, slot](const HomeTheme::HeatmapView view, const bool showLabel,
                   const HomeTheme::CarouselLabelColor labelColor) {
        heatmapViews_[slot] = view;
        carouselLabels_[slot] = showLabel ? 1 : 0;
        carouselLabelColors_[slot] = labelColor;
        heatmapSettingsFinished_ = true;
      },
      [] {}));
}

void ThemePickerActivity::openStatisticsSettings(const int slot) {
  widgetSlot_ = slot;
  statisticsSettingsFinished_ = false;
  enterNewActivity(new BaseStatisticsActivity(
      renderer, mappedInput, statisticsStyles_[slot],
      statisticsSummary_[slot] != 0,
      [this, slot](const HomeTheme::StatisticsStyle style, const bool showSummary) {
        statisticsStyles_[slot] = style;
        statisticsSummary_[slot] = showSummary ? 1 : 0;
        statisticsSettingsFinished_ = true;
      },
      [] {}));
}

void ThemePickerActivity::openTodaysReadingSettings(const int slot) {
  widgetSlot_ = slot;
  todaysReadingSettingsFinished_ = false;
  enterNewActivity(new BaseTodaysReadingActivity(
      renderer, mappedInput, todaysReadingStyles_[slot], todaysStatProgress_[slot] != 0,
      [this, slot](const HomeTheme::TodaysReadingStyle style, const bool showProgress) {
        todaysReadingStyles_[slot] = style;
        todaysStatProgress_[slot] = showProgress ? 1 : 0;
        todaysReadingSettingsFinished_ = true;
      },
      [] {}));
}

void ThemePickerActivity::openStreaksSettings(const int slot) {
  widgetSlot_ = slot;
  streaksSettingsFinished_ = false;
  enterNewActivity(new BaseStreaksActivity(
      renderer, mappedInput, isHalfStack50Row(layout_, slot)
                                 ? false
                                 : useOneByTwoWidgetLayout(layout_, slot) || streakCompact_[slot] != 0,
      [this, slot](const bool compact) {
        streakCompact_[slot] = compact ? 1 : 0;
        streaksSettingsFinished_ = true;
      },
      [] {}));
}

void ThemePickerActivity::openTemperatureSettings(const int slot) {
  (void)slot;
  temperatureSettingsFinished_ = false;
  bool fahrenheit = false;
  temperature_preferences::loadFahrenheit(fahrenheit);
  enterNewActivity(new BaseTemperatureActivity(
      renderer, mappedInput, fahrenheit,
      [this](const bool selectedFahrenheit) {
        temperature_preferences::saveFahrenheit(selectedFahrenheit);
        temperature_.reloadPreferences();
        temperatureSettingsFinished_ = true;
      },
      [] {}));
}

void ThemePickerActivity::openLibrarySettings(const int slot) {
  widgetSlot_ = slot;
  librarySettingsFinished_ = false;
  LibraryWidget::FolderPaths folders;
  for (int index = 0; index < LibraryWidget::kFolderCount; ++index) {
    folders[static_cast<size_t>(index)] = libraryFolders_[slot][index][0] == '/'
                                              ? libraryFolders_[slot][index]
                                              : "/";
  }
  enterNewActivity(new BaseLibraryActivity(
      renderer, mappedInput, folders, backgrounds_[slot] != 0, carouselLabels_[slot] != 0,
      [this, slot](const LibraryWidget::FolderPaths& selectedFolders, const bool background, const bool showLabel) {
        for (int index = 0; index < LibraryWidget::kFolderCount; ++index) {
          std::strncpy(libraryFolders_[slot][index], selectedFolders[static_cast<size_t>(index)].c_str(),
                       sizeof(libraryFolders_[slot][index]) - 1);
          libraryFolders_[slot][index][sizeof(libraryFolders_[slot][index]) - 1] = '\0';
        }
        backgrounds_[slot] = background ? 1 : 0;
        carouselLabels_[slot] = showLabel ? 1 : 0;
        librarySettingsFinished_ = true;
      },
      [] {}));
}

void ThemePickerActivity::openDescriptionSettings(const int slot) {
  widgetSlot_ = slot;
  descriptionSettingsFinished_ = false;
  enterNewActivity(new BaseDescriptionActivity(
      renderer, mappedInput, backgrounds_[slot] != 0, descriptionTitles_[slot] != 0,
      descriptionAuthors_[slot] != 0, descriptionProgress_[slot] != 0,
      descriptionRatings_[slot] != 0,
      [this, slot](const bool background, const bool showTitle, const bool showAuthor, const bool showProgress,
                   const bool showRating) {
        backgrounds_[slot] = background ? 1 : 0;
        descriptionTitles_[slot] = showTitle ? 1 : 0;
        descriptionAuthors_[slot] = showAuthor ? 1 : 0;
        descriptionProgress_[slot] = showProgress ? 1 : 0;
        descriptionRatings_[slot] = showRating ? 1 : 0;
        descriptionSettingsFinished_ = true;
      },
      [] {}));
}

void ThemePickerActivity::openImageSettings(const int slot) {
  widgetSlot_ = slot;
  imageSettingsFinished_ = false;
  const int visualSlot = layout_ == HomeTheme::Layout::OneByOne ? 0 : slot;
  int widgetX = 0;
  int widgetY = 0;
  int widgetWidth = 0;
  int widgetHeight = 0;
  HomeTheme::Theme layoutTheme{};
  layoutTheme.layout = layout_;
  for (int index = 0; index < HomeTheme::slotCount(layout_); ++index) {
    layoutTheme.widgets[index] = widgets_[index];
  }
  homeWidgetLayout_.widgetBounds(layout_, visualSlot, editingSleep_, widgetX, widgetY, widgetWidth, widgetHeight,
                                 editingSleep_ ? &layoutTheme : nullptr);
  enterNewActivity(new ImageSettingsActivity(
      renderer, mappedInput, imagePaths_[slot], imageCropToFill_[slot] != 0, imagePadding_[slot] != 0,
      imageCropAnchorX_[slot], imageCropAnchorY_[slot], widgetX, widgetY, widgetWidth, widgetHeight,
      [this, slot](const std::string& path, const bool cropToFill, const bool padding,
                   const uint8_t cropAnchorX, const uint8_t cropAnchorY) {
        std::strncpy(imagePaths_[slot], path.c_str(), sizeof(imagePaths_[slot]) - 1);
        imagePaths_[slot][sizeof(imagePaths_[slot]) - 1] = '\0';
        imageCropToFill_[slot] = cropToFill ? 1 : 0;
        imagePadding_[slot] = padding ? 1 : 0;
        imageCropAnchorX_[slot] = cropAnchorX;
        imageCropAnchorY_[slot] = cropAnchorY;
        imageSettingsFinished_ = true;
      },
      [] {}));
}

void ThemePickerActivity::openShortcutSettings() {
  shortcutSettingsFinished_ = false;
  enterNewActivity(new ShortcutSettingsActivity(
      renderer, mappedInput, shortcutItems_,
      [this](const uint8_t* items) {
        for (int slot = 0; slot < HomeTheme::kShortcutSlotCount; ++slot) shortcutItems_[slot] = items[slot];
      },
      [this] { shortcutSettingsFinished_ = true; }));
}

void ThemePickerActivity::moveWidgetPopupSelection(const int delta) {
  const int options = widgetOptionCount(layout_, editingSleep_);
  if (options <= 0) return;
  popupSelected_ = (popupSelected_ + options + delta) % options;
  widgetPopupScroll_ = (popupSelected_ / kWidgetGridPageSize) * kWidgetGridPageSize;
}

void ThemePickerActivity::pageWidgetPopup(const int delta) {
  const int options = widgetOptionCount(layout_, editingSleep_);
  if (options <= 0) return;
  const int maxPageStart = ((options - 1) / kWidgetGridPageSize) * kWidgetGridPageSize;
  const int nextPage = widgetPopupScroll_ + delta * kWidgetGridPageSize;
  if (nextPage > maxPageStart) {
    widgetPopupScroll_ = 0;
    popupSelected_ = 0;
  } else if (nextPage < 0) {
    widgetPopupScroll_ = maxPageStart;
    popupSelected_ = options - 1;
  } else {
    widgetPopupScroll_ = nextPage;
    popupSelected_ = std::max(widgetPopupScroll_,
                              std::min(popupSelected_,
                                       std::min(options - 1, widgetPopupScroll_ + kWidgetGridPageSize - 1)));
  }
}

void ThemePickerActivity::cycleOneByOneWidget(const int delta) {
  if (layout_ != HomeTheme::Layout::OneByOne || editingSleep_) return;
  const int slot = oneByOneSlotAtPage(widgets_, widgetPageIndex_);
  const int options = widgetOptionCount(HomeTheme::Layout::OneByOne, false);
  if (options <= 0) return;

  int current = widgetOptionIndex(HomeTheme::Layout::OneByOne, false, widgets_[slot]);
  current = (current + delta + options) % options;
  widgets_[slot] = widgetOptionAt(HomeTheme::Layout::OneByOne, false, current);
  borders_[slot] = HomeTheme::Border::None;
  render();
}

void ThemePickerActivity::switchLayout(const HomeTheme::Layout layout) {
  if (layout == layout_) return;
  if (layout == HomeTheme::Layout::OneByOne) {
    layout_ = layout;
    widgets_[0] = HomeTheme::Widget::RecentGrid;
    borders_[0] = HomeTheme::Border::None;
    widgets_[1] = HomeTheme::Widget::Flow;
    for (int slot = 2; slot < 4; ++slot) {
      widgets_[slot] = HomeTheme::Widget::Empty;
      borders_[slot] = HomeTheme::Border::None;
    }
  } else if (layout_ == HomeTheme::Layout::OneByOne) {
    layout_ = layout;
    widgets_[0] = HomeTheme::Widget::Carousel;
    widgets_[1] = HomeTheme::Widget::Description;
    widgets_[2] = HomeTheme::Widget::Empty;
    widgets_[3] = HomeTheme::Widget::Empty;
  } else {
    layout_ = layout;
  }
  widgetSlot_ = 0;
  widgetPageIndex_ = 0;
  widgetPopup_ = false;
  borderPopup_ = false;
  ratioPopup_ = false;
  saveEditorState();
  render();
}

void ThemePickerActivity::handleTouch(const int x, const int y, const bool longPress) {
  if (screen_ == Screen::Mode) {
    const int top = themeListTop(renderer, systemFontId()) + kThemeModeListGap;
    const int listItemHeight = SettingsListLayout::describedRowHeight(renderer, systemFontIdForPointSize(8));
    for (int index = 0; index < 2; ++index) {
      const int itemY = top + index * (listItemHeight + kModeItemGap);
      if (y < itemY || y >= itemY + listItemHeight) continue;
      sleepMode_ = index == 1;
      selected_ = sleepMode_ ? HomeTheme::sleepActiveIndex() : HomeTheme::activeIndex();
      listCursor_ = sleepMode_ ? sleepThemeListCursor(selected_) : selected_ + 1;
      screen_ = Screen::List;
      render();
      break;
    }
    return;
  }
  if (screen_ == Screen::List) {
    const int themesPerPage = themePageCapacity(renderer, sleepMode_);
    const int contentTop = themeListTop(renderer, systemFontId()) + kThemeModeListGap;
    if (themeActionPopup_) {
      const int actionCount = sleepFixedOptionPopup_ ? 1 : 3;
      const PopUpBounds box = PopUp::bounds(renderer, actionCount);
      if (!inside(x, y, box.x, box.y, box.width, box.height)) {
        themeActionPopup_ = false;
        sleepFixedOptionPopup_ = false;
        render();
        return;
      }
      const int optionY = y - box.y - box.header;
      if (optionY < 0 || optionY >= box.rows * box.row) return;
      handleThemeAction(std::min(actionCount - 1, optionY / box.row));
      return;
    }
    const int themeCount = sleepMode_ ? HomeTheme::sleepCount() : HomeTheme::count();
    const int fixedOptionCount = sleepMode_ ? kSleepFixedOptionCount : 0;
    const int listItemHeight = SettingsListLayout::describedRowHeight(renderer, systemFontIdForPointSize(8));
    const int listItemGap = kModeItemGap;
    const int fixedOptionsHeight = fixedOptionCount * listItemHeight + std::max(0, fixedOptionCount - 1) * listItemGap;
    const int newThemeY = contentTop + fixedOptionsHeight;
    if (y >= newThemeY && y < newThemeY + listItemHeight) {
      beginNewTheme();
      return;
    }
    if (sleepMode_) {
      int fixedIndex = -1;
      for (int index = 0; index < fixedOptionCount; ++index) {
        const int itemY = contentTop + index * (listItemHeight + listItemGap);
        if (y >= itemY && y < itemY + listItemHeight) {
          fixedIndex = index;
          break;
        }
      }
      if (fixedIndex >= 0) {
        const int toggleLeft = renderer.getScreenWidth() - 84;
        if (!longPress && x >= toggleLeft) {
          SETTINGS.sleepScreen = fixedIndex == 1 ? SystemSetting::COVER : SystemSetting::CUSTOM;
          SETTINGS.saveToFile();
          render();
        } else {
          sleepFixedOption_ = fixedIndex;
          themeActionSelected_ = 0;
          sleepFixedOptionPopup_ = true;
          themeActionPopup_ = true;
          render();
        }
        return;
      }
    }
    const int themeRowHeight = listItemHeight;
    const int themeRowGap = listItemGap;
    const int themeRowStep = themeRowHeight + themeRowGap;
    const int themePageCount = std::max(1, (themeCount + themesPerPage - 1) / themesPerPage);
    const int themeCursor = sleepMode_ ? listCursor_ - fixedOptionCount - 1 : listCursor_ - 1;
    const int themePage = std::min(themePageCount - 1, std::max(0, themeCursor) / themesPerPage);
    const int pageStart = themePage * themesPerPage;
    const int pageCount = std::min(themeCount, pageStart + themesPerPage) - pageStart;
    const int themeListTop = newThemeY + listItemHeight + listItemGap;
    if (y >= themeListTop && y < themeListTop + pageCount * themeRowStep) {
      const int pageIndex = (y - themeListTop) / themeRowStep;
      const int index = pageStart + pageIndex;
      if (index < 0 || index >= themeCount) return;
      const int itemY = themeListTop + pageIndex * themeRowStep;
      if (y >= itemY + themeRowHeight) return;
      if (sleepMode_) {
        activateSleepTheme(index);
      } else {
        selected_ = index;
      }
      listCursor_ = sleepMode_ ? sleepThemeListCursor(index) : index + 1;
      const int toggleLeft = renderer.getScreenWidth() - 84;
      if (x >= toggleLeft) {
        if (!sleepMode_) {
          HomeTheme::activate(index);
        }
        render();
      } else {
        themeActionSelected_ = 0;
        sleepFixedOptionPopup_ = false;
        themeActionPopup_ = true;
        render();
      }
      return;
    }
    return;
  }
  if (screen_ == Screen::Layouts) {
    const int contentTop = themeListTop(renderer, systemFontId()) + kThemeModeListGap;
    const int availableHeight = std::max(1, renderer.getScreenHeight() - contentTop);
    const int sectionHeight = std::max(1, availableHeight / kLayoutsPerPage);
    if (y >= contentTop && y < contentTop + availableHeight) {
      const int pageStart = (layoutSelection_ / kLayoutsPerPage) * kLayoutsPerPage;
      const int pageIndex = std::min(kLayoutsPerPage - 1, std::max(0, (y - contentTop) / sectionHeight));
      layoutSelection_ = std::min(layoutCount() - 1, pageStart + pageIndex);
      applySelectedLayout();
    }
    return;
  } else {
    if (ratioPopup_) {
      const int optionCount = ratioOptionCount(layout_, widgetSlot_);
      const PopUpBounds box = PopUp::bounds(renderer, optionCount);
      if (!inside(x, y, box.x, box.y, box.width, box.height)) {
        ratioPopup_ = false;
        render();
        return;
      }
      const int optionY = y - box.y - box.header;
      if (optionY < 0 || optionY >= box.rows * box.row) return;
      const int selected = optionY / box.row;
      if (selected >= optionCount) return;
      applyRatioSelection(selected);
      return;
    }
    if (borderPopup_) {
      const PopUpBounds box = PopUp::bounds(renderer, 4);
      if (!inside(x, y, box.x, box.y, box.width, box.height)) {
        borderPopup_ = false;
        render();
        return;
      }
      const int optionY = y - box.y - box.header;
      if (optionY < 0 || optionY >= box.rows * box.row) return;
      const int selected = optionY / box.row;
      if (selected >= 4) return;
      borders_[widgetSlot_] = static_cast<HomeTheme::Border>(selected);
      borderPopup_ = false;
      render();
      return;
    }
    if (widgetPopup_) {
      const int options = widgetOptionCount(layout_, editingSleep_);
      const WidgetGridBounds box =
          widgetGridBounds(renderer);
      if (!inside(x, y, box.x, box.y, box.width, box.height)) {
        widgetPopup_ = false;
        render();
        return;
      }
      const int column = (x - box.gridX) / (box.cellWidth + 12);
      const int row = (y - box.gridY) / (box.cellHeight + 12);
      if (column < 0 || column >= kWidgetGridColumns || row < 0 || row >= kWidgetGridRows) return;
      const int cellX = box.gridX + column * (box.cellWidth + 12);
      const int cellY = box.gridY + row * (box.cellHeight + 12);
      if (!inside(x, y, cellX, cellY, box.cellWidth, box.cellHeight)) return;
      popupSelected_ = widgetPopupScroll_ + row * kWidgetGridColumns + column;
      if (popupSelected_ >= options) return;
      const bool wasLibrary = widgets_[widgetSlot_] == HomeTheme::Widget::Library;
      const bool wasDescription = widgets_[widgetSlot_] == HomeTheme::Widget::Description;
      const bool wasRecent = widgets_[widgetSlot_] == HomeTheme::Widget::Recent;
      const bool wasCarousel = widgets_[widgetSlot_] == HomeTheme::Widget::Carousel;
      const bool wasStreaks = widgets_[widgetSlot_] == HomeTheme::Widget::Streaks;
      widgets_[widgetSlot_] = widgetOptionAt(layout_, editingSleep_, popupSelected_);
      if (widgets_[widgetSlot_] == HomeTheme::Widget::Image && imagePaths_[widgetSlot_][0] == '\0') {
        widgetPopup_ = false;
        openImageSettings(widgetSlot_);
        return;
      }
      if (widgets_[widgetSlot_] == HomeTheme::Widget::Empty) borders_[widgetSlot_] = HomeTheme::Border::None;
      if (layout_ == HomeTheme::Layout::OneByOne) {
        const int itemCount = oneByOneWidgetCount(widgets_);
        widgetPageIndex_ = itemCount <= 0 ? 0 : std::min(widgetPageIndex_, itemCount - 1);
      }
      if (supportsDescriptionSettings(widgets_[widgetSlot_])) {
        if (!wasDescription) {
          backgrounds_[widgetSlot_] = 0;
          descriptionTitles_[widgetSlot_] = 1;
          descriptionAuthors_[widgetSlot_] = 1;
          descriptionProgress_[widgetSlot_] = 1;
          descriptionRatings_[widgetSlot_] = 1;
        }
        carouselLabels_[widgetSlot_] = 0;
        carouselStyles_[widgetSlot_] = HomeTheme::CarouselStyle::Centered;
        carouselLabelColors_[widgetSlot_] = HomeTheme::CarouselLabelColor::Black;
        carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::None;
      } else if (supportsLibrarySettings(widgets_[widgetSlot_])) {
        if (!wasLibrary) {
          setDefaultLibraryFolders(libraryFolders_[widgetSlot_]);
          backgrounds_[widgetSlot_] = 0;
          carouselLabels_[widgetSlot_] = 1;
          carouselStyles_[widgetSlot_] = HomeTheme::CarouselStyle::Centered;
          carouselLabelColors_[widgetSlot_] = HomeTheme::CarouselLabelColor::Black;
          carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::None;
        }
      } else if (supportsCarouselSettings(widgets_[widgetSlot_])) {
        carouselStyles_[widgetSlot_] = HomeTheme::defaultCarouselStyle(widgets_[widgetSlot_]);
        carouselLabels_[widgetSlot_] = 1;
        carouselLabelColors_[widgetSlot_] = HomeTheme::CarouselLabelColor::Black;
        carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::None;
        if (widgets_[widgetSlot_] == HomeTheme::Widget::Recent && !wasRecent) {
          backgrounds_[widgetSlot_] = 0;
          carouselStyles_[widgetSlot_] = HomeTheme::CarouselStyle::Left;
          carouselLabels_[widgetSlot_] = 0;
          carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::Gray;
          recentTitles_[widgetSlot_] = 1;
          recentAuthors_[widgetSlot_] = 1;
          recentProgress_[widgetSlot_] = 1;
          recentRatings_[widgetSlot_] = 1;
        }
        if (widgets_[widgetSlot_] == HomeTheme::Widget::Carousel && !wasCarousel) {
          backgrounds_[widgetSlot_] = 0;
          carouselStyles_[widgetSlot_] = HomeTheme::CarouselStyle::Left;
          carouselLabels_[widgetSlot_] = 0;
          carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::Gray;
          carouselProgress_[widgetSlot_] = 1;
        }
      } else if (supportsHeatmapSettings(widgets_[widgetSlot_])) {
        heatmapViews_[widgetSlot_] = HomeTheme::HeatmapView::Weekly;
        carouselLabels_[widgetSlot_] = 1;
        carouselLabelColors_[widgetSlot_] = HomeTheme::CarouselLabelColor::Black;
      } else if (supportsStreaksSettings(widgets_[widgetSlot_])) {
        if (!wasStreaks) {
          backgrounds_[widgetSlot_] = 0;
          streakCompact_[widgetSlot_] = 0;
        }
        carouselLabels_[widgetSlot_] = 0;
        carouselStyles_[widgetSlot_] = HomeTheme::CarouselStyle::Centered;
        carouselLabelColors_[widgetSlot_] = HomeTheme::CarouselLabelColor::Black;
        carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::None;
      } else {
        carouselStyles_[widgetSlot_] = HomeTheme::CarouselStyle::Centered;
        carouselLabels_[widgetSlot_] = 0;
        carouselLabelColors_[widgetSlot_] = HomeTheme::CarouselLabelColor::Black;
        carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::None;
      }
      widgetPopup_ = false;
      render();
      return;
    }
    const PreviewBounds preview =
        widgetPreviewBounds(renderer, themeListTop(renderer, systemFontId()) + kThemeModeListGap);
    const int previewX = preview.x;
    const int previewY = preview.y;
    const int previewW = preview.width;
    const int previewH = preview.height;
    const int columns = layoutColumns(layout_);
    const int cellW = previewW / columns;
    const int rows = layoutRows(layout_);
    const int cellH = previewH / rows;
    const int widgetPageCount = layout_ == HomeTheme::Layout::OneByOne ? oneByOneWidgetCount(widgets_) : 0;
    const int widgetPage = widgetPageCount <= 0 ? 0 : std::min(widgetPageCount - 1, std::max(0, widgetPageIndex_));
    const int firstSlot = layout_ == HomeTheme::Layout::OneByOne
                              ? oneByOneSlotAtPage(widgets_, widgetPage)
                              : 0;
    const int lastSlot = layout_ == HomeTheme::Layout::OneByOne ? firstSlot + 1 : HomeTheme::slotCount(layout_);
    if (layout_ == HomeTheme::Layout::OneByOne) {
      constexpr int containerRadius = 22;
      constexpr int edgeMargin = 10;
      const int centerY = previewY + previewH / 2;
      const int leftCenterX = edgeMargin + containerRadius;
      const int rightCenterX = renderer.getScreenWidth() - edgeMargin - containerRadius;
      const int optionCount = widgetOptionCount(layout_, editingSleep_);
      const int optionPage = optionCount <= 0 ? 0 : widgetOptionIndex(layout_, editingSleep_, widgets_[firstSlot]);
      if (optionPage > 0 && inside(x, y, leftCenterX - containerRadius, centerY - containerRadius,
                             containerRadius * 2, containerRadius * 2)) {
        cycleOneByOneWidget(-1);
      } else if (optionPage + 1 < optionCount &&
                 inside(x, y, rightCenterX - containerRadius, centerY - containerRadius,
                        containerRadius * 2, containerRadius * 2)) {
        cycleOneByOneWidget(1);
      }
      return;
    }
    if (longPress &&
        (layout_ == HomeTheme::Layout::OneByThree || isHalfStackLayout(layout_) || isFourStackLayout(layout_)) &&
        inside(x, y, previewX, previewY, previewW, previewH)) {
      for (int slot = 0; slot < HomeTheme::slotCount(layout_); ++slot) {
        const LayoutCellBounds cell = layoutCellBounds(layout_, previewX, previewY, previewW, previewH, slot);
        if (inside(x, y, cell.x, cell.y, cell.width, cell.height)) {
          openRatioPopup(slot);
          return;
        }
      }
    }
    for (int slot = firstSlot; slot < lastSlot; ++slot) {
      const LayoutCellBounds cell = layoutCellBounds(layout_, previewX, previewY, previewW, previewH, slot);
      const int cellX = cell.x;
      const int cellY = cell.y;
      const int cellW = cell.width;
      const int cellH = cell.height;
      if (supportsCarouselSettings(widgets_[slot])) {
        const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
        if (inside(x, y, settings.x - 8, settings.y - 8, settings.size + 16, settings.size + 16)) {
          openCarouselSettings(slot);
          return;
        }
      }
      if (supportsShortcutSettings(widgets_[slot])) {
        const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
        if (inside(x, y, settings.x - 8, settings.y - 8, settings.size + 16, settings.size + 16)) {
          openShortcutSettings();
          return;
        }
      }
      if (supportsHeatmapSettings(widgets_[slot])) {
        const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
        if (inside(x, y, settings.x - 8, settings.y - 8, settings.size + 16, settings.size + 16)) {
          openHeatmapSettings(slot);
          return;
        }
      }
#if FREEINK_DEVICE_STICKY
      if (supportsTemperatureSettings(widgets_[slot])) {
        const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
        if (inside(x, y, settings.x - 8, settings.y - 8, settings.size + 16, settings.size + 16)) {
          openTemperatureSettings(slot);
          return;
        }
      }
#endif
      if (supportsLibrarySettings(widgets_[slot])) {
        const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
        if (inside(x, y, settings.x - 8, settings.y - 8, settings.size + 16, settings.size + 16)) {
          openLibrarySettings(slot);
          return;
        }
      }
      if (supportsDescriptionSettings(widgets_[slot])) {
        const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
        if (inside(x, y, settings.x - 8, settings.y - 8, settings.size + 16, settings.size + 16)) {
          openDescriptionSettings(slot);
          return;
        }
      }
      if (supportsImageSettings(widgets_[slot])) {
        const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
        if (inside(x, y, settings.x - 8, settings.y - 8, settings.size + 16, settings.size + 16)) {
          openImageSettings(slot);
          return;
        }
      }
      if (supportsStatisticsSettings(widgets_[slot])) {
        const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
        if (inside(x, y, settings.x - 8, settings.y - 8, settings.size + 16, settings.size + 16)) {
          openStatisticsSettings(slot);
          return;
        }
      }
      if (supportsTodaysReadingSettings(widgets_[slot])) {
        const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
        if (inside(x, y, settings.x - 8, settings.y - 8, settings.size + 16, settings.size + 16)) {
          openTodaysReadingSettings(slot);
          return;
        }
      }
      if (supportsStreaksSettings(widgets_[slot])) {
        const CarouselSettingsBounds settings = carouselSettingsBounds(cellX, cellY, cellW, cellH);
        if (inside(x, y, settings.x - 8, settings.y - 8, settings.size + 16, settings.size + 16)) {
          openStreaksSettings(slot);
          return;
        }
      }
    }
    if (inside(x, y, previewX, previewY, previewW, previewH)) {
      if (layout_ == HomeTheme::Layout::OneByThree || isHalfStackLayout(layout_) || isFourStackLayout(layout_)) {
        const int dividerCount = isFourStackLayout(layout_) ? 3 : 2;
        for (int divider = 0; divider < dividerCount; ++divider) {
          const LayoutCellBounds cell = layoutCellBounds(layout_, previewX, previewY, previewW, previewH, divider);
          const BorderIconBounds icon = borderIconBounds(cell.x, cell.y, cell.width, cell.height);
          if (inside(x, y, icon.x - 4, icon.y - 4, icon.size + 8, icon.size + 8)) {
            openBorderPopup(divider);
            return;
          }
        }
      }
      int slot = layout_ == HomeTheme::Layout::OneByOne ? firstSlot : -1;
      if (slot < 0) {
        for (int candidate = 0; candidate < HomeTheme::slotCount(layout_); ++candidate) {
          const LayoutCellBounds cell = layoutCellBounds(layout_, previewX, previewY, previewW, previewH, candidate);
          if (inside(x, y, cell.x, cell.y, cell.width, cell.height)) {
            slot = candidate;
            break;
          }
        }
      }
      if (slot >= 0 && slot < HomeTheme::slotCount(layout_)) {
        const LayoutCellBounds cell = layoutCellBounds(layout_, previewX, previewY, previewW, previewH, slot);
        const BorderIconBounds icon = borderIconBounds(cell.x, cell.y, cell.width, cell.height);
        if (inside(x, y, icon.x - 4, icon.y - 4, icon.size + 8, icon.size + 8)) {
          openBorderPopup(layout_ == HomeTheme::Layout::OneByOne ? firstSlot : 0);
        } else {
          openWidgetPopup(slot);
        }
      }
      return;
    }
  }
}

void ThemePickerActivity::loop() {
  if (screen_ == Screen::Quick && !subActivity) {
    handleQuickInput();
    if (screen_ == Screen::Quick && quickWarmupPending_ &&
        static_cast<int32_t>(millis() - quickWarmupAt_) >= 0 && !mappedInput.wasTouchActivity()) {
      quickWarmupPending_ = false;
      render();
    }
    return;
  }
  if (subActivity) {
    subActivity->loop();
    if (sleepWallpaperSettingsFinished_) {
      const bool bookCover = sleepWallpaperSettingsBookCover_;
      const bool fixedOption = sleepWallpaperSettingsFixedOption_;
      sleepWallpaperSettingsFinished_ = false;
      sleepWallpaperSettingsFixedOption_ = false;
      exitActivity();
      if (fixedOption) {
        screen_ = Screen::List;
        render();
        return;
      }
      if (creatingTheme_) {
        saveSleepSpecialTheme(bookCover ? "Book Cover" : "Wallpaper", sleepScreenMode_);
        return;
      }
      if (editingExisting_ && editingSleep_) {
        const char* imagePath = sleepScreenMode_ == SystemSetting::COVER ? "" : SETTINGS.sleepCustomBmp;
        HomeTheme::setSleepSettings(selected_, sleepScreenMode_, imagePath, SETTINGS.sleepImageQuality);
        editingExisting_ = false;
        screen_ = Screen::List;
        render();
        return;
      }
      layoutSelection_ = layoutSelectionIndex(layout_);
      applySelectedLayout();
      return;
    }
    if (carouselSettingsFinished_) {
      exitActivity();
      carouselSettingsFinished_ = false;
      render();
    }
    if (heatmapSettingsFinished_) {
      exitActivity();
      heatmapSettingsFinished_ = false;
      render();
    }
    if (temperatureSettingsFinished_) {
      exitActivity();
      temperatureSettingsFinished_ = false;
      render();
    }
    if (librarySettingsFinished_) {
      exitActivity();
      librarySettingsFinished_ = false;
      render();
    }
    if (descriptionSettingsFinished_) {
      exitActivity();
      descriptionSettingsFinished_ = false;
      render();
    }
    if (statisticsSettingsFinished_) {
      exitActivity();
      statisticsSettingsFinished_ = false;
      render();
    }
    if (todaysReadingSettingsFinished_) {
      exitActivity();
      todaysReadingSettingsFinished_ = false;
      render();
    }
    if (streaksSettingsFinished_) {
      exitActivity();
      streaksSettingsFinished_ = false;
      render();
    }
    if (imageSettingsFinished_) {
      exitActivity();
      imageSettingsFinished_ = false;
      render();
    }
    if (shortcutSettingsFinished_) {
      exitActivity();
      shortcutSettingsFinished_ = false;
      render();
    }
    return;
  }
  if (screen_ == Screen::Widgets && widgetPopup_ && mappedInput.hasTouch()) {
    if (mappedInput.wasTouchSwipeUpForRenderer(renderer)) {
      pageWidgetPopup(1);
      render();
      return;
    }
    if (mappedInput.wasTouchSwipeDownForRenderer(renderer)) {
      pageWidgetPopup(-1);
      render();
      return;
    }
  }
  if (screen_ == Screen::Widgets && !widgetPopup_ && !borderPopup_ && !ratioPopup_ && mappedInput.hasTouch()) {
    const bool swipeLeft = mappedInput.wasTouchSwipeLeft() || mappedInput.wasTouchSwipeLeftForRenderer(renderer);
    const bool swipeRight = mappedInput.wasTouchSwipeRight() || mappedInput.wasTouchSwipeRightForRenderer(renderer);
    if (swipeLeft) {
      if (layout_ == HomeTheme::Layout::OneByOne) {
        cycleOneByOneWidget(1);
        return;
      }
    }
    if (swipeRight) {
      if (layout_ == HomeTheme::Layout::OneByOne) {
        cycleOneByOneWidget(-1);
        return;
      }
    }
  }
  if (screen_ == Screen::Layouts && mappedInput.hasTouch()) {
    float swipeStartNx = 0.0f;
    float swipeStartNy = 0.0f;
    const bool bottomEdgeSwipe =
        mappedInput.wasTouchSwipeUpInScreen(renderer, swipeStartNx, swipeStartNy) && swipeStartNy >= 0.95f;
    if (!bottomEdgeSwipe && mappedInput.wasTouchSwipeUpForRenderer(renderer)) {
      layoutSelection_ = std::min(layoutCount() - 1, layoutSelection_ + kLayoutsPerPage);
      render();
      return;
    }
    if (mappedInput.wasTouchSwipeDownForRenderer(renderer)) {
      layoutSelection_ = std::max(0, layoutSelection_ - kLayoutsPerPage);
      render();
      return;
    }
  }
  if (!borderPopup_ && SubPage::closeInput(renderer, mappedInput, [this] {
        if (ratioPopup_) {
          ratioPopup_ = false;
          render();
        } else if (widgetPopup_) {
          widgetPopup_ = false;
          render();
        } else if (themeActionPopup_) {
          themeActionPopup_ = false;
          sleepFixedOptionPopup_ = false;
          render();
        } else if (screen_ == Screen::Widgets) {
          saveEditorAndClose();
        } else if (screen_ == Screen::Layouts) {
          returnToThemeList();
        } else if (screen_ == Screen::List && !openSleepTheme_) {
          screen_ = Screen::Mode;
          render();
        } else {
          close();
        }
      })) {
    return;
  }
  if (screen_ == Screen::List && !themeActionPopup_ && mappedInput.hasTouch()) {
    if (mappedInput.wasTouchSwipeUpForRenderer(renderer)) {
      pageThemeList(1);
      return;
    }
    if (mappedInput.wasTouchSwipeDownForRenderer(renderer)) {
      pageThemeList(-1);
      return;
    }
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    if (widgetPopup_) {
      widgetPopup_ = false;
      render();
      return;
    }
    if (borderPopup_) {
      borderPopup_ = false;
      render();
      return;
    }
    if (ratioPopup_) {
      ratioPopup_ = false;
      render();
      return;
    }
    if (themeActionPopup_) {
      themeActionPopup_ = false;
      sleepFixedOptionPopup_ = false;
      render();
      return;
    }
    return;
  }
  if (mappedInput.hasTouch()) {
    float nx = 0.0f;
    float ny = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, nx, ny)) {
      const int tapX = static_cast<int>(nx * renderer.getScreenWidth());
      const int tapY = static_cast<int>(ny * renderer.getScreenHeight());
      handleTouch(tapX, tapY, mappedInput.lastTouchHeldMs() >= 500);
      return;
    }
  }
  if (screen_ == Screen::Mode) {
    if (mappedInput.wasPressed(MappedInputManager::Button::Up) ||
        mappedInput.wasPressed(MappedInputManager::Button::Down)) {
      sleepMode_ = !sleepMode_;
      render();
    } else if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      selected_ = sleepMode_ ? HomeTheme::sleepActiveIndex() : HomeTheme::activeIndex();
      listCursor_ = sleepMode_ ? sleepThemeListCursor(selected_) : selected_ + 1;
      screen_ = Screen::List;
      render();
    }
    return;
  }
  if (screen_ == Screen::List) {
    if (themeActionPopup_) {
      if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
        moveThemeActionSelection(-1);
        render();
      } else if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
        moveThemeActionSelection(1);
        render();
      } else if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
        handleThemeAction(themeActionSelected_);
      }
      return;
    }
    const int themeCount = sleepMode_ ? HomeTheme::sleepCount() : HomeTheme::count();
    const int fixedOptionCount = sleepMode_ ? kSleepFixedOptionCount : 0;
    const int maxCursor = themeCount + fixedOptionCount;
    if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
      listCursor_ = std::max(0, listCursor_ - 1);
      render();
    } else if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
      listCursor_ = std::min(maxCursor, listCursor_ + 1);
      render();
    } else if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      if (listCursor_ == 0) {
        beginNewTheme();
      } else if (sleepMode_ && listCursor_ <= fixedOptionCount) {
        sleepFixedOption_ = listCursor_ - 1;
        themeActionSelected_ = 0;
        sleepFixedOptionPopup_ = true;
        themeActionPopup_ = true;
        render();
      } else {
        selected_ = sleepMode_ ? listCursor_ - fixedOptionCount - 1 : listCursor_ - 1;
        if (sleepMode_) activateSleepTheme(selected_);
        themeActionSelected_ = 0;
        sleepFixedOptionPopup_ = false;
        themeActionPopup_ = true;
        render();
      }
    }
    return;
  }
  if (screen_ == Screen::Layouts) {
    if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
      layoutSelection_ = std::max(0, layoutSelection_ - 1);
      render();
    } else if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
      layoutSelection_ = std::min(layoutCount() - 1, layoutSelection_ + 1);
      render();
    } else if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      applySelectedLayout();
    }
    return;
  }
  if (screen_ == Screen::Widgets) {
    if (ratioPopup_) {
      if (mappedInput.wasPressed(MappedInputManager::Button::Up) ||
          mappedInput.wasPressed(MappedInputManager::Button::Down)) {
        ratioPopupSelected_ = (ratioPopupSelected_ + 1) % ratioOptionCount(layout_, widgetSlot_);
        render();
      } else if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
        applyRatioSelection(ratioPopupSelected_);
      }
      return;
    }
    if (borderPopup_) {
      const PopUpBounds box = PopUp::bounds(renderer, 4);
      if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
        borderPopupSelected_ = (borderPopupSelected_ + 3) % 4;
        render();
      } else if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
        borderPopupSelected_ = (borderPopupSelected_ + 1) % 4;
        render();
      } else if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
        borders_[widgetSlot_] = static_cast<HomeTheme::Border>(borderPopupSelected_);
        borderPopup_ = false;
        render();
      }
      (void)box;
      return;
    }
    if (widgetPopup_) {
      if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
        moveWidgetPopupSelection(-1);
        render();
      } else if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
        moveWidgetPopupSelection(1);
        render();
      } else if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
        const bool wasLibrary = widgets_[widgetSlot_] == HomeTheme::Widget::Library;
        const bool wasDescription = widgets_[widgetSlot_] == HomeTheme::Widget::Description;
        const bool wasRecent = widgets_[widgetSlot_] == HomeTheme::Widget::Recent;
        const bool wasCarousel = widgets_[widgetSlot_] == HomeTheme::Widget::Carousel;
        const bool wasStreaks = widgets_[widgetSlot_] == HomeTheme::Widget::Streaks;
        widgets_[widgetSlot_] = widgetOptionAt(layout_, editingSleep_, popupSelected_);
        if (widgets_[widgetSlot_] == HomeTheme::Widget::Image && imagePaths_[widgetSlot_][0] == '\0') {
          widgetPopup_ = false;
          openImageSettings(widgetSlot_);
          return;
        }
        if (widgets_[widgetSlot_] == HomeTheme::Widget::Empty) borders_[widgetSlot_] = HomeTheme::Border::None;
        if (layout_ == HomeTheme::Layout::OneByOne) {
          const int itemCount = oneByOneWidgetCount(widgets_);
          widgetPageIndex_ = itemCount <= 0 ? 0 : std::min(widgetPageIndex_, itemCount - 1);
        }
        if (supportsDescriptionSettings(widgets_[widgetSlot_])) {
          if (!wasDescription) {
            backgrounds_[widgetSlot_] = 0;
            descriptionTitles_[widgetSlot_] = 1;
            descriptionAuthors_[widgetSlot_] = 1;
            descriptionProgress_[widgetSlot_] = 1;
            descriptionRatings_[widgetSlot_] = 1;
          }
          carouselLabels_[widgetSlot_] = 0;
          carouselStyles_[widgetSlot_] = HomeTheme::CarouselStyle::Centered;
          carouselLabelColors_[widgetSlot_] = HomeTheme::CarouselLabelColor::Black;
          carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::None;
        } else if (supportsLibrarySettings(widgets_[widgetSlot_])) {
          if (!wasLibrary) {
            setDefaultLibraryFolders(libraryFolders_[widgetSlot_]);
            backgrounds_[widgetSlot_] = 0;
            carouselLabels_[widgetSlot_] = 1;
            carouselStyles_[widgetSlot_] = HomeTheme::CarouselStyle::Centered;
            carouselLabelColors_[widgetSlot_] = HomeTheme::CarouselLabelColor::Black;
            carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::None;
          }
        } else if (supportsCarouselSettings(widgets_[widgetSlot_])) {
          carouselStyles_[widgetSlot_] = HomeTheme::defaultCarouselStyle(widgets_[widgetSlot_]);
          carouselLabels_[widgetSlot_] = 1;
          carouselLabelColors_[widgetSlot_] = HomeTheme::CarouselLabelColor::Black;
          carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::None;
          if (widgets_[widgetSlot_] == HomeTheme::Widget::Recent && !wasRecent) {
            backgrounds_[widgetSlot_] = 0;
            carouselStyles_[widgetSlot_] = HomeTheme::CarouselStyle::Left;
            carouselLabels_[widgetSlot_] = 0;
            carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::Gray;
            recentTitles_[widgetSlot_] = 1;
            recentAuthors_[widgetSlot_] = 1;
            recentProgress_[widgetSlot_] = 1;
            recentRatings_[widgetSlot_] = 1;
          }
          if (widgets_[widgetSlot_] == HomeTheme::Widget::Carousel && !wasCarousel) {
            backgrounds_[widgetSlot_] = 0;
            carouselStyles_[widgetSlot_] = HomeTheme::CarouselStyle::Left;
            carouselLabels_[widgetSlot_] = 0;
            carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::Gray;
            carouselProgress_[widgetSlot_] = 1;
          }
        } else if (supportsHeatmapSettings(widgets_[widgetSlot_])) {
          heatmapViews_[widgetSlot_] = HomeTheme::HeatmapView::Weekly;
          carouselLabels_[widgetSlot_] = 1;
          carouselLabelColors_[widgetSlot_] = HomeTheme::CarouselLabelColor::Black;
        } else if (supportsStreaksSettings(widgets_[widgetSlot_])) {
          if (!wasStreaks) {
            backgrounds_[widgetSlot_] = 0;
            streakCompact_[widgetSlot_] = 0;
          }
          carouselLabels_[widgetSlot_] = 0;
          carouselStyles_[widgetSlot_] = HomeTheme::CarouselStyle::Centered;
          carouselLabelColors_[widgetSlot_] = HomeTheme::CarouselLabelColor::Black;
          carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::None;
        } else {
          carouselStyles_[widgetSlot_] = HomeTheme::CarouselStyle::Centered;
          carouselLabels_[widgetSlot_] = 0;
          carouselLabelColors_[widgetSlot_] = HomeTheme::CarouselLabelColor::Black;
          carouselShadowStyles_[widgetSlot_] = HomeTheme::CarouselShadowStyle::None;
        }
        widgetPopup_ = false;
        render();
      }
      return;
    }
    if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
      if (layout_ == HomeTheme::Layout::OneByOne) {
        widgetPageIndex_ = std::max(0, widgetPageIndex_ - 1);
      } else {
        widgetSlot_ = std::max(0, widgetSlot_ - 1);
      }
      render();
    } else if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
      if (layout_ == HomeTheme::Layout::OneByOne) {
        widgetPageIndex_ = std::min(std::max(0, oneByOneWidgetCount(widgets_) - 1), widgetPageIndex_ + 1);
      } else {
        widgetSlot_ = std::min(HomeTheme::slotCount(layout_) - 1, widgetSlot_ + 1);
      }
      render();
    } else if (mappedInput.wasPressed(MappedInputManager::Button::Left)) {
      openWidgetPopup(layout_ == HomeTheme::Layout::OneByOne ? oneByOneSlotAtPage(widgets_, widgetPageIndex_) : widgetSlot_);
    } else if (mappedInput.wasPressed(MappedInputManager::Button::Right)) {
      openWidgetPopup(layout_ == HomeTheme::Layout::OneByOne ? oneByOneSlotAtPage(widgets_, widgetPageIndex_) : widgetSlot_);
    } else if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      saveEditorAndClose();
    }
  }
}
