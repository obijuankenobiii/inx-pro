/**
 * @file ReaderPresetsActivity.cpp
 * @brief Definitions for ReaderPresetsActivity.
 */

#include "ReaderPresetsActivity.h"
#include "activity/page/Page.h"

#include <Arduino.h>
#include <EpdFontFamily.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "../util/KeyboardEntryActivity.h"
#include "GfxRenderer.h"
#include "activity/page/components/global/PopUp.h"
#include "activity/page/components/global/Toggle.h"
#include "images/Close.h"
#include "images/LibraryFilterRight.h"
#include "ReaderFontSettingsDraw.h"
#include "ReaderPresetEditorActivity.h"
#include "ReaderAnimationActivity.h"
#include "ButtonMappingActivity.h"
#include "FontManagerActivity.h"
#include "state/ReaderPreset.h"
#include "state/ReaderSetting.h"
#include "state/SystemSetting.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/ScreenComponents.h"

namespace {
constexpr int kRowValueRightInset = 30;
constexpr int kNavigationRightInset = 24;
constexpr int kPresetVisibleCount = 7;
constexpr int kPresetListGap = 20;
constexpr const char* kAddPresetButtonLabel = "New preset +";
constexpr int kAddPresetRowHeight = UiLayout::LIST_ITEM_HEIGHT + 34 + SettingsListLayout::kMetalioRowExtra;
constexpr int kAddPresetRowGap = 12;
constexpr int kAddPresetCaretSize = 30;

void drawScrollBar(const GfxRenderer& renderer, const int x, const int y, const int height, const int total,
                   const int visible, const int offset) {
  if (total <= visible || height <= 0) return;

  constexpr int width = 3;
  const int maxOffset = std::max(1, total - visible);
  const int thumbHeight = std::max(14, height * visible / total);
  const int thumbTravel = std::max(1, height - thumbHeight);
  const int thumbY = y + offset * thumbTravel / maxOffset;
  renderer.rectangle.fill(x, y, width, height, static_cast<int>(GfxRenderer::FillTone::Gray), true);
  renderer.rectangle.fill(x, thumbY, width, thumbHeight, static_cast<int>(GfxRenderer::FillTone::Ink), true);
}

const char* overlayOptionFor(const int presetIndex, const int optionIndex) {
  if (presetIndex == 0) {
    static constexpr const char* kDefaultOptions[] = {"Edit", "Cancel"};
    return (optionIndex >= 0 && optionIndex < 2) ? kDefaultOptions[optionIndex] : "";
  }
  static constexpr const char* kPresetOptions[] = {"Edit", "Rename", "Delete", "Cancel"};
  return (optionIndex >= 0 && optionIndex < 4) ? kPresetOptions[optionIndex] : "";
}

int overlayOptionCountFor(const int presetIndex) { return presetIndex == 0 ? 2 : 4; }

MappedInputManager::Button readerSettingsItemPrevButton() {
  return MappedInputManager::Button::Up;
}

MappedInputManager::Button readerSettingsItemNextButton() {
  return MappedInputManager::Button::Down;
}

const char* readerQualityLabel(const uint8_t quality) {
  switch (quality) {
    case SystemSetting::READER_IMAGE_MEDIUM:
      return "Medium";
    case SystemSetting::READER_IMAGE_HIGH:
      return "High";
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    case SystemSetting::READER_IMAGE_ULTRA:
      return "Ultra";
#endif
    default:
      return "Low";
  }
}

const char* systemRefreshLabel() {
  static char buf[12];
  const int pages = READER_SETTINGS.getRefreshFrequency();
  if (pages == 0) {
    return "Off";
  }
  snprintf(buf, sizeof(buf), "%u page%s", pages, pages == 1 ? "" : "s");
  return buf;
}

const char* dailyReadingGoalLabel() {
  static char buf[16];
  if (READER_SETTINGS.dailyReadingGoalMinutes == 0) return "Off";
  snprintf(buf, sizeof(buf), "%u min", static_cast<unsigned>(READER_SETTINGS.dailyReadingGoalMinutes));
  return buf;
}

void renderOpenNavigationIcon(const GfxRenderer& renderer, const int screenW, const int itemY, const int rowHeight,
                              const bool invert) {
  constexpr int iconWidth = 32;
  constexpr int iconHeight = 30;
  const int iconX = screenW - kNavigationRightInset - iconWidth;
  const int iconY = itemY + (rowHeight - iconHeight) / 2;
  renderer.bitmap.icon(LibraryFilterRight, iconX, iconY, iconWidth, iconHeight,
                       BitmapRender::Orientation::None, invert);
}

void renderNavigationRowDivider(const GfxRenderer& renderer, const int screenW, const int itemY,
                                const int rowHeight) {
  constexpr int iconWidth = 32;
  constexpr int iconGap = 5;
  const int iconX = screenW - kNavigationRightInset - iconWidth;
  const int y = itemY + rowHeight - 1;
  renderer.line.render(SettingsListLayout::kDividerInset, y, iconX - iconGap, y, true,
                       LineRender::Style::Dotted);
  renderer.line.render(iconX + iconWidth + iconGap, y, screenW - SettingsListLayout::kDividerInset, y, true,
                       LineRender::Style::Dotted);
}

}

