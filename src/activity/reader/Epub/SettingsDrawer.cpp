/**
 * @file SettingsDrawer.cpp
 * @brief Definitions for SettingsDrawer.
 */

#include "SettingsDrawer.h"
#include "system/UiLayout.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#if defined(ARDUINO_ARCH_ESP32)
#include <esp_heap_caps.h>
#endif

#include "../../settings/SettingsListLayout.h"
#include "../../settings/ReaderFontSettingsDraw.h"
#include "../../page/components/global/Toggle.h"
#include "StatusBar.h"
#include "images/AlignCenter.h"
#include "images/AlignCss.h"
#include "images/AlignJustify.h"
#include "images/AlignLeft.h"
#include "images/AlignRight.h"
#include "images/Check.h"
#include "images/Delete.h"
#include "images/AudioFile.h"
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || \
    FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_EEGO_A4 || FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <BoardConfig.h>
#include "images/Temp.h"
#include "images/LightOff.h"
#include "images/LightOn.h"
#include "system/Frontlight.h"
#endif
#include "images/LibraryFilterLeft.h"
#include "images/LibraryFilterRight.h"
#include "images/PresetBars.h"
#include "images/PresetFont.h"
#include "images/PresetLayout.h"
#include "images/PresetSettings.h"
#include "images/Rotate.h"
#include "images/Touch.h"
#include "state/ReaderPreset.h"
#include "state/SystemSetting.h"
#include "system/FontManager.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/ScreenComponents.h"
#include "system/BackgroundAudio.h"

constexpr int LIST_ITEM_HEIGHT = UiLayout::LIST_ITEM_HEIGHT;

namespace {
const char* statusBarItemName(const StatusBarItem item) {
  static const char* names[] = {"None",       "Page Numbers",   "Percentage",   "Chapter Title",      "Battery Icon",
                                "Battery %",  "Battery Icon+%", "Progress Bar", "Progress Bar+%",     "Page Bars",
                                "Book Title", "Author Name",    "Page Num+%",   "Time Left (Chapter)", "Time Left (Book)",
                                "Clock",      "Book Page Number"};
  int index = static_cast<int>(item);
  if (index < 0 || index >= static_cast<int>(StatusBarItem::STATUS_BAR_ITEM_COUNT)) {
    index = 0;
  }
  return names[index];
}

constexpr int tabSize = 40;
constexpr int selectorRows = 5;
constexpr int selectorRowHeight = LIST_ITEM_HEIGHT;
constexpr int standaloneRows = 5;

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#define FRONTLIGHT_ROWS 3
#elif INX_HAS_FRONTLIGHT && !FREEINK_CAP_WARMLIGHT
#define FRONTLIGHT_ROWS 1
#else
#define FRONTLIGHT_ROWS 2
#endif


constexpr int kFrontlightRowHeight = SettingsListLayout::kRowHeight;
constexpr int kBottomControlHeight = kFrontlightRowHeight * FRONTLIGHT_ROWS;
constexpr int kFrontlightCaretSize = 30;
constexpr int kFrontlightCaretGap = 8;
constexpr int kFrontlightIconSize = 40;
constexpr int kFrontlightTrackHeight = 4;
constexpr int kFrontlightKnobRadius = 15;
constexpr int kFrontlightKnobBorder = 2;
constexpr int kFrontlightControlPadding = 20;

bool landscapeDrawer(const GfxRenderer& renderer) {
  const auto orientation = renderer.getOrientation();
  return orientation == GfxRenderer::LandscapeClockwise || orientation == GfxRenderer::LandscapeCounterClockwise;
}

struct FrontlightBarBounds {
  int x, y, width, height, rowHeight, contentTop;
  bool landscape;
};

FrontlightBarBounds frontlightBarBounds(const GfxRenderer& renderer, const int drawerX, const int drawerY,
                                        const int drawerWidth, const int drawerHeight) {
  if (landscapeDrawer(renderer)) {
    const int height = std::max(1, drawerHeight);
    const int headerHeight = SettingsListLayout::kRowHeight;
    const int contentHeight = std::max(FRONTLIGHT_ROWS, height - headerHeight);
    return {0, drawerY, drawerX, height, contentHeight / FRONTLIGHT_ROWS, headerHeight, true};
  }
  return {drawerX, renderer.getScreenHeight() - kBottomControlHeight, drawerWidth,
          kBottomControlHeight, kFrontlightRowHeight, 0, false};
}

int frontlightTrackLeft(const FrontlightBarBounds& bar) {
  const int iconWidth = bar.landscape ? 0 : kFrontlightIconSize + kFrontlightCaretGap;
  return bar.x + kFrontlightControlPadding + iconWidth + kFrontlightCaretSize + kFrontlightCaretGap;
}

int frontlightTrackRight(const FrontlightBarBounds& bar) {
  return bar.x + bar.width - kFrontlightControlPadding - kFrontlightCaretSize - kFrontlightCaretGap;
}

uint8_t* allocateSelectorFrame(const size_t size) {
#if defined(ARDUINO_ARCH_ESP32)
  if (void* memory = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)) {
    return static_cast<uint8_t*>(memory);
  }
  return static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_8BIT));
#else
  return static_cast<uint8_t*>(std::malloc(size));
#endif
}

void freeSelectorFrame(uint8_t* frame) {
  if (!frame) return;
#if defined(ARDUINO_ARCH_ESP32)
  heap_caps_free(frame);
#else
  std::free(frame);
#endif
}

int drawerTabHeight(const bool /*embedded*/) { return SettingsListLayout::kRowHeight; }

int drawerListTop(const bool embedded) {
  return drawerTabHeight(embedded) + ((FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO) ? 5 : 1);
}

int systemSizedDrawerRowHeight(const GfxRenderer& renderer) {
  (void)renderer;
  return SettingsListLayout::kRowHeight;
}

int settingsValueAreaLeft(const GfxRenderer& renderer, const int drawerX, const int drawerWidth,
                          const int valueColumnRight, const char* label) {
  constexpr int labelValueGap = 20;
  const int defaultLeft = drawerX + drawerWidth * 40 / 100;
  const int labelRight = drawerX + 23 + renderer.text.getWidth(systemFontId(), label ? label : "");
  return std::min(valueColumnRight - 48, std::max(defaultLeft, labelRight + labelValueGap));
}

int settingsStepperValueAreaLeft(const GfxRenderer& renderer, const int drawerX, const int drawerWidth,
                                 const int valueColumnRight, const char* label, const char* value) {
  constexpr int iconSize = 30;
  constexpr int gap = 8;
  const int valueWidth = std::max(1, renderer.text.getWidth(systemFontId(), value ? value : ""));
  const int controlWidth = iconSize * 2 + gap * 2 + valueWidth;
  return std::min(settingsValueAreaLeft(renderer, drawerX, drawerWidth, valueColumnRight, label),
                  valueColumnRight - controlWidth);
}
constexpr int kDrawerListBottomPadding = 12;

struct SelectorBounds {
  int x;
  int y;
  int width;
  int height;
  int rows;
};

SelectorBounds selectorBounds(const int drawerX, const int drawerWidth, const int fieldY, const int fieldHeight,
                              const int screenHeight, const int rows, const bool openUpward) {
  const int left = drawerX + drawerWidth * 40 / 100;
  const int right = drawerX + drawerWidth - 24;
  const int width = std::max(80, right - left);
  const int available = openUpward ? std::max(1, fieldY - 1)
                                   : std::max(1, screenHeight - std::max(0, std::min(fieldY + fieldHeight, screenHeight - 1)) - 1);
  const int visibleRows = std::max(1, std::min(rows, available / selectorRowHeight));
  const int height = visibleRows * selectorRowHeight + 1;
  const int y = openUpward ? std::max(0, fieldY - height)
                           : std::max(0, std::min(fieldY + fieldHeight, screenHeight - 1));
  return {left, y, width, height, visibleRows};
}

bool isLandscapeReader(const GfxRenderer& gfx) {
  const auto o = gfx.getOrientation();
  return o == GfxRenderer::LandscapeClockwise || o == GfxRenderer::LandscapeCounterClockwise;
}

void drawSettingsDropdown(const GfxRenderer& renderer, int left, int right, int itemY, int itemHeight,
                          const char* value) {
  constexpr int iconSize = 30;
  constexpr int valueCaretGap = 20;
  const int caretX = right - iconSize;
  const int valueRight = caretX - valueCaretGap;
  const int textMaxW = std::max(1, valueRight - left);
  const std::string shown = renderer.text.truncate(systemFontId(), value ? value : "", textMaxW,
                                                    EpdFontFamily::REGULAR);
  const int valueWidth = renderer.text.getWidth(systemFontId(), shown.c_str(), EpdFontFamily::REGULAR);
  const int textY = itemY + (itemHeight - renderer.text.getLineHeight(systemFontId())) / 2;
  renderer.text.render(systemFontId(), valueRight - valueWidth, textY, shown.c_str(), true,
                       EpdFontFamily::REGULAR);
  renderer.bitmap.icon(LibraryFilterRight, caretX, itemY + (itemHeight - iconSize) / 2, iconSize, iconSize);
}

struct ValueStepperGeometry {
  int x;
  int valueWidth;
  int width;
};

ValueStepperGeometry valueStepperGeometry(const GfxRenderer& renderer, const char* value, const int left,
                                          const int right) {
  constexpr int iconSize = 30;
  constexpr int gap = 8;
  const int maxTextWidth = std::max(1, right - left - iconSize * 2 - gap * 2);
  const std::string shown = renderer.text.truncate(systemFontId(), value ? value : "", maxTextWidth,
                                                    EpdFontFamily::REGULAR);
  const int valueWidth = renderer.text.getWidth(systemFontId(), shown.c_str(), EpdFontFamily::REGULAR);
  const int width = iconSize + gap + valueWidth + gap + iconSize;
  return {std::max(left, right - width), valueWidth, width};
}

bool valueStepperLeftHit(const int tapX, const ValueStepperGeometry& geometry) {
  constexpr int iconSize = 30;
  constexpr int gap = 8;
  constexpr int touchPadding = 10;
  const int left = geometry.x - touchPadding;
  const int right = geometry.x + iconSize + gap / 2;
  return tapX >= left && tapX < right;
}

bool valueStepperRightHit(const int tapX, const ValueStepperGeometry& geometry) {
  constexpr int iconSize = 30;
  constexpr int gap = 8;
  constexpr int touchPadding = 10;
  const int left = geometry.x + iconSize + gap + geometry.valueWidth + gap / 2;
  const int right = geometry.x + geometry.width + touchPadding;
  return tapX >= left && tapX < right;
}

void drawValueStepper(GfxRenderer& renderer, const char* value, int left, int right, int itemY, int itemHeight) {
  constexpr int iconSize = 30;
  constexpr int gap = 8;
  const int maxTextWidth = std::max(1, right - left - iconSize * 2 - gap * 2);
  const std::string shown = renderer.text.truncate(systemFontId(), value ? value : "", maxTextWidth,
                                                    EpdFontFamily::REGULAR);
  const ValueStepperGeometry geometry = valueStepperGeometry(renderer, value, left, right);
  const int valueW = geometry.valueWidth;
  const int x = geometry.x;
  const int iconY = itemY + (itemHeight - iconSize) / 2 + 5;
  const int textY = itemY + (itemHeight - renderer.text.getLineHeight(systemFontId())) / 2;

  renderer.bitmap.icon(LibraryFilterLeft, x, iconY, iconSize, iconSize);
  renderer.text.render(systemFontId(), x + iconSize + gap, textY, shown.c_str(), true, EpdFontFamily::REGULAR);
  renderer.bitmap.icon(LibraryFilterRight, x + iconSize + gap + valueW + gap, iconY, iconSize, iconSize);
}

int marginEditorValueAreaLeft(const GfxRenderer& renderer, const int controlsLeft, const int drawerX,
                              const int drawerWidth, const char* value) {
  constexpr int iconSize = 30;
  constexpr int gap = 8;
  const int valueColumnRight = drawerX + drawerWidth - 24;
  const int valueWidth = renderer.text.getWidth(systemFontId(), value ? value : "", EpdFontFamily::REGULAR);
  const int stepperWidth = iconSize * 2 + gap * 2 + valueWidth;
  const int minimumLeft = controlsLeft + drawerWidth * 10 / 100;
  return std::max(minimumLeft, valueColumnRight - stepperWidth);
}

void drawJustificationSegments(const GfxRenderer& renderer, int left, int right, int itemY, int itemHeight,
                               int selectedIndex) {
  static constexpr const uint8_t* kIcons[] = {AlignJustify, AlignLeft, AlignRight, AlignCenter, AlignCss};
  constexpr int kCount = sizeof(kIcons) / sizeof(kIcons[0]);
  const int boxY = itemY + 7;
  const int boxH = itemHeight - 14;
  const int segmentW = std::max(1, (right - left) / kCount);

  for (int i = 0; i < kCount; ++i) {
    const int segmentX = left + i * segmentW;
    const int width = (i == kCount - 1) ? right - segmentX : segmentW;
    const bool selected = i == selectedIndex;
    renderer.rectangle.fill(segmentX, boxY, width, boxH, selected, false);
    renderer.rectangle.render(segmentX, boxY, width, boxH, true, false);
    constexpr int kIconSize = 30;
    const int iconX = segmentX + std::max(0, (width - kIconSize) / 2);
    const int iconY = boxY + std::max(0, (boxH - kIconSize) / 2);
    renderer.bitmap.icon(kIcons[i], iconX, iconY, kIconSize, kIconSize, BitmapRender::Orientation::None, selected);
  }
}

const char* fontSizeLabel(const BookSettings& settings) {
  static char label[16];
  if (FontManager::isOutlineFontFamilySlot(settings.fontFamily)) {
    int pointSize = settings.fontSize;
    if (pointSize < FontManager::OUTLINE_FONT_MIN_POINT_SIZE ||
        pointSize > FontManager::OUTLINE_FONT_MAX_POINT_SIZE) {
      pointSize = FontManager::pointSizeForLegacyReaderSize(settings.fontSize);
    }
    std::snprintf(label, sizeof(label), "%d pt", pointSize);
    return label;
  }

  static constexpr const char* legacySizes[] = {"Extra Small", "Small", "Medium", "Large", "X Large"};
  const int index = settings.fontSize < SystemSetting::FONT_SIZE_COUNT ? settings.fontSize : SystemSetting::SMALL;
  return legacySizes[index];
}

