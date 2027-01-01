#include "HomeTheme.h"

#include <SDCardManager.h>
#include <Serialization.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <cstring>
#include <string>

namespace HomeTheme {
namespace {

bool validTodaysReadingStyle(const TodaysReadingStyle style) {
  return style == TodaysReadingStyle::Activity || style == TodaysReadingStyle::GoalSummary;
}

constexpr char kThemeFile[] = "/.system/home_themes.bin";
constexpr uint8_t kVersion = 38;
constexpr uint8_t kStatisticsStylesVersion = 38;
constexpr uint8_t kSleepThemesVersion = 27;
constexpr uint8_t kDescriptionOptionsVersion = 17;
constexpr uint8_t kRecentOptionsVersion = 18;
constexpr uint8_t kCarouselProgressVersion = 19;
constexpr uint8_t kCarouselFullHeightVersion = 25;
constexpr uint8_t kStatisticsSummaryVersion = 26;
constexpr uint8_t kStreakCompactVersion = 28;
constexpr uint8_t kImagePathsVersion = 29;
constexpr uint8_t kImageCropToFillVersion = 30;
constexpr uint8_t kImagePaddingVersion = 31;
constexpr uint8_t kImageCropAnchorVersion = 32;
constexpr uint8_t kSleepScreenModeVersion = 33;
constexpr uint8_t kSleepSettingsVersion = 34;
constexpr uint8_t kShortcutItemsVersion = 35;
constexpr uint8_t kTodaysReadingStyleVersion = 36;
constexpr uint8_t kTodaysStatProgressVersion = 37;
constexpr uint8_t kBookDetailsOptionsVersion = 20;
constexpr uint8_t kLegacyFavoriteIconOptionVersion = 20;
constexpr uint8_t kVersionBeforeRecentRatingOptions = 21;
constexpr uint8_t kRecentRatingOptionsVersion = 22;
constexpr uint8_t kLibraryFoldersVersion = 17;
constexpr uint8_t kLegacyLibraryFoldersVersion = 13;
constexpr uint8_t kLegacyMultiLibraryFoldersVersion = 14;
constexpr uint8_t kLegacySingleLibraryFoldersVersion = 15;
constexpr uint8_t kHeatmapViewVersion = 12;
constexpr uint8_t kLegacyCarouselShadowVersion = 8;
constexpr uint8_t kLegacyCarouselShadowStyleVersion = 9;
constexpr uint8_t kSleepThemeVersion = 3;
constexpr int kMaxThemes = 32;

Theme* themeStorage = nullptr;
Theme* themes = nullptr;
Theme* sleepThemeStorage = nullptr;
Theme* sleepThemes = nullptr;
#define sleepTheme (sleepThemes[selectedSleepTheme])
int themeCount = 0;
int selectedTheme = 0;
int sleepThemeCount = 0;
int selectedSleepTheme = 0;
bool loaded = false;
unsigned saveBatchDepth = 0;
bool saveBatchPending = false;

bool ensureStorage() {
  if (themeStorage != nullptr) return true;

  constexpr uint32_t caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
  themeStorage = static_cast<Theme*>(heap_caps_calloc(kMaxThemes * 2 + 1, sizeof(Theme), caps));
  if (themeStorage == nullptr) {


    themeStorage = static_cast<Theme*>(heap_caps_calloc(kMaxThemes * 2 + 1, sizeof(Theme), MALLOC_CAP_8BIT));
  }
  if (themeStorage == nullptr) return false;

  themes = themeStorage;
  sleepThemeStorage = themeStorage + kMaxThemes;
  sleepThemes = sleepThemeStorage;
  return true;
}

void setName(Theme& theme, const std::string& name) {
  std::strncpy(theme.name, name.c_str(), sizeof(theme.name) - 1);
  theme.name[sizeof(theme.name) - 1] = '\0';
}

bool defaultBackground(Widget widget);
CarouselStyle defaultCarouselStyleForWidget(Widget widget);
void setDefaultBackgrounds(Theme& theme);
void setDefaultCarouselStyles(Theme& theme);
bool defaultCarouselLabel(Widget widget);
void setDefaultCarouselLabels(Theme& theme);
CarouselLabelColor defaultCarouselLabelColor(Widget widget);
void setDefaultCarouselLabelColors(Theme& theme);
void setDefaultCarouselShadowStyles(Theme& theme);
void setDefaultDescriptionOptions(Theme& theme);
void setDefaultRecentOptions(Theme& theme);
void setDefaultCarouselProgress(Theme& theme);
void setDefaultTodaysStatProgress(Theme& theme);
void setDefaultHeatmapViews(Theme& theme);
void setDefaultLibraryFolders(Theme& theme);
void setDefaultImageCropAnchors(Theme& theme);

void setDefaultShortcutItems(Theme& theme) {
  for (int index = 0; index < kShortcutSlotCount; ++index) {
    theme.shortcutItems[index] = static_cast<uint8_t>(index);
  }
}

void makeDefault() {
  themeCount = 1;
  selectedTheme = 0;
  sleepThemeCount = 1;
  selectedSleepTheme = 0;
  themes[0] = {};
  setName(themes[0], "Home");
  themes[0].layout = Layout::HalfTop50Middle30;
  for (Widget& widget : themes[0].widgets) widget = Widget::Empty;
  themes[0].widgets[0] = Widget::Carousel;
  themes[0].widgets[1] = Widget::Heatmap;
  themes[0].widgets[2] = Widget::TodaysReading;
  setDefaultBackgrounds(themes[0]);
  setDefaultCarouselStyles(themes[0]);
  setDefaultCarouselLabels(themes[0]);
  setDefaultCarouselLabelColors(themes[0]);
  setDefaultCarouselShadowStyles(themes[0]);
  setDefaultDescriptionOptions(themes[0]);
  setDefaultRecentOptions(themes[0]);
  setDefaultCarouselProgress(themes[0]);
  setDefaultTodaysStatProgress(themes[0]);
  setDefaultHeatmapViews(themes[0]);
  setDefaultLibraryFolders(themes[0]);
  setDefaultImageCropAnchors(themes[0]);
  setDefaultShortcutItems(themes[0]);
  themes[0].carouselStyles[0] = CarouselStyle::Centered;
  themes[0].borders[0] = Border::Normal;
  themes[0].carouselLabels[0] = 0;
  themes[0].backgrounds[0] = 1;
  themes[0].carouselShadowStyles[0] = CarouselShadowStyle::Gray;
  themes[0].carouselProgress[0] = 1;
  themes[0].backgrounds[1] = 0;
  themes[0].descriptionProgress[1] = 0;
  sleepTheme = {};
  setName(sleepTheme, "Sleep");
  sleepTheme.layout = Layout::OneByTwo;
  sleepTheme.widgets[0] = Widget::Clock;
  setDefaultTodaysStatProgress(sleepTheme);
  setDefaultLibraryFolders(sleepTheme);
  setDefaultImageCropAnchors(sleepTheme);
  setDefaultShortcutItems(sleepTheme);
}

bool repairEmptyHomeTheme() {
  bool repaired = false;
  for (int index = 0; index < themeCount; ++index) {
    if (themes[index].layout != Layout::OneByOne || themes[index].widgets[0] != Widget::RecentGrid ||
        themes[index].widgets[1] != Widget::Empty) {
      continue;
    }
    themes[index].widgets[1] = Widget::Flow;
    repaired = true;
  }
  if (repaired) return true;
  if (themeCount <= 0 || themes[0].layout != Layout::OneByTwo ||
      themes[0].widgets[0] != Widget::Empty || themes[0].widgets[1] != Widget::Empty) {
    return false;
  }
  themes[0].widgets[0] = Widget::Carousel;
  themes[0].widgets[1] = Widget::Description;
  setDefaultBackgrounds(themes[0]);
  setDefaultCarouselStyles(themes[0]);
  setDefaultCarouselLabels(themes[0]);
  setDefaultCarouselLabelColors(themes[0]);
  setDefaultCarouselShadowStyles(themes[0]);
  setDefaultDescriptionOptions(themes[0]);
  setDefaultRecentOptions(themes[0]);
  setDefaultCarouselProgress(themes[0]);
  setDefaultHeatmapViews(themes[0]);
  setDefaultLibraryFolders(themes[0]);
  themes[0].carouselStyles[0] = CarouselStyle::Left;
  themes[0].borders[0] = Border::Normal;
  themes[0].carouselLabels[0] = 0;
  themes[0].backgrounds[0] = 1;
  themes[0].carouselShadowStyles[0] = CarouselShadowStyle::Gray;
  themes[0].carouselProgress[0] = 1;
  themes[0].backgrounds[1] = 0;
  themes[0].descriptionProgress[1] = 0;
  return true;
}

void ensureLoaded() {
  if (!loaded) load();
}

bool validLayout(const uint8_t value) { return value <= static_cast<uint8_t>(Layout::OneByFourThirdBottom30); }

bool validWidget(const uint8_t value) { return value <= static_cast<uint8_t>(Widget::TodaysStat); }

bool validBorder(const uint8_t value) {
  return value <= static_cast<uint8_t>(Border::Thick);
}

bool validCarouselStyle(const uint8_t value) {
  return value <= static_cast<uint8_t>(CarouselStyle::Panorama);
}

bool validCarouselShadowStyle(const uint8_t value) {
  return value <= static_cast<uint8_t>(CarouselShadowStyle::Gray);
}

bool validHeatmapView(const uint8_t value) { return value <= static_cast<uint8_t>(HeatmapView::Monthly); }

bool defaultBackground(const Widget widget) {
  return widget == Widget::Carousel || widget == Widget::Recent;
}

bool defaultCarouselLabel(const Widget widget) {
  return widget == Widget::Carousel || widget == Widget::Favorites || widget == Widget::Heatmap;
}

CarouselStyle defaultCarouselStyleForWidget(const Widget widget) {
  return widget == Widget::Favorites || widget == Widget::Recent ? CarouselStyle::Left : CarouselStyle::Centered;
}

void setDefaultBackgrounds(Theme& theme) {
  for (int i = 0; i < 4; ++i) theme.backgrounds[i] = defaultBackground(theme.widgets[i]) ? 1 : 0;
}

void setDefaultCarouselStyles(Theme& theme) {
  for (int i = 0; i < 4; ++i) theme.carouselStyles[i] = defaultCarouselStyleForWidget(theme.widgets[i]);
}

void setDefaultCarouselLabels(Theme& theme) {
  for (int i = 0; i < 4; ++i) theme.carouselLabels[i] = defaultCarouselLabel(theme.widgets[i]) ? 1 : 0;
}

CarouselLabelColor defaultCarouselLabelColor(const Widget /*widget*/) { return CarouselLabelColor::Black; }

void setDefaultCarouselLabelColors(Theme& theme) {
  for (int i = 0; i < 4; ++i) theme.carouselLabelColors[i] = defaultCarouselLabelColor(theme.widgets[i]);
}

void setDefaultCarouselShadowStyles(Theme& theme) {
  for (CarouselShadowStyle& style : theme.carouselShadowStyles) style = CarouselShadowStyle::None;
}

void setDefaultDescriptionOptions(Theme& theme) {
  for (int i = 0; i < 4; ++i) {
    theme.descriptionTitles[i] = 1;
    theme.descriptionAuthors[i] = 1;
    theme.descriptionProgress[i] = 1;
    theme.descriptionRatings[i] = 1;
  }
}

void setDefaultRecentOptions(Theme& theme) {
  for (int i = 0; i < 4; ++i) {
    theme.recentTitles[i] = 1;
    theme.recentAuthors[i] = 1;
    theme.recentProgress[i] = 1;
    theme.recentRatings[i] = 1;
  }
}

void setDefaultCarouselProgress(Theme& theme) {
  for (uint8_t& value : theme.carouselProgress) value = 1;
}

void setDefaultHeatmapViews(Theme& theme) {
  for (HeatmapView& view : theme.heatmapViews) view = HeatmapView::Weekly;
}

void setDefaultTodaysStatProgress(Theme& theme) {
  for (uint8_t& value : theme.todaysStatProgress) value = 1;
}

void setDefaultLibraryFolders(Theme& theme) {
  for (auto& library : theme.libraryFolders) {
    for (char (&folder)[128] : library) {
      std::strncpy(folder, "/", sizeof(folder) - 1);
      folder[sizeof(folder) - 1] = '\0';
    }
  }
}

void setDefaultImageCropAnchors(Theme& theme) {
  for (uint8_t& value : theme.imageCropAnchorX) value = 128;
  for (uint8_t& value : theme.imageCropAnchorY) value = 128;
}

void setLibraryFolder(char (&destination)[128], const char* source) {
  const std::string value = source && source[0] == '/' ? source : "/";
  std::strncpy(destination, value.c_str(), sizeof(destination) - 1);
  destination[sizeof(destination) - 1] = '\0';
}

}

void load() {
  if (!ensureStorage()) {
    loaded = true;
    themeCount = 0;
    selectedTheme = 0;
    sleepThemeCount = 0;
    selectedSleepTheme = 0;
    return;
  }
  loaded = true;
  makeDefault();

  FsFile file;
  if (!SdMan.openFileForRead("CPS", kThemeFile, file)) return;

  uint8_t version = 0;
  uint8_t storedCount = 0;
  uint8_t storedActive = 0;
  serialization::readPod(file, version);
  serialization::readPod(file, storedCount);
  serialization::readPod(file, storedActive);
  if ((version != 1 && version != 2 && version != 3 && version != 4 && version != 5 && version != 6 && version != 7 &&
       version != kLegacyCarouselShadowVersion && version != kLegacyCarouselShadowStyleVersion &&
       version != 10 && version != 11 && version != kHeatmapViewVersion && version != kLegacyLibraryFoldersVersion &&
       version != kLegacyMultiLibraryFoldersVersion && version != kLegacySingleLibraryFoldersVersion && version != 16 &&
       version != 17 && version != 18 && version != kCarouselProgressVersion &&
       version != kVersionBeforeRecentRatingOptions &&
       version != kLegacyFavoriteIconOptionVersion && version != 23 && version != 24 && version != 25 && version != 26 &&
       version != kSleepThemesVersion && version != kStreakCompactVersion && version != kImagePathsVersion &&
       version != kImageCropToFillVersion &&
       version != kImagePaddingVersion && version != kImageCropAnchorVersion &&
       version != kSleepScreenModeVersion && version != kSleepSettingsVersion && version != kShortcutItemsVersion &&
       version != kTodaysReadingStyleVersion && version != kTodaysStatProgressVersion && version != kVersion) || storedCount == 0 ||
      storedCount > kMaxThemes) {
    file.close();
    return;
  }

  themeCount = 0;
  auto readTheme = [&](Theme& theme) -> bool {
    std::string name;
    uint8_t layout = 0;
    serialization::readString(file, name);
    serialization::readPod(file, layout);




    if (!validLayout(layout) || name.empty()) return false;

    theme = {};
    setName(theme, name);
    theme.layout = static_cast<Layout>(layout);
    setDefaultImageCropAnchors(theme);
    for (Widget& widget : theme.widgets) {
      uint8_t value = 0;
      serialization::readPod(file, value);
      if (!validWidget(value)) {
        return false;
      }
      widget = static_cast<Widget>(value);
      if (widget == Widget::ListShortcuts) widget = Widget::Shortcuts;
    }
    for (Border& border : theme.borders) {
      if (version == 1) {
        border = Border::None;
        continue;
      }
      uint8_t value = 0;
      serialization::readPod(file, value);
      if (!validBorder(value)) {
        return false;
      }
      border = static_cast<Border>(value);
    }
    for (int i = 0; i < 4; ++i) {
      if (version < kLegacyCarouselShadowVersion) {
        theme.backgrounds[i] = defaultBackground(theme.widgets[i]) ? 1 : 0;
        continue;
      }
      serialization::readPod(file, theme.backgrounds[i]);
      theme.backgrounds[i] = theme.backgrounds[i] != 0 ? 1 : 0;
    }
    for (int i = 0; i < 4; ++i) {
      if (version < kLegacyCarouselShadowVersion) {
        theme.carouselStyles[i] = defaultCarouselStyleForWidget(theme.widgets[i]);
        continue;
      }
      uint8_t value = 0;
      serialization::readPod(file, value);
      if (!validCarouselStyle(value)) return false;
      theme.carouselStyles[i] = static_cast<CarouselStyle>(value);
    }
    for (int i = 0; i < 4; ++i) {
      if (version < kLegacyCarouselShadowVersion) {
        theme.carouselLabels[i] = defaultCarouselLabel(theme.widgets[i]) ? 1 : 0;
        continue;
      }
      serialization::readPod(file, theme.carouselLabels[i]);
      theme.carouselLabels[i] = theme.carouselLabels[i] != 0 ? 1 : 0;
      if (version < kDescriptionOptionsVersion && theme.widgets[i] == Widget::Heatmap) theme.carouselLabels[i] = 1;
    }
    for (int i = 0; i < 4; ++i) {
      if (version < kLegacyCarouselShadowVersion) {
        theme.carouselLabelColors[i] = defaultCarouselLabelColor(theme.widgets[i]);
        continue;
      }
      uint8_t value = 0;
      serialization::readPod(file, value);
      theme.carouselLabelColors[i] = value <= static_cast<uint8_t>(CarouselLabelColor::Gray)
                                         ? static_cast<CarouselLabelColor>(value)
                                         : defaultCarouselLabelColor(theme.widgets[i]);
    }
    uint8_t legacyShadows[4] = {};
    if (version == kLegacyCarouselShadowVersion || version == kLegacyCarouselShadowStyleVersion) {
      for (uint8_t& shadow : legacyShadows) serialization::readPod(file, shadow);
    }
    for (int i = 0; i < 4; ++i) {
      if (version < kLegacyCarouselShadowStyleVersion) {
        theme.carouselShadowStyles[i] = legacyShadows[i] != 0 ? CarouselShadowStyle::Black
                                                                : CarouselShadowStyle::None;
        continue;
      }
      uint8_t value = 0;
      serialization::readPod(file, value);
      CarouselShadowStyle style = CarouselShadowStyle::None;
      if (version == kLegacyCarouselShadowStyleVersion) {
        if (legacyShadows[i] != 0) {
          style = value <= 1 ? CarouselShadowStyle::Black : CarouselShadowStyle::Gray;
        }
      } else if (validCarouselShadowStyle(value)) {
        style = static_cast<CarouselShadowStyle>(value);
      }
      theme.carouselShadowStyles[i] = style;
    }
    for (int i = 0; i < 4; ++i) {
      if (version < kDescriptionOptionsVersion) {
        theme.descriptionTitles[i] = 1;
        theme.descriptionAuthors[i] = 1;
        theme.descriptionProgress[i] = 1;
        theme.descriptionRatings[i] = 1;
        continue;
      }
      serialization::readPod(file, theme.descriptionTitles[i]);
      serialization::readPod(file, theme.descriptionAuthors[i]);
      serialization::readPod(file, theme.descriptionProgress[i]);
      theme.descriptionTitles[i] = theme.descriptionTitles[i] != 0 ? 1 : 0;
      theme.descriptionAuthors[i] = theme.descriptionAuthors[i] != 0 ? 1 : 0;
      theme.descriptionProgress[i] = theme.descriptionProgress[i] != 0 ? 1 : 0;
      if (version >= kBookDetailsOptionsVersion) {
        if (version <= kLegacyFavoriteIconOptionVersion) {
          uint8_t ignoredFavoriteIconOption = 0;
          serialization::readPod(file, ignoredFavoriteIconOption);
        }
        serialization::readPod(file, theme.descriptionRatings[i]);
      } else {
        theme.descriptionRatings[i] = 1;
      }
      theme.descriptionRatings[i] = theme.descriptionRatings[i] != 0 ? 1 : 0;
    }
    for (int i = 0; i < 4; ++i) {
      if (version < kRecentOptionsVersion) {
        theme.recentTitles[i] = 1;
        theme.recentAuthors[i] = 1;
        theme.recentProgress[i] = 1;
        theme.recentRatings[i] = 1;
        continue;
      }
      serialization::readPod(file, theme.recentTitles[i]);
      serialization::readPod(file, theme.recentAuthors[i]);
      serialization::readPod(file, theme.recentProgress[i]);
      if (version >= kRecentRatingOptionsVersion) {
        serialization::readPod(file, theme.recentRatings[i]);
      } else {
        theme.recentRatings[i] = 1;
      }
      theme.recentTitles[i] = theme.recentTitles[i] != 0 ? 1 : 0;
      theme.recentAuthors[i] = theme.recentAuthors[i] != 0 ? 1 : 0;
      theme.recentProgress[i] = theme.recentProgress[i] != 0 ? 1 : 0;
      theme.recentRatings[i] = theme.recentRatings[i] != 0 ? 1 : 0;
    }
    for (int i = 0; i < 4; ++i) {
      if (version < kCarouselProgressVersion) {
        theme.carouselProgress[i] = 1;
        continue;
      }
      serialization::readPod(file, theme.carouselProgress[i]);
      theme.carouselProgress[i] = theme.carouselProgress[i] != 0 ? 1 : 0;
    }
    for (int i = 0; i < 4; ++i) {
      if (version < kCarouselFullHeightVersion) {
        theme.carouselFullHeight[i] = 0;
        continue;
      }
      serialization::readPod(file, theme.carouselFullHeight[i]);
      theme.carouselFullHeight[i] = theme.carouselFullHeight[i] != 0 ? 1 : 0;
    }
    for (int i = 0; i < 4; ++i) {
      if (version < kStatisticsSummaryVersion) {
        theme.statisticsSummary[i] = 1;
        continue;
      }
      serialization::readPod(file, theme.statisticsSummary[i]);
      theme.statisticsSummary[i] = theme.statisticsSummary[i] != 0 ? 1 : 0;
    }
    for (int i = 0; i < 4; ++i) {
      uint8_t value = theme.carouselStyles[i] == CarouselStyle::Left ? 1 : 0;
      if (version >= kStatisticsStylesVersion) serialization::readPod(file, value);
      theme.statisticsStyles[i] = validStatisticsStyle(value);
    }
    for (int i = 0; i < 4; ++i) {
      if (version < kStreakCompactVersion) {
        theme.streakCompact[i] = 0;
        continue;
      }
      serialization::readPod(file, theme.streakCompact[i]);
      theme.streakCompact[i] = theme.streakCompact[i] != 0 ? 1 : 0;
    }
    for (TodaysReadingStyle& style : theme.todaysReadingStyles) {
      if (version < kTodaysReadingStyleVersion) {
        style = TodaysReadingStyle::Activity;
        continue;
      }
      uint8_t value = 0;
      serialization::readPod(file, value);
      const TodaysReadingStyle storedStyle = static_cast<TodaysReadingStyle>(value);
      style = validTodaysReadingStyle(storedStyle) ? storedStyle : TodaysReadingStyle::Activity;
    }
    for (uint8_t& value : theme.todaysStatProgress) {
      if (version < kTodaysStatProgressVersion) {
        value = 1;
        continue;
      }
      serialization::readPod(file, value);
      value = value != 0 ? 1 : 0;
    }
    for (int i = 0; i < 4; ++i) {
      if (version < kHeatmapViewVersion) {
        theme.heatmapViews[i] = HeatmapView::Weekly;
        continue;
      }
      uint8_t value = 0;
      serialization::readPod(file, value);
      theme.heatmapViews[i] = validHeatmapView(value) ? static_cast<HeatmapView>(value) : HeatmapView::Weekly;
    }
    if (version >= kLibraryFoldersVersion || version == kLegacyMultiLibraryFoldersVersion) {
      for (auto& library : theme.libraryFolders) {
        std::string value;
        serialization::readString(file, value);
        setLibraryFolder(library[0], value.c_str());
        if (version >= kLibraryFoldersVersion || version == kLegacyMultiLibraryFoldersVersion) {
          for (int extra = 1; extra < 3; ++extra) {
            if (version >= kLibraryFoldersVersion || version == kLegacyMultiLibraryFoldersVersion) {
              serialization::readString(file, value);
              setLibraryFolder(library[extra], value.c_str());
            } else {
              setLibraryFolder(library[extra], "/");
            }
          }
        }
      }
    } else if (version == kLegacyLibraryFoldersVersion || version == kLegacySingleLibraryFoldersVersion) {
      for (auto& library : theme.libraryFolders) {
        std::string value;
        serialization::readString(file, value);
        setLibraryFolder(library[0], value.c_str());
        setLibraryFolder(library[1], "/");
        setLibraryFolder(library[2], "/");
      }
    } else {
      setDefaultLibraryFolders(theme);
    }
    if (version >= kImagePathsVersion) {
      for (auto& imagePath : theme.imagePaths) {
        std::string value;
        serialization::readString(file, value);
        std::strncpy(imagePath, value.c_str(), sizeof(imagePath) - 1);
        imagePath[sizeof(imagePath) - 1] = '\0';
      }
    }
    if (version >= kImageCropToFillVersion) {
      for (uint8_t& value : theme.imageCropToFill) {
        serialization::readPod(file, value);
        value = value != 0 ? 1 : 0;
      }
    }
    if (version >= kImagePaddingVersion) {
      for (uint8_t& value : theme.imagePadding) {
        serialization::readPod(file, value);
        value = value != 0 ? 1 : 0;
      }
    }
    if (version >= kImageCropAnchorVersion) {
      for (uint8_t& value : theme.imageCropAnchorX) serialization::readPod(file, value);
      for (uint8_t& value : theme.imageCropAnchorY) serialization::readPod(file, value);
    }
    if (version >= kSleepScreenModeVersion) {
      serialization::readPod(file, theme.sleepScreenMode);
      if (theme.sleepScreenMode != 0 && theme.sleepScreenMode != 2 && theme.sleepScreenMode != 3 &&
          theme.sleepScreenMode != 4) {
        theme.sleepScreenMode = 0;
      }
    }
    if (version >= kSleepSettingsVersion) {
      serialization::readString(file, name);
      std::strncpy(theme.sleepCustomBmp, name.c_str(), sizeof(theme.sleepCustomBmp) - 1);
      theme.sleepCustomBmp[sizeof(theme.sleepCustomBmp) - 1] = '\0';
      serialization::readPod(file, theme.sleepImageQuality);
      if (theme.sleepImageQuality >= 3) theme.sleepImageQuality = 2;
    }
    if (version >= kShortcutItemsVersion) {
      for (uint8_t& value : theme.shortcutItems) {
        serialization::readPod(file, value);
        if (value > kShortcutItemCount) value = 0;
      }
    } else {
      setDefaultShortcutItems(theme);
    }
    if (theme.layout == Layout::Classic) {
      theme.layout = Layout::OneByTwo;
      for (Widget& widget : theme.widgets) widget = Widget::Empty;
      for (Border& border : theme.borders) border = Border::None;
      for (uint8_t& background : theme.backgrounds) background = 0;
      for (CarouselStyle& style : theme.carouselStyles) style = CarouselStyle::Centered;
      for (uint8_t& label : theme.carouselLabels) label = 0;
      for (CarouselLabelColor& color : theme.carouselLabelColors) color = CarouselLabelColor::Black;
      for (CarouselShadowStyle& style : theme.carouselShadowStyles) style = CarouselShadowStyle::None;
      setDefaultDescriptionOptions(theme);
      setDefaultRecentOptions(theme);
      setDefaultCarouselProgress(theme);
      for (uint8_t& value : theme.carouselFullHeight) value = 0;
      for (uint8_t& value : theme.statisticsSummary) value = 1;
      for (uint8_t& value : theme.streakCompact) value = 0;
      for (TodaysReadingStyle& style : theme.todaysReadingStyles) style = TodaysReadingStyle::Activity;
      setDefaultTodaysStatProgress(theme);
      for (HeatmapView& view : theme.heatmapViews) view = HeatmapView::Weekly;
      setDefaultLibraryFolders(theme);
    }
    return true;
  };

  for (uint8_t i = 0; i < storedCount; ++i) {
    if (!readTheme(themes[themeCount])) {
      file.close();
      makeDefault();
      return;
    }
    ++themeCount;
  }
  sleepThemeCount = 0;
  selectedSleepTheme = 0;
  if (version >= kSleepThemesVersion) {
    uint8_t storedSleepCount = 0;
    uint8_t storedSleepActive = 0;
    serialization::readPod(file, storedSleepCount);
    serialization::readPod(file, storedSleepActive);
    if (storedSleepCount > kMaxThemes) {
      file.close();
      makeDefault();
      return;
    }
    for (uint8_t i = 0; i < storedSleepCount; ++i) {
      if (!readTheme(sleepThemes[sleepThemeCount])) {
        file.close();
        makeDefault();
        return;
      }
      ++sleepThemeCount;
    }
    selectedSleepTheme = sleepThemeCount > 0 ? std::min<int>(storedSleepActive, sleepThemeCount - 1) : 0;
  } else if (version >= kSleepThemeVersion && !readTheme(sleepThemes[0])) {
    file.close();
    makeDefault();
    return;
  } else if (version >= kSleepThemeVersion) {
    sleepThemeCount = 1;
  }
  file.close();

  if (themeCount == 0) {
    makeDefault();
  } else {
    setName(themes[0], "Home");
    selectedTheme = std::min<int>(storedActive, themeCount - 1);
    selectedSleepTheme = sleepThemeCount > 0 ? std::min(selectedSleepTheme, sleepThemeCount - 1) : 0;
    if (version < kLegacyCarouselShadowVersion) {
      sleepThemes[0] = {};
      setName(sleepThemes[0], "Sleep");
      sleepThemes[0].layout = Layout::OneByTwo;
      sleepThemes[0].widgets[0] = Widget::Clock;
      setDefaultLibraryFolders(sleepThemes[0]);
    }
    if (repairEmptyHomeTheme()) {
      save();
    }
  }
}

SaveBatch::SaveBatch() {
  ensureLoaded();
  ++saveBatchDepth;
}

SaveBatch::~SaveBatch() {
  if (--saveBatchDepth == 0 && saveBatchPending) {
    saveBatchPending = false;
    save();
  }
}

bool save() {
  ensureLoaded();
  if (saveBatchDepth) {
    saveBatchPending = true;
    return true;
  }
  SdMan.mkdir("/.system");

  FsFile file;
  if (!SdMan.openFileForWrite("CPS", kThemeFile, file)) return false;
  serialization::writePod(file, kVersion);
  const uint8_t storedCount = static_cast<uint8_t>(themeCount);
  const uint8_t storedActive = static_cast<uint8_t>(selectedTheme);
  serialization::writePod(file, storedCount);
  serialization::writePod(file, storedActive);
  auto writeTheme = [&](const Theme& theme) {
    serialization::writeString(file, theme.name);
    const uint8_t layout = static_cast<uint8_t>(theme.layout);
    serialization::writePod(file, layout);
    for (const Widget widget : theme.widgets) {
      const uint8_t value = static_cast<uint8_t>(widget);
      serialization::writePod(file, value);
    }
    for (const Border border : theme.borders) {
      const uint8_t value = static_cast<uint8_t>(border);
      serialization::writePod(file, value);
    }
    for (const uint8_t background : theme.backgrounds) serialization::writePod(file, background);
    for (const CarouselStyle style : theme.carouselStyles) {
      const uint8_t value = static_cast<uint8_t>(style);
      serialization::writePod(file, value);
    }
    for (const uint8_t label : theme.carouselLabels) serialization::writePod(file, label);
    for (const CarouselLabelColor color : theme.carouselLabelColors) {
      serialization::writePod(file, static_cast<uint8_t>(color));
    }
    for (const CarouselShadowStyle style : theme.carouselShadowStyles) {
      serialization::writePod(file, static_cast<uint8_t>(style));
    }
    for (int i = 0; i < 4; ++i) {
      serialization::writePod(file, theme.descriptionTitles[i]);
      serialization::writePod(file, theme.descriptionAuthors[i]);
      serialization::writePod(file, theme.descriptionProgress[i]);
      serialization::writePod(file, theme.descriptionRatings[i]);
    }
    for (int i = 0; i < 4; ++i) {
      serialization::writePod(file, theme.recentTitles[i]);
      serialization::writePod(file, theme.recentAuthors[i]);
      serialization::writePod(file, theme.recentProgress[i]);
      serialization::writePod(file, theme.recentRatings[i]);
    }
    for (int i = 0; i < 4; ++i) serialization::writePod(file, theme.carouselProgress[i]);
    for (int i = 0; i < 4; ++i) serialization::writePod(file, theme.carouselFullHeight[i]);
    for (int i = 0; i < 4; ++i) serialization::writePod(file, theme.statisticsSummary[i]);
    for (const auto style : theme.statisticsStyles) serialization::writePod(file, static_cast<uint8_t>(style));
    for (int i = 0; i < 4; ++i) serialization::writePod(file, theme.streakCompact[i]);
    for (const TodaysReadingStyle style : theme.todaysReadingStyles) {
      serialization::writePod(file, static_cast<uint8_t>(style));
    }
    for (const uint8_t value : theme.todaysStatProgress) serialization::writePod(file, value);
    for (const HeatmapView view : theme.heatmapViews) {
      serialization::writePod(file, static_cast<uint8_t>(view));
    }
    for (const auto& library : theme.libraryFolders) {
      for (const char (&folder)[128] : library) serialization::writeString(file, std::string(folder));
    }
    for (const char (&imagePath)[128] : theme.imagePaths) {
      serialization::writeString(file, std::string(imagePath));
    }
    for (const uint8_t value : theme.imageCropToFill) serialization::writePod(file, value);
    for (const uint8_t value : theme.imagePadding) serialization::writePod(file, value);
    for (const uint8_t value : theme.imageCropAnchorX) serialization::writePod(file, value);
    for (const uint8_t value : theme.imageCropAnchorY) serialization::writePod(file, value);
    serialization::writePod(file, theme.sleepScreenMode);
    serialization::writeString(file, std::string(theme.sleepCustomBmp));
    serialization::writePod(file, theme.sleepImageQuality);
    for (const uint8_t value : theme.shortcutItems) serialization::writePod(file, value);
  };
  for (int i = 0; i < themeCount; ++i) writeTheme(themes[i]);
  const uint8_t storedSleepCount = static_cast<uint8_t>(sleepThemeCount);
  const uint8_t storedSleepActive = static_cast<uint8_t>(selectedSleepTheme);
  serialization::writePod(file, storedSleepCount);
  serialization::writePod(file, storedSleepActive);
  for (int i = 0; i < sleepThemeCount; ++i) writeTheme(sleepThemes[i]);
  file.close();
  return true;
}

int count() {
  ensureLoaded();
  return themeCount;
}

const Theme& at(const int index) {
  ensureLoaded();
  const int safeIndex = std::max(0, std::min(index, themeCount - 1));
  return themes[safeIndex];
}

const Theme& sleep() {
  ensureLoaded();
  return sleepThemeCount > 0 ? sleepTheme : sleepThemes[0];
}

int sleepCount() {
  ensureLoaded();
  return sleepThemeCount;
}

const Theme& sleepAt(const int index) {
  ensureLoaded();
  if (sleepThemeCount <= 0) return sleepThemes[0];
  const int safeIndex = std::max(0, std::min(index, sleepThemeCount - 1));
  return sleepThemes[safeIndex];
}

int sleepActiveIndex() {
  ensureLoaded();
  return sleepThemeCount > 0 ? selectedSleepTheme : 0;
}

void activateSleep(const int index) {
  ensureLoaded();
  if (index < 0 || index >= sleepThemeCount) return;
  selectedSleepTheme = index;
  save();
}

uint8_t sleepScreenMode(const int index) {
  ensureLoaded();
  if (index < 0 || index >= sleepThemeCount) return 0;
  return sleepThemes[index].sleepScreenMode;
}

void setSleepScreenMode(const int index, const uint8_t mode) {
  ensureLoaded();
  if (index < 0 || index >= sleepThemeCount) return;
  if (mode != 0 && mode != 2 && mode != 3 && mode != 4) return;
  sleepThemes[index].sleepScreenMode = mode;
  save();
}

void setSleepSettings(const int index, const uint8_t mode, const char* imagePath, const uint8_t imageQuality) {
  ensureLoaded();
  if (index < 0 || index >= sleepThemeCount) return;
  if (mode != 0 && mode != 2 && mode != 3 && mode != 4) return;
  sleepThemes[index].sleepScreenMode = mode;
  std::strncpy(sleepThemes[index].sleepCustomBmp, imagePath ? imagePath : "",
               sizeof(sleepThemes[index].sleepCustomBmp) - 1);
  sleepThemes[index].sleepCustomBmp[sizeof(sleepThemes[index].sleepCustomBmp) - 1] = '\0';
  sleepThemes[index].sleepImageQuality = imageQuality < 3 ? imageQuality : 2;
  save();
}

int activeIndex() {
  ensureLoaded();
  return selectedTheme;
}

const Theme& active() { return at(activeIndex()); }

void activate(const int index) {
  ensureLoaded();
  if (index < 0 || index >= themeCount) return;
  selectedTheme = index;
  save();
}

int add(const Layout layout, const Widget* widgets, const Border* borders, const uint8_t* backgrounds,
        const CarouselStyle* carouselStyles, const uint8_t* carouselLabels,
        const CarouselLabelColor* carouselLabelColors, const CarouselShadowStyle* carouselShadowStyles,
        const HeatmapView* heatmapViews, const uint8_t* descriptionTitles, const uint8_t* descriptionAuthors,
        const uint8_t* descriptionProgress, const uint8_t* descriptionRatings,
        const uint8_t* recentTitles, const uint8_t* recentAuthors,
        const uint8_t* recentProgress, const uint8_t* recentRatings, const uint8_t* carouselProgress,
        const uint8_t* carouselFullHeight,
        const uint8_t* statisticsSummary,
        const char (*libraryFolders)[3][128],
        const int slotCountValue) {
  ensureLoaded();
  if (themeCount >= kMaxThemes) return -1;

  Theme& theme = themes[themeCount];
  theme = {};
  setName(theme, "Theme " + std::to_string(themeCount));
  theme.layout = layout;
  for (int i = 0; i < 4; ++i) {
    theme.widgets[i] = layout != Layout::Classic && widgets && i < slotCountValue ? widgets[i] : Widget::Empty;
    theme.borders[i] = layout != Layout::Classic && borders && i < slotCountValue ? borders[i] : Border::None;
    theme.backgrounds[i] = layout != Layout::Classic && backgrounds && i < slotCountValue
                               ? (backgrounds[i] != 0 ? 1 : 0)
                               : (layout != Layout::Classic && defaultBackground(theme.widgets[i]) ? 1 : 0);
    theme.carouselStyles[i] = layout != Layout::Classic && carouselStyles && i < slotCountValue
                                  ? (validCarouselStyle(static_cast<uint8_t>(carouselStyles[i]))
                                         ? carouselStyles[i]
                                         : defaultCarouselStyleForWidget(theme.widgets[i]))
                                         : defaultCarouselStyleForWidget(theme.widgets[i]);
    theme.carouselLabels[i] = layout != Layout::Classic && carouselLabels && i < slotCountValue
                                  ? (carouselLabels[i] != 0 ? 1 : 0)
                                  : (layout != Layout::Classic && defaultCarouselLabel(theme.widgets[i]) ? 1 : 0);
    theme.carouselLabelColors[i] = layout != Layout::Classic && carouselLabelColors && i < slotCountValue
                                      ? carouselLabelColors[i]
                                      : defaultCarouselLabelColor(theme.widgets[i]);
    theme.carouselShadowStyles[i] = layout != Layout::Classic && carouselShadowStyles && i < slotCountValue &&
                                            validCarouselShadowStyle(static_cast<uint8_t>(carouselShadowStyles[i]))
                                        ? carouselShadowStyles[i]
                                        : CarouselShadowStyle::None;
    theme.descriptionTitles[i] = layout != Layout::Classic && descriptionTitles && i < slotCountValue
                                     ? (descriptionTitles[i] != 0 ? 1 : 0)
                                     : 1;
    theme.descriptionAuthors[i] = layout != Layout::Classic && descriptionAuthors && i < slotCountValue
                                      ? (descriptionAuthors[i] != 0 ? 1 : 0)
                                      : 1;
    theme.descriptionProgress[i] = layout != Layout::Classic && descriptionProgress && i < slotCountValue
                                       ? (descriptionProgress[i] != 0 ? 1 : 0)
                                       : 1;
    theme.descriptionRatings[i] = layout != Layout::Classic && descriptionRatings && i < slotCountValue
                                      ? (descriptionRatings[i] != 0 ? 1 : 0)
                                      : 1;
    theme.recentTitles[i] = layout != Layout::Classic && recentTitles && i < slotCountValue
                                ? (recentTitles[i] != 0 ? 1 : 0)
                                : 1;
    theme.recentAuthors[i] = layout != Layout::Classic && recentAuthors && i < slotCountValue
                                 ? (recentAuthors[i] != 0 ? 1 : 0)
                                 : 1;
    theme.recentProgress[i] = layout != Layout::Classic && recentProgress && i < slotCountValue
                                  ? (recentProgress[i] != 0 ? 1 : 0)
                                  : 1;
    theme.recentRatings[i] = layout != Layout::Classic && recentRatings && i < slotCountValue
                                 ? (recentRatings[i] != 0 ? 1 : 0)
                                 : 1;
    theme.carouselProgress[i] = layout != Layout::Classic && carouselProgress && i < slotCountValue
                                    ? (carouselProgress[i] != 0 ? 1 : 0)
                                    : 1;
    theme.carouselFullHeight[i] = layout != Layout::Classic && carouselFullHeight && i < slotCountValue
                                      ? (carouselFullHeight[i] != 0 ? 1 : 0)
                                      : 0;
    theme.statisticsStyles[i] = StatisticsStyle::BarChart;
    theme.statisticsSummary[i] = layout != Layout::Classic && statisticsSummary && i < slotCountValue
                                     ? (statisticsSummary[i] != 0 ? 1 : 0)
                                     : 1;
    theme.heatmapViews[i] = layout != Layout::Classic && heatmapViews && i < slotCountValue &&
                                   validHeatmapView(static_cast<uint8_t>(heatmapViews[i]))
                               ? heatmapViews[i]
                               : HeatmapView::Weekly;
    for (int folder = 0; folder < 3; ++folder) {
      setLibraryFolder(theme.libraryFolders[i][folder], layout != Layout::Classic && libraryFolders && i < slotCountValue
                                                         ? libraryFolders[i][folder]
                                                         : "/");
    }
  }
  ++themeCount;
  selectedTheme = themeCount - 1;
  save();
  return selectedTheme;
}

void update(const int index, const Layout layout, const Widget* widgets, const Border* borders,
            const uint8_t* backgrounds, const CarouselStyle* carouselStyles, const uint8_t* carouselLabels,
            const CarouselLabelColor* carouselLabelColors, const CarouselShadowStyle* carouselShadowStyles,
            const HeatmapView* heatmapViews, const uint8_t* descriptionTitles, const uint8_t* descriptionAuthors,
            const uint8_t* descriptionProgress, const uint8_t* descriptionRatings,
            const uint8_t* recentTitles, const uint8_t* recentAuthors,
            const uint8_t* recentProgress, const uint8_t* recentRatings, const uint8_t* carouselProgress,
            const uint8_t* carouselFullHeight,
            const uint8_t* statisticsSummary,
            const char (*libraryFolders)[3][128],
            const int slotCountValue) {
  ensureLoaded();
  if (index < 0 || index >= themeCount) return;
  Theme& theme = themes[index];
  theme.layout = layout;
  for (int i = 0; i < 4; ++i) {
    theme.widgets[i] = layout != Layout::Classic && widgets && i < slotCountValue ? widgets[i] : Widget::Empty;
    theme.borders[i] = layout != Layout::Classic && borders && i < slotCountValue ? borders[i] : Border::None;
    theme.backgrounds[i] = layout != Layout::Classic && backgrounds && i < slotCountValue
                               ? (backgrounds[i] != 0 ? 1 : 0)
                               : (layout != Layout::Classic && defaultBackground(theme.widgets[i]) ? 1 : 0);
    theme.carouselStyles[i] = layout != Layout::Classic && carouselStyles && i < slotCountValue
                                  ? (validCarouselStyle(static_cast<uint8_t>(carouselStyles[i]))
                                         ? carouselStyles[i]
                                         : defaultCarouselStyleForWidget(theme.widgets[i]))
                                         : defaultCarouselStyleForWidget(theme.widgets[i]);
    theme.carouselLabels[i] = layout != Layout::Classic && carouselLabels && i < slotCountValue
                                  ? (carouselLabels[i] != 0 ? 1 : 0)
                                  : (layout != Layout::Classic && defaultCarouselLabel(theme.widgets[i]) ? 1 : 0);
    theme.carouselLabelColors[i] = layout != Layout::Classic && carouselLabelColors && i < slotCountValue
                                      ? carouselLabelColors[i]
                                      : defaultCarouselLabelColor(theme.widgets[i]);
    theme.carouselShadowStyles[i] = layout != Layout::Classic && carouselShadowStyles && i < slotCountValue &&
                                            validCarouselShadowStyle(static_cast<uint8_t>(carouselShadowStyles[i]))
                                        ? carouselShadowStyles[i]
                                        : CarouselShadowStyle::None;
    theme.descriptionTitles[i] = layout != Layout::Classic && descriptionTitles && i < slotCountValue
                                     ? (descriptionTitles[i] != 0 ? 1 : 0)
                                     : 1;
    theme.descriptionAuthors[i] = layout != Layout::Classic && descriptionAuthors && i < slotCountValue
                                      ? (descriptionAuthors[i] != 0 ? 1 : 0)
                                      : 1;
    theme.descriptionProgress[i] = layout != Layout::Classic && descriptionProgress && i < slotCountValue
                                       ? (descriptionProgress[i] != 0 ? 1 : 0)
                                       : 1;
    theme.descriptionRatings[i] = layout != Layout::Classic && descriptionRatings && i < slotCountValue
                                      ? (descriptionRatings[i] != 0 ? 1 : 0)
                                      : 1;
    theme.recentTitles[i] = layout != Layout::Classic && recentTitles && i < slotCountValue
                                ? (recentTitles[i] != 0 ? 1 : 0)
                                : 1;
    theme.recentAuthors[i] = layout != Layout::Classic && recentAuthors && i < slotCountValue
                                 ? (recentAuthors[i] != 0 ? 1 : 0)
                                 : 1;
    theme.recentProgress[i] = layout != Layout::Classic && recentProgress && i < slotCountValue
                                  ? (recentProgress[i] != 0 ? 1 : 0)
                                  : 1;
    theme.recentRatings[i] = layout != Layout::Classic && recentRatings && i < slotCountValue
                                 ? (recentRatings[i] != 0 ? 1 : 0)
                                 : 1;
    theme.carouselProgress[i] = layout != Layout::Classic && carouselProgress && i < slotCountValue
                                    ? (carouselProgress[i] != 0 ? 1 : 0)
                                    : 1;
    theme.carouselFullHeight[i] = layout != Layout::Classic && carouselFullHeight && i < slotCountValue
                                      ? (carouselFullHeight[i] != 0 ? 1 : 0)
                                      : 0;
    theme.statisticsSummary[i] = layout != Layout::Classic && statisticsSummary && i < slotCountValue
                                     ? (statisticsSummary[i] != 0 ? 1 : 0)
                                     : 1;
    theme.heatmapViews[i] = layout != Layout::Classic && heatmapViews && i < slotCountValue &&
                                   validHeatmapView(static_cast<uint8_t>(heatmapViews[i]))
                               ? heatmapViews[i]
                               : HeatmapView::Weekly;
    for (int folder = 0; folder < 3; ++folder) {
      setLibraryFolder(theme.libraryFolders[i][folder], layout != Layout::Classic && libraryFolders && i < slotCountValue
                                                         ? libraryFolders[i][folder]
                                                         : "/");
    }
  }
  selectedTheme = index;
  save();
}

void updateSleep(const Layout layout, const Widget* widgets, const Border* borders, const uint8_t* backgrounds,
                 const CarouselStyle* carouselStyles, const uint8_t* carouselLabels,
                 const CarouselLabelColor* carouselLabelColors, const CarouselShadowStyle* carouselShadowStyles,
                 const HeatmapView* heatmapViews, const uint8_t* descriptionTitles, const uint8_t* descriptionAuthors,
                 const uint8_t* descriptionProgress, const uint8_t* descriptionRatings,
                 const uint8_t* recentTitles, const uint8_t* recentAuthors,
                 const uint8_t* recentProgress, const uint8_t* recentRatings, const uint8_t* carouselProgress,
                 const uint8_t* carouselFullHeight,
                 const uint8_t* statisticsSummary,
                 const char (*libraryFolders)[3][128],
                 const int slotCountValue) {
  ensureLoaded();
  sleepTheme.layout = layout;
  for (int i = 0; i < 4; ++i) {
    sleepTheme.widgets[i] = layout != Layout::Classic && widgets && i < slotCountValue ? widgets[i] : Widget::Empty;
    sleepTheme.borders[i] = layout != Layout::Classic && borders && i < slotCountValue ? borders[i] : Border::None;
    sleepTheme.backgrounds[i] = layout != Layout::Classic && backgrounds && i < slotCountValue
                                    ? (backgrounds[i] != 0 ? 1 : 0)
                                    : (layout != Layout::Classic && defaultBackground(sleepTheme.widgets[i]) ? 1 : 0);
    sleepTheme.carouselStyles[i] = layout != Layout::Classic && carouselStyles && i < slotCountValue
                                       ? (validCarouselStyle(static_cast<uint8_t>(carouselStyles[i]))
                                              ? carouselStyles[i]
                                              : defaultCarouselStyleForWidget(sleepTheme.widgets[i]))
                                              : defaultCarouselStyleForWidget(sleepTheme.widgets[i]);
    sleepTheme.carouselLabels[i] = layout != Layout::Classic && carouselLabels && i < slotCountValue
                                       ? (carouselLabels[i] != 0 ? 1 : 0)
                                       : (layout != Layout::Classic && defaultCarouselLabel(sleepTheme.widgets[i]) ? 1 : 0);
    sleepTheme.carouselLabelColors[i] = layout != Layout::Classic && carouselLabelColors && i < slotCountValue
                                           ? carouselLabelColors[i]
                                           : defaultCarouselLabelColor(sleepTheme.widgets[i]);
    sleepTheme.carouselShadowStyles[i] = layout != Layout::Classic && carouselShadowStyles && i < slotCountValue &&
                                                 validCarouselShadowStyle(static_cast<uint8_t>(carouselShadowStyles[i]))
                                             ? carouselShadowStyles[i]
                                             : CarouselShadowStyle::None;
    sleepTheme.descriptionTitles[i] = layout != Layout::Classic && descriptionTitles && i < slotCountValue
                                          ? (descriptionTitles[i] != 0 ? 1 : 0)
                                          : 1;
    sleepTheme.descriptionAuthors[i] = layout != Layout::Classic && descriptionAuthors && i < slotCountValue
                                           ? (descriptionAuthors[i] != 0 ? 1 : 0)
                                           : 1;
    sleepTheme.descriptionProgress[i] = layout != Layout::Classic && descriptionProgress && i < slotCountValue
                                            ? (descriptionProgress[i] != 0 ? 1 : 0)
                                            : 1;
    sleepTheme.descriptionRatings[i] = layout != Layout::Classic && descriptionRatings && i < slotCountValue
                                           ? (descriptionRatings[i] != 0 ? 1 : 0)
                                           : 1;
    sleepTheme.recentTitles[i] = layout != Layout::Classic && recentTitles && i < slotCountValue
                                     ? (recentTitles[i] != 0 ? 1 : 0)
                                     : 1;
    sleepTheme.recentAuthors[i] = layout != Layout::Classic && recentAuthors && i < slotCountValue
                                      ? (recentAuthors[i] != 0 ? 1 : 0)
                                      : 1;
    sleepTheme.recentProgress[i] = layout != Layout::Classic && recentProgress && i < slotCountValue
                                       ? (recentProgress[i] != 0 ? 1 : 0)
                                       : 1;
    sleepTheme.recentRatings[i] = layout != Layout::Classic && recentRatings && i < slotCountValue
                                      ? (recentRatings[i] != 0 ? 1 : 0)
                                      : 1;
    sleepTheme.carouselProgress[i] = layout != Layout::Classic && carouselProgress && i < slotCountValue
                                         ? (carouselProgress[i] != 0 ? 1 : 0)
                                         : 1;
    sleepTheme.carouselFullHeight[i] = layout != Layout::Classic && carouselFullHeight && i < slotCountValue
                                           ? (carouselFullHeight[i] != 0 ? 1 : 0)
                                           : 0;
    sleepTheme.statisticsSummary[i] = layout != Layout::Classic && statisticsSummary && i < slotCountValue
                                          ? (statisticsSummary[i] != 0 ? 1 : 0)
                                          : 1;
    sleepTheme.heatmapViews[i] = layout != Layout::Classic && heatmapViews && i < slotCountValue &&
                                         validHeatmapView(static_cast<uint8_t>(heatmapViews[i]))
                                     ? heatmapViews[i]
                                     : HeatmapView::Weekly;
    for (int folder = 0; folder < 3; ++folder) {
      setLibraryFolder(sleepTheme.libraryFolders[i][folder],
                       layout != Layout::Classic && libraryFolders && i < slotCountValue
                           ? libraryFolders[i][folder]
                           : "/");
    }
  }
  save();
}

int addSleep(const Layout layout, const Widget* widgets, const Border* borders, const uint8_t* backgrounds,
             const CarouselStyle* carouselStyles, const uint8_t* carouselLabels,
             const CarouselLabelColor* carouselLabelColors, const CarouselShadowStyle* carouselShadowStyles,
             const HeatmapView* heatmapViews, const uint8_t* descriptionTitles, const uint8_t* descriptionAuthors,
             const uint8_t* descriptionProgress, const uint8_t* descriptionRatings,
             const uint8_t* recentTitles, const uint8_t* recentAuthors, const uint8_t* recentProgress,
             const uint8_t* recentRatings, const uint8_t* carouselProgress, const uint8_t* carouselFullHeight,
             const uint8_t* statisticsSummary, const char (*libraryFolders)[3][128], const int slotCountValue) {
  ensureLoaded();
  if (sleepThemeCount >= kMaxThemes || themeCount >= kMaxThemes) return -1;

  const int previousThemeCount = themeCount;
  const int previousActiveTheme = selectedTheme;
  const int temporaryHomeIndex = add(layout, widgets, borders, backgrounds, carouselStyles, carouselLabels,
                                     carouselLabelColors, carouselShadowStyles, heatmapViews, descriptionTitles,
                                     descriptionAuthors, descriptionProgress, descriptionRatings, recentTitles,
                                     recentAuthors, recentProgress, recentRatings, carouselProgress,
                                     carouselFullHeight, statisticsSummary, libraryFolders, slotCountValue);
  if (temporaryHomeIndex < 0) return -1;

  const int newIndex = sleepThemeCount;
  sleepThemes[newIndex] = themes[temporaryHomeIndex];
  setName(sleepThemes[newIndex], "Sleep " + std::to_string(newIndex + 1));
  ++sleepThemeCount;
  themeCount = previousThemeCount;
  selectedTheme = std::min(previousActiveTheme, themeCount - 1);
  selectedSleepTheme = newIndex;
  save();
  return newIndex;
}

void updateSleepAt(const int index, const Layout layout, const Widget* widgets, const Border* borders,
                   const uint8_t* backgrounds, const CarouselStyle* carouselStyles, const uint8_t* carouselLabels,
                   const CarouselLabelColor* carouselLabelColors, const CarouselShadowStyle* carouselShadowStyles,
                   const HeatmapView* heatmapViews, const uint8_t* descriptionTitles,
                   const uint8_t* descriptionAuthors, const uint8_t* descriptionProgress,
                   const uint8_t* descriptionRatings, const uint8_t* recentTitles, const uint8_t* recentAuthors,
                   const uint8_t* recentProgress, const uint8_t* recentRatings, const uint8_t* carouselProgress,
                   const uint8_t* carouselFullHeight, const uint8_t* statisticsSummary,
                   const char (*libraryFolders)[3][128], const int slotCountValue) {
  ensureLoaded();
  if (index < 0 || index >= sleepThemeCount) return;
  const int previousActive = selectedSleepTheme;
  selectedSleepTheme = index;
  updateSleep(layout, widgets, borders, backgrounds, carouselStyles, carouselLabels, carouselLabelColors,
              carouselShadowStyles, heatmapViews, descriptionTitles, descriptionAuthors, descriptionProgress,
              descriptionRatings, recentTitles, recentAuthors, recentProgress, recentRatings, carouselProgress,
              carouselFullHeight, statisticsSummary, libraryFolders, slotCountValue);
  selectedSleepTheme = previousActive;
  save();
}

void updateStreakCompact(const int index, const bool sleepMode, const uint8_t* values) {
  ensureLoaded();
  if (values == nullptr) return;
  Theme* themeList = sleepMode ? sleepThemes : themes;
  const int themeCountValue = sleepMode ? sleepThemeCount : themeCount;
  if (index < 0 || index >= themeCountValue) return;
  for (int i = 0; i < 4; ++i) themeList[index].streakCompact[i] = values[i] != 0 ? 1 : 0;
  save();
}

void setTodaysReadingStyles(const int index, const bool sleepMode, const TodaysReadingStyle* values) {
  ensureLoaded();
  Theme* themeList = sleepMode ? sleepThemes : themes;
  const int themeCountValue = sleepMode ? sleepThemeCount : themeCount;
  if (values == nullptr || index < 0 || index >= themeCountValue) return;
  for (int slot = 0; slot < 4; ++slot) {
    themeList[index].todaysReadingStyles[slot] =
        validTodaysReadingStyle(values[slot]) ? values[slot] : TodaysReadingStyle::Activity;
  }
  save();
}

void setStatisticsStyles(const int index, const bool sleepMode, const StatisticsStyle* values) {
  ensureLoaded();
  Theme* themeList = sleepMode ? sleepThemes : themes;
  const int count = sleepMode ? sleepThemeCount : themeCount;
  if (!values || index < 0 || index >= count) return;
  for (int slot = 0; slot < 4; ++slot)
    themeList[index].statisticsStyles[slot] = validStatisticsStyle(static_cast<uint8_t>(values[slot]));
  save();
}

const char* statisticsStyleLabel(StatisticsStyle style) {
  switch (style) {
    case StatisticsStyle::LineChart: return "Line Chart";
    case StatisticsStyle::DailyReading: return "Daily Reading";
    case StatisticsStyle::ReadingTrend: return "Reading Trend";
    case StatisticsStyle::WeeklyGoals: return "Weekly Goals";
    case StatisticsStyle::TopBooks: return "Top Books";
    default: return "Bar Chart";
  }
}

void setTodaysStatProgress(const int index, const bool sleepMode, const uint8_t* values) {
  ensureLoaded();
  Theme* themeList = sleepMode ? sleepThemes : themes;
  const int themeCountValue = sleepMode ? sleepThemeCount : themeCount;
  if (values == nullptr || index < 0 || index >= themeCountValue) return;
  for (int slot = 0; slot < 4; ++slot) themeList[index].todaysStatProgress[slot] = values[slot] != 0 ? 1 : 0;
  save();
}

void setImageSettings(const int index, const bool sleepMode, const char (*paths)[128], const uint8_t* cropToFill,
                      const uint8_t* padding, const uint8_t* cropAnchorX, const uint8_t* cropAnchorY) {
  ensureLoaded();
  Theme* themeList = sleepMode ? sleepThemes : themes;
  const int themeCountValue = sleepMode ? sleepThemeCount : themeCount;
  if (paths == nullptr || cropToFill == nullptr || padding == nullptr || cropAnchorX == nullptr ||
      cropAnchorY == nullptr || index < 0 || index >= themeCountValue) return;
  for (int slot = 0; slot < 4; ++slot) {
    std::strncpy(themeList[index].imagePaths[slot], paths[slot], sizeof(themeList[index].imagePaths[slot]) - 1);
    themeList[index].imagePaths[slot][sizeof(themeList[index].imagePaths[slot]) - 1] = '\0';
    themeList[index].imageCropToFill[slot] = cropToFill[slot] != 0 ? 1 : 0;
    themeList[index].imagePadding[slot] = padding[slot] != 0 ? 1 : 0;
    themeList[index].imageCropAnchorX[slot] = cropAnchorX[slot];
    themeList[index].imageCropAnchorY[slot] = cropAnchorY[slot];
  }
  save();
}

void setShortcutItems(const int index, const bool sleepMode, const uint8_t* items) {
  ensureLoaded();
  Theme* themeList = sleepMode ? sleepThemes : themes;
  const int themeCountValue = sleepMode ? sleepThemeCount : themeCount;
  if (!items || index < 0 || index >= themeCountValue) return;
  for (int slot = 0; slot < kShortcutSlotCount; ++slot) {
    themeList[index].shortcutItems[slot] = items[slot] <= kShortcutItemCount ? items[slot] : kShortcutItemCount;
  }
  save();
}

bool removeSleep(const int index) {
  ensureLoaded();
  if (index < 0 || index >= sleepThemeCount) return false;
  for (int i = index; i < sleepThemeCount - 1; ++i) sleepThemes[i] = sleepThemes[i + 1];
  --sleepThemeCount;
  if (sleepThemeCount <= 0) {
    selectedSleepTheme = 0;
  } else if (selectedSleepTheme > index) {
    --selectedSleepTheme;
  } else if (selectedSleepTheme == index) {
    selectedSleepTheme = std::min(selectedSleepTheme, sleepThemeCount - 1);
  }
  save();
  return true;
}

bool remove(const int index) {
  ensureLoaded();
  if (index < 0 || index >= themeCount || themeCount <= 1) return false;

  for (int i = index; i < themeCount - 1; ++i) themes[i] = themes[i + 1];
  --themeCount;
  if (selectedTheme > index) {
    --selectedTheme;
  } else if (selectedTheme == index) {
    selectedTheme = std::min(selectedTheme, themeCount - 1);
  }
  save();
  return true;
}

bool rename(const int index, const char* name) {
  ensureLoaded();
  if (index < 0 || index >= themeCount || name == nullptr || name[0] == '\0') return false;
  setName(themes[index], std::string(name));
  return save();
}

bool renameSleep(const int index, const char* name) {
  ensureLoaded();
  if (index < 0 || index >= sleepThemeCount || name == nullptr || name[0] == '\0') return false;
  setName(sleepThemes[index], std::string(name));
  return save();
}

const char* layoutLabel(const Layout layout) {
  switch (layout) {
    case Layout::Classic:
      return "Home";
    case Layout::OneByTwo:
      return "1 x 2";
    case Layout::TwoByTwo:
      return "2 x 2";
    case Layout::OneByOne:
      return "1 x 1";
    case Layout::OneByThree:
      return "1 x 3";
    case Layout::OneByFour:
      return "1 x 4";
    case Layout::HalfTop:
      return "40 | 30 | 30";
    case Layout::HalfMiddle:
      return "30 | 40 | 30";
    case Layout::HalfBottom:
      return "30 | 30 | 40";
    case Layout::HalfTop50:
      return "50 | 25 | 25";
    case Layout::HalfMiddle50:
      return "25 | 50 | 25";
    case Layout::HalfBottom50:
      return "25 | 25 | 50";
    case Layout::HalfTopMiddle40:
      return "40 | 40 | 20";
    case Layout::HalfTopBottom40:
      return "40 | 20 | 40";
    case Layout::HalfMiddleBottom40:
      return "20 | 40 | 40";
    case Layout::HalfTop50Middle30:
      return "50 | 30 | 20";
    case Layout::HalfTop50Bottom30:
      return "50 | 20 | 30";
    case Layout::HalfMiddle50Top30:
      return "30 | 50 | 20";
    case Layout::HalfMiddle50Bottom30:
      return "20 | 50 | 30";
    case Layout::HalfBottom50Top30:
      return "30 | 20 | 50";
    case Layout::HalfBottom50Middle30:
      return "20 | 30 | 50";
    case Layout::OneByFourTop40:
      return "40 | 20 | 20 | 20";
    case Layout::OneByFourSecond40:
      return "20 | 40 | 20 | 20";
    case Layout::OneByFourThird40:
      return "20 | 20 | 40 | 20";
    case Layout::OneByFourBottom40:
      return "20 | 20 | 20 | 40";
    case Layout::OneByFourFirstSecond30:
      return "30 | 30 | 20 | 20";
    case Layout::OneByFourFirstThird30:
      return "30 | 20 | 30 | 20";
    case Layout::OneByFourFirstBottom30:
      return "30 | 20 | 20 | 30";
    case Layout::OneByFourSecondThird30:
      return "20 | 30 | 30 | 20";
    case Layout::OneByFourSecondBottom30:
      return "20 | 30 | 20 | 30";
    case Layout::OneByFourThirdBottom30:
      return "20 | 20 | 30 | 30";
    default:
      return "Unknown";
  }
}

const char* widgetLabel(const Widget widget) {
  switch (widget) {
    case Widget::Empty:
      return "Empty";
    case Widget::Carousel:
      return "Recent Carousel";
    case Widget::Shortcuts:
      return "Shortcuts";
    case Widget::Clock:
      return "Clock";
    case Widget::Recent:
      return "Recent";
    case Widget::Temperature:
      return "Temperature";
    case Widget::Calendar:
      return "Calendar";
    case Widget::ListShortcuts:
      return "List shortcuts";
    case Widget::Humidity:
      return "Humidity";
    case Widget::TodaysReading:
      return "Today's Reading";
    case Widget::TodaysStat:
      return "Today's Stat";
    case Widget::Favorites:
      return "Favorite Carousel";
    case Widget::Heatmap:
      return "Reading Heatmap";
    case Widget::Library:
      return "Library";
    case Widget::Description:
      return "Book Details";
    case Widget::RecentGrid:
      return "Recent 3 x 2 Grid";
    case Widget::Flow:
      return "Title & Description Flow";
    case Widget::VerticalBookshelf:
      return "Vertical Bookshelf";
    case Widget::Statistics:
      return "Statistics";
    case Widget::Streaks:
      return "Streaks";
    case Widget::Image:
      return "Image";
    default:
      return "Unknown";
  }
}

const char* carouselStyleLabel(const CarouselStyle style) {
  switch (style) {
    case CarouselStyle::Centered:
      return "Centered";
    case CarouselStyle::Left:
      return "Left";
    case CarouselStyle::Right:
      return "Right";
    case CarouselStyle::Slide:
      return "Slide";
    case CarouselStyle::SlideFront:
      return "Slide Front";
    case CarouselStyle::Stack:
      return "Stack";
    case CarouselStyle::Panorama:
      return "Panorama";
    default:
      return "Centered";
  }
}

const char* carouselLabelColorLabel(const CarouselLabelColor color) {
  switch (color) {
    case CarouselLabelColor::Black:
      return "Black";
    case CarouselLabelColor::Gray:
      return "Gray";
    default:
      return "Black";
  }
}

const char* carouselShadowStyleLabel(const CarouselShadowStyle style) {
  switch (style) {
    case CarouselShadowStyle::None:
      return "None";
    case CarouselShadowStyle::Black:
      return "Black";
    case CarouselShadowStyle::Gray:
      return "Gray";
    default:
      return "None";
  }
}

CarouselStyle defaultCarouselStyle(const Widget widget) { return defaultCarouselStyleForWidget(widget); }

const char* heatmapViewLabel(const HeatmapView view) {
  switch (view) {
    case HeatmapView::Daily:
      return "Daily";
    case HeatmapView::Weekly:
      return "Weekly";
    case HeatmapView::Monthly:
      return "Monthly";
    default:
      return "Weekly";
  }
}

const char* todaysReadingStyleLabel(const TodaysReadingStyle style) {
  switch (style) {
    case TodaysReadingStyle::GoalSummary:
      return "Goal summary";
    case TodaysReadingStyle::Activity:
    default:
      return "Activity";
  }
}

int slotCount(const Layout layout) {
  return layout == Layout::TwoByTwo || layout == Layout::OneByOne || layout == Layout::OneByFour ||
                 layout == Layout::OneByFourTop40 || layout == Layout::OneByFourSecond40 ||
                 layout == Layout::OneByFourThird40 || layout == Layout::OneByFourBottom40 ||
                 layout == Layout::OneByFourFirstSecond30 || layout == Layout::OneByFourFirstThird30 ||
                 layout == Layout::OneByFourFirstBottom30 || layout == Layout::OneByFourSecondThird30 ||
                 layout == Layout::OneByFourSecondBottom30 || layout == Layout::OneByFourThirdBottom30
             ? 4
       : layout == Layout::OneByThree || layout == Layout::HalfTop || layout == Layout::HalfMiddle ||
                 layout == Layout::HalfBottom || layout == Layout::HalfTop50 ||
                 layout == Layout::HalfMiddle50 || layout == Layout::HalfBottom50 ||
                 layout == Layout::HalfTopMiddle40 || layout == Layout::HalfTopBottom40 ||
                 layout == Layout::HalfMiddleBottom40 || layout == Layout::HalfTop50Middle30 ||
                 layout == Layout::HalfTop50Bottom30 || layout == Layout::HalfMiddle50Top30 ||
                 layout == Layout::HalfMiddle50Bottom30 || layout == Layout::HalfBottom50Top30 ||
                 layout == Layout::HalfBottom50Middle30 ? 3
       : layout == Layout::OneByTwo                            ? 2
                                                               : 0;
}

}