ReaderPresetsActivity::ReaderPresetsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                             const std::function<void()>& onGoBack,
                                             std::function<void()> tabNavigateRecent,
                                             std::function<void()> tabNavigateLibrary,
                                             std::function<void()> tabNavigateSync,
                                             std::function<void()> tabNavigateStatistics,
                                             const bool embedded,
                                             const bool presetsOnly,
                                             std::function<void()> hardwareBackHandler)
    : ActivityWithSubactivity("ReaderPresets", renderer, mappedInput),
      navigation::Menu(renderer),
      onGoBack_(onGoBack),
      onHardwareBack_(std::move(hardwareBackHandler)),
      onTabRecent_(std::move(tabNavigateRecent)),
      onTabLibrary_(std::move(tabNavigateLibrary)),
      onTabSync_(std::move(tabNavigateSync)),
      onTabStatistics_(std::move(tabNavigateStatistics)),
      embedded_(embedded),
      presetsOnly_(presetsOnly) {
  tabSelectorIndex = 2;
}

void ReaderPresetsActivity::onEnter() {
  READER_PRESETS.load();
  const int screenH = renderer.getScreenHeight();
  const int listTop = SettingsListLayout::kPanelListTop;
  const int contentBottom = screenH - navigation::Menu::bottomInset() - 10;


  listItemHeight_ = kListItemHeight;
  if (!presetsOnly_) {
    const int rows = rowCount();
    const int availableHeight = std::max(0, contentBottom - listTop);
    itemsPerPage_ = std::min(rows, std::max(1, availableHeight / listItemHeight_));
  } else {
    const int presetListTop = listTop + kAddPresetRowHeight + kAddPresetRowGap;
    itemsPerPage_ = std::min(kPresetVisibleCount,
                             std::max(1, (contentBottom - kPresetListGap - presetListTop) / listItemHeight_));
  }
  selectedRow_ = -1;
  scrollOffset_ = 0;
  enteredHalfRefresh_ = false;
  render();
  updateRequired_ = false;
}

void ReaderPresetsActivity::onExit() { exitActivity(); }

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr int kSystemFixedRowCount = 6;
#else
constexpr int kSystemFixedRowCount = 5;
#endif

bool ReaderPresetsActivity::isSystemSettingRow(const int row) const {
  if (presetsOnly_) return false;
  return row == 0 || (row >= 2 && row < kSystemFixedRowCount + 1);
}

int systemSettingLocalRow(const int row) {
  if (row == 0) return 1;
  if (row >= 2 && row <= kSystemFixedRowCount) return row;
  return -1;
}

void ReaderPresetsActivity::changeSystemSetting(const int row, const int delta) {
  (void)delta;
  const int systemLocalRow = systemSettingLocalRow(row - systemHeaderRow());
  if (systemLocalRow == 1) {
    READER_SETTINGS.textAntiAliasing = !READER_SETTINGS.textAntiAliasing;
  } else if (systemLocalRow == 5) {
    READER_SETTINGS.hideWatermark = !READER_SETTINGS.hideWatermark;
  }
  READER_SETTINGS.saveToFile();
}

int ReaderPresetsActivity::presetRowsStart() const { return 0; }

int ReaderPresetsActivity::rowCount() const {
  return presetsOnly_ ? READER_PRESETS.count() : kSystemFixedRowCount + 2;
}

int ReaderPresetsActivity::presetIndexForRow(int row) const {
  const int start = presetRowsStart();
  return row < start ? -1 : row - start;
}

bool ReaderPresetsActivity::isButtonMappingRow(const int row) const {
  return !presetsOnly_ && row == kSystemFixedRowCount + 1;
}

bool ReaderPresetsActivity::isFontManagerRow(const int row) const {
  return !presetsOnly_ && row == 1;
}

void ReaderPresetsActivity::navigateToSelectedMenu() {
  if (tabSelectorIndex == 0 && onTabRecent_) {
    onTabRecent_();
  } else if (tabSelectorIndex == 1 && onTabLibrary_) {
    onTabLibrary_();
  } else if (tabSelectorIndex == 3 && onTabSync_) {
    onTabSync_();
  } else if (tabSelectorIndex == 4 && onTabStatistics_) {
    onTabStatistics_();
  }
}

