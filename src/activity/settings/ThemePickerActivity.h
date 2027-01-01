#pragma once

#include <functional>
#include <array>
#include <vector>
#include <memory>
#include <esp_heap_caps.h>
#include <utility>

#include "activity/ActivityWithSubactivity.h"
#include "activity/settings/BaseDescriptionActivity.h"
#include "activity/settings/BaseStatisticsActivity.h"
#include "activity/settings/BaseTodaysReadingActivity.h"
#include "activity/settings/BaseStreaksActivity.h"
#include "activity/settings/SleepImagePickerActivity.h"
#include "activity/settings/SleepWallpaperActivity.h"
#include "activity/settings/ShortcutSettingsActivity.h"
#include "activity/settings/ImageSettingsActivity.h"
#include "activity/page/components/widget/Calendar.h"
#include "activity/page/components/widget/Carousel.h"
#include "activity/page/components/widget/Clock.h"
#include "activity/page/components/widget/Recent.h"
#include "activity/page/components/widget/RecentGrid.h"
#include "activity/page/components/widget/Flow.h"
#include "activity/page/components/widget/verticalbookshelf/VerticalBookshelf.h"
#include "activity/page/components/widget/Shortcut.h"
#include "activity/page/components/widget/Temperature.h"
#include "activity/page/components/widget/Humidity.h"
#include "activity/page/components/widget/ImageWidget.h"
#include "activity/page/components/widget/TodaysReading.h"
#include "activity/page/components/widget/TodaysStat.h"
#include "activity/page/components/widget/Favorites.h"
#include "activity/page/components/widget/Heatmap.h"
#include "activity/page/components/widget/Library.h"
#include "activity/page/components/widget/Description.h"
#include "activity/page/components/widget/WeeklyStatistics.h"
#include "activity/page/components/widget/Streaks.h"
#include "activity/page/components/home/HomeWidgetLayout.h"
#include "state/HomeTheme.h"