void setFontFamily(BookSettings& settings, const uint8_t family) {
  const bool wasOutline = FontManager::isOutlineFontFamilySlot(settings.fontFamily);
  const bool isOutline = FontManager::isOutlineFontFamilySlot(family);
  settings.fontFamily = family;

  if (isOutline && !wasOutline) {
    settings.fontSize = static_cast<uint8_t>(FontManager::pointSizeForLegacyReaderSize(settings.fontSize));
  } else if (!isOutline && wasOutline) {
    settings.fontSize = FontManager::legacyReaderSizeForPointSize(settings.fontSize);
  }
}

/** List selection: portrait uses Up/Down only so Left/Right stay for value edits (matches pre-drawer UX). */
bool readSettingsListPrev(const MappedInputManager& in, const GfxRenderer& r) {
  if (isLandscapeReader(r)) {
    return in.wasPressed(MappedInputManager::Button::Right);
  }
  return in.wasPressed(MappedInputManager::Button::Up);
}

bool readSettingsListNext(const MappedInputManager& in, const GfxRenderer& r) {
  if (isLandscapeReader(r)) {
    return in.wasPressed(MappedInputManager::Button::Left);
  }
  return in.wasPressed(MappedInputManager::Button::Down);
}

/** Portrait: Left/Right adjust values. Landscape: Down/Up (swap with list so value edits match device). */
bool readValueDecrease(const MappedInputManager& in, const GfxRenderer& r) {
  if (isLandscapeReader(r)) {
    return in.wasPressed(MappedInputManager::Button::Down);
  }
  return in.wasPressed(MappedInputManager::Button::Left);
}

bool readValueIncrease(const MappedInputManager& in, const GfxRenderer& r) {
  if (isLandscapeReader(r)) {
    return in.wasPressed(MappedInputManager::Button::Up);
  }
  return in.wasPressed(MappedInputManager::Button::Right);
}

}

/**
 * @brief Constructs a new SettingsDrawer
 * @param renderer Reference to the graphics renderer
 * @param settings Reference to book settings to modify
 * @param onSettingsChanged Callback triggered when settings are changed
 */
SettingsDrawer::SettingsDrawer(GfxRenderer& renderer, BookSettings& settings, std::function<void()> onSettingsChanged)
    : renderer(renderer),
      settings(settings),
      onSettingsChanged(onSettingsChanged),
      lastInputTime(0),
      settingsUpdated(false) {
  itemHeight = systemSizedDrawerRowHeight(renderer);
  syncLayoutFromRenderer();

  selectedIndex = 0;
  scrollOffset = 0;
  visible = false;
  dismissed = false;

  groupExpanded_.fill(false);

  setupMenu();
}

/**
 * @brief Destructor
 */
SettingsDrawer::~SettingsDrawer() {
  clearSelectorFrame();
  discardStoredFrame();
}

void SettingsDrawer::setEmbeddedRegion(int x, int y, int w, int h) {
  embedded_ = true;
  drawerX = x;
  drawerY = y;
  drawerWidth = w;
  drawerHeight = h;
  itemHeight = systemSizedDrawerRowHeight(renderer);
  itemsPerPage = std::max(1, (drawerHeight - drawerListTop(embedded_) - kDrawerListBottomPadding) / itemHeight);
  setupMenu();
}

int SettingsDrawer::snapEmbeddedHeight(int maxHeight) const {
  const int usable = maxHeight - drawerListTop(true) - kDrawerListBottomPadding;
  const int rowHeight = systemSizedDrawerRowHeight(renderer);
  const int rows = std::min(5, std::max(1, usable / rowHeight));
  return drawerListTop(true) + rows * rowHeight + kDrawerListBottomPadding;
}

void SettingsDrawer::syncLayoutFromRenderer() {
  itemHeight = systemSizedDrawerRowHeight(renderer);
  if (embedded_) {
    itemsPerPage = std::max(1, (drawerHeight - drawerListTop(embedded_) - kDrawerListBottomPadding) / itemHeight);
    return;
  }
  const int sw = renderer.getScreenWidth();
  const int sh = renderer.getScreenHeight();


  drawerWidth = landscapeDrawer(renderer) ? sw * 65 / 100 : sw;
  drawerX = sw - drawerWidth;
  drawerY = 0;

  int bottomReserve = 24;
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || \
    FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_EEGO_A4 || FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (!landscapeDrawer(renderer) && frontlight.present()) bottomReserve = kBottomControlHeight;
#endif
  const int maxRows = std::max(1, (sh - drawerListTop(embedded_) - bottomReserve) / itemHeight);
  itemsPerPage = std::min(standaloneRows, maxRows);
  drawerHeight = drawerListTop(embedded_) + itemsPerPage * itemHeight + 1;
}

/**
 * @brief Sets up the menu structure based on current expansion states
 */
void SettingsDrawer::setupMenu() {
  menuItems.clear();

  if (selectedGroup_ == GroupType::FONT) {
    if (!embedded_) {
      MenuEntry presetEntry;
      presetEntry.item = MenuItem::PresetPicker;
      presetEntry.group = GroupType::FONT;
      presetEntry.name = "Preset";
      presetEntry.getValueText = [](const BookSettings& s) -> const char* {
        static thread_local std::string name;
        if (s.readerPresetIndex == BookSettings::kNoReaderPreset) {
          return "Custom";
        }
        name = READER_PRESETS.nameOf(s.readerPresetIndex);
        return name.empty() ? "Custom" : name.c_str();
      };
      presetEntry.change = [](BookSettings& s, const int delta) {
        const int count = READER_PRESETS.count();
        if (count <= 0) return;
        int selected = s.readerPresetIndex == BookSettings::kNoReaderPreset ? 0 : s.readerPresetIndex;
        selected = (selected + delta + count) % count;
        READER_PRESETS.applyToBook(selected, s);
      };
      menuItems.push_back(presetEntry);
    }

    MenuEntry fontFamEntry;
    fontFamEntry.item = MenuItem::FontFamily;
    fontFamEntry.group = GroupType::FONT;
    fontFamEntry.name = "Style";
    fontFamEntry.getValueText = [](const BookSettings& s) -> const char* {
      thread_local std::string tls;
      tls = FontManager::readerFontFamilyLabel(s.fontFamily);
      return tls.c_str();
    };
    fontFamEntry.change = [](BookSettings& s, int delta) {
      const int n = static_cast<int>(FontManager::readerFontFamilyOptionCount());
      if (n <= 0) {
        return;
      }
      int newVal = static_cast<int>(s.fontFamily) + delta;
      if (newVal < 0) {
        newVal = n - 1;
      }
      if (newVal >= n) {
        newVal = 0;
      }
      setFontFamily(s, static_cast<uint8_t>(newVal));
      FontManager::clampReaderFontFamilySlot(s.fontFamily);
      s.markCustomSettings();
    };
    menuItems.push_back(fontFamEntry);

    MenuEntry fontEntry;
    fontEntry.item = MenuItem::FontSize;
    fontEntry.group = GroupType::FONT;
    fontEntry.name = "Size";
    fontEntry.getValueText = [](const BookSettings& s) -> const char* { return fontSizeLabel(s); };
    fontEntry.change = [](BookSettings& s, int delta) {
      if (FontManager::isOutlineFontFamilySlot(s.fontFamily)) {
        int pointSize = s.fontSize;
        if (pointSize < FontManager::OUTLINE_FONT_MIN_POINT_SIZE ||
            pointSize > FontManager::OUTLINE_FONT_MAX_POINT_SIZE) {
          pointSize = FontManager::pointSizeForLegacyReaderSize(s.fontSize);
        }
        pointSize = std::max<int>(FontManager::OUTLINE_FONT_MIN_POINT_SIZE,
                                  std::min<int>(FontManager::OUTLINE_FONT_MAX_POINT_SIZE, pointSize + delta));
        s.fontSize = static_cast<uint8_t>(pointSize);
      } else {
        const int newVal = static_cast<int>(s.fontSize) + delta;
        if (newVal < 0 || newVal >= SystemSetting::FONT_SIZE_COUNT) return;
        s.fontSize = static_cast<uint8_t>(newVal);
      }
      s.markCustomSettings();
    };
    menuItems.push_back(fontEntry);

    MenuEntry weightEntry;
    weightEntry.item = MenuItem::FontWeight;
    weightEntry.group = GroupType::FONT;
    weightEntry.name = "Weight";
    weightEntry.getValueText = [](const BookSettings& s) -> const char* {
      static char buf[8];
      const int value = std::clamp<int>(s.fontWeight, 10, 30);
      snprintf(buf, sizeof(buf), "%d.%d", value / 10, value % 10);
      return buf;
    };
    weightEntry.change = [](BookSettings& s, const int delta) {
      s.fontWeight = static_cast<uint8_t>(std::clamp<int>(static_cast<int>(s.fontWeight) + delta * 2, 10, 30));
      s.markCustomSettings();
    };
    menuItems.push_back(weightEntry);

    MenuEntry alignEntry;
    alignEntry.item = MenuItem::Alignment;
    alignEntry.group = GroupType::FONT;
    alignEntry.name = "Alignment";
    alignEntry.getValueText = [](const BookSettings& s) -> const char* {
      static const char* align[] = {"Justify", "Left", "Center", "Right", "Book's style"};
      int index = s.paragraphAlignment;
      if (index > 4) index = 0;
      return align[index];
    };
    alignEntry.change = [](BookSettings& s, int delta) {
      int newVal = s.paragraphAlignment + delta;
      if (newVal >= 0 && newVal <= 4) {
        s.paragraphAlignment = newVal;
        s.markCustomSettings();
      }
    };
    menuItems.push_back(alignEntry);

    MenuEntry hyphenationEntry;
    hyphenationEntry.item = MenuItem::Hyphenation;
    hyphenationEntry.group = GroupType::FONT;
    hyphenationEntry.name = "Hyphenation";
    hyphenationEntry.getValueText = [](const BookSettings& s) -> const char* {
      return s.hyphenationEnabled ? "On" : "Off";
    };
    hyphenationEntry.change = [](BookSettings& s, int) {
      s.hyphenationEnabled = !s.hyphenationEnabled;
      s.markCustomSettings();
    };
    menuItems.push_back(hyphenationEntry);

  }

  if (selectedGroup_ == GroupType::LAYOUT) {
    MenuEntry lineHeightEntry;
    lineHeightEntry.item = MenuItem::LineHeight;
    lineHeightEntry.group = GroupType::LAYOUT;
    lineHeightEntry.name = "Line height";
    lineHeightEntry.getValueText = [](const BookSettings& s) -> const char* {
      static char buf[8];
      snprintf(buf, sizeof(buf), "%d%%", s.lineHeight);
      return buf;
    };
    lineHeightEntry.change = [](BookSettings& s, int delta) {
      int newVal = static_cast<int>(s.lineHeight) + delta * 5;
      if (newVal < 10) newVal = 10;
      if (newVal > 200) newVal = 200;
      s.lineHeight = static_cast<uint8_t>(newVal);
      s.markCustomSettings();
    };
    menuItems.push_back(lineHeightEntry);

    MenuEntry textSpaceEntry;
    textSpaceEntry.item = MenuItem::TextSpace;
    textSpaceEntry.group = GroupType::LAYOUT;
    textSpaceEntry.name = "Word spacing";
    textSpaceEntry.getValueText = [](const BookSettings& s) -> const char* {
      static char buf[8];
      snprintf(buf, sizeof(buf), "%d%%", s.textSpace);
      return buf;
    };
    textSpaceEntry.change = [](BookSettings& s, int delta) {
      int newVal = static_cast<int>(s.textSpace) + delta * 5;
      if (newVal < 10) newVal = 10;
      if (newVal > 200) newVal = 200;
      s.textSpace = static_cast<uint8_t>(newVal);
      s.markCustomSettings();
    };
    menuItems.push_back(textSpaceEntry);

    MenuEntry extraParaEntry;
    extraParaEntry.item = MenuItem::ExtraParagraphSpacing;
    extraParaEntry.group = GroupType::LAYOUT;
    extraParaEntry.name = "Extra Paragraph Spacing";
    extraParaEntry.getValueText = [](const BookSettings& s) -> const char* {
      return s.extraParagraphSpacing ? "On" : "Off";
    };
    extraParaEntry.change = [](BookSettings& s, int) {
      s.extraParagraphSpacing = !s.extraParagraphSpacing;
      s.markCustomSettings();
    };
    menuItems.push_back(extraParaEntry);

    MenuEntry cssIndentEntry;
    cssIndentEntry.item = MenuItem::ParagraphCssIndent;
    cssIndentEntry.group = GroupType::LAYOUT;
    cssIndentEntry.name = "Indent";
    cssIndentEntry.getValueText = [](const BookSettings& s) -> const char* {
      return s.paragraphCssIndentEnabled ? "On" : "Off";
    };
    cssIndentEntry.change = [](BookSettings& s, int) {
      s.paragraphCssIndentEnabled = s.paragraphCssIndentEnabled ? 0 : 1;
      s.markCustomSettings();
    };
    menuItems.push_back(cssIndentEntry);

    MenuEntry marginEntry;
    marginEntry.item = MenuItem::Margins;
    marginEntry.group = GroupType::LAYOUT;
    marginEntry.name = "Margins";
    marginEntry.getValueText = [](const BookSettings&) -> const char* { return ""; };
    marginEntry.change = [](BookSettings&, int) {};
    menuItems.push_back(marginEntry);

  }

  if (selectedGroup_ == GroupType::CONTROLS) {
    MenuEntry orientationEntry;
    orientationEntry.item = MenuItem::ReadingOrientation;
    orientationEntry.group = GroupType::CONTROLS;
    orientationEntry.name = "Orientation";
    orientationEntry.getValueText = [](const BookSettings& s) -> const char* {
      static const char* orientation[] = {"Portrait", "Landscape CW", "Inverted", "Landscape CCW"};
      int index = s.orientation;
      if (index > 3) index = 0;
      return orientation[index];
    };
    orientationEntry.change = [](BookSettings& s, int delta) {
      int newVal = s.orientation + delta;
      if (newVal >= 0 && newVal <= 3) {
        s.orientation = newVal;
        s.markCustomSettings();
      }
    };
    menuItems.push_back(orientationEntry);

    MenuEntry pageAutoTurnEntry;
    pageAutoTurnEntry.item = MenuItem::PageAutoTurn;
    pageAutoTurnEntry.group = GroupType::CONTROLS;
    pageAutoTurnEntry.name = "Auto Turn";
    pageAutoTurnEntry.getValueText = [](const BookSettings& s) -> const char* {
      static char buf[12];
      if (s.pageAutoTurnSeconds == 0) return "Off";
      snprintf(buf, sizeof(buf), "%u sec", static_cast<unsigned>(s.pageAutoTurnSeconds));
      return buf;
    };
    pageAutoTurnEntry.change = [](BookSettings& s, const int delta) {
      const int current = s.pageAutoTurnSeconds / 10;
      const int next = std::max(0, std::min(18, current + delta));
      s.pageAutoTurnSeconds = static_cast<uint8_t>(next * 10);
      s.markCustomSettings();
    };
    menuItems.push_back(pageAutoTurnEntry);

    MenuEntry bionicEntry;
    bionicEntry.item = MenuItem::BionicReading;
    bionicEntry.group = GroupType::CONTROLS;
    bionicEntry.name = "Bionic Reading";
    bionicEntry.getValueText = [](const BookSettings& s) -> const char* {
      return s.bionicReadingEnabled ? "On" : "Off";
    };
    bionicEntry.change = [](BookSettings& s, int) {
      s.bionicReadingEnabled = s.bionicReadingEnabled ? 0 : 1;
      s.markCustomSettings();
    };
    menuItems.push_back(bionicEntry);

    if (!embedded_) {
      MenuEntry darkModeEntry;
      darkModeEntry.item = MenuItem::DarkMode;
      darkModeEntry.group = GroupType::CONTROLS;
      darkModeEntry.name = "Dark mode";
      darkModeEntry.getValueText = [](const BookSettings& s) -> const char* {
        return s.darkMode ? "On" : "Off";
      };
      darkModeEntry.change = [](BookSettings& s, int) {
        s.darkMode = s.darkMode ? 0 : 1;
        s.markCustomSettings();
      };
      menuItems.push_back(darkModeEntry);
    }

    MenuEntry guideLinesEntry;
    guideLinesEntry.item = MenuItem::ReadingGuideLines;
    guideLinesEntry.group = GroupType::CONTROLS;
    guideLinesEntry.name = "Guide Lines";
    guideLinesEntry.getValueText = [](const BookSettings& s) -> const char* {
      static const char* styles[] = {"Off", "Grid", "Notebook"};
      int index = s.readingGuideLinesEnabled;
      if (index > 2) index = 0;
      return styles[index];
    };
    guideLinesEntry.change = [](BookSettings& s, int delta) {
      int newVal = s.readingGuideLinesEnabled + delta;
      if (newVal >= 0 && newVal <= 2) {
        s.readingGuideLinesEnabled = newVal;
        s.markCustomSettings();
      }
    };
    menuItems.push_back(guideLinesEntry);
  }

  if (selectedGroup_ == GroupType::STATUS_BAR) {
    MenuEntry statusLeftEntry;
    statusLeftEntry.item = MenuItem::StatusBarLeft;
    statusLeftEntry.group = GroupType::STATUS_BAR;
    statusLeftEntry.name = "Left";
    statusLeftEntry.getValueText = [](const BookSettings& s) -> const char* {
      return statusBarItemName(s.statusBarLeft.item);
    };
    statusLeftEntry.change = [](BookSettings& s, int delta) {
      int newVal = static_cast<int>(s.statusBarLeft.item) + delta;
      if (newVal >= 0 && newVal < static_cast<int>(StatusBarItem::STATUS_BAR_ITEM_COUNT)) {
        s.statusBarLeft.item = static_cast<StatusBarItem>(newVal);
        s.markCustomSettings();
      }
    };
    menuItems.push_back(statusLeftEntry);

    MenuEntry statusMiddleEntry;
    statusMiddleEntry.item = MenuItem::StatusBarMiddle;
    statusMiddleEntry.group = GroupType::STATUS_BAR;
    statusMiddleEntry.name = "Middle";
    statusMiddleEntry.getValueText = [](const BookSettings& s) -> const char* {
      return statusBarItemName(s.statusBarMiddle.item);
    };
    statusMiddleEntry.change = [](BookSettings& s, int delta) {
      int newVal = static_cast<int>(s.statusBarMiddle.item) + delta;
      if (newVal >= 0 && newVal < static_cast<int>(StatusBarItem::STATUS_BAR_ITEM_COUNT)) {
        s.statusBarMiddle.item = static_cast<StatusBarItem>(newVal);
        s.markCustomSettings();
      }
    };
    menuItems.push_back(statusMiddleEntry);

    MenuEntry statusRightEntry;
    statusRightEntry.item = MenuItem::StatusBarRight;
    statusRightEntry.group = GroupType::STATUS_BAR;
    statusRightEntry.name = "Right";
    statusRightEntry.getValueText = [](const BookSettings& s) -> const char* {
      return statusBarItemName(s.statusBarRight.item);
    };
    statusRightEntry.change = [](BookSettings& s, int delta) {
      int newVal = static_cast<int>(s.statusBarRight.item) + delta;
      if (newVal >= 0 && newVal < static_cast<int>(StatusBarItem::STATUS_BAR_ITEM_COUNT)) {
        s.statusBarRight.item = static_cast<StatusBarItem>(newVal);
        s.markCustomSettings();
      }
    };
    menuItems.push_back(statusRightEntry);
  }

  if (selectedGroup_ == GroupType::STATUS_BAR) {
    MenuEntry fullStyleEntry;
    fullStyleEntry.item = MenuItem::StatusBarFullStyle;
    fullStyleEntry.group = GroupType::STATUS_BAR_FULL;
    fullStyleEntry.name = "Full Bar";
    fullStyleEntry.getValueText = [](const BookSettings& s) -> const char* {
      return statusBarItemName(static_cast<StatusBarItem>(s.statusBarFullStyle));
    };
    fullStyleEntry.change = [](BookSettings& s, int delta) {
      int idx = 0;
      for (int i = 0; i < StatusBar::kFullBarStyleCount; ++i) {
        if (StatusBar::kFullBarStyles[i] == static_cast<StatusBarItem>(s.statusBarFullStyle)) {
          idx = i;
          break;
        }
      }
      const int newIdx = idx + delta;
      if (newIdx >= 0 && newIdx < StatusBar::kFullBarStyleCount) {
        s.statusBarFullStyle = static_cast<uint8_t>(StatusBar::kFullBarStyles[newIdx]);
        s.markCustomSettings();
      }
    };
    menuItems.push_back(fullStyleEntry);
  }
}