void ReaderPresetsActivity::render() {
  if (embedded_) updateRequired_ = true;
  const int screenW = renderer.getScreenWidth();
  renderer.clearScreen(0xFF);

  const int listTop = SettingsListLayout::kPanelListTop;
  const int presetListTop = presetsOnly_ ? listTop + kAddPresetRowHeight + kAddPresetRowGap : listTop;
  std::vector<int> navigationDividerYs;

  if (presetsOnly_) {
    const int font = systemFontId();
    const int smallFont = systemFontIdForPointSize(8);
    const int titleY = SettingsListLayout::rowTextTop(renderer, listTop, font);
    const int titleHeight = renderer.text.getLineHeight(font);
    const int textWidth = std::max(8, screenW - SettingsListLayout::kDividerInset - kAddPresetCaretSize - 28);
    const char* title = LanguageManager::translateText(kAddPresetButtonLabel);
    const char* subtitle = LanguageManager::translateText("Create a new reader preset");
    const std::string shownTitle = renderer.text.truncate(font, title ? title : "", textWidth,
                                                          EpdFontFamily::REGULAR);
    const std::string shownSubtitle = renderer.text.truncate(smallFont, subtitle ? subtitle : "", textWidth,
                                                             EpdFontFamily::REGULAR);
    renderer.rectangle.fill(0, listTop, screenW, kAddPresetRowHeight,
                            static_cast<int>(GfxRenderer::FillTone::Paper));
    renderer.text.render(font, SettingsListLayout::kDividerInset, titleY, shownTitle.c_str(), true,
                         EpdFontFamily::REGULAR);
    renderer.text.renderGray(smallFont, SettingsListLayout::kDividerInset, titleY + titleHeight + 4,
                             shownSubtitle.c_str(), true,
                             EpdFontFamily::REGULAR);
    renderer.bitmap.icon(LibraryFilterRight, screenW - SettingsListLayout::kDividerInset - kAddPresetCaretSize,
                         listTop + (kAddPresetRowHeight - kAddPresetCaretSize) / 2,
                         kAddPresetCaretSize, kAddPresetCaretSize);
    const int dividerY = listTop + kAddPresetRowHeight + kAddPresetRowGap / 2;
    renderer.line.render(SettingsListLayout::kDividerInset, dividerY,
                         screenW - SettingsListLayout::kDividerInset, dividerY, true,
                         LineRender::Style::Dotted);
  }

  const int rows = rowCount();
  for (int i = 0; i < itemsPerPage_ && (i + scrollOffset_) < rows; i++) {
    const int rowIndex = i + scrollOffset_;
    const int itemY = (presetsOnly_ ? presetListTop : listTop) + i * listItemHeight_;


    constexpr bool isSelected = false;
    const bool hasNextItem = i + 1 < itemsPerPage_ && rowIndex + 1 < rows;
    const int textY = SettingsListLayout::rowTextTop(renderer, itemY, systemFontId());

    if (isSystemSettingRow(rowIndex)) {
      renderer.rectangle.fill(
          0, itemY, screenW, listItemHeight_,
          isSelected ? static_cast<int>(GfxRenderer::FillTone::Ink) : static_cast<int>(GfxRenderer::FillTone::Paper));
      const char* label = "Text Anti-Aliasing";
      const char* value = nullptr;
      bool isToggle = true;
      bool isNavigation = false;
      bool toggleChecked = READER_SETTINGS.textAntiAliasing != 0;
      const int systemLocalRow = systemSettingLocalRow(rowIndex);
      if (systemLocalRow == 2) {
        label = "Refresh Frequency";
        value = systemRefreshLabel();
        isToggle = false;
      } else if (systemLocalRow == 3) {
        label = "Image Quality";
        value = readerQualityLabel(READER_SETTINGS.readerImageGrayscale);
        isToggle = false;
      } else if (systemLocalRow == 4) {
        label = "Daily Reading Goal";
        value = dailyReadingGoalLabel();
        isToggle = false;
      } else if (systemLocalRow == 5) {
        label = "Aye, Aye, Captain!";
        isToggle = true;
        toggleChecked = READER_SETTINGS.hideWatermark != 0;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
      } else if (systemLocalRow == 6) {
        label = "Animation";
        isNavigation = true;
        isToggle = false;
#endif
      }
      const char* translatedLabel = LanguageManager::translateText(label);
      const bool animationEnabled = READER_SETTINGS.textAntiAliasing != 0;
      const bool animationDisabled = isNavigation && !animationEnabled;
      const int valueRight = screenW - kRowValueRightInset;
      int labelRight = valueRight;
      std::string shownValue;
      if (isNavigation) {
        labelRight = screenW - kNavigationRightInset - 32 - 20;
      } else if (isToggle) {
        labelRight = valueRight - Toggle::width;
      } else {
        const char* translatedValue = LanguageManager::translateText(value);
        shownValue = renderer.text.truncate(systemFontId(), translatedValue ? translatedValue : "",
                                            std::max(8, screenW / 2 - 20), EpdFontFamily::REGULAR);
        labelRight = valueRight - renderer.text.getWidth(systemFontId(), shownValue.c_str(),
                                                         EpdFontFamily::REGULAR);
      }
      const std::string shownLabel = renderer.text.truncate(
          systemFontId(), translatedLabel ? translatedLabel : "", std::max(8, labelRight - 20 - 20),
          EpdFontFamily::REGULAR);
      if (animationDisabled) {
        renderer.text.renderGray(systemFontId(), SettingsListLayout::kDividerInset, textY, shownLabel.c_str(), true,
                                 EpdFontFamily::REGULAR);
      } else {
        renderer.text.render(systemFontId(), SettingsListLayout::kDividerInset, textY, shownLabel.c_str(),
                             isSelected ? 0 : 1);
      }
      if (isToggle) {
        ReaderFontSettingsDraw::drawToggleCheckbox(renderer, screenW - kRowValueRightInset, itemY, listItemHeight_,
                                                   isSelected, toggleChecked);
      } else if (isNavigation && animationEnabled) {
        renderOpenNavigationIcon(renderer, screenW, itemY, listItemHeight_, isSelected);
      } else {
        const int valueW = renderer.text.getWidth(systemFontId(), shownValue.c_str(), EpdFontFamily::REGULAR);
        renderer.text.render(systemFontId(), valueRight - valueW, textY, shownValue.c_str(),
                             isSelected ? 0 : 1);
      }
      if (hasNextItem) {
        renderer.line.render(SettingsListLayout::kDividerInset, itemY + listItemHeight_ - 1,
                             screenW - SettingsListLayout::kDividerInset, itemY + listItemHeight_ - 1, true,
                             LineRender::Style::Dotted);
      }
      continue;
    }

    if (isButtonMappingRow(rowIndex)) {
      renderer.rectangle.fill(
          0, itemY, screenW, listItemHeight_,
          isSelected ? static_cast<int>(GfxRenderer::FillTone::Ink) : static_cast<int>(GfxRenderer::FillTone::Paper));
      const char* label = LanguageManager::translateText("Button & Gestures");
      const std::string shownLabel = renderer.text.truncate(systemFontId(), label ? label : "",
                                                             std::max(8, screenW - SettingsListLayout::kDividerInset - 20 - 40),
                                                             EpdFontFamily::REGULAR);
      renderer.text.render(systemFontId(), SettingsListLayout::kDividerInset, textY, shownLabel.c_str(),
                           isSelected ? 0 : 1);
      renderOpenNavigationIcon(renderer, screenW, itemY, listItemHeight_, isSelected);
      if (hasNextItem) {
        navigationDividerYs.push_back(itemY + listItemHeight_ - 1);
      }
      continue;
    }

    if (isFontManagerRow(rowIndex)) {
      renderer.rectangle.fill(
          0, itemY, screenW, listItemHeight_,
          isSelected ? static_cast<int>(GfxRenderer::FillTone::Ink) : static_cast<int>(GfxRenderer::FillTone::Paper));
      const char* label = LanguageManager::translateText("Font");
      const std::string shownLabel = renderer.text.truncate(systemFontId(), label ? label : "",
                                                             std::max(8, screenW - SettingsListLayout::kDividerInset - 20 - 40),
                                                             EpdFontFamily::REGULAR);
      renderer.text.render(systemFontId(), SettingsListLayout::kDividerInset, textY, shownLabel.c_str(),
                           isSelected ? 0 : 1);
      renderOpenNavigationIcon(renderer, screenW, itemY, listItemHeight_, isSelected);
      if (hasNextItem) {
        navigationDividerYs.push_back(itemY + listItemHeight_ - 1);
      }
      continue;
    }

    renderer.rectangle.fill(
        0, itemY, screenW, listItemHeight_,
        isSelected ? static_cast<int>(GfxRenderer::FillTone::Ink) : static_cast<int>(GfxRenderer::FillTone::Paper));
    const int presetIndex = presetIndexForRow(rowIndex);
    const std::string name = READER_PRESETS.nameOf(presetIndex);
    const int valueRight = screenW - kRowValueRightInset;
    int labelRight = valueRight - Toggle::width;
    std::string shownTag;
    if (presetIndex == 0) {
      const char* tag = LanguageManager::translateText("Default");
      shownTag = renderer.text.truncate(systemFontId(), tag ? tag : "", std::max(8, screenW / 3),
                                        EpdFontFamily::REGULAR);
      const int tagW = renderer.text.getWidth(systemFontId(), shownTag.c_str(), EpdFontFamily::REGULAR);
      labelRight = valueRight - tagW;
      renderer.text.render(systemFontId(), valueRight - tagW, textY, shownTag.c_str(),
                           isSelected ? 0 : 1);
    } else {
      Toggle::render(renderer, screenW - kRowValueRightInset, itemY, listItemHeight_,
                     READER_PRESETS.isPresetDefault(presetIndex), isSelected);
    }
    const std::string shownName = renderer.text.truncate(systemFontId(), name.c_str(),
                                                         std::max(8, labelRight - 20 - 20),
                                                         EpdFontFamily::REGULAR);
    renderer.text.render(systemFontId(), SettingsListLayout::kDividerInset, textY, shownName.c_str(),
                         isSelected ? 0 : 1);
    if (hasNextItem) {
      renderer.line.render(SettingsListLayout::kDividerInset, itemY + listItemHeight_ - 1,
                           screenW - SettingsListLayout::kDividerInset, itemY + listItemHeight_ - 1, true,
                           LineRender::Style::Dotted);
    }
  }
  for (const int dividerY : navigationDividerYs) {
    renderer.line.render(SettingsListLayout::kDividerInset, dividerY,
                         screenW - SettingsListLayout::kDividerInset, dividerY, true,
                         LineRender::Style::Dotted);
  }
  if (presetsOnly_) {
    drawScrollBar(renderer, screenW - 8, presetListTop, itemsPerPage_ * listItemHeight_, rows, itemsPerPage_, scrollOffset_);
  }
  if (overlayOpen_) {
    renderOverlay();
  }
  if (actionSelectorOpen_) {
    renderActionSelectorOverlay();
  }
}