class ThemePickerActivity final : public ActivityWithSubactivity {
 public:
  ThemePickerActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::function<void()> onBack,
                      bool openSleepTheme = false, bool quickLaunch = false)
      : ActivityWithSubactivity("ThemePicker", renderer, mappedInput), openSleepTheme_(openSleepTheme),
        quickLaunch_(quickLaunch), carousel_(renderer), shortcut_(renderer),
        clock_(renderer), calendar_(renderer), recent_(renderer), temperature_(renderer),
        humidity_(renderer), todaysReading_(renderer),
        todaysStat_(renderer), favorites_(renderer), heatmap_(renderer), library_(renderer), description_(renderer), recentGrid_(renderer),
        flow_(renderer), weeklyStatistics_(renderer), streaks_(renderer), imageWidget_(renderer),
        homeWidgetLayout_(renderer),
        onBack_(std::move(onBack)) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;

 private:
  enum class Screen { Mode, List, Layouts, Widgets, Quick };

  Screen screen_ = Screen::Mode;
  int selected_ = 0;
  int listCursor_ = 0;
  int layoutSelection_ = 1;
  HomeTheme::Layout layout_ = HomeTheme::Layout::OneByTwo;
  int widgetSlot_ = 0;
  int widgetPageIndex_ = 0;
  HomeTheme::Widget widgets_[4] = {};
  HomeTheme::Border borders_[4] = {};
  uint8_t backgrounds_[4] = {};
  HomeTheme::CarouselStyle carouselStyles_[4] = {};
  uint8_t carouselLabels_[4] = {};
  uint8_t descriptionTitles_[4] = {};
  uint8_t descriptionAuthors_[4] = {};
  uint8_t descriptionProgress_[4] = {};
  uint8_t descriptionRatings_[4] = {};
  uint8_t recentTitles_[4] = {};
  uint8_t recentAuthors_[4] = {};
  uint8_t recentProgress_[4] = {};
  uint8_t recentRatings_[4] = {};
  uint8_t carouselProgress_[4] = {};
  uint8_t carouselFullHeight_[4] = {};
  uint8_t statisticsSummary_[4] = {};
  HomeTheme::StatisticsStyle statisticsStyles_[4] = {};
  uint8_t streakCompact_[4] = {};
  uint8_t todaysStatProgress_[4] = {1, 1, 1, 1};
  HomeTheme::TodaysReadingStyle todaysReadingStyles_[4] = {};
  HomeTheme::CarouselLabelColor carouselLabelColors_[4] = {};
  HomeTheme::CarouselShadowStyle carouselShadowStyles_[4] = {};
  HomeTheme::HeatmapView heatmapViews_[4] = {};
  char libraryFolders_[4][3][128] = {};
  char imagePaths_[4][128] = {};
  uint8_t imageCropToFill_[4] = {};
  uint8_t imagePadding_[4] = {};
  uint8_t imageCropAnchorX_[4] = {};
  uint8_t imageCropAnchorY_[4] = {};
  uint8_t shortcutItems_[HomeTheme::kShortcutSlotCount] = {
      static_cast<uint8_t>(HomeTheme::ShortcutItem::Bookmarks),
      static_cast<uint8_t>(HomeTheme::ShortcutItem::Highlights),
      static_cast<uint8_t>(HomeTheme::ShortcutItem::Favorites),
      static_cast<uint8_t>(HomeTheme::ShortcutItem::Statistics),
  };
  bool editingExisting_ = false;
  bool creatingTheme_ = false;
  bool editingSleep_ = false;
  bool sleepMode_ = false;
  bool openSleepTheme_ = false;
  bool quickLaunch_ = false;
  bool quickIgnoreRelease_ = false;
  bool quickOpening_ = false;
  bool quickWarmupPending_ = false;
  unsigned long quickWarmupAt_ = 0;
  struct QuickPreview {
    int theme = -1;
    uint32_t signature = 0;
    std::unique_ptr<uint8_t, decltype(&heap_caps_free)> bits{nullptr, &heap_caps_free};
  };
  static std::array<QuickPreview, 3> quickPreviews_;
  static int quickPreviewWidth_, quickPreviewHeight_, quickPreviewStyle_;
  int quickNewOrigin_ = -1;
  bool widgetPopup_ = false;
  bool borderPopup_ = false;
  bool ratioPopup_ = false;
  bool themeActionPopup_ = false;
  bool sleepFixedOptionPopup_ = false;
  bool carouselSettingsFinished_ = false;
  bool heatmapSettingsFinished_ = false;
  bool temperatureSettingsFinished_ = false;
  bool librarySettingsFinished_ = false;
  bool descriptionSettingsFinished_ = false;
  bool statisticsSettingsFinished_ = false;
  bool todaysReadingSettingsFinished_ = false;
  bool streaksSettingsFinished_ = false;
  bool imageSettingsFinished_ = false;
  bool shortcutSettingsFinished_ = false;
  bool sleepWallpaperSettingsFinished_ = false;
  bool sleepWallpaperSettingsBookCover_ = false;
  bool sleepWallpaperSettingsFixedOption_ = false;
  uint8_t sleepScreenMode_ = 0;
  int popupSelected_ = 0;
  int widgetPopupScroll_ = 0;
  int borderPopupSelected_ = 0;
  int ratioPopupSelected_ = 0;
  int themeActionSelected_ = 0;
  int sleepFixedOption_ = 0;
  Carousel carousel_;
  Shortcut shortcut_;
  Clock clock_;
  Calendar calendar_;
  Recent recent_;
  RecentGrid recentGrid_;
  Flow flow_;
  widget::verticalbookshelf::VerticalBookshelf verticalBookshelf_;
  Temperature temperature_;
  Humidity humidity_;
  TodaysReading todaysReading_;
  TodaysStat todaysStat_;
  Favorites favorites_;
  Heatmap heatmap_;
  LibraryWidget library_;
  Description description_;
  WeeklyStatistics weeklyStatistics_;
  Streaks streaks_;
  ImageWidget imageWidget_;
  HomeWidgetLayout homeWidgetLayout_;
  std::function<void()> onBack_;

  void render();
  void renderMode();
  void renderQuickSwitcher();
  void handleQuickInput();
  void invalidateQuickPreviews();
  void prepareQuickPreviewSize();
  bool captureQuickPreview(int index, bool fromScreen);
  void renderQuickPreview(const HomeTheme::Theme& theme);
  void renderList();
  void renderLayoutPicker();
  void renderWidgetPicker();
  void renderThemeActionPopup();
  void pageThemeList(int delta);
  void renderWidgetPreview(HomeTheme::Widget widget, int x, int y, int width, int height, bool background,
                           HomeTheme::CarouselStyle style, bool showLabel, HomeTheme::CarouselLabelColor labelColor,
                           HomeTheme::CarouselShadowStyle shadowStyle, HomeTheme::HeatmapView heatmapView,
                           const char (*libraryFolders)[128], const char* imagePath, bool imageCropToFill,
                           bool imagePadding, float imageCropAnchorX, float imageCropAnchorY,
                           bool descriptionShowTitle,
                           bool descriptionShowAuthor,
                           bool descriptionShowProgress, bool descriptionShowRating,
                           bool recentShowTitle, bool recentShowAuthor,
                           bool recentShowProgress, bool recentShowRating, bool carouselShowProgress,
                           bool carouselFullHeight, bool statisticsSummary, bool streakCompact, bool compact20,
                           bool sideBySideStats,
                           bool stackedHeatmapPreview = false, bool showEmptyAddLabel = false,
                           int layoutSlot = -1, bool widgetSelectorPreview = false);
  void renderDividerBorder(HomeTheme::Border border, int x, int y, int width);
  void renderBorder(HomeTheme::Border border, int x, int y, int width, int height);
  void handleTouch(int x, int y, bool longPress = false);
  void beginNewTheme();
  void beginEditTheme();
  void initializeNewThemeEditor();
  void applySelectedLayout();
  void returnToThemeList();
  void renameSelectedTheme();
  void handleThemeAction(int action);
  void editTheme(bool chooseLayout = true);
  void promoteSelectedOneByOneWidget();
  void commitEditor();
  void saveEditorState();
  void saveEditorAndClose();
  void openWidgetPopup(int slot);
  void renderWidgetPopup();
  void openBorderPopup(int slot);
  void openRatioPopup(int slot);
  void renderRatioPopup();
  void applyRatioSelection(int selection);
  void openCarouselSettings(int slot);
  void openHeatmapSettings(int slot);
  void openTemperatureSettings(int slot);
  void openLibrarySettings(int slot);
  void openDescriptionSettings(int slot);
  void openImageSettings(int slot);
  void openShortcutSettings();
  void openSleepWallpaperSettings(bool bookCover = false, bool fixedOption = false);
  void saveSleepSpecialTheme(const char* name, uint8_t mode);
  void activateSleepTheme(int index);
  void applySelectedSleepScreenMode();
  void openStatisticsSettings(int slot);
  void openTodaysReadingSettings(int slot);
  void openStreaksSettings(int slot);
  void renderBorderPopup();
  void moveWidgetPopupSelection(int delta);
  void pageWidgetPopup(int delta);
  void moveThemeActionSelection(int delta);
  void cycleOneByOneWidget(int delta);
  void close();
  void switchLayout(HomeTheme::Layout layout);
};