/**
 * @brief Shows the settings drawer
 */
void SettingsDrawer::show() {
  if (visible) return;
  syncLayoutFromRenderer();
  visible = true;
  dismissed = false;
  closeSelector();
  closeMarginEditor();
  selectedIndex = -1;
  scrollOffset = 0;
  if (!embedded_) {


    discardStoredFrame();
    renderer.syncWriteBufferFromActive();
    renderer.freeBwBufferChunks();
    storedFrame_ = renderer.storeBwBuffer();
  }
  renderWithRefresh(HalDisplay::FAST_REFRESH);
}

/**
 * @brief Hides the settings drawer
 */
void SettingsDrawer::hide() {
  visible = false;
  dismissed = true;
  closeSelector();
  closeMarginEditor();
}

bool SettingsDrawer::restoreStoredFrame() {
  if (!storedFrame_) return false;
  if (!renderer.copyStoredBwToFramebuffer()) {
    discardStoredFrame();
    return false;
  }
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
  discardStoredFrame();
  return true;
}

void SettingsDrawer::discardStoredFrame() {
  if (!storedFrame_) return;
  renderer.freeBwBufferChunks();
  storedFrame_ = false;
}

void SettingsDrawer::relayoutForRendererChange() {
  syncLayoutFromRenderer();
  setupMenu();
}

/**
 * @brief Renders the settings drawer
 */
void SettingsDrawer::render() {
  if (!visible) return;
  renderWithRefresh(HalDisplay::FAST_REFRESH);
}

/**
 * @brief Renders the settings drawer with specified refresh mode
 * @param mode Display refresh mode to use
 */
void SettingsDrawer::renderWithRefresh(HalDisplay::RefreshMode mode) {
#ifdef SIMULATOR
  const bool profile = embedded_ && std::getenv("CROSSPOINT_SIM_PROFILE_PRESET");
  const uint32_t profileStart = micros();
#endif
  if (!visible) {
    return;
  }
  if (selectorOpen_ && selectorGroup_ != selectedGroup_) {
    closeSelector();
  }
  syncLayoutFromRenderer();
  if (!selectorFrameRestored_) {
    renderer.syncWriteBufferFromActive();
  }
  if (!embedded_) {
    ScreenComponents::drawWhiteOverlay(renderer);
  }
  drawBackground();
  drawMenuItems();
  if (!marginEditorOpen_ && numberEditorTarget_ < 0) {
    drawScrollIndicator();
  }
  if (selectorOpen_) {
    drawSelectorPopup();
  }
  drawFrontlightBar();
  renderer.line.render(drawerX, drawerY + drawerHeight - 1, drawerX + drawerWidth, drawerY + drawerHeight - 1, true);
  if (embedded_) {
#ifdef SIMULATOR
    const uint32_t previewStart = micros();
#endif
    const bool previewChanged = onEmbeddedInvalidate_ && onEmbeddedInvalidate_();
#ifdef SIMULATOR
    const uint32_t displayStart = micros();
#endif
    if (previewChanged) renderer.displayBuffer(mode);
    else renderer.displayWindow({drawerX, drawerY, drawerWidth, drawerHeight}, mode);
#ifdef SIMULATOR
    if (profile) INX_SERIAL.printf("[PRESET][PROFILE] t=%u target=%d draw_us=%u preview_us=%u display_us=%u\n",
        static_cast<unsigned>(millis()), numberEditorTarget_, static_cast<unsigned>(previewStart - profileStart),
        static_cast<unsigned>(displayStart - previewStart), static_cast<unsigned>(micros() - displayStart));
#endif
    renderer.syncWriteBufferFromActive();
    selectorFrameRestored_ = false;
    return;
  }
  renderer.displayBuffer(mode);
  renderer.syncWriteBufferFromActive();
  selectorFrameRestored_ = false;
}

/**
 * @brief Draws the background panel of the settings drawer
 */
void SettingsDrawer::drawBackground() {
  renderer.rectangle.fill(drawerX, drawerY, drawerWidth, drawerHeight, false);
  renderer.line.render(drawerX, drawerY, drawerX + drawerWidth, drawerY, true);
  drawTabs();
  renderer.line.render(drawerX, drawerY + drawerHeight - 1, drawerX + drawerWidth, drawerY + drawerHeight - 1, true);
}

void SettingsDrawer::drawTabs() {
  struct Tab {
    GroupType group;
    const uint8_t* icon;
    bool touchControl;
    bool rotateControl;
  };
  static constexpr Tab regularTabs[] = {
      {GroupType::FONT, PresetFont, false, false},
      {GroupType::LAYOUT, PresetBars, false, false},
      {GroupType::STATUS_BAR, PresetLayout, false, false},
      {GroupType::CONTROLS, PresetSettings, false, false},
  };
  static constexpr Tab inBookTabs[] = {
      {GroupType::FONT, PresetFont, false, false},
      {GroupType::LAYOUT, PresetBars, false, false},
      {GroupType::STATUS_BAR, PresetLayout, false, false},
      {GroupType::CONTROLS, PresetSettings, false, false},
      {GroupType::FONT, Touch, true, false},
      {GroupType::FONT, Rotate, false, true},
  };

  const Tab* tabs = embedded_ ? regularTabs : inBookTabs;
  const int count = embedded_ ? static_cast<int>(sizeof(regularTabs) / sizeof(regularTabs[0]))
                              : static_cast<int>(sizeof(inBookTabs) / sizeof(inBookTabs[0]));

  const int y = drawerY + 1;
  const int width = std::max(1, drawerWidth / count);
  const int iconOffset = embedded_ ? 0 : ((FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO) ? 4 : 0);
  const int tabHeight = drawerTabHeight(embedded_);
  const int tabPadding = (tabHeight - tabSize) / 2;
  for (int i = 0; i < count; ++i) {
    const int x = drawerX + i * width;
    const int w = i == count - 1 ? drawerX + drawerWidth - x : width;
    const bool selected = !tabs[i].touchControl && !tabs[i].rotateControl && tabs[i].group == selectedGroup_;
    renderer.rectangle.fill(x, y, w, tabHeight, selected, false);
    renderer.bitmap.icon(tabs[i].icon, x + std::max(0, (w - tabSize) / 2), y + tabPadding + iconOffset, tabSize,
                         tabSize,
                         BitmapRender::Orientation::None, selected);
    if (tabs[i].touchControl && !touchEnabled_) {
      const int iconX = x + std::max(0, (w - tabSize) / 2);
      const int iconY = y + tabPadding + iconOffset;
      for (int offset = 2; offset < tabSize - 2; ++offset) {
        renderer.drawPixel(iconX + offset, iconY + offset, true);
        renderer.drawPixel(iconX + offset + 1, iconY + offset, true);
        renderer.drawPixel(iconX + offset, iconY + offset + 1, true);
      }
    }
  }
  for (int i = 1; i < count; ++i) {
    const int dividerX = drawerX + i * width;
    renderer.line.render(dividerX, y, dividerX, y + tabHeight, true, LineRender::Style::Dotted);
  }
  renderer.line.render(drawerX, y + tabHeight - 1, drawerX + drawerWidth, y + tabHeight - 1, true);
}

/**
 * @brief Draws all menu items in the current scroll view
 */