void ReaderPresetsActivity::renderEmbedded() {
  if (!embedded_ || subActivity) return;
  render();
  updateRequired_ = false;
}

bool ReaderPresetsActivity::takeRenderRequest() {
  if (!embedded_ || subActivity || !updateRequired_) return false;
  updateRequired_ = false;
  return true;
}

void ReaderPresetsActivity::renderOverlay() {
  if (embedded_) updateRequired_ = true;
  const int optionCount = overlayOptionCountFor(overlayPresetIndex_);
  std::vector<std::string> options;
  options.reserve(static_cast<size_t>(optionCount));
  for (int i = 0; i < optionCount; ++i) {
    options.emplace_back(overlayOptionFor(overlayPresetIndex_, i));
  }
  const PopUpBounds box = PopUp::bounds(renderer, optionCount);
  PopUp::background(renderer, box);
  PopUp::title(renderer, box, READER_PRESETS.nameOf(overlayPresetIndex_));
  PopUp::list(renderer, box, options, overlaySel_, 0);
  PopUp::border(renderer, box);

}

void ReaderPresetsActivity::openGenericSelector(std::string title, std::vector<std::string> options,
                                                const int currentIndex, std::function<void(int)> onCommit) {
  selectorTitle_ = std::move(title);
  selectorOptions_ = std::move(options);
  selectorOnCommit_ = std::move(onCommit);
  actionSelectorOpen_ = true;
  actionSelectorSel_ =
      selectorOptions_.empty() ? 0 : std::max(0, std::min(currentIndex, static_cast<int>(selectorOptions_.size()) - 1));
  const int contentTop = SettingsListLayout::kPanelListTop;
  const PopUpBounds box = PopUp::bounds(renderer, static_cast<int>(selectorOptions_.size()), contentTop);
  const int maxScroll = std::max(0, static_cast<int>(selectorOptions_.size()) - box.rows);


  actionSelectorScroll_ = std::clamp(actionSelectorSel_ - box.rows / 2, 0, maxScroll);
  updateRequired_ = true;
}

