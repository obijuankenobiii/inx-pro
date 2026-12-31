#pragma once

#include <cstdint>

namespace HomeTheme {

enum class Layout : uint8_t {
  Classic = 0,
  OneByTwo = 1,
  TwoByTwo = 2,
  OneByOne = 3,
  OneByThree = 4,
  HalfTop = 5,
  HalfMiddle = 6,
  HalfBottom = 7,
  HalfTop50 = 8,
  HalfMiddle50 = 9,
  HalfBottom50 = 10,
  HalfTopMiddle40 = 11,
  HalfTopBottom40 = 12,
  HalfMiddleBottom40 = 13,
  HalfTop50Middle30 = 14,
  HalfTop50Bottom30 = 15,
  HalfMiddle50Top30 = 16,
  HalfMiddle50Bottom30 = 17,
  HalfBottom50Top30 = 18,
  HalfBottom50Middle30 = 19,
  OneByFour = 20,
  OneByFourTop40 = 21,
  OneByFourSecond40 = 22,
  OneByFourThird40 = 23,
  OneByFourBottom40 = 24,
  OneByFourFirstSecond30 = 25,
  OneByFourFirstThird30 = 26,
  OneByFourFirstBottom30 = 27,
  OneByFourSecondThird30 = 28,
  OneByFourSecondBottom30 = 29,
  OneByFourThirdBottom30 = 30,
};

enum class Widget : uint8_t {
  Empty = 0,
  Carousel = 1,
  Shortcuts = 2,
  Clock = 3,
  Recent = 4,
  Temperature = 5,
  Calendar = 6,
  ListShortcuts = 7,
  Humidity = 8,
  TodaysReading = 9,
  Favorites = 10,
  Heatmap = 11,
  Library = 12,
  Description = 13,
  RecentGrid = 14,
  Flow = 15,
  VerticalBookshelf = 16,
  Statistics = 17,
  Streaks = 18,
  Image = 19,
  TodaysStat = 20,
};

enum class ShortcutItem : uint8_t {
  Bookmarks = 0,
  Highlights = 1,
  Favorites = 2,
  Statistics = 3,
  Home = 4,
  Library = 5,
  Settings = 6,
  Device = 7,
  Apps = 8,
  Search = 9,
};

constexpr int kShortcutItemCount = 10;
constexpr int kShortcutSlotCount = 4;

enum class HeatmapView : uint8_t {
  Daily = 0,
  Weekly = 1,
  Monthly = 2,
};

enum class CarouselStyle : uint8_t {
  Centered = 0,
  Left = 1,
  Right = 2,
  Slide = 3,
  SlideFront = 4,
  Stack = 5,
  Panorama = 6,
};

inline bool isSlideCarouselStyle(CarouselStyle style) {
  return style == CarouselStyle::Slide || style == CarouselStyle::SlideFront;
}

inline bool isProjectedCarouselStyle(CarouselStyle style) {
  return isSlideCarouselStyle(style) || style == CarouselStyle::Stack || style == CarouselStyle::Panorama;
}

enum class CarouselLabelColor : uint8_t {
  Black = 0,
  Gray = 1,
};

enum class CarouselShadowStyle : uint8_t {
  None = 0,
  Black = 1,
  Gray = 2,
};

enum class TodaysReadingStyle : uint8_t {
  Activity = 0,
  GoalSummary = 1,
};

enum class StatisticsStyle : uint8_t {
  BarChart = 0,
  LineChart = 1,
  DailyReading = 2,
  ReadingTrend = 3,
  WeeklyGoals = 4,
  TopBooks = 5,
};
constexpr int kStatisticsStyleCount = 6;
inline StatisticsStyle validStatisticsStyle(uint8_t value) {
  return value < kStatisticsStyleCount ? static_cast<StatisticsStyle>(value) : StatisticsStyle::BarChart;
}
const char* statisticsStyleLabel(StatisticsStyle style);

enum class Border : uint8_t {
  None = 0,
  Subtle = 1,
  Normal = 2,
  Thick = 3,
};

struct Theme {
  char name[32];
  Layout layout;
  Widget widgets[4];
  Border borders[4];
  uint8_t backgrounds[4];
  CarouselStyle carouselStyles[4];
  uint8_t carouselLabels[4];
  CarouselLabelColor carouselLabelColors[4];
  CarouselShadowStyle carouselShadowStyles[4];
  uint8_t descriptionTitles[4];
  uint8_t descriptionAuthors[4];
  uint8_t descriptionProgress[4];
  uint8_t descriptionRatings[4];
  uint8_t recentTitles[4];
  uint8_t recentAuthors[4];
  uint8_t recentProgress[4];
  uint8_t recentRatings[4];
  uint8_t carouselProgress[4];
  uint8_t carouselFullHeight[4];
  uint8_t statisticsSummary[4];
  StatisticsStyle statisticsStyles[4];
  uint8_t streakCompact[4];
  TodaysReadingStyle todaysReadingStyles[4];
  uint8_t todaysStatProgress[4];
  HeatmapView heatmapViews[4];
  char libraryFolders[4][3][128];
  char imagePaths[4][128];
  uint8_t imageCropToFill[4];
  uint8_t imagePadding[4];
  uint8_t imageCropAnchorX[4];
  uint8_t imageCropAnchorY[4];
  uint8_t sleepScreenMode;
  char sleepCustomBmp[64];
  uint8_t sleepImageQuality;
  uint8_t shortcutItems[kShortcutSlotCount];
};

void load();
bool save();

/** Coalesce theme setters into one save at scope exit; nested batches are supported. */
class SaveBatch final {
 public:
  SaveBatch();
  ~SaveBatch();
  SaveBatch(const SaveBatch&) = delete;
  SaveBatch& operator=(const SaveBatch&) = delete;
};

int count();
const Theme& at(int index);
const Theme& sleep();
int sleepCount();
const Theme& sleepAt(int index);
int sleepActiveIndex();
void activateSleep(int index);
uint8_t sleepScreenMode(int index);
void setSleepScreenMode(int index, uint8_t mode);
void setSleepSettings(int index, uint8_t mode, const char* imagePath, uint8_t imageQuality);
int activeIndex();
const Theme& active();
void activate(int index);
int add(Layout layout, const Widget* widgets, const Border* borders, const uint8_t* backgrounds,
        const CarouselStyle* carouselStyles, const uint8_t* carouselLabels, const CarouselLabelColor* carouselLabelColors,
        const CarouselShadowStyle* carouselShadowStyles, const HeatmapView* heatmapViews,
        const uint8_t* descriptionTitles, const uint8_t* descriptionAuthors, const uint8_t* descriptionProgress,
        const uint8_t* descriptionRatings,
        const uint8_t* recentTitles, const uint8_t* recentAuthors, const uint8_t* recentProgress,
        const uint8_t* recentRatings, const uint8_t* carouselProgress, const uint8_t* carouselFullHeight,
        const uint8_t* statisticsSummary,
        const char (*libraryFolders)[3][128],
        int slotCount);
void update(int index, Layout layout, const Widget* widgets, const Border* borders, const uint8_t* backgrounds,
            const CarouselStyle* carouselStyles, const uint8_t* carouselLabels,
            const CarouselLabelColor* carouselLabelColors, const CarouselShadowStyle* carouselShadowStyles,
            const HeatmapView* heatmapViews, const uint8_t* descriptionTitles, const uint8_t* descriptionAuthors,
            const uint8_t* descriptionProgress, const uint8_t* descriptionRatings,
            const uint8_t* recentTitles, const uint8_t* recentAuthors,
            const uint8_t* recentProgress, const uint8_t* recentRatings, const uint8_t* carouselProgress,
            const uint8_t* carouselFullHeight,
            const uint8_t* statisticsSummary,
            const char (*libraryFolders)[3][128], int slotCount);
void updateSleep(Layout layout, const Widget* widgets, const Border* borders, const uint8_t* backgrounds,
                 const CarouselStyle* carouselStyles, const uint8_t* carouselLabels,
                 const CarouselLabelColor* carouselLabelColors, const CarouselShadowStyle* carouselShadowStyles,
                 const HeatmapView* heatmapViews, const uint8_t* descriptionTitles, const uint8_t* descriptionAuthors,
                 const uint8_t* descriptionProgress, const uint8_t* descriptionRatings,
                 const uint8_t* recentTitles, const uint8_t* recentAuthors,
                 const uint8_t* recentProgress, const uint8_t* recentRatings, const uint8_t* carouselProgress,
                 const uint8_t* carouselFullHeight,
                 const uint8_t* statisticsSummary,
                 const char (*libraryFolders)[3][128], int slotCount);
int addSleep(Layout layout, const Widget* widgets, const Border* borders, const uint8_t* backgrounds,
             const CarouselStyle* carouselStyles, const uint8_t* carouselLabels,
             const CarouselLabelColor* carouselLabelColors, const CarouselShadowStyle* carouselShadowStyles,
             const HeatmapView* heatmapViews, const uint8_t* descriptionTitles, const uint8_t* descriptionAuthors,
             const uint8_t* descriptionProgress, const uint8_t* descriptionRatings,
             const uint8_t* recentTitles, const uint8_t* recentAuthors, const uint8_t* recentProgress,
             const uint8_t* recentRatings, const uint8_t* carouselProgress, const uint8_t* carouselFullHeight,
             const uint8_t* statisticsSummary, const char (*libraryFolders)[3][128], int slotCount);
void updateSleepAt(int index, Layout layout, const Widget* widgets, const Border* borders,
                   const uint8_t* backgrounds, const CarouselStyle* carouselStyles, const uint8_t* carouselLabels,
                   const CarouselLabelColor* carouselLabelColors, const CarouselShadowStyle* carouselShadowStyles,
                   const HeatmapView* heatmapViews, const uint8_t* descriptionTitles,
                   const uint8_t* descriptionAuthors, const uint8_t* descriptionProgress,
                   const uint8_t* descriptionRatings, const uint8_t* recentTitles, const uint8_t* recentAuthors,
                   const uint8_t* recentProgress, const uint8_t* recentRatings, const uint8_t* carouselProgress,
                   const uint8_t* carouselFullHeight, const uint8_t* statisticsSummary,
                   const char (*libraryFolders)[3][128], int slotCount);
void updateStreakCompact(int index, bool sleepMode, const uint8_t* values);
void setTodaysReadingStyles(int index, bool sleepMode, const TodaysReadingStyle* values);
void setStatisticsStyles(int index, bool sleepMode, const StatisticsStyle* values);
void setTodaysStatProgress(int index, bool sleepMode, const uint8_t* values);
bool removeSleep(int index);
bool remove(int index);
bool rename(int index, const char* name);
bool renameSleep(int index, const char* name);
void setImageSettings(int index, bool sleepMode, const char (*paths)[128], const uint8_t* cropToFill,
                      const uint8_t* padding, const uint8_t* cropAnchorX, const uint8_t* cropAnchorY);
void setShortcutItems(int index, bool sleepMode, const uint8_t* items);

const char* layoutLabel(Layout layout);
const char* widgetLabel(Widget widget);
const char* carouselStyleLabel(CarouselStyle style);
const char* carouselLabelColorLabel(CarouselLabelColor color);
const char* carouselShadowStyleLabel(CarouselShadowStyle style);
CarouselStyle defaultCarouselStyle(Widget widget);
const char* heatmapViewLabel(HeatmapView view);
const char* todaysReadingStyleLabel(TodaysReadingStyle style);
int slotCount(Layout layout);

}