void SettingsDrawer::drawMenuItems() {
  if (numberEditorTarget_ >= 0) {
    drawNumberEditor();
    return;
  }
  if (marginEditorOpen_) {
    drawMarginEditor();
    return;
  }
  for (int i = 0; i < itemsPerPage && (i + scrollOffset) < static_cast<int>(menuItems.size()); i++) {
    drawMenuItemRow(i, i + scrollOffset);
  }
}

void SettingsDrawer::drawMarginEditor() {
  const int startY = drawerY + drawerListTop(embedded_);
  const int contentHeight = std::max(1, drawerHeight - drawerListTop(embedded_));
  const int rowHeight = std::max(1, contentHeight / 5);
  const int backY = startY + rowHeight * 4;



  const int controlsLeft = embedded_ ? drawerX + 20 : drawerX + drawerWidth * 48 / 100;

  static constexpr const char* labels[] = {"Top", "Left", "Right", "Bottom"};
  const uint8_t values[] = {settings.marginTop, settings.marginLeft, settings.marginRight, settings.marginBottom};
  for (int i = 0; i < 4; ++i) {
    const int itemY = startY + i * rowHeight;
    renderer.rectangle.fill(drawerX, itemY, drawerWidth, rowHeight, false);
    const int textY = itemY + (rowHeight - renderer.text.getLineHeight(systemFontId())) / 2;
    char value[12];
    snprintf(value, sizeof(value), "%u px", values[i]);
    const int valueAreaLeft = marginEditorValueAreaLeft(renderer, controlsLeft, drawerX, drawerWidth, value);
    const int labelMaxWidth = std::max(8, valueAreaLeft - controlsLeft - 12);
    const char* translatedLabel = LanguageManager::translateText(labels[i]);
    const std::string shownLabel = renderer.text.truncate(systemFontId(), translatedLabel ? translatedLabel : "",
                                                         labelMaxWidth, EpdFontFamily::REGULAR);
    renderer.text.render(systemFontId(), controlsLeft, textY, shownLabel.c_str(), true);
    const int right = drawerX + drawerWidth - UiLayout::PAGE_INSET;
    renderer.text.render(systemFontId(), right - 42 - renderer.text.getWidth(systemFontId(), value), textY, value, true);
    renderer.bitmap.icon(LibraryFilterRight, right - 30, itemY + (rowHeight - 30) / 2, 30, 30);
    renderer.line.render(controlsLeft, itemY + rowHeight - 1, drawerX + drawerWidth, itemY + rowHeight - 1, true,
                         LineRender::Style::Dotted);
  }

  const int actualBackHeight = std::max(1, startY + contentHeight - backY);
  renderer.rectangle.fill(controlsLeft, backY, drawerX + drawerWidth - controlsLeft, actualBackHeight, false);
  renderer.line.render(controlsLeft, backY, drawerX + drawerWidth, backY, true, LineRender::Style::Dotted);
  constexpr int iconSize = 30;
  constexpr int gap = 8;
  const int valueColumnRight = drawerX + drawerWidth - UiLayout::PAGE_INSET;
  const int textWidth = renderer.text.getWidth(systemFontId(), "Back", EpdFontFamily::REGULAR);
  const int iconX = valueColumnRight - iconSize - gap - textWidth;
  const int textY = backY + (actualBackHeight - renderer.text.getLineHeight(systemFontId())) / 2;
  renderer.bitmap.icon(LibraryFilterLeft, iconX, backY + (actualBackHeight - iconSize) / 2, iconSize, iconSize);
  renderer.text.render(systemFontId(), iconX + iconSize + gap, textY, "Back", true);

  if (!embedded_) {
    drawMarginPreview(drawerX, startY, std::max(1, controlsLeft - drawerX - 8), contentHeight);
  }
}

uint8_t& SettingsDrawer::numberEditorValue() {
  switch (numberEditorTarget_) {
    case 0: return settings.marginTop;
    case 1: return settings.marginLeft;
    case 2: return settings.marginRight;
    case 3: return settings.marginBottom;
    case 4: return settings.lineHeight;
    default: return settings.textSpace;
  }
}

void SettingsDrawer::openNumberEditor(int target) {
  numberEditorTarget_ = target;
  numberEditorText_ = std::to_string(numberEditorValue());
  numberEditorReplace_ = true;
  INX_SERIAL.printf("[PRESET][NUMBER] open target=%d value=%s\n", target, numberEditorText_.c_str());
}

void SettingsDrawer::applyNumberEditorValue(int value) {
  const int minimum = numberEditorTarget_ < 4 ? 0 : 10;
  const int maximum = numberEditorTarget_ < 4 ? 80 : 200;
  if (value < minimum || value > maximum) return;
  if (numberEditorValue() == value) return;
  numberEditorValue() = static_cast<uint8_t>(value);
  settings.markCustomSettings();
  settingsUpdated = true;
  if (onSettingsChanged) onSettingsChanged();
  INX_SERIAL.printf("[PRESET][NUMBER] target=%d value=%d\n", numberEditorTarget_, value);
}

void SettingsDrawer::drawNumberEditor() {
  const int top = drawerY + drawerListTop(embedded_);
  const int bottom = drawerY + drawerHeight;


  const int row = std::max(1, (bottom - top) / 5);
  const int font = systemFontId();
  const auto label = [&](const char* text, int cx, int cy, bool gray = false) {
    const int xx = cx - renderer.text.getWidth(font, text) / 2;
    const int yy = cy - renderer.text.getLineHeight(font) / 2;
    if (gray) renderer.text.renderGrayUntranslated(font, xx, yy, text);
    else renderer.text.renderUntranslated(font, xx, yy, text);
  };
  renderer.rectangle.fill(drawerX, top, drawerWidth, bottom - top, false);
  const int third = drawerWidth / 3;
  const int side = std::max(1, std::min(third - 40, row - 16));
  for (int col : {0, 2}) {
    const int bx = drawerX + (2 * col + 1) * drawerWidth / 6 - side / 2;
    const int by = top + row / 2 - side / 2;

    for (int yy = by; yy < by + side; yy += 3)
      for (int xx = bx; xx < bx + side; xx += 3) renderer.drawPixel(xx, yy, true);
    renderer.rectangle.render(bx, by, side, side, true);

    const int stroke = std::max(2, side / 24);
    const int length = std::max(stroke, side / 3);
    renderer.rectangle.fill(bx + (side - length) / 2, by + (side - stroke) / 2, length, stroke, true);
    if (col == 2)
      renderer.rectangle.fill(bx + (side - stroke) / 2, by + (side - length) / 2, stroke, length, true);
  }
  const auto shown = numberEditorText_ + (numberEditorTarget_ < 4 ? " px" : "%");
  label(shown.c_str(), drawerX + drawerWidth / 2, top + row / 2);
  static constexpr const char* keys[] = {"7", "8", "9", "4", "5", "6", "1", "2", "3", "", "0", ""};
  const int keypadTop = top + row;
  for (int r = 0; r < 4; ++r) {
    const int keyTop = keypadTop + (bottom - keypadTop) * r / 4;
    const int keyBottom = keypadTop + (bottom - keypadTop) * (r + 1) / 4;
    renderer.line.render(drawerX, keyTop, drawerX + drawerWidth, keyTop, true, LineRender::Style::Dotted);
    for (int c = 0; c < 3; ++c) {
      const int cx = drawerX + (2 * c + 1) * drawerWidth / 6;
      if (r == 3 && c == 0) {
        renderer.bitmap.icon(LibraryFilterLeft, cx - 15, (keyTop + keyBottom) / 2 - 15, 30, 30);
      } else if (r == 3 && c == 2) {
        renderer.bitmap.iconScaled(Delete, cx - 15, (keyTop + keyBottom) / 2 - 15, 30, 30, 30, 30);
      } else label(keys[r * 3 + c], cx, (keyTop + keyBottom) / 2);
    }
  }
  for (int c = 1; c < 3; ++c)
    renderer.line.render(drawerX + drawerWidth * c / 3, keypadTop, drawerX + drawerWidth * c / 3, bottom,
                         true, LineRender::Style::Dotted);
}

void SettingsDrawer::handleNumberEditorInput(MappedInputManager& input) {
  const auto back = [&]() {
    numberEditorTarget_ = -1;
    input.discardPendingButtonEdges();
    renderWithRefresh(HalDisplay::FAST_REFRESH);
  };
  if (input.wasReleased(MappedInputManager::Button::Back) || input.wasPressed(MappedInputManager::Button::Confirm)) {
    back(); return;
  }
  const std::string previousText = numberEditorText_;
  int delta = 0;
  if (input.wasPressed(MappedInputManager::Button::Left)) delta = -1;
  if (input.wasPressed(MappedInputManager::Button::Right)) delta = 1;
  float nx = 0, ny = 0;
  if (input.wasTouchTapInScreen(renderer, nx, ny)) {
    const int xx = nx * renderer.getScreenWidth(), yy = ny * renderer.getScreenHeight();
    const int top = drawerY + drawerListTop(embedded_), bottom = drawerY + drawerHeight;
    const int row = std::max(1, (bottom - top) / 5);
    const bool insideEditor = xx >= drawerX && xx < drawerX + drawerWidth && yy >= top && yy < bottom;
    if (!insideEditor) {
      const bool outsideDrawer = xx < drawerX || xx >= drawerX + drawerWidth || yy < drawerY || yy >= drawerY + drawerHeight;
      numberEditorTarget_ = -1;
      numberEditorText_.clear();
      numberEditorReplace_ = true;
      input.restoreTouchTapInScreen(renderer, nx, ny);
      if (outsideDrawer && !embedded_) {
        hide();
      } else {
        renderWithRefresh(HalDisplay::FAST_REFRESH);
      }
      return;
    }
    const int col = std::min(2, (xx - drawerX) * 3 / drawerWidth);
    if (yy < top + row) {
      const int side = std::max(1, std::min(drawerWidth / 3 - 40, row - 16));
      const int cx = drawerX + (2 * col + 1) * drawerWidth / 6;
      const int cy = top + row / 2;
      if (std::abs(xx - cx) <= side / 2 && std::abs(yy - cy) <= side / 2)
        delta = col == 0 ? -1 : col == 2 ? 1 : 0;
    } else {
      const int keyRow = std::min(3, (yy - top - row) * 4 / (bottom - top - row));
      if (keyRow == 3 && col == 0) {
        back();
        return;
      } else if (keyRow == 3 && col == 2) {
        if (!numberEditorText_.empty()) numberEditorText_.pop_back();
        numberEditorReplace_ = false;
      } else if (keyRow != 3 || col == 1) {
        const int digit = keyRow == 3 ? 0 : 7 - keyRow * 3 + col;
        std::string next = numberEditorReplace_ ? "" : numberEditorText_;
        if (next == "0") next.clear();
        next += char('0' + digit);
        const int maximum = numberEditorTarget_ < 4 ? 80 : 200;
        if (next.size() <= 3 && std::atoi(next.c_str()) <= maximum) {
          numberEditorText_ = next;
          numberEditorReplace_ = false;
        }
      }
      if (!numberEditorText_.empty()) applyNumberEditorValue(std::atoi(numberEditorText_.c_str()));
    }
  }
  if (delta) {
    const int value = std::clamp((numberEditorText_.empty() ? int(numberEditorValue()) : std::atoi(numberEditorText_.c_str())) + delta,
                               numberEditorTarget_ < 4 ? 0 : 10, numberEditorTarget_ < 4 ? 80 : 200);
    numberEditorText_ = std::to_string(value);
    numberEditorReplace_ = true;
    applyNumberEditorValue(value);
  }
  if (numberEditorText_ != previousText) renderWithRefresh(HalDisplay::FAST_REFRESH);
}

void SettingsDrawer::drawMarginPreview(const int x, const int y, const int width, const int height) {
  const int pageHeight = std::max(20, height - 40);
  const int pageWidth = std::max(20, std::min(width - 20, pageHeight * 7 / 10));
  const int pageX = x + 10;
  const int pageY = y + (height - pageHeight) / 2;
  renderer.rectangle.fill(pageX, pageY, pageWidth, pageHeight, false);
  renderer.rectangle.render(pageX, pageY, pageWidth, pageHeight, true);




  const int left = pageX + 1 + settings.marginLeft;
  const int right = pageX + pageWidth - 1 - settings.marginRight;
  const int top = pageY + 1 + settings.marginTop;
  const int bottom = pageY + pageHeight - 1 - settings.marginBottom;
  const int contentWidth = std::max(8, right - left);
  const int contentHeight = std::max(8, bottom - top);
  const int lineGap = std::max(5, contentHeight / 14);
  const int paragraphGap = std::max(lineGap * 3 + 5, contentHeight / 5);
  const auto drawTextLine = [&](const int x1, const int lineY, const int x2) {
    renderer.line.render(x1, lineY, x2, lineY, true);
    if (lineY + 1 <= bottom) {
      renderer.line.render(x1, lineY + 1, x2, lineY + 1, true);
    }
  };

  for (int paragraph = 0; paragraph < 4; ++paragraph) {
    const int paragraphY = top + paragraph * paragraphGap;
    if (paragraphY >= bottom) break;
    drawTextLine(left, paragraphY, right - (contentWidth / 5));
    if (paragraphY + lineGap < bottom) {
      drawTextLine(left, paragraphY + lineGap, right);
    }
    if (paragraphY + lineGap * 2 < bottom) {
      drawTextLine(left, paragraphY + lineGap * 2, left + contentWidth / 2);
    }
  }
  if (bottom > top) {
    drawTextLine(left + contentWidth / 8, bottom, right - contentWidth / 12);
  }
}

void SettingsDrawer::openMarginEditor() {
  closeSelector();
  marginEditorOpen_ = true;
  marginEditorSelected_ = 0;
}

void SettingsDrawer::closeMarginEditor() {
  numberEditorTarget_ = -1;
  marginEditorOpen_ = false;
  marginEditorSelected_ = 0;
}