void ReaderPresetsActivity::openSelectorForRow(const int row) {
  const int systemLocalRow = isSystemSettingRow(row) ? systemSettingLocalRow(row) : -1;
  if (systemLocalRow == 1 || systemLocalRow == 5) return;
  if (systemLocalRow == 2) {
    std::vector<std::string> options = {"1 page", "5 pages", "10 pages", "15 pages", "30 pages", "Off"};
    const int idx = READER_SETTINGS.refreshFrequency < options.size() ? READER_SETTINGS.refreshFrequency : 5;
    openGenericSelector("Refresh Frequency", std::move(options), idx, [](const int chosen) {
      READER_SETTINGS.refreshFrequency = static_cast<uint8_t>(chosen);
      READER_SETTINGS.saveToFile();
    });
    return;
  }
  if (systemLocalRow == 3) {
    std::vector<std::string> options = {"Low", "Medium", "High"};
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    options.emplace_back("Ultra");
#endif
    openGenericSelector("Image Quality", std::move(options), READER_SETTINGS.readerImageGrayscale,
                        [](const int chosen) {
                          READER_SETTINGS.readerImageGrayscale = static_cast<uint8_t>(chosen);
                          READER_SETTINGS.saveToFile();
                        });
    return;
  }
  if (systemLocalRow == 4) {
    std::vector<std::string> options = {"Off"};
    for (int minutes = 5; minutes <= 120; minutes += 5) {
      options.push_back(std::to_string(minutes) + " min");
    }
    const int current = READER_SETTINGS.dailyReadingGoalMinutes == 0
                            ? 0
                            : std::min<int>(24, READER_SETTINGS.dailyReadingGoalMinutes / 5);
    openGenericSelector("Daily Reading Goal", std::move(options), current, [](const int chosen) {
      READER_SETTINGS.dailyReadingGoalMinutes = static_cast<uint8_t>(chosen == 0 ? 0 : chosen * 5);
      READER_SETTINGS.saveToFile();
    });
    return;
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (systemLocalRow == 6) {
    if (READER_SETTINGS.textAntiAliasing == 0) return;
    enterNewActivity(new ReaderAnimationActivity(renderer, mappedInput, [this]() { subFinished_ = true; }));
  }
#endif
}

void ReaderPresetsActivity::handleActionSelectorInput() {
  const int optionCount = static_cast<int>(selectorOptions_.size());
  if (optionCount == 0) {
    actionSelectorOpen_ = false;
    render();
    return;
  }

  if (mappedInput.hasTouch() && (mappedInput.wasTouchSwipeUp() || mappedInput.wasTouchSwipeDown())) {
    const int contentTop = SettingsListLayout::kPanelListTop;
    const PopUpBounds box = PopUp::bounds(renderer, optionCount, contentTop);
    const int maxScroll = std::max(0, optionCount - box.rows);
    if (mappedInput.wasTouchSwipeUp()) {
      actionSelectorScroll_ = std::min(actionSelectorScroll_ + box.rows, maxScroll);
    } else {
      actionSelectorScroll_ = std::max(0, actionSelectorScroll_ - box.rows);
    }
    actionSelectorSel_ = std::min(actionSelectorScroll_, optionCount - 1);
    renderActionSelectorOverlay();
    return;
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    actionSelectorOpen_ = false;
    updateRequired_ = true;
    return;
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
    if (selectorOnCommit_) {
      selectorOnCommit_(actionSelectorSel_);
    }
    actionSelectorOpen_ = false;
    if (embedded_) {
      updateRequired_ = true;
    } else {
      render();
    }
    return;
  }

  if (mappedInput.hasTouch()) {
    float tapNx = 0.0f, tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int screenW = renderer.getScreenWidth();
      const int screenH = renderer.getScreenHeight();
      const int contentTop = SettingsListLayout::kPanelListTop;
      const PopUpBounds box = PopUp::bounds(renderer, optionCount, contentTop);
      const int tapX = static_cast<int>(tapNx * screenW);
      const int tapY = static_cast<int>(tapNy * screenH);
      const int optionY = tapY - box.y - box.header;
      if (tapX >= box.x && tapX < box.x + box.width && optionY >= 0 && optionY < box.rows * box.row) {
        const int optionIndex = actionSelectorScroll_ + optionY / box.row;
        if (optionIndex >= 0 && optionIndex < optionCount) {
          actionSelectorSel_ = optionIndex;
          if (selectorOnCommit_) {
            selectorOnCommit_(actionSelectorSel_);
          }
          actionSelectorOpen_ = false;
          if (embedded_) {
            updateRequired_ = true;
          } else {
            render();
          }
          return;
        }
      }
      actionSelectorOpen_ = false;
      if (embedded_) {
        updateRequired_ = true;
      } else {
        render();
      }
      return;
    }
  }

  if (mappedInput.wasPressed(readerSettingsItemPrevButton())) {
      const int contentTop = SettingsListLayout::kPanelListTop;
    const int visibleRows = PopUp::bounds(renderer, optionCount, contentTop).rows;
    actionSelectorSel_ = (actionSelectorSel_ - 1 + optionCount) % optionCount;
    if (actionSelectorSel_ < actionSelectorScroll_) actionSelectorScroll_ = actionSelectorSel_;
    if (actionSelectorSel_ >= actionSelectorScroll_ + visibleRows) {
      actionSelectorScroll_ = actionSelectorSel_ - visibleRows + 1;
    }
    renderActionSelectorOverlay();
    return;
  }
  if (mappedInput.wasPressed(readerSettingsItemNextButton())) {
      const int contentTop = SettingsListLayout::kPanelListTop;
    const int visibleRows = PopUp::bounds(renderer, optionCount, contentTop).rows;
    actionSelectorSel_ = (actionSelectorSel_ + 1) % optionCount;
    if (actionSelectorSel_ < actionSelectorScroll_) actionSelectorScroll_ = actionSelectorSel_;
    if (actionSelectorSel_ >= actionSelectorScroll_ + visibleRows) {
      actionSelectorScroll_ = actionSelectorSel_ - visibleRows + 1;
    }
    renderActionSelectorOverlay();
    return;
  }
}