void SettingsDrawer::applyMarginChange(const int delta) {
  uint8_t* value = nullptr;
  switch (marginEditorSelected_) {
    case 0:
      value = &settings.marginTop;
      break;
    case 1:
      value = &settings.marginLeft;
      break;
    case 2:
      value = &settings.marginRight;
      break;
    case 3:
      value = &settings.marginBottom;
      break;
    default:
      return;
  }
  const int next = std::max(0, std::min(80, static_cast<int>(*value) + delta * 5));
  if (next == *value) return;
  *value = static_cast<uint8_t>(next);
  settings.markCustomSettings();
  settingsUpdated = true;
  if (onSettingsChanged) onSettingsChanged();
}

bool SettingsDrawer::handleMarginEditorInput(MappedInputManager& input) {
  if (!marginEditorOpen_) return false;
  if (input.wasReleased(MappedInputManager::Button::Back)) {
    closeMarginEditor();
    renderWithRefresh(HalDisplay::FAST_REFRESH);
    return true;
  }

  const uint32_t currentTime = xTaskGetTickCount();
  const int startY = drawerY + drawerListTop(embedded_);
  const int contentHeight = std::max(1, drawerHeight - drawerListTop(embedded_));
  const int rowHeight = std::max(1, contentHeight / 5);
  const int backY = startY + rowHeight * 4;
  const int screenW = renderer.getScreenWidth();
  const int screenH = renderer.getScreenHeight();

  if (input.hasTouch()) {
    suppressBackReleaseUntil_ = currentTime + pdMS_TO_TICKS(1000);
    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (input.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int tapX = static_cast<int>(tapNx * screenW);
      const int tapY = static_cast<int>(tapNy * screenH);
      const int editorTop = startY;
      const int editorBottom = startY + contentHeight;
      const bool insideEditor = tapX >= drawerX && tapX < drawerX + drawerWidth && tapY >= editorTop &&
                                tapY < editorBottom;
      if (!insideEditor) {


        if (!embedded_) {
          hide();
          lastInputTime = currentTime;
        }
        return true;
      }

      const int controlsLeft = embedded_ ? drawerX + 20 : drawerX + drawerWidth * 48 / 100;
      if (tapY >= backY && tapX >= controlsLeft) {
        closeMarginEditor();
        lastInputTime = currentTime;
        renderWithRefresh(HalDisplay::FAST_REFRESH);
        return true;
      }

      const int row = (tapY - startY) / rowHeight;
      if (row >= 0 && row < 4) {
        marginEditorSelected_ = row;
        if (tapX >= controlsLeft) {
          openNumberEditor(row);
          lastInputTime = currentTime;
          renderWithRefresh(HalDisplay::FAST_REFRESH);
        }
        return true;
      }
    }
    return true;
  }

  if (suppressBackReleaseUntil_ != 0) {
    if (currentTime < suppressBackReleaseUntil_) {
      if (input.wasReleased(MappedInputManager::Button::Back)) {
        suppressBackReleaseUntil_ = 0;
      }
      return true;
    }
    suppressBackReleaseUntil_ = 0;
  }

  if (input.wasReleased(MappedInputManager::Button::Back)) {
    closeMarginEditor();
    renderWithRefresh(HalDisplay::FAST_REFRESH);
    return true;
  }
  if (input.wasPressed(MappedInputManager::Button::Up)) {
    marginEditorSelected_ = (marginEditorSelected_ + 3) % 4;
    renderWithRefresh(HalDisplay::FAST_REFRESH);
    return true;
  }
  if (input.wasPressed(MappedInputManager::Button::Down)) {
    marginEditorSelected_ = (marginEditorSelected_ + 1) % 4;
    renderWithRefresh(HalDisplay::FAST_REFRESH);
    return true;
  }
  if (input.wasPressed(MappedInputManager::Button::Confirm)) {
    openNumberEditor(marginEditorSelected_);
    renderWithRefresh(HalDisplay::FAST_REFRESH);
    return true;
  }
  if (input.wasPressed(MappedInputManager::Button::Left)) {
    applyMarginChange(-1);
    renderWithRefresh(HalDisplay::FAST_REFRESH);
    return true;
  }
  if (input.wasPressed(MappedInputManager::Button::Right)) {
    applyMarginChange(1);
    renderWithRefresh(HalDisplay::FAST_REFRESH);
    return true;
  }
  return true;
}

#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || \
    FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_EEGO_A4 || FREEINK_DEVICE_METALIO_EINK4_PLUS
namespace {
int frontlightPercentFromTrack(const int x, const int left, const int width, const bool brightness) {
  const int clamped = std::max(left, std::min(left + width, x));
  const float fraction = static_cast<float>(clamped - left) / static_cast<float>(std::max(1, width));
  if (brightness) return frontlight_ui::percentFromFraction(fraction);
  return static_cast<int>(fraction * 100.0f + 0.5f);
}
}
#endif

void SettingsDrawer::drawFrontlightBar() {
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || \
    FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_EEGO_A4
  if (embedded_ || !frontlight.present()) return;

  const auto bar = frontlightBarBounds(renderer, drawerX, drawerY, drawerWidth, drawerHeight);
  const int barY = bar.y;
  renderer.rectangle.fill(bar.x, barY, bar.width, bar.height, false);
  renderer.line.render(bar.x, barY, bar.x + bar.width, barY, true);
  if (bar.landscape) renderer.line.render(bar.x + bar.width - 1, barY, bar.x + bar.width - 1, barY + bar.height - 1, true);
  if (bar.landscape) {
    renderer.line.render(bar.x, barY + bar.height - 1, bar.x + bar.width, barY + bar.height - 1, true);
  }
  if (bar.landscape) {
    const int titleFont = systemFontId();
    renderer.text.render(titleFont, bar.x + kFrontlightControlPadding,
                         bar.y + (bar.contentTop - renderer.text.getLineHeight(titleFont)) / 2,
                         "Light", true, EpdFontFamily::BOLD);
    renderer.line.render(bar.x, bar.y + bar.contentTop - 1, bar.x + bar.width,
                         bar.y + bar.contentTop - 1, true);
  }
#if FRONTLIGHT_ROWS > 1
  renderer.line.render(bar.x, barY + bar.contentTop + bar.rowHeight, bar.x + bar.width,
                       barY + bar.contentTop + bar.rowHeight, true, LineRender::Style::Dotted);
#endif

  for (int control = 0; control < FRONTLIGHT_ROWS; ++control) {
    const int rowTop = barY + bar.contentTop + control * bar.rowHeight;
    const int labelFont = bar.landscape ? systemFontId() : systemFontIdForPointSize(8);
    const int labelLine = renderer.text.getLineHeight(labelFont);
    const int sliderHeight = kFrontlightCaretSize;
    const int groupHeight = labelLine + 8 + sliderHeight;
    const int groupTop = rowTop + std::max(0, (bar.rowHeight - groupHeight) / 2);
    const int centerY = bar.landscape ? groupTop + labelLine + 8 + sliderHeight / 2
                                      : rowTop + bar.rowHeight / 2;
    const int iconX = bar.landscape ? bar.x + kFrontlightControlPadding
                                    : bar.x + kFrontlightControlPadding;
    const int iconY = centerY - kFrontlightIconSize / 2;
    const int trackLeft = frontlightTrackLeft(bar);
    const int trackRight = frontlightTrackRight(bar);
    const int trackWidth = std::max(1, trackRight - trackLeft);
    const int value = control == 0 ? frontlight.brightness()
                                   : control == 1 ? frontlight.colorTemperature()
                                                  : BackgroundAudio::instance().volumePercent();
    const float fraction = control == 0 ? frontlight_ui::fractionFromPercent(value)
                                       : static_cast<float>(value) / 100.0f;
    const int markerX = trackLeft + static_cast<int>(trackWidth * fraction + 0.5f);

    if (!bar.landscape && control == 0) {
      renderer.bitmap.icon(frontlight.brightness() > 0 ? LightOn : LightOff, iconX, iconY,
                           kFrontlightIconSize, kFrontlightIconSize);
    } else if (!bar.landscape && control == 1) {
      renderer.bitmap.icon(Temp, iconX, iconY, kFrontlightIconSize, kFrontlightIconSize);
    } else if (!bar.landscape && control == 2) {
      renderer.bitmap.icon(AudioFile, iconX, iconY, kFrontlightIconSize, kFrontlightIconSize);
    }
    if (bar.landscape) {
      const char* label = control == 0 ? "Brightness" : control == 1 ? "Warmth" : "Sound";
      renderer.text.render(labelFont, trackLeft,
                           groupTop, label, true,
                           EpdFontFamily::REGULAR);
    }
    renderer.bitmap.icon(LibraryFilterLeft, trackLeft - kFrontlightCaretGap - kFrontlightCaretSize,
                         centerY - kFrontlightCaretSize / 2, kFrontlightCaretSize, kFrontlightCaretSize);
    renderer.bitmap.icon(LibraryFilterRight, trackRight + kFrontlightCaretGap,
                         centerY - kFrontlightCaretSize / 2, kFrontlightCaretSize, kFrontlightCaretSize);
    constexpr int activeTrackHeight = kFrontlightTrackHeight * 2;
    constexpr int inactiveTrackHeight = kFrontlightTrackHeight;
    if (markerX > trackLeft) {
      renderer.rectangle.fill(trackLeft, centerY - activeTrackHeight / 2, markerX - trackLeft, activeTrackHeight,
                              static_cast<int>(GfxRenderer::FillTone::Ink), true);
    }
    if (markerX < trackRight) {
      renderer.rectangle.fill(markerX, centerY - inactiveTrackHeight / 2, trackRight - markerX,
                              inactiveTrackHeight, static_cast<int>(GfxRenderer::FillTone::Gray), true);
    }
    renderer.circle.render(markerX, centerY, kFrontlightKnobRadius, true);
    renderer.circle.render(markerX, centerY, kFrontlightKnobRadius - kFrontlightKnobBorder, false);
  }
#endif
}

bool SettingsDrawer::handleFrontlightInput(MappedInputManager& input, const uint32_t currentTime) {
#if INX_HAS_FRONTLIGHT || FREEINK_DEVICE_X4PRO || FREEINK_DEVICE_MURPHY_M4 || FREEINK_DEVICE_PICCO || \
    FREEINK_DEVICE_LILYGO || FREEINK_DEVICE_EEGO_A4
  if (embedded_ || !frontlight.present()) return false;

  const auto bar = frontlightBarBounds(renderer, drawerX, drawerY, drawerWidth, drawerHeight);
  const int barY = bar.y;
  const int barBottom = bar.y + bar.height;
  const auto applyPosition = [&](const int x) {
    const int trackLeft = frontlightTrackLeft(bar);
    const int trackRight = frontlightTrackRight(bar);
    const int value = frontlightPercentFromTrack(x, trackLeft, std::max(1, trackRight - trackLeft),
                                                 frontlightDragControl_ == 0);
    if (frontlightDragControl_ == 0) {
      if (value == frontlight.brightness()) return false;
      frontlight.setBrightness(static_cast<uint8_t>(value));
    } else if (frontlightDragControl_ == 1) {
      if (value == frontlight.colorTemperature()) return false;
      frontlight.setColorTemperature(static_cast<uint8_t>(value));
    } else {
      if (value == BackgroundAudio::instance().volumePercent()) return false;
      BackgroundAudio::instance().setVolumePercent(static_cast<uint8_t>(value));
    }
    frontlightDragChanged_ = true;
    return true;
  };
  const auto renderChange = [&](const bool changed) {
    if (!changed) return;
    lastInputTime = currentTime;
  };
  const auto commit = [&]() {
    const bool wasDragging = frontlightDragging_;
    const bool changed = frontlightDragChanged_;
    const bool volumeChanged = changed && frontlightDragControl_ == 2;
    frontlightDragging_ = false;
    frontlightDragChanged_ = false;
    frontlightCaretPressed_ = false;
    if (changed && frontlightDragControl_ < 2) frontlight_ui::persist();
    if (wasDragging && changed) renderWithRefresh(HalDisplay::FAST_REFRESH);
    if (volumeChanged) BackgroundAudio::instance().showVolumeOverlay();
  };

  if (frontlightCaretPressed_) {
    if (input.isTouchPressed()) return true;
    commit();
    return true;
  }

  if (frontlightDragging_) {
    if (input.isTouchPressed()) {
      float nx = 0.0f;
      float ny = 0.0f;
      if (input.isTouchHeldInScreen(renderer, nx, ny)) {
        renderChange(applyPosition(static_cast<int>(nx * renderer.getScreenWidth())));
      }
      return true;
    }
    commit();
    return true;
  }

  float nx = 0.0f;
  float ny = 0.0f;
  if (input.wasTouchPressedInScreen(renderer, nx, ny)) {
    const int x = static_cast<int>(nx * renderer.getScreenWidth());
    const int y = static_cast<int>(ny * renderer.getScreenHeight());
    if (x >= bar.x && x < bar.x + bar.width && y >= barY && y < barBottom) {
#if FRONTLIGHT_ROWS > 1
      frontlightDragControl_ = std::min<uint8_t>(FRONTLIGHT_ROWS - 1,
          static_cast<uint8_t>((y - barY - bar.contentTop) / std::max(1, bar.rowHeight)));
#else
      frontlightDragControl_ = 0;
#endif
      const int labelFont = bar.landscape ? systemFontId() : systemFontIdForPointSize(8);
      const int rowTop = barY + bar.contentTop + frontlightDragControl_ * bar.rowHeight;
      const int groupTop = rowTop + std::max(0, (bar.rowHeight -
                                                  (renderer.text.getLineHeight(labelFont) + 8 +
                                                   kFrontlightCaretSize)) / 2);
      const int centerY = bar.landscape ? groupTop + renderer.text.getLineHeight(labelFont) + 8 +
                                             kFrontlightCaretSize / 2
                                        : rowTop + bar.rowHeight / 2;
      const int iconX = bar.x + kFrontlightControlPadding;
      const int iconY = centerY - kFrontlightIconSize / 2;
      const int trackLeft = frontlightTrackLeft(bar);
      const int trackRight = frontlightTrackRight(bar);
      const bool onIcon = !bar.landscape && x >= iconX && x < iconX + kFrontlightIconSize &&
                          y >= iconY && y < iconY + kFrontlightIconSize;




      const bool leftArrow = x >= (bar.landscape ? bar.x + kFrontlightControlPadding
                                                 : iconX + kFrontlightIconSize) &&
                             x < trackLeft - kFrontlightCaretGap / 2;
      const bool rightArrow = x > trackRight + kFrontlightCaretGap / 2;
      if (frontlightDragControl_ == 0 && onIcon) {
        if (frontlight.brightness() > 0) {
          frontlight.off();
        } else {
          frontlight.on();
        }
        frontlightCaretPressed_ = true;
        frontlightDragChanged_ = true;
        lastInputTime = currentTime;
        renderWithRefresh(HalDisplay::FAST_REFRESH);
        return true;
      }
      if (leftArrow || rightArrow) {
        const bool increase = rightArrow;
        const int current = frontlightDragControl_ == 0 ? frontlight.brightness()
                           : frontlightDragControl_ == 1 ? frontlight.colorTemperature()
                                                         : BackgroundAudio::instance().volumePercent();
        const int next = frontlightDragControl_ == 0 ? frontlight_ui::stepBrightness(current, increase)
                           : frontlight_ui::stepPercent(current, increase);
        if (frontlightDragControl_ == 0) {
          frontlight.setBrightness(static_cast<uint8_t>(next));
        } else if (frontlightDragControl_ == 1) {
          frontlight.setColorTemperature(static_cast<uint8_t>(next));
        } else {
          BackgroundAudio::instance().setVolumePercent(static_cast<uint8_t>(next));
          BackgroundAudio::instance().showVolumeOverlay();
        }
        frontlightCaretPressed_ = true;
        frontlightDragChanged_ = true;
        lastInputTime = currentTime;
        renderWithRefresh(HalDisplay::FAST_REFRESH);
        return true;
      }

      frontlightDragging_ = true;
      frontlightDragChanged_ = false;
      renderChange(applyPosition(x));
      return true;
    }
  }
  return false;
#else
  (void)input;
  (void)currentTime;
  return false;
#endif
}

void SettingsDrawer::drawMenuItemRow(int visibleRow, int menuIndex) {
  if (menuIndex < 0 || menuIndex >= static_cast<int>(menuItems.size())) {
    return;
  }

  const int startY = drawerY + drawerListTop(embedded_);
  const int itemY = startY + (visibleRow * itemHeight);
  const auto& entry = menuItems[static_cast<size_t>(menuIndex)];
  const bool isSelected = false;
  const bool isLastMenuItem = menuIndex + 1 >= static_cast<int>(menuItems.size());

  renderer.rectangle.fill(
      drawerX, itemY, drawerWidth, itemHeight,
      isSelected ? static_cast<int>(GfxRenderer::FillTone::Ink) : static_cast<int>(GfxRenderer::FillTone::Paper));

  if (entry.item == MenuItem::Separator || entry.item == MenuItem::StatusBarSeparator ||
      entry.item == MenuItem::StatusBarFullSeparator) {
    const int textX = drawerX + 15;
    const int textY = itemY + (itemHeight - renderer.text.getLineHeight(systemFontId())) / 2;
    const char* translatedName = LanguageManager::translateText(entry.name ? entry.name : "");
    const std::string shownName = renderer.text.truncate(systemFontId(), translatedName ? translatedName : "",
                                                         std::max(8, drawerWidth - 55), EpdFontFamily::REGULAR);
    renderer.text.render(systemFontId(), textX, textY, shownName.c_str(), isSelected ? 0 : 1);

    const char* indicator = LanguageManager::translateText(entry.getValueText(settings));
    if (indicator && indicator[0] != '\0') {
      const int indicatorW = renderer.text.getWidth(systemFontId(), indicator);
      renderer.text.render(systemFontId(), drawerX + drawerWidth - indicatorW - 30, textY, indicator,
                           isSelected ? 0 : 1, EpdFontFamily::BOLD);
    }

    if (!isLastMenuItem) {
      renderer.line.render(drawerX, itemY + itemHeight - 1, drawerX + drawerWidth, itemY + itemHeight - 1, true,
                           LineRender::Style::Dotted);
    }
    return;
  }

  const int textX = drawerX + 23;
  const int textY = itemY + (itemHeight - renderer.text.getLineHeight(systemFontId())) / 2;
  const char* translatedName = LanguageManager::translateText(entry.name ? entry.name : "");
  const char* rawValue = entry.getValueText(settings);
  const char* translatedValue = LanguageManager::translateText(rawValue ? rawValue : "");

  const int valueColumnRight = drawerX + drawerWidth - 24;
  const bool checkboxEntry = entry.item == MenuItem::ExtraParagraphSpacing ||
                             entry.item == MenuItem::ParagraphCssIndent || entry.item == MenuItem::Hyphenation ||
                             entry.item == MenuItem::BionicReading || entry.item == MenuItem::DarkMode ||
                             entry.item == MenuItem::AntiAliasing;
  const bool valueStepper = entry.item == MenuItem::FontSize || entry.item == MenuItem::FontWeight ||
                            entry.item == MenuItem::LineHeight ||
                            entry.item == MenuItem::TextSpace;
  const int valueAreaLeft = checkboxEntry
                                ? valueColumnRight - Toggle::width
                                : (valueStepper
                                       ? settingsStepperValueAreaLeft(renderer, drawerX, drawerWidth, valueColumnRight,
                                                                      translatedName, translatedValue)
                                       : settingsValueAreaLeft(renderer, drawerX, drawerWidth, valueColumnRight,
                                                                translatedName));
  const int labelMaxWidth = std::max(8, valueAreaLeft - 20 - textX);
  const std::string shownName = renderer.text.truncate(systemFontId(), translatedName ? translatedName : "",
                                                       labelMaxWidth, EpdFontFamily::REGULAR);
  renderer.text.render(systemFontId(), textX, textY, shownName.c_str(), isSelected ? 0 : 1);
  const int labelRight = textX + renderer.text.getWidth(systemFontId(), shownName.c_str(), EpdFontFamily::REGULAR);
  if (entry.item == MenuItem::Margins) {
    constexpr int kIconSize = 30;
    renderer.bitmap.icon(LibraryFilterRight, valueColumnRight - kIconSize, itemY + (itemHeight - kIconSize) / 2, kIconSize,
                         kIconSize);
  } else if (isDropdownItem(entry.item)) {
    drawSettingsDropdown(renderer, valueAreaLeft, valueColumnRight, itemY, itemHeight, translatedValue);
  } else if ((entry.item == MenuItem::LineHeight || entry.item == MenuItem::TextSpace)) {
    renderer.text.render(systemFontId(), valueColumnRight - 42 - renderer.text.getWidth(systemFontId(), translatedValue),
                         textY, translatedValue, true);
    renderer.bitmap.icon(LibraryFilterRight, valueColumnRight - 30, itemY + (itemHeight - 30) / 2, 30, 30);
  } else if (valueStepper) {
    drawValueStepper(renderer, translatedValue, valueAreaLeft, valueColumnRight, itemY, itemHeight);
  } else if (entry.item == MenuItem::Alignment) {
    int alignment = settings.paragraphAlignment;
    if (alignment < 0 || alignment > 4) alignment = 0;
    drawJustificationSegments(renderer, valueAreaLeft, valueColumnRight, itemY, itemHeight, alignment);
  } else {
    bool checkbox = checkboxEntry;
    bool checked = false;
    switch (entry.item) {
      case MenuItem::ExtraParagraphSpacing:
        checkbox = true;
        checked = settings.extraParagraphSpacing != 0;
        break;
      case MenuItem::ParagraphCssIndent:
        checkbox = true;
        checked = settings.paragraphCssIndentEnabled != 0;
        break;
      case MenuItem::Hyphenation:
        checkbox = true;
        checked = settings.hyphenationEnabled != 0;
        break;
      case MenuItem::BionicReading:
        checkbox = true;
        checked = settings.bionicReadingEnabled != 0;
        break;
      case MenuItem::DarkMode:
        checkbox = true;
        checked = settings.darkMode != 0;
        break;
      case MenuItem::AntiAliasing:
        checkbox = true;
        checked = settings.textAntiAliasing != 0;
        break;
      case MenuItem::ChapterSkip:
        checkbox = false;
        break;
      default:
        break;
    }
    if (checkbox) {
      ReaderFontSettingsDraw::drawToggleCheckbox(renderer, valueColumnRight, itemY, itemHeight, isSelected, checked);
    } else {
      const char* val = translatedValue;
      if (val && val[0] != '\0') {
        const int maxValueWidth = std::max(8, valueColumnRight - labelRight - 20);
        const std::string shown = renderer.text.truncate(systemFontId(), val, maxValueWidth);
        const int valW = renderer.text.getWidth(systemFontId(), shown.c_str());
        renderer.text.render(systemFontId(), valueColumnRight - valW, textY, shown.c_str(), isSelected ? 0 : 1);
      }
    }
  }

  if (!isLastMenuItem) {
    renderer.line.render(drawerX, itemY + itemHeight - 1, drawerX + drawerWidth, itemY + itemHeight - 1, true,
                         LineRender::Style::Dotted);
  }
}

bool SettingsDrawer::isDropdownItem(const MenuItem item) const {
  switch (item) {
    case MenuItem::FontFamily:
      return true;
    case MenuItem::FontSize:
      return true;
    case MenuItem::PresetPicker:
    case MenuItem::ReadingOrientation:
    case MenuItem::PageAutoTurn:
    case MenuItem::ReadingGuideLines:
    case MenuItem::StatusBarLeft:
    case MenuItem::StatusBarMiddle:
    case MenuItem::StatusBarRight:
    case MenuItem::StatusBarFullStyle:
      return true;
    default:
      return false;
  }
}

bool SettingsDrawer::selectorOpensUpward() const {
  return embedded_ && selectorMenuIndex_ >= 0 && selectorMenuIndex_ < static_cast<int>(menuItems.size()) &&
         menuItems[static_cast<size_t>(selectorMenuIndex_)].item == MenuItem::StatusBarFullStyle;
}

void SettingsDrawer::openSelector(const int menuIndex) {
  if (menuIndex < 0 || menuIndex >= static_cast<int>(menuItems.size()) ||
      !isDropdownItem(menuItems[static_cast<size_t>(menuIndex)].item)) {
    return;
  }

  closeSelector();
  selectorOptions_.clear();
  const MenuItem item = menuItems[static_cast<size_t>(menuIndex)].item;
  int current = 0;
  if (item == MenuItem::FontFamily) {
    selectorOptions_ = FontManager::readerFontFamilyEnumLabels();
    current = settings.fontFamily;
  } else if (item == MenuItem::FontSize) {
    if (FontManager::isOutlineFontFamilySlot(settings.fontFamily)) {
      for (int pointSize = FontManager::OUTLINE_FONT_MIN_POINT_SIZE;
           pointSize <= FontManager::OUTLINE_FONT_MAX_POINT_SIZE; ++pointSize) {
        selectorOptions_.emplace_back(std::to_string(pointSize) + " pt");
      }
      current = static_cast<int>(settings.fontSize) - FontManager::OUTLINE_FONT_MIN_POINT_SIZE;
    } else {
      selectorOptions_ = {"Extra Small", "Small", "Medium", "Large", "X Large"};
      current = settings.fontSize < SystemSetting::FONT_SIZE_COUNT ? settings.fontSize : SystemSetting::SMALL;
    }
  } else if (item == MenuItem::PresetPicker) {
    const int count = READER_PRESETS.count();
    selectorOptions_.reserve(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) {
      selectorOptions_.emplace_back(READER_PRESETS.nameOf(i));
    }
    current = settings.readerPresetIndex == BookSettings::kNoReaderPreset ? 0 : settings.readerPresetIndex;
  } else if (item == MenuItem::ReadingOrientation) {
    selectorOptions_ = {"Portrait", "Landscape CW", "Inverted", "Landscape CCW"};
    current = settings.orientation;
  } else if (item == MenuItem::PageAutoTurn) {
    selectorOptions_.push_back("Off");
    for (int seconds = 10; seconds <= 180; seconds += 10) {
      selectorOptions_.push_back(std::to_string(seconds) + " sec");
    }
    current = settings.pageAutoTurnSeconds / 10;
  } else if (item == MenuItem::ReadingGuideLines) {
    selectorOptions_ = {"Off", "Grid", "Notebook"};
    current = settings.readingGuideLinesEnabled;
  } else if (item == MenuItem::StatusBarLeft || item == MenuItem::StatusBarMiddle || item == MenuItem::StatusBarRight) {
    for (int i = 0; i < static_cast<int>(StatusBarItem::STATUS_BAR_ITEM_COUNT); ++i) {
      selectorOptions_.emplace_back(statusBarItemName(static_cast<StatusBarItem>(i)));
    }
    if (item == MenuItem::StatusBarLeft) {
      current = static_cast<int>(settings.statusBarLeft.item);
    } else if (item == MenuItem::StatusBarMiddle) {
      current = static_cast<int>(settings.statusBarMiddle.item);
    } else {
      current = static_cast<int>(settings.statusBarRight.item);
    }
  } else if (item == MenuItem::StatusBarFullStyle) {
    for (int i = 0; i < StatusBar::kFullBarStyleCount; ++i) {
      selectorOptions_.emplace_back(statusBarItemName(StatusBar::kFullBarStyles[i]));
      if (StatusBar::kFullBarStyles[i] == static_cast<StatusBarItem>(settings.statusBarFullStyle)) {
        current = i;
      }
    }
  }

  if (selectorOptions_.empty()) return;
  selectorMenuIndex_ = menuIndex;
  selectorSelected_ = std::max(0, std::min(current, static_cast<int>(selectorOptions_.size()) - 1));
  selectorGroup_ = selectedGroup_;
  const int contentHeight = std::max(1, drawerHeight - drawerListTop(embedded_));
  const int visibleRows = std::max(1, (contentHeight - itemHeight) / itemHeight);
  selectorScroll_ = std::max(0, selectorSelected_ - (visibleRows - 1));
  selectorOpen_ = true;
  captureSelectorFrame();
}

void SettingsDrawer::closeSelector() {
  restoreSelectorFrame();
  selectorOpen_ = false;
  selectorMenuIndex_ = -1;
  selectorSelected_ = 0;
  selectorScroll_ = 0;
  selectorOptions_.clear();
}