void ReaderPresetsActivity::renderActionSelectorOverlay() {
  if (embedded_) updateRequired_ = true;
  const int optionCount = static_cast<int>(selectorOptions_.size());
  const int contentTop = SettingsListLayout::kPanelListTop;
  if (optionCount <= 0) return;
  const PopUpBounds box = PopUp::bounds(renderer, optionCount, contentTop);
  PopUp::background(renderer, box);
  PopUp::title(renderer, box, selectorTitle_);
  PopUp::list(renderer, box, selectorOptions_, actionSelectorSel_, actionSelectorScroll_);
  PopUp::border(renderer, box);

}

void ReaderPresetsActivity::openEditor(int presetIndex) {


  mappedInput.discardPendingButtonEdges();
  mappedInput.discardPendingTouchTap();
  mappedInput.discardPendingSwipe();
  mappedInput.ignoreCurrentTouch();
  enterNewActivity(
      new ReaderPresetEditorActivity(renderer, mappedInput, presetIndex, [this]() { subFinished_ = true; }));
}

void ReaderPresetsActivity::openRenameKeyboard(int presetIndex) {
  const std::string current = READER_PRESETS.nameOf(presetIndex);
  enterNewActivity(new KeyboardEntryActivity(
      renderer, mappedInput, "Rename preset", current, 10, 40, false,
      [this, presetIndex](const std::string& entered) {
        pendingRenameIndex_ = presetIndex;
        pendingRenameName_ = entered;
        subFinished_ = true;
      },
      [this]() { subFinished_ = true; }));
}