void SettingsDrawer::captureSelectorFrame() {
  if (!selectorOpen_ || selectorOptions_.empty()) return;

  clearSelectorFrame();
  selectorFrameRestored_ = false;
  renderer.syncWriteBufferFromActive();
  const size_t size = renderer.getBufferSize();
  uint8_t* frame = renderer.getFrameBuffer();
  if (size == 0 || !frame) return;

  selectorFrame_ = allocateSelectorFrame(size);
  if (!selectorFrame_) return;
  std::memcpy(selectorFrame_, frame, size);
  selectorFrameSize_ = size;
}

void SettingsDrawer::restoreSelectorFrame() {
  if (selectorFrame_ && selectorFrameSize_ == renderer.getBufferSize()) {
    if (uint8_t* frame = renderer.getFrameBuffer()) {
      std::memcpy(frame, selectorFrame_, selectorFrameSize_);
      selectorFrameRestored_ = true;
    }
  }
  clearSelectorFrame();
}

void SettingsDrawer::clearSelectorFrame() {
  freeSelectorFrame(selectorFrame_);
  selectorFrame_ = nullptr;
  selectorFrameSize_ = 0;
}

void SettingsDrawer::commitSelectorSelection() {
  if (!selectorOpen_ || selectorMenuIndex_ < 0 || selectorMenuIndex_ >= static_cast<int>(menuItems.size()) ||
      selectorSelected_ < 0 || selectorSelected_ >= static_cast<int>(selectorOptions_.size())) {
    closeSelector();
    return;
  }

  const MenuItem item = menuItems[static_cast<size_t>(selectorMenuIndex_)].item;
  if (item == MenuItem::FontFamily) {
    setFontFamily(settings, static_cast<uint8_t>(selectorSelected_));
    FontManager::clampReaderFontFamilySlot(settings.fontFamily);
    settings.markCustomSettings();
    settingsUpdated = true;
  } else if (item == MenuItem::FontSize) {
    if (FontManager::isOutlineFontFamilySlot(settings.fontFamily)) {
      settings.fontSize = static_cast<uint8_t>(FontManager::OUTLINE_FONT_MIN_POINT_SIZE + selectorSelected_);
    } else {
      settings.fontSize = static_cast<uint8_t>(selectorSelected_);
    }
    settings.markCustomSettings();
    settingsUpdated = true;
  } else if (item == MenuItem::PresetPicker) {
    READER_PRESETS.applyToBook(selectorSelected_, settings);
    settingsUpdated = true;
    setupMenu();
  } else if (item == MenuItem::ReadingOrientation) {
    settings.orientation = static_cast<uint8_t>(selectorSelected_);
    settings.markCustomSettings();
  } else if (item == MenuItem::PageAutoTurn) {
    settings.pageAutoTurnSeconds = static_cast<uint8_t>(selectorSelected_ * 10);
    settings.markCustomSettings();
  } else if (item == MenuItem::ReadingGuideLines) {
    settings.readingGuideLinesEnabled = static_cast<uint8_t>(selectorSelected_);
    settings.markCustomSettings();
    settingsUpdated = true;
  } else if (item == MenuItem::StatusBarLeft) {
    settings.statusBarLeft.item = static_cast<StatusBarItem>(selectorSelected_);
    settings.markCustomSettings();
    settingsUpdated = true;
  } else if (item == MenuItem::StatusBarMiddle) {
    settings.statusBarMiddle.item = static_cast<StatusBarItem>(selectorSelected_);
    settings.markCustomSettings();
    settingsUpdated = true;
  } else if (item == MenuItem::StatusBarRight) {
    settings.statusBarRight.item = static_cast<StatusBarItem>(selectorSelected_);
    settings.markCustomSettings();
    settingsUpdated = true;
  } else if (item == MenuItem::StatusBarFullStyle) {
    settings.statusBarFullStyle = static_cast<uint8_t>(StatusBar::kFullBarStyles[selectorSelected_]);
    settings.markCustomSettings();
    settingsUpdated = true;
  }


  if (onSettingsChanged) onSettingsChanged();
}

void SettingsDrawer::drawSelectorPopup() {
  if (!selectorOpen_ || selectorGroup_ != selectedGroup_ || selectorOptions_.empty() || selectorMenuIndex_ < 0 ||
      selectorMenuIndex_ >= static_cast<int>(menuItems.size())) {
    return;
  }

  const int startY = drawerY + drawerListTop(embedded_);
  const int contentHeight = std::max(1, drawerHeight - drawerListTop(embedded_));
  const int visibleRows = std::max(1, (contentHeight - itemHeight) / itemHeight);
  const int optionRows = std::min(visibleRows, static_cast<int>(selectorOptions_.size()));
  const int backY = drawerY + drawerHeight - itemHeight;
  constexpr int selectionCheckSize = 40;
  constexpr int selectionCheckRightInset = 20;
  const int selectionCheckX = drawerX + drawerWidth - selectionCheckRightInset - selectionCheckSize;

  renderer.rectangle.fill(drawerX, startY, drawerWidth, contentHeight, false);
  for (int i = 0; i < optionRows; ++i) {
    const int optionIndex = selectorScroll_ + i;
    const int rowY = startY + i * itemHeight;
    if (optionIndex < static_cast<int>(selectorOptions_.size())) {
      const int textY = rowY + (itemHeight - renderer.text.getLineHeight(systemFontId())) / 2;
      const int textRight = selectionCheckX - 20;
      const std::string shown = renderer.text.truncate(systemFontId(),
                                                        selectorOptions_[static_cast<size_t>(optionIndex)].c_str(),
                                                        std::max(1, textRight - (drawerX + 23)));
      renderer.text.render(systemFontId(), drawerX + 23, textY, shown.c_str(), true);
      if (optionIndex == selectorSelected_) {
        renderer.bitmap.icon(Check, selectionCheckX, rowY + (itemHeight - selectionCheckSize) / 2,
                             selectionCheckSize, selectionCheckSize);
      }
    }
    if (i + 1 < optionRows) {
      renderer.line.render(drawerX + 20, rowY + itemHeight - 1, drawerX + drawerWidth - 20,
                           rowY + itemHeight - 1, true,
                           LineRender::Style::Dotted);
    }
  }

  if (static_cast<int>(selectorOptions_.size()) > visibleRows) {
    const int trackX = drawerX + drawerWidth - 8;
    const int trackY = startY + 2;
    const int trackHeight = std::max(1, visibleRows * itemHeight - 5);
    const int totalOptions = static_cast<int>(selectorOptions_.size());
    const int thumbHeight = std::max(8, trackHeight * visibleRows / totalOptions);
    const int scrollRange = std::max(1, totalOptions - visibleRows);
    const int thumbRange = std::max(0, trackHeight - thumbHeight);
    const int thumbY = trackY + thumbRange * selectorScroll_ / scrollRange;
    renderer.rectangle.fill(trackX, thumbY, 2, thumbHeight, true);
  }

  renderer.line.render(drawerX, backY, drawerX + drawerWidth, backY, true, LineRender::Style::Dotted);
  constexpr int iconSize = 30;
  constexpr int gap = 8;
  const int textWidth = renderer.text.getWidth(systemFontId(), "Back", EpdFontFamily::REGULAR);
  const int iconX = drawerX + drawerWidth - UiLayout::PAGE_INSET - iconSize - gap - textWidth;
  const int textY = backY + (itemHeight - renderer.text.getLineHeight(systemFontId())) / 2;
  renderer.bitmap.icon(LibraryFilterLeft, iconX, backY + (itemHeight - iconSize) / 2, iconSize, iconSize);
  renderer.text.render(systemFontId(), iconX + iconSize + gap, textY, "Back", true);
}

bool SettingsDrawer::handleSelectorInput(MappedInputManager& input) {
  if (!selectorOpen_) return false;
  if (selectorGroup_ != selectedGroup_ || selectorMenuIndex_ < 0 ||
      selectorMenuIndex_ >= static_cast<int>(menuItems.size()) || selectorOptions_.empty()) {
    closeSelector();
    renderWithRefresh(HalDisplay::FAST_REFRESH);
    return true;
  }

  const int screenW = renderer.getScreenWidth();
  const int screenH = renderer.getScreenHeight();
  const int startY = drawerY + drawerListTop(embedded_);
  const int contentHeight = std::max(1, drawerHeight - drawerListTop(embedded_));
  const int visibleRows = std::max(1, (contentHeight - itemHeight) / itemHeight);
  const int backY = drawerY + drawerHeight - itemHeight;

  if (input.wasTouchSwipeUpForRenderer(renderer) || input.wasTouchSwipeDownForRenderer(renderer)) {
    const int maxScroll = std::max(0, static_cast<int>(selectorOptions_.size()) - visibleRows);
    const int page = std::max(1, visibleRows);
    if (input.wasTouchSwipeUpForRenderer(renderer)) {
      selectorScroll_ = std::min(selectorScroll_ + page, maxScroll);
    } else {
      selectorScroll_ = std::max(0, selectorScroll_ - page);
    }
    renderWithRefresh(HalDisplay::FAST_REFRESH);
    return true;
  }

  float tapNx = 0.0f;
  float tapNy = 0.0f;
  if (input.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
    const int tapX = static_cast<int>(tapNx * screenW);
    const int tapY = static_cast<int>(tapNy * screenH);
    const int optionY = tapY - startY;
    if (tapX >= drawerX && tapX < drawerX + drawerWidth && optionY >= 0 && optionY < visibleRows * itemHeight) {
      const int optionIndex = selectorScroll_ + optionY / itemHeight;
      if (optionIndex >= 0 && optionIndex < static_cast<int>(selectorOptions_.size())) {
        selectorSelected_ = optionIndex;
        commitSelectorSelection();
        renderWithRefresh(HalDisplay::FAST_REFRESH);
        return true;
      }
    }

    if (tapX >= drawerX && tapX < drawerX + drawerWidth && tapY >= backY && tapY < drawerY + drawerHeight) {
      closeSelector();
      renderWithRefresh(HalDisplay::FAST_REFRESH);
      return true;
    }

    const int listTop = drawerY + drawerListTop(embedded_);
    if (tapX >= drawerX && tapX < drawerX + drawerWidth && tapY >= drawerY && tapY < listTop) {
      static constexpr GroupType tabs[] = {
          GroupType::FONT,
          GroupType::LAYOUT,
          GroupType::STATUS_BAR,
          GroupType::CONTROLS,
      };
      const int tabWidth = std::max(1, drawerWidth / static_cast<int>(sizeof(tabs) / sizeof(tabs[0])));
      const int tab = std::min(static_cast<int>(sizeof(tabs) / sizeof(tabs[0])) - 1,
                               std::max(0, (tapX - drawerX) / tabWidth));
      closeSelector();
      selectGroup(tabs[tab]);
      renderWithRefresh(HalDisplay::FAST_REFRESH);
      return true;
    }

    closeSelector();
    renderWithRefresh(HalDisplay::FAST_REFRESH);
    return true;
  }

  if (input.wasReleased(MappedInputManager::Button::Back)) {
    closeSelector();
    renderWithRefresh(HalDisplay::FAST_REFRESH);
    return true;
  }
  if (input.wasPressed(MappedInputManager::Button::Up) || input.wasPressed(MappedInputManager::Button::Down)) {
    const int count = static_cast<int>(selectorOptions_.size());
    const int direction = input.wasPressed(MappedInputManager::Button::Up) ? -1 : 1;
    selectorSelected_ = (selectorSelected_ + direction + count) % count;
    if (selectorSelected_ < selectorScroll_) selectorScroll_ = selectorSelected_;
    if (selectorSelected_ >= selectorScroll_ + visibleRows) {
      selectorScroll_ = selectorSelected_ - visibleRows + 1;
    }
    renderWithRefresh(HalDisplay::FAST_REFRESH);
    return true;
  }
  if (input.wasPressed(MappedInputManager::Button::Confirm)) {
    commitSelectorSelection();
    renderWithRefresh(HalDisplay::FAST_REFRESH);
    return true;
  }
  return true;
}

/**
 * @brief Draws a scroll indicator when content exceeds visible area
 */
void SettingsDrawer::drawScrollIndicator() {
  int totalItems = static_cast<int>(menuItems.size());
  if (totalItems <= itemsPerPage) return;

  int startY = drawerY + drawerListTop(embedded_);
  int listHeight = itemsPerPage * itemHeight;
  int thumbH = (itemsPerPage * listHeight) / totalItems;
  int thumbY = startY + (scrollOffset * listHeight) / totalItems;

  renderer.rectangle.fill(drawerX + drawerWidth - 4, thumbY, 2, thumbH, true);
}

void SettingsDrawer::clearScrollIndicatorArea() {
  const int startY = drawerY + drawerListTop(embedded_);
  const int listHeight = itemsPerPage * itemHeight;
  renderer.rectangle.fill(drawerX + drawerWidth - 5, startY, 4, listHeight, false);
}

void SettingsDrawer::refreshSelectionRows(int previousIndex, bool redrawScrollIndicator) {
  (void)previousIndex;
  (void)redrawScrollIndicator;
  if (!visible) {
    return;
  }

  renderWithRefresh(HalDisplay::FAST_REFRESH);
}

/**
 * @brief Toggles expansion state of a settings group
 * @param group The group to toggle
 */
void SettingsDrawer::toggleGroup(GroupType group) {
  groupExpanded_[groupIndex(group)] = !groupExpanded_[groupIndex(group)];
  setupMenu();

  for (size_t i = 0; i < menuItems.size(); i++) {
    if (menuItems[i].group == group &&
        (menuItems[i].item == MenuItem::Separator || menuItems[i].item == MenuItem::StatusBarSeparator ||
         menuItems[i].item == MenuItem::StatusBarFullSeparator)) {
      selectedIndex = static_cast<int>(i);
      if (selectedIndex < scrollOffset) {
        scrollOffset = selectedIndex;
      } else if (selectedIndex >= scrollOffset + itemsPerPage) {
        scrollOffset = selectedIndex - itemsPerPage + 1;
      }
      break;
    }
  }
}

void SettingsDrawer::selectGroup(const GroupType group) {
  if (selectedGroup_ == group) {
    return;
  }
  selectedGroup_ = group;
  selectedIndex = -1;
  scrollOffset = 0;
  closeSelector();
  setupMenu();
}