void ReaderPresetsActivity::activateSelectedRow() {
  if (selectedRow_ < 0) {
    return;
  }
  if (presetsOnly_) {
    overlayPresetIndex_ = presetIndexForRow(selectedRow_);
    overlaySel_ = -1;
    overlayOpen_ = true;
    renderOverlay();
    return;
  }
  if (isSystemSettingRow(selectedRow_)) {
    const int systemLocalRow = systemSettingLocalRow(selectedRow_);
    if (systemLocalRow == 1 || systemLocalRow == 5) {
      changeSystemSetting(selectedRow_, 0);
      selectedRow_ = -1;
      render();
      return;
    }
    openSelectorForRow(selectedRow_);
    if (actionSelectorOpen_) renderActionSelectorOverlay();
    return;
  }
  if (isButtonMappingRow(selectedRow_)) {
    enterNewActivity(new ButtonMappingActivity(renderer, mappedInput, [this]() { subFinished_ = true; }));
    return;
  }
  if (isFontManagerRow(selectedRow_)) {
    enterNewActivity(new FontManagerActivity(renderer, mappedInput, [this]() { subFinished_ = true; }));
    return;
  }
  overlayPresetIndex_ = presetIndexForRow(selectedRow_);
  overlaySel_ = -1;
  overlayOpen_ = true;
  renderOverlay();
}

void ReaderPresetsActivity::handleOverlayInput() {
  const int n = overlayOptionCountFor(overlayPresetIndex_);

  if (mappedInput.wasPressed(readerSettingsItemPrevButton())) {
    overlaySel_ = overlaySel_ < 0 ? n - 1 : (overlaySel_ - 1 + n) % n;
    renderOverlay();
    return;
  }
  if (mappedInput.wasPressed(readerSettingsItemNextButton())) {
    overlaySel_ = overlaySel_ < 0 ? 0 : (overlaySel_ + 1) % n;
    renderOverlay();
    return;
  }

  if (mappedInput.hasTouch()) {
    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int screenW = renderer.getScreenWidth();
      const int screenH = renderer.getScreenHeight();
      const PopUpBounds box = PopUp::bounds(renderer, n);
      const int tapX = static_cast<int>(tapNx * screenW);
      const int tapY = static_cast<int>(tapNy * screenH);
      const int optionY = tapY - box.y - box.header;
      if (tapX >= box.x && tapX < box.x + box.width && optionY >= 0 && optionY < n * box.row) {
        overlaySel_ = optionY / box.row;
        const char* choice = overlayOptionFor(overlayPresetIndex_, overlaySel_);
        const int presetIndex = overlayPresetIndex_;
        overlayOpen_ = false;
        if (strcmp(choice, "Edit") == 0) {
          openEditor(presetIndex);
        } else if (strcmp(choice, "Rename") == 0) {
          openRenameKeyboard(presetIndex);
        } else if (strcmp(choice, "Delete") == 0) {
          READER_PRESETS.remove(presetIndex);
          const int rows = rowCount();
          if (selectedRow_ >= rows) selectedRow_ = std::max(0, rows - 1);
          render();
        } else {
          render();
        }
      } else {
        overlayOpen_ = false;
        render();
      }
      return;
    }
  }

}

void ReaderPresetsActivity::handleListInput() {
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    if (onHardwareBack_) {
      onHardwareBack_();
    } else {
      onGoBack_();
    }
    return;
  }

  float swipeStartNx = 0.0f;
  float swipeStartNy = 0.0f;


  if (mappedInput.wasTouchSwipeUpInScreen(renderer, swipeStartNx, swipeStartNy) && swipeStartNy >= 0.95f) {
    if (onHardwareBack_) {
      onHardwareBack_();
    } else {
      onGoBack_();
    }
    return;
  }

  if (mappedInput.hasTouch()) {
    const bool swipeUp = mappedInput.wasTouchSwipeUpForRenderer(renderer);
    const bool swipeDown = mappedInput.wasTouchSwipeDownForRenderer(renderer);
    if (swipeUp || swipeDown) {
      const int rows = rowCount();
      const int maxScroll = std::max(0, rows - itemsPerPage_);
      const int pageSize = std::max(1, itemsPerPage_);
      if (swipeUp) {
        scrollOffset_ = std::min(maxScroll, scrollOffset_ + pageSize);
      } else {
        scrollOffset_ = std::max(0, scrollOffset_ - pageSize);
      }
      render();
      return;
    }

    float tapNx = 0.0f, tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int screenW = renderer.getScreenWidth();
      const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
      const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());

      const int listTop = SettingsListLayout::kPanelListTop;
      const int presetListTop = presetsOnly_ ? listTop + kAddPresetRowHeight + kAddPresetRowGap : listTop;
      if (presetsOnly_) {
        if (tapY >= listTop && tapY < listTop + kAddPresetRowHeight) {
          openEditor(-1);
          return;
        }
      }
      const int tappedRowTop = presetsOnly_ ? presetListTop : listTop;
      const int tappedRow = (tapY - tappedRowTop) / listItemHeight_;
      const int rowCountValue = rowCount();
      if (tapX >= 0 && tapX < screenW && tapY >= tappedRowTop && tappedRow >= 0 &&
          tappedRow < itemsPerPage_ && scrollOffset_ + tappedRow < rowCountValue) {
        if (presetsOnly_) {
          const int tappedRowIndex = scrollOffset_ + tappedRow;
          const int presetIndex = presetIndexForRow(tappedRowIndex);
          const int itemY = presetListTop + tappedRow * listItemHeight_;
          const ToggleBounds toggle = Toggle::bounds(screenW - kRowValueRightInset, itemY, listItemHeight_);
          if (presetIndex > 0 && tapX >= toggle.x && tapX < toggle.x + toggle.width && tapY >= toggle.y &&
              tapY < toggle.y + toggle.height) {
            READER_PRESETS.setDefaultPreset(READER_PRESETS.isPresetDefault(presetIndex) ? 0 : presetIndex);
            render();
            return;
          }
          overlayPresetIndex_ = presetIndex;
          overlaySel_ = -1;
          overlayOpen_ = true;
          renderOverlay();
          return;
        }
        selectedRow_ = scrollOffset_ + tappedRow;
        activateSelectedRow();
        selectedRow_ = -1;
        return;
      }
    }
  }

}

void ReaderPresetsActivity::finishSubActivity() {
  mappedInput.discardPendingButtonEdges();
  mappedInput.discardPendingTouchTap();
  mappedInput.discardPendingSwipe();
  exitActivity();
  if (pendingRenameIndex_ >= 0) {
    READER_PRESETS.rename(pendingRenameIndex_, pendingRenameName_);
    pendingRenameIndex_ = -1;
    pendingRenameName_.clear();
  }
  const int rows = rowCount();
  if (selectedRow_ >= rows) selectedRow_ = std::max(0, rows - 1);
  render();
}

void ReaderPresetsActivity::loop() {
  if (subActivity) {
    ActivityWithSubactivity::loop();
    if (subFinished_) {
      subFinished_ = false;
      finishSubActivity();
    }
    return;
  }

  if (actionSelectorOpen_) {
    handleActionSelectorInput();
  } else if (overlayOpen_) {
    handleOverlayInput();
  } else {
    handleListInput();
  }
}