/**
 * @brief Handles input for the settings drawer
 * @param input Reference to the input manager
 */
void SettingsDrawer::handleInput(MappedInputManager& input) {
  if (!visible) return;

  uint32_t currentTime = xTaskGetTickCount();
  if (landscapeDrawer(renderer) && handleFrontlightInput(input, currentTime)) return;
  if (numberEditorTarget_ >= 0) {
    handleNumberEditorInput(input);
    lastInputTime = currentTime;
    return;
  }
  if (selectorOpen_) {
    handleSelectorInput(input);
    lastInputTime = currentTime;
    return;
  }

  if (!landscapeDrawer(renderer) && handleFrontlightInput(input, currentTime)) {
    return;
  }

  if (marginEditorOpen_) {
    bool dispatchToDrawer = false;
    if (input.hasTouch()) {
      float tapNx = 0.0f;
      float tapNy = 0.0f;
      if (input.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
        const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
        const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
        const int editorTop = drawerY + drawerListTop(embedded_);
        const int editorBottom = drawerY + drawerHeight;
        const bool insideEditor = tapX >= drawerX && tapX < drawerX + drawerWidth && tapY >= editorTop &&
                                  tapY < editorBottom;


        input.restoreTouchTapInScreen(renderer, tapNx, tapNy);
        if (!insideEditor) {
          closeMarginEditor();


          lastInputTime = 0;
          dispatchToDrawer = true;
        }
      }
    }
    if (!dispatchToDrawer) {
      handleMarginEditorInput(input);
      lastInputTime = currentTime;
      return;
    }
  }




  if (!embedded_ && input.hasTouch()) {
    float swipeStartNx = 0.0f;
    float swipeStartNy = 0.0f;
    if (input.wasTouchSwipeUpInScreen(renderer, swipeStartNx, swipeStartNy) && swipeStartNy >= 0.85f) {
      hide();
      lastInputTime = currentTime;
      return;
    }
  }




  const TickType_t inputDebounce = embedded_ ? pdMS_TO_TICKS(40) : pdMS_TO_TICKS(150);
  if (currentTime - lastInputTime < inputDebounce) {
    return;
  }

  bool needRedraw = false;

  if (input.hasTouch()) {
    if (input.wasTouchSwipeUpForRenderer(renderer) || input.wasTouchSwipeDownForRenderer(renderer)) {
      const int totalItems = static_cast<int>(menuItems.size());
      const int maxScroll = std::max(0, totalItems - itemsPerPage);
      const int page = std::max(1, itemsPerPage);
      if (input.wasTouchSwipeUpForRenderer(renderer)) {
        scrollOffset = std::min(scrollOffset + page, maxScroll);
      } else {
        scrollOffset = std::max(scrollOffset - page, 0);
      }
      selectedIndex = -1;
      lastInputTime = currentTime;
      renderWithRefresh(HalDisplay::FAST_REFRESH);
      return;
    }

    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (input.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
      const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
      const bool insideDrawer = tapX >= drawerX && tapX < drawerX + drawerWidth && tapY >= drawerY &&
                                tapY < drawerY + drawerHeight;

      if (!insideDrawer) {
        if (!embedded_) {
          hide();
          lastInputTime = currentTime;
        }
        return;
      }

      const int listStartY = drawerY + drawerListTop(embedded_);
      if (tapY >= drawerY && tapY < listStartY) {
        static constexpr GroupType tabs[] = {
            GroupType::FONT,
            GroupType::LAYOUT,
            GroupType::STATUS_BAR,
            GroupType::CONTROLS,
        };
        const int count = static_cast<int>(sizeof(tabs) / sizeof(tabs[0]));
        const int tabCount = embedded_ ? count : count + 2;
        const int tabWidth = std::max(1, drawerWidth / tabCount);
        const int tab = std::min(tabCount - 1, std::max(0, (tapX - drawerX) / tabWidth));
        if (!embedded_ && tab == count) {
          touchEnabled_ = !touchEnabled_;
          if (onTouchEnabledChanged_) {
            onTouchEnabledChanged_(touchEnabled_);
          }
          lastInputTime = currentTime;
          renderWithRefresh(HalDisplay::FAST_REFRESH);
          return;
        }
        if (!embedded_ && tab == count + 1) {
          settings.orientation = settings.orientation == SystemSetting::LANDSCAPE_CCW
                                     ? SystemSetting::PORTRAIT
                                     : SystemSetting::LANDSCAPE_CCW;
          settings.markCustomSettings();
          settingsUpdated = true;
          hide();
          lastInputTime = currentTime;
          return;
        }
        selectGroup(tabs[tab]);
        lastInputTime = currentTime;
        renderWithRefresh(HalDisplay::FAST_REFRESH);
        return;
      }
      const int visibleRow = (tapY - listStartY) / itemHeight;
      const int tappedIndex = scrollOffset + visibleRow;
      if (tapY >= listStartY && visibleRow >= 0 && visibleRow < itemsPerPage && tappedIndex >= 0 &&
          tappedIndex < static_cast<int>(menuItems.size())) {
        const int previousIndex = selectedIndex;
        selectedIndex = tappedIndex;
        const auto selectedItem = menuItems[static_cast<size_t>(selectedIndex)].item;
        if (selectedItem == MenuItem::Separator || selectedItem == MenuItem::StatusBarSeparator ||
            selectedItem == MenuItem::StatusBarFullSeparator) {
          toggleGroup(menuItems[static_cast<size_t>(selectedIndex)].group);
          lastInputTime = currentTime;
          renderWithRefresh(HalDisplay::FAST_REFRESH);
        } else if (isDropdownItem(selectedItem)) {
          openSelector(selectedIndex);
          lastInputTime = currentTime;
          renderWithRefresh(HalDisplay::FAST_REFRESH);
        } else if ((selectedItem == MenuItem::LineHeight || selectedItem == MenuItem::TextSpace)) {
          openNumberEditor(selectedItem == MenuItem::LineHeight ? 4 : 5);
          lastInputTime = currentTime;
          renderWithRefresh(HalDisplay::FAST_REFRESH);
        } else if (selectedItem == MenuItem::Margins) {
          openMarginEditor();
          lastInputTime = currentTime;
          renderWithRefresh(HalDisplay::FAST_REFRESH);
        } else {
          bool appliedTouchPosition = false;
          if (selectedItem == MenuItem::FontSize || selectedItem == MenuItem::FontWeight ||
              selectedItem == MenuItem::LineHeight ||
              selectedItem == MenuItem::TextSpace) {
            const auto& entry = menuItems[static_cast<size_t>(selectedIndex)];
            const char* value = entry.getValueText(settings);
            const int valueColumnRight = drawerX + drawerWidth - 24;
            const char* translatedValue = LanguageManager::translateText(value ? value : "");
            const int valueAreaLeft = settingsStepperValueAreaLeft(renderer, drawerX, drawerWidth, valueColumnRight,
                                                                    entry.name, translatedValue);
            const ValueStepperGeometry geometry = valueStepperGeometry(renderer, translatedValue, valueAreaLeft,
                                                                        valueColumnRight);
            if (valueStepperLeftHit(tapX, geometry)) {
              applyChange(-1);
              appliedTouchPosition = true;
            } else if (valueStepperRightHit(tapX, geometry)) {
              applyChange(1);
              appliedTouchPosition = true;
            }
          } else if (selectedItem == MenuItem::Alignment) {
            const int valueColumnRight = drawerX + drawerWidth - 24;
            const auto& entry = menuItems[static_cast<size_t>(selectedIndex)];
            const int valueAreaLeft = settingsValueAreaLeft(renderer, drawerX, drawerWidth, valueColumnRight, entry.name);
            if (tapX >= valueAreaLeft && tapX <= valueColumnRight) {
              constexpr int segmentCount = 5;
              const int segmentWidth = std::max(1, (valueColumnRight - valueAreaLeft) / segmentCount);
              const int segment = std::min(segmentCount - 1, (tapX - valueAreaLeft) / segmentWidth);
              settings.paragraphAlignment = static_cast<uint8_t>(segment);
              settings.markCustomSettings();
              settingsUpdated = true;
              appliedTouchPosition = true;
            }
          }
          if (!appliedTouchPosition) {
            applyChange(1);
          }
          lastInputTime = currentTime;
          refreshSelectionRows(previousIndex, true);
        }
        return;
      }

      return;
    }
  }

  if (readSettingsListPrev(input, renderer)) {
    const int previousIndex = selectedIndex;
    const int totalItems = static_cast<int>(menuItems.size());
    if (totalItems > 0) {
      selectedIndex = (selectedIndex - 1 + totalItems) % totalItems;
      const int maxScroll = std::max(0, totalItems - itemsPerPage);
      const bool scrolled = selectedIndex < scrollOffset || selectedIndex >= scrollOffset + itemsPerPage;
      if (selectedIndex < scrollOffset) {
        scrollOffset = selectedIndex;
      } else if (selectedIndex >= scrollOffset + itemsPerPage) {
        scrollOffset = std::min(selectedIndex - itemsPerPage + 1, maxScroll);
      }
      scrollOffset = std::max(0, std::min(scrollOffset, maxScroll));
      if (scrolled) {
        needRedraw = true;
      } else {
        lastInputTime = currentTime;
        refreshSelectionRows(previousIndex, false);
        return;
      }
    }
  }

  if (readSettingsListNext(input, renderer)) {
    const int previousIndex = selectedIndex;
    const int totalItems = static_cast<int>(menuItems.size());
    if (totalItems > 0) {
      selectedIndex = (selectedIndex + 1) % totalItems;
      const int maxScroll = std::max(0, totalItems - itemsPerPage);
      const bool scrolled = selectedIndex < scrollOffset || selectedIndex >= scrollOffset + itemsPerPage;
      if (selectedIndex < scrollOffset) {
        scrollOffset = selectedIndex;
      } else if (selectedIndex >= scrollOffset + itemsPerPage) {
        scrollOffset = std::min(selectedIndex - itemsPerPage + 1, maxScroll);
      }
      scrollOffset = std::max(0, std::min(scrollOffset, maxScroll));
      if (scrolled) {
        needRedraw = true;
      } else {
        lastInputTime = currentTime;
        refreshSelectionRows(previousIndex, false);
        return;
      }
    }
  }

  if (readValueDecrease(input, renderer)) {
    applyChange(-1);
    needRedraw = true;
  }

  if (readValueIncrease(input, renderer)) {
    applyChange(1);
    needRedraw = true;
  }

  if (input.wasPressed(MappedInputManager::Button::Confirm)) {
    if (selectedIndex >= 0 && selectedIndex < static_cast<int>(menuItems.size())) {
      const auto& selected = menuItems[selectedIndex];
      if (selected.item == MenuItem::Separator || selected.item == MenuItem::StatusBarSeparator ||
          selected.item == MenuItem::StatusBarFullSeparator) {
        toggleGroup(selected.group);
        needRedraw = true;
      } else if (isDropdownItem(selected.item)) {
        openSelector(selectedIndex);
        needRedraw = true;
      } else if ((selected.item == MenuItem::LineHeight || selected.item == MenuItem::TextSpace)) {
        openNumberEditor(selected.item == MenuItem::LineHeight ? 4 : 5);
        needRedraw = true;
      } else if (selected.item == MenuItem::Margins) {
        openMarginEditor();
        needRedraw = true;
      }
    }
  }

  if (input.wasReleased(MappedInputManager::Button::Back)) {
    hide();
    needRedraw = true;
  }

  if (needRedraw) {
    lastInputTime = currentTime;
    renderWithRefresh(HalDisplay::FAST_REFRESH);
  }
}

/**
 * @brief Applies a delta change to the currently selected menu item
 * @param delta Amount to change (-1 or 1)
 */
void SettingsDrawer::applyChange(int delta) {
  if (selectedIndex < 0 || selectedIndex >= static_cast<int>(menuItems.size())) return;
  const MenuItem selectedItem = menuItems[selectedIndex].item;
  if ((selectedItem == MenuItem::LineHeight || selectedItem == MenuItem::TextSpace)) {
    openNumberEditor(selectedItem == MenuItem::LineHeight ? 4 : 5);
    return;
  }
  if (selectedItem == MenuItem::Margins) {
    openMarginEditor();
    return;
  }
  menuItems[selectedIndex].change(settings, delta);

  if (selectedItem == MenuItem::PresetPicker) {
    settingsUpdated = true;
    setupMenu();
    if (selectedIndex >= static_cast<int>(menuItems.size())) {
      selectedIndex = std::max(0, static_cast<int>(menuItems.size()) - 1);
    }
  } else {
    switch (selectedItem) {
      case MenuItem::FontSize:
      case MenuItem::FontWeight:
      case MenuItem::LineHeight:
      case MenuItem::TextSpace:
      case MenuItem::Alignment:
      case MenuItem::ExtraParagraphSpacing:
      case MenuItem::ParagraphCssIndent:
      case MenuItem::BionicReading:
      case MenuItem::Hyphenation:
      case MenuItem::FontFamily:
        settingsUpdated = true;
        break;
      case MenuItem::ReadingOrientation:
      case MenuItem::PageAutoTurn:
      case MenuItem::ReaderImageGrayscale:
      case MenuItem::ReaderPowerButton:
      case MenuItem::DarkMode:
        break;
      case MenuItem::ReadingGuideLines:
        settingsUpdated = true;
        break;
      case MenuItem::StatusBarLeft:
      case MenuItem::StatusBarMiddle:
      case MenuItem::StatusBarRight:
      case MenuItem::StatusBarFullStyle:
        settingsUpdated = true;
        break;
      case MenuItem::Margins:
        settingsUpdated = true;
        break;
      case MenuItem::RefreshRate:
      case MenuItem::AntiAliasing:
      case MenuItem::ChapterSkip:
      case MenuItem::NavigationLock:
      case MenuItem::Separator:
      case MenuItem::StatusBarSeparator:
      case MenuItem::StatusBarFullSeparator:
      case MenuItem::PresetPicker:
        break;
    }
  }

  if (selectedItem != MenuItem::ReaderPowerButton && onSettingsChanged) onSettingsChanged();
}
