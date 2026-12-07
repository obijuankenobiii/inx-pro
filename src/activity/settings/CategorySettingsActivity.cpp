/**
 * @file CategorySettingsActivity.cpp
 * @brief Definitions for CategorySettingsActivity.
 */

#include "CategorySettingsActivity.h"
#include "system/UiLayout.h"
#include "activity/page/Page.h"

#include <EpdFontFamily.h>
#include <GfxRenderer.h>
#include <HardwareSerial.h>
#include <SDCardManager.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>

#include "system/TouchHitTest.h"
#include <iterator>
#include <string>

#include "CalibreSettingsActivity.h"
#if FREEINK_CAP_BLE_HID_HOST
#include "BluetoothActivity.h"
#endif
#include "ClearCacheActivity.h"
#include "ClockStylePickerActivity.h"
#include "LanguageManagerActivity.h"
#include "TimeSyncActivity.h"
#include "activity/page/components/global/PopUp.h"
#include "activity/page/components/global/Toggle.h"
#include "ReaderFontSettingsDraw.h"
#include "MetadataGeneratorActivity.h"
#include "ThemePickerActivity.h"
#include "images/Close.h"
#include "images/LibraryFilterLeft.h"
#include "images/LibraryFilterRight.h"
#include "state/ReaderSetting.h"
#include "state/SystemSetting.h"
#include "system/FontManager.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"
#include "util/StringUtils.h"
#include <Utf8.h>

namespace {
constexpr const char* kSleepImageIndexPath = "/.system/sleep_images.idx";
constexpr uint8_t kSelectorModeSetting = 0;
constexpr uint8_t kSelectorModeSleepImage = 1;
constexpr const char* kSleepImageRefreshValue = "__refresh";
constexpr int kActionRowGap = 0;
constexpr int kActionRowPadding = UiLayout::PAGE_INSET;
constexpr int kActionCaretSize = 30;
constexpr int kActionCaretGap = 8;

const char* actionDescription(const char* name) {
  if (name == nullptr) return "";
  if (strcmp(name, "Delete Cache") == 0) return "Remove generated cache files";
  if (strcmp(name, "Generate Metadata") == 0) return "Build metadata for your books";
  return "";
}

int actionTextTopPadding(const GfxRenderer& renderer, const int font) {
  return std::max(0, kActionRowPadding - renderer.text.getFontTopInset(font));
}

int actionTextBottomPadding(const GfxRenderer& renderer, const int font) {
  return std::max(0, kActionRowPadding - renderer.text.getGlyphBottomInset(font, 'g'));
}

int actionRowHeight(const GfxRenderer& renderer, const int titleFont, const int subtitleFont) {
  const int contentHeight = renderer.text.getLineHeight(titleFont) + 4 + renderer.text.getLineHeight(subtitleFont);
  return contentHeight + actionTextTopPadding(renderer, titleFont) +
         actionTextBottomPadding(renderer, subtitleFont);
}

bool isSupportedSleepImageFile(const std::string& filename) {
  return StringUtils::checkFileExtension(filename, ".bmp") || StringUtils::checkFileExtension(filename, ".jpg") ||
         StringUtils::checkFileExtension(filename, ".jpeg");
}

void writeString(FsFile& file, const std::string& s) {
  file.write(reinterpret_cast<const uint8_t*>(s.c_str()), s.length());
}

void drawValueStepper(GfxRenderer& renderer, const char* value, int left, int right, int itemY, int itemHeight) {
  constexpr int iconSize = 30;
  constexpr int gap = 8;
  const int font = systemFontId();
  const int valueWidth = renderer.text.getWidth(font, value, EpdFontFamily::REGULAR);
  const int width = iconSize + gap + valueWidth + gap + iconSize;
  const int x = std::max(left, right - width);
  const int iconY = itemY + (itemHeight - iconSize) / 2;
  const int textY = itemY + (itemHeight - renderer.text.getLineHeight(font)) / 2;

  renderer.bitmap.icon(LibraryFilterLeft, x, iconY, iconSize, iconSize);
  renderer.text.render(font, x + iconSize + gap, textY, value, true, EpdFontFamily::REGULAR);
  renderer.bitmap.icon(LibraryFilterRight, x + iconSize + gap + valueWidth + gap, iconY, iconSize, iconSize);
}

int centeredHeadingY(const GfxRenderer& renderer, const int font, const int itemY, const int itemHeight,
                     const char* text) {
  const int lineHeight = renderer.text.getLineHeight(font);
  int topInset = std::numeric_limits<int>::max();
  int bottomInset = std::numeric_limits<int>::max();
  const unsigned char* cursor = reinterpret_cast<const unsigned char*>(text ? text : "");
  while (const uint32_t codepoint = utf8NextCodepoint(&cursor)) {
    const int glyphTop = renderer.text.getGlyphTopInset(font, codepoint, EpdFontFamily::REGULAR);
    if (glyphTop <= 0) continue;
    topInset = std::min(topInset, glyphTop);
    bottomInset = std::min(bottomInset,
                           renderer.text.getGlyphBottomInset(font, codepoint, EpdFontFamily::REGULAR));
  }
  if (topInset == std::numeric_limits<int>::max()) {
    topInset = renderer.text.getFontTopInset(font, EpdFontFamily::REGULAR);
    bottomInset = renderer.text.getGlyphBottomInset(font, 'H', EpdFontFamily::REGULAR);
  }
  const int visibleHeight = std::max(1, lineHeight - topInset - bottomInset);
  return itemY + (itemHeight - visibleHeight) / 2 - topInset;
}

void markManualTimezoneSelection(uint8_t SystemSetting::* valuePtr) {
  if (valuePtr == &SystemSetting::timeZoneQuarterOffset) {
    SETTINGS.timeZoneAutoDetectEnabled = 0;
    SETTINGS.timeZoneId[0] = '\0';
  }
}

}

/**
 * @brief Static trampoline function for task creation
 */
void CategorySettingsActivity::taskTrampoline(void* param) {
  auto* self = static_cast<CategorySettingsActivity*>(param);
  self->displayTaskLoop();
}

/**
 * @brief Initialize activity state and create display task
 */
void CategorySettingsActivity::onEnter() {
  Activity::onEnter();
  renderingMutex = xSemaphoreCreateMutex();

  halfRefreshOnLoadApplied_ = false;
  selectedIndex = -1;
  scrollOffset = 0;
  updateRequired = true;

  if (categoryName != nullptr && strcmp(categoryName, "Reader") == 0) {
    FontManager::scanSDFonts("/fonts", true);
    FontManager::clampReaderFontFamilySlot(READER_SETTINGS.fontFamily);
  }

  setupMenu();

  if (embedded) {
    render();
    updateRequired = false;
    return;
  }

  xTaskCreate(&CategorySettingsActivity::taskTrampoline, "CategorySettingsActivityTask", 4096, this, 1,
              &displayTaskHandle);
}

/**
 * @brief Clean up resources and delete display task
 */
void CategorySettingsActivity::onExit() {
  ActivityWithSubactivity::onExit();

  if (renderingMutex) {
    xSemaphoreTake(renderingMutex, portMAX_DELAY);
  }

  if (displayTaskHandle) {
    vTaskDelete(displayTaskHandle);
    displayTaskHandle = nullptr;
  }

  if (renderingMutex) {
    xSemaphoreGive(renderingMutex);
    vSemaphoreDelete(renderingMutex);
    renderingMutex = nullptr;
  }
}

void CategorySettingsActivity::navigateToSelectedMenu() {
  if (tabSelectorIndex == 0 && onTabRecent) {
    onTabRecent();
    return;
  }
  if (tabSelectorIndex == 1 && onTabLibrary) {
    onTabLibrary();
    return;
  }
  if (tabSelectorIndex == 3 && onTabSync) {
    onTabSync();
    return;
  }
  if (tabSelectorIndex == 4 && onTabStatistics) {
    onTabStatistics();
    return;
  }
}

/**
 * @brief Toggles expansion state of a group
 */
void CategorySettingsActivity::toggleGroup(GroupType group) {
  if (group == GroupType::THEME) {
    exitActivity();
    enterNewActivity(new ThemePickerActivity(renderer, mappedInput, [this] {
      exitActivity();
      updateRequired = true;
    }));
    return;
  }
  openGroup(group);
}

void CategorySettingsActivity::openGroup(const GroupType group) {
  detailGroup = group;
  groupOpen = true;
  detailScroll = 0;
  groupExpanded_.fill(false);
  groupExpanded_[groupIndex(group)] = true;
  setupMenu();
  selectedIndex = -1;
  updateRequired = true;
}

void CategorySettingsActivity::closeGroup() {
  groupOpen = false;
  detailGroup = GroupType::NONE;
  detailScroll = 0;
  groupExpanded_.fill(false);
  setupMenu();
  selectedIndex = -1;
  scrollOffset = 0;
  updateRequired = true;
}

void CategorySettingsActivity::detailRows(std::vector<int>& rows) const {
  rows.clear();
  for (int i = 0; i < static_cast<int>(menuItems.size()); ++i) {
    const MenuEntry& entry = menuItems[static_cast<size_t>(i)];
    if (entry.group == detailGroup && entry.type != SettingType::SEPARATOR) {
      rows.push_back(i);
    }
  }
}

bool CategorySettingsActivity::groupInput() {
  if (!groupOpen || selectorOpen || subActivity) return false;

  std::vector<int> rows;
  detailRows(rows);
  const bool actionList = detailGroup == GroupType::DEVICE_ACTIONS;
  const bool appsStyleList = detailGroup == GroupType::DEVICE_ADVANCED;
  const int itemFont = systemFontId();
  const int subtitleFont = systemFontIdForPointSize(8);
  const int rowHeight = actionList ? actionRowHeight(renderer, itemFont, subtitleFont)
                                   : appsStyleList ? SettingsListLayout::kPageRowHeight
                                                   : SettingsListLayout::kRowHeight;
  const int rowStep = actionList ? rowHeight + kActionRowGap : rowHeight;
  const int listTop = actionList ? SettingsListLayout::kHeaderContentTop + 5
                                 : SettingsListLayout::kHeaderContentTop;
  const int visible = std::max(1, (renderer.getScreenHeight() - listTop - 10 + (actionList ? kActionRowGap : 0)) / rowStep);

  if (mappedInput.hasTouch() && mappedInput.wasTouchSwipeUp()) {
    closeGroup();
    return true;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    closeGroup();
    return true;
  }

  if (mappedInput.hasTouch()) {
    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
      const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
      const int closeLeft = renderer.getScreenWidth() - navigation::Menu::leftMargin - navigation::Menu::iconSize;
      if (tapX >= closeLeft && tapX < closeLeft + navigation::Menu::iconSize && tapY >= navigation::Menu::headerContentTop &&
          tapY < navigation::Menu::headerContentTop + navigation::Menu::iconSize) {
        closeGroup();
        return true;
      }
      if (tapY >= listTop && tapY < listTop + visible * rowHeight) {
        const int rowOffset = tapY - listTop;
        const int rowInPage = rowOffset / rowStep;
        const int rowY = listTop + rowInPage * rowStep;
        if (actionList && tapY >= rowY + rowHeight) {
          return true;
        }
        const int row = detailScroll + rowInPage;
        if (row >= 0 && row < static_cast<int>(rows.size())) {
          selectedIndex = rows[static_cast<size_t>(row)];
          const MenuEntry& selected = menuItems[static_cast<size_t>(selectedIndex)];
          if (selected.type == SettingType::TOGGLE) {
            selected.change(0);
            selectedIndex = -1;
          } else if (selected.type == SettingType::ENUM || selected.type == SettingType::VALUE) {
            openSelectorForSelected();
            selectedIndex = -1;
          } else if (selected.type == SettingType::ACTION) {
            selected.change(0);
            selectedIndex = -1;
          }
          return true;
        }
      }
      closeGroup();
      return true;
    }
  }
  return false;
}

void CategorySettingsActivity::renderGroupPage() {
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  const int titleFont = systemFontIdForPointSize(SettingsListLayout::kHeaderFontSize);
  const int itemFont = systemFontId();
  const int subtitleFont = systemFontIdForPointSize(8);
  const bool actionList = detailGroup == GroupType::DEVICE_ACTIONS;
  const bool appsStyleList = detailGroup == GroupType::DEVICE_ADVANCED;
  const int rowHeight = actionList ? actionRowHeight(renderer, itemFont, subtitleFont)
                                   : appsStyleList ? SettingsListLayout::kPageRowHeight
                                                   : SettingsListLayout::kRowHeight;
  const int rowGap = actionList ? kActionRowGap : 0;
  const int rowStep = rowHeight + rowGap;
  const int listTop = actionList ? SettingsListLayout::kHeaderContentTop + 5
                                 : SettingsListLayout::kHeaderContentTop;
  const int visible = std::max(1, (pageHeight - listTop - 10 + rowGap) / rowStep);

  std::vector<int> rows;
  detailRows(rows);
  const int maxScroll = std::max(0, static_cast<int>(rows.size()) - visible);
  detailScroll = std::max(0, std::min(detailScroll, maxScroll));

  const char* title = "Settings";
  const auto titleEntry = std::find_if(menuItems.begin(), menuItems.end(), [this](const MenuEntry& entry) {
    return entry.type == SettingType::SEPARATOR && entry.group == detailGroup && entry.name;
  });
  if (titleEntry != menuItems.end()) title = titleEntry->name;
  const char* translatedTitle = LanguageManager::translateText(title ? title : "");
  const std::string shownTitle = renderer.text.truncate(titleFont, translatedTitle ? translatedTitle : "",
                                                         std::max(8, pageWidth - 100), EpdFontFamily::BOLD);
  constexpr int headerTop = navigation::Menu::headerContentTop;
  constexpr int headerSize = navigation::Menu::iconSize;
  const int titleY = headerTop + (headerSize - renderer.text.getLineHeight(titleFont)) / 2 - 2;
  renderer.text.render(titleFont, navigation::Menu::leftMargin, titleY, shownTitle.c_str(), true,
                       EpdFontFamily::BOLD);
  renderer.bitmap.iconScaled(Close, pageWidth - navigation::Menu::leftMargin - headerSize, headerTop, 40, 40,
                             headerSize, headerSize);

  for (int i = 0; i < visible && detailScroll + i < static_cast<int>(rows.size()); ++i) {
    const int index = rows[static_cast<size_t>(detailScroll + i)];
    const MenuEntry& entry = menuItems[static_cast<size_t>(index)];
    const int itemY = listTop + i * rowStep;
    const int textX = SettingsListLayout::kDividerInset;
    const char* translatedName = LanguageManager::translateText(entry.name ? entry.name : "");
    const char* rawDescription = actionList ? actionDescription(entry.name) : "";
    const char* translatedDescription = LanguageManager::translateText(rawDescription);
    const bool hasDescription = actionList && rawDescription[0] != '\0';
    const int titleY = hasDescription ? itemY + actionTextTopPadding(renderer, itemFont)
                                      : itemY + (rowHeight - renderer.text.getLineHeight(itemFont)) / 2;
    const int textY = titleY;
    const char* rawValue = entry.getValueText ? entry.getValueText() : "";
    const char* translatedValue = LanguageManager::translateText(rawValue ? rawValue : "");
    const bool useCheckbox = entry.type == SettingType::TOGGLE && entry.valuePtr;
    const int valueRight = pageWidth - SettingsListLayout::kDividerInset;
    const int controlLeft = useCheckbox ? valueRight - Toggle::width : valueRight;
    std::string shownValue;
    int renderedValueLeft = controlLeft;
    if (!useCheckbox && translatedValue && translatedValue[0] != '\0') {
      shownValue = renderer.text.truncate(itemFont, translatedValue, std::max(8, pageWidth / 2 - 20),
                                          EpdFontFamily::REGULAR);
      renderedValueLeft = valueRight - renderer.text.getWidth(itemFont, shownValue.c_str(),
                                                               EpdFontFamily::REGULAR);
    }
    const int actionRight = pageWidth - SettingsListLayout::kDividerInset - kActionCaretSize - kActionCaretGap;
    const int labelRight = actionList ? actionRight : renderedValueLeft;
    const int labelMaxWidth = std::max(8, labelRight - 20 - textX);
    const std::string shownName = renderer.text.truncate(itemFont, translatedName ? translatedName : "",
                                                         labelMaxWidth, EpdFontFamily::REGULAR);
    renderer.text.render(itemFont, textX, textY, shownName.c_str(), true, EpdFontFamily::REGULAR);
    if (hasDescription) {
      const std::string shownDescription = renderer.text.truncate(
          subtitleFont, translatedDescription ? translatedDescription : "", labelMaxWidth,
          EpdFontFamily::REGULAR);
      renderer.text.renderGray(subtitleFont, textX, titleY + renderer.text.getLineHeight(itemFont) + 4,
                               shownDescription.c_str(), true, EpdFontFamily::REGULAR);
    }
    if (actionList) {
      renderer.bitmap.icon(LibraryFilterRight, pageWidth - SettingsListLayout::kDividerInset - kActionCaretSize,
                           itemY + (rowHeight - kActionCaretSize) / 2, kActionCaretSize, kActionCaretSize);
    }
    if (useCheckbox) {
      ReaderFontSettingsDraw::drawToggleCheckbox(renderer, pageWidth - SettingsListLayout::kDividerInset, itemY,
                                                  rowHeight, false,
                                                  SETTINGS.*(entry.valuePtr) != 0);
    } else {
      if (!shownValue.empty()) {
        const int valueWidth = renderer.text.getWidth(itemFont, shownValue.c_str(), EpdFontFamily::REGULAR);
        renderer.text.render(itemFont, pageWidth - SettingsListLayout::kDividerInset - valueWidth, textY,
                             shownValue.c_str(), true,
                             EpdFontFamily::REGULAR);
      }
    }
    if (i + 1 < visible && detailScroll + i + 1 < static_cast<int>(rows.size())) {
      const int dividerY = itemY + rowHeight - 1;
      renderer.line.render(SettingsListLayout::kDividerInset, dividerY,
                           pageWidth - SettingsListLayout::kDividerInset, dividerY, true,
                           LineRender::Style::Dotted);
    }
  }
}

/**
 * @brief Sets up the menu structure based on expansion states
 */
void CategorySettingsActivity::setupMenu() {
  menuItems.clear();

  for (int i = 0; i < settingsCount; i++) {
    const auto& setting = settingsList[i];
    const SettingInfo* const settingPtr = &setting;

    if (setting.type == SettingType::SEPARATOR) {
      MenuEntry entry;
      entry.name = setting.name;
      entry.type = SettingType::SEPARATOR;
      entry.group = setting.group;
      entry.valuePtr = nullptr;
      entry.valueRange = {0, 0, 0};
      entry.setting = settingPtr;
      entry.getValueText = []() -> const char* { return ""; };
      entry.change = [](int) {};
      menuItems.push_back(entry);
    } else {
      if (setting.group == GroupType::NONE || isGroupExpanded(setting.group)) {
        MenuEntry entry;
        entry.name = setting.name;
        entry.type = setting.type;
        entry.valuePtr = setting.valuePtr;
        entry.valueRange = setting.valueRange;
        entry.group = setting.group;
        entry.setting = settingPtr;

        if (setting.type == SettingType::INFO) {
          entry.getValueText = [settingPtr]() -> const char* {
            return settingPtr->enumValues.empty() ? "" : settingPtr->enumValues[0].c_str();
          };
          entry.change = [](int) {};
        }
        if (setting.type == SettingType::TOGGLE) {
          entry.getValueText = [settingPtr]() -> const char* {
            return (SETTINGS.*(settingPtr->valuePtr)) ? "ON" : "OFF";
          };
          entry.change = [this, settingPtr](int) {
            SETTINGS.*(settingPtr->valuePtr) = !(SETTINGS.*(settingPtr->valuePtr));
            SETTINGS.saveToFile();
            updateRequired = true;
          };
        }
        if (setting.type == SettingType::ENUM) {
          if (setting.name != nullptr &&
              (strcmp(setting.name, "Font Family") == 0 || strcmp(setting.name, "System font") == 0)) {
            entry.getValueText = [settingPtr]() -> const char* {
              thread_local std::string tls;
              tls = FontManager::readerFontFamilyLabel(SETTINGS.*(settingPtr->valuePtr));
              return tls.c_str();
            };
            entry.change = [this, settingPtr](int delta) {
              int current = SETTINGS.*(settingPtr->valuePtr);
              const int n = static_cast<int>(FontManager::readerFontFamilyOptionCount());
              if (n <= 0) {
                return;
              }
              int newVal = current + delta;
              if (newVal < 0) {
                newVal = n - 1;
              }
              if (newVal >= n) {
                newVal = 0;
              }
              SETTINGS.*(settingPtr->valuePtr) = static_cast<uint8_t>(newVal);
              SETTINGS.saveToFile();
              updateRequired = true;
            };
          } else {
            entry.getValueText = [settingPtr]() -> const char* {
              const int current = SETTINGS.*(settingPtr->valuePtr);
              if (!settingPtr->enumOptionValues.empty() &&
                  settingPtr->enumOptionValues.size() == settingPtr->enumValues.size()) {
                for (size_t i = 0; i < settingPtr->enumOptionValues.size(); ++i) {
                  if (settingPtr->enumOptionValues[i] == current) {
                    return settingPtr->enumValues[i].c_str();
                  }
                }
                return "Unknown";
              }
              if (current >= 0 && current < (int)settingPtr->enumValues.size()) {
                return settingPtr->enumValues[current].c_str();
              }
              return "Unknown";
            };
            entry.change = [this, settingPtr](int delta) {
              if (!settingPtr->enumOptionValues.empty() &&
                  settingPtr->enumOptionValues.size() == settingPtr->enumValues.size()) {
                int currentIndex = 0;
                const int current = SETTINGS.*(settingPtr->valuePtr);
                for (size_t i = 0; i < settingPtr->enumOptionValues.size(); ++i) {
                  if (settingPtr->enumOptionValues[i] == current) {
                    currentIndex = static_cast<int>(i);
                    break;
                  }
                }
                int newIndex = currentIndex + delta;
                if (newIndex < 0) newIndex = static_cast<int>(settingPtr->enumOptionValues.size()) - 1;
                if (newIndex >= static_cast<int>(settingPtr->enumOptionValues.size())) newIndex = 0;
                SETTINGS.*(settingPtr->valuePtr) = settingPtr->enumOptionValues[static_cast<size_t>(newIndex)];
                markManualTimezoneSelection(settingPtr->valuePtr);
              } else {
                int current = SETTINGS.*(settingPtr->valuePtr);
                int newVal = current + delta;
                if (newVal < 0) newVal = settingPtr->enumValues.size() - 1;
                if (newVal >= (int)settingPtr->enumValues.size()) newVal = 0;
                SETTINGS.*(settingPtr->valuePtr) = newVal;
                markManualTimezoneSelection(settingPtr->valuePtr);
              }
              SETTINGS.saveToFile();
              updateRequired = true;
            };
          }
        }
        if (setting.type == SettingType::VALUE) {
          entry.getValueText = [settingPtr]() -> const char* {
            static char buffer[32];
            snprintf(buffer, sizeof(buffer), "%d", SETTINGS.*(settingPtr->valuePtr));
            return buffer;
          };
          entry.change = [this, settingPtr](int delta) {
            int current = SETTINGS.*(settingPtr->valuePtr);
            int newVal = current + (delta * settingPtr->valueRange.step);
            if (newVal < settingPtr->valueRange.min) newVal = settingPtr->valueRange.max;
            if (newVal > settingPtr->valueRange.max) newVal = settingPtr->valueRange.min;
            SETTINGS.*(settingPtr->valuePtr) = newVal;
            SETTINGS.saveToFile();
            updateRequired = true;
          };
        }
        if (setting.type == SettingType::ACTION) {
          entry.getValueText = []() -> const char* { return ""; };
          entry.change = [this, settingPtr](int) {
            if (strcmp(settingPtr->name, "Index your library") == 0) {
              if (onIndexLibrary) {
                onIndexLibrary();
              }
              return;
            }
            if (strcmp(settingPtr->name, "Generate Metadata") == 0) {
              exitActivity();
              enterNewActivity(new MetadataGeneratorActivity(renderer, mappedInput, [this] {
                exitActivity();
                updateRequired = true;
              }));
              return;
            }
            if (strcmp(settingPtr->name, "Delete Cache") == 0) {
              exitActivity();
              enterNewActivity(new ClearCacheActivity(renderer, mappedInput, [this] {
                exitActivity();
                updateRequired = true;
              }));
              return;
            }
#if FREEINK_CAP_BLE_HID_HOST
            if (strcmp(settingPtr->name, "Bluetooth") == 0) {
              exitActivity();
              enterNewActivity(new BluetoothActivity(renderer, mappedInput, [this] {
                exitActivity();
                updateRequired = true;
              }));
              return;
            }
#endif
            if (strcmp(settingPtr->name, "Language") == 0) {
              exitActivity();
              enterNewActivity(new LanguageManagerActivity(renderer, mappedInput, [this] {
                exitActivity();
                updateRequired = true;
              }));
              return;
            }
            if (strcmp(settingPtr->name, "Theme") == 0) {
              exitActivity();
              enterNewActivity(new ThemePickerActivity(renderer, mappedInput, [this] {
                exitActivity();
                updateRequired = true;
              }));
              return;
            }
            if (strcmp(settingPtr->name, "Choose clock") == 0 || strcmp(settingPtr->name, "Face") == 0) {
              exitActivity();
              enterNewActivity(new ClockStylePickerActivity(renderer, mappedInput, [this] {
                exitActivity();
                updateRequired = true;
              }));
              return;
            }
            if (strcmp(settingPtr->name, "Sync") == 0) {
              exitActivity();
              enterNewActivity(new TimeSyncActivity(renderer, mappedInput, [this] {
                exitActivity();
                updateRequired = true;
              }));
              return;
            }
            updateRequired = true;
          };
        }

        menuItems.push_back(entry);
      }
    }
  }
}

/**
 * @brief Applies a delta change to the currently selected menu item
 */
void CategorySettingsActivity::applyChange(int delta) {
  if (selectedIndex < 0 || selectedIndex >= (int)menuItems.size()) return;
  const auto& selected = menuItems[selectedIndex];
  if (selected.type == SettingType::SEPARATOR) return;

  if (selected.type == SettingType::ACTION) return;
  selected.change(delta);
}

int CategorySettingsActivity::selectedOptionIndex(const MenuEntry& entry) const {
  if (!entry.valuePtr) {
    return 0;
  }
  const auto* setting = entry.setting;
  const int current = SETTINGS.*(entry.valuePtr);
  if (entry.type == SettingType::VALUE) {
    const int step = std::max(1, static_cast<int>(entry.valueRange.step));
    return std::max(0, (current - static_cast<int>(entry.valueRange.min)) / step);
  }
  if (entry.type == SettingType::ENUM && setting && !setting->enumOptionValues.empty() &&
      setting->enumOptionValues.size() == setting->enumValues.size()) {
    for (size_t i = 0; i < setting->enumOptionValues.size(); ++i) {
      if (setting->enumOptionValues[i] == current) {
        return static_cast<int>(i);
      }
    }
    return 0;
  }
  return std::max(0, current);
}

void CategorySettingsActivity::applySelectedOption(MenuEntry& entry, const int optionIndex) {
  if (!entry.valuePtr) {
    return;
  }
  const auto* setting = entry.setting;
  if (entry.type == SettingType::VALUE) {
    const int step = std::max(1, static_cast<int>(entry.valueRange.step));
    const int value = static_cast<int>(entry.valueRange.min) + optionIndex * step;
    SETTINGS.*(entry.valuePtr) = static_cast<uint8_t>(
        std::max(static_cast<int>(entry.valueRange.min), std::min(static_cast<int>(entry.valueRange.max), value)));
  } else if (setting && !setting->enumOptionValues.empty() &&
             setting->enumOptionValues.size() == setting->enumValues.size() && optionIndex >= 0 &&
             optionIndex < static_cast<int>(setting->enumOptionValues.size())) {
    SETTINGS.*(entry.valuePtr) = setting->enumOptionValues[static_cast<size_t>(optionIndex)];
  } else {
    SETTINGS.*(entry.valuePtr) = static_cast<uint8_t>(optionIndex);
  }
  markManualTimezoneSelection(entry.valuePtr);
  SETTINGS.saveToFile();
}

void CategorySettingsActivity::openSelectorForSelected() {
  if (selectedIndex < 0 || selectedIndex >= static_cast<int>(menuItems.size())) {
    return;
  }
  const auto& entry = menuItems[selectedIndex];
  if (entry.type != SettingType::ENUM && entry.type != SettingType::VALUE && entry.type != SettingType::TOGGLE) {
    return;
  }

  selectorOptions.clear();
  selectorValues.clear();
  if (entry.type == SettingType::TOGGLE) {
    selectorOptions = {"Off", "On"};
  } else if (entry.type == SettingType::ENUM) {
    if (entry.name != nullptr && strcmp(entry.name, "Font Family") == 0) {
      selectorOptions = FontManager::readerFontFamilyEnumLabels();
    } else if (entry.setting) {
      selectorOptions = entry.setting->enumValues;
    }
  } else {
    const int step = std::max(1, static_cast<int>(entry.valueRange.step));
    for (int value = entry.valueRange.min; value <= entry.valueRange.max; value += step) {
      char buffer[16];
      std::snprintf(buffer, sizeof(buffer), "%d", value);
      selectorOptions.emplace_back(buffer);
    }
  }
  if (selectorOptions.empty()) {
    return;
  }

  selectorMode = kSelectorModeSetting;
  selectorOpen = true;
  selectorSourceIndex = selectedIndex;
  selectorSelectedIndex = std::min(selectedOptionIndex(entry), static_cast<int>(selectorOptions.size()) - 1);
  selectorScrollOffset = std::max(0, selectorSelectedIndex - 2);
  updateRequired = true;
}

bool CategorySettingsActivity::rebuildSleepImageIndex() {
  SdMan.mkdir("/.system");

  std::vector<std::pair<std::string, std::string>> images;
  auto dir = SdMan.open("/sleep");
  if (dir && dir.isDirectory()) {
    char name[256];
    while (auto file = dir.openNextFile()) {
      file.getName(name, sizeof(name));
      std::string filename = name;
      if (!filename.empty() && filename[0] != '.' && isSupportedSleepImageFile(filename)) {
        images.emplace_back(filename, filename);
      }
      file.close();
    }
    dir.close();
  }

  std::sort(images.begin(), images.end(),
            [](const std::pair<std::string, std::string>& a, const std::pair<std::string, std::string>& b) {
              return a.first < b.first;
            });

  if (SdMan.exists("/sleep.bmp")) {
    images.emplace_back("/sleep.bmp", "sleep.bmp (SD root)");
  }
  if (SdMan.exists("/sleep.jpg")) {
    images.emplace_back("/sleep.jpg", "sleep.jpg (SD root)");
  }
  if (SdMan.exists("/sleep.jpeg")) {
    images.emplace_back("/sleep.jpeg", "sleep.jpeg (SD root)");
  }

  FsFile idxFile;
  if (!SdMan.openFileForWrite("SLP", kSleepImageIndexPath, idxFile)) {
    return false;
  }
  for (const auto& image : images) {
    writeString(idxFile, image.first);
    idxFile.write('\t');
    writeString(idxFile, image.second);
    idxFile.write('\n');
  }
  idxFile.close();
  return true;
}

void CategorySettingsActivity::loadSleepImageIndexRows() {
  if (!SdMan.exists(kSleepImageIndexPath)) {
    rebuildSleepImageIndex();
  }

  FsFile idxFile;
  if (!SdMan.openFileForRead("SLP", kSleepImageIndexPath, idxFile)) {
    return;
  }

  std::string line;
  while (idxFile.available()) {
    const int c = idxFile.read();
    if (c < 0) {
      break;
    }
    if (c == '\n' || c == '\r') {
      if (!line.empty()) {
        const size_t tab = line.find('\t');
        if (tab != std::string::npos) {
          selectorValues.push_back(line.substr(0, tab));
          selectorOptions.push_back(line.substr(tab + 1));
        }
        line.clear();
      }
      continue;
    }
    line.push_back(static_cast<char>(c));
  }
  if (!line.empty()) {
    const size_t tab = line.find('\t');
    if (tab != std::string::npos) {
      selectorValues.push_back(line.substr(0, tab));
      selectorOptions.push_back(line.substr(tab + 1));
    }
  }
  idxFile.close();
}

void CategorySettingsActivity::openSleepImageSelector() {
  selectorMode = kSelectorModeSleepImage;
  selectorSourceIndex = selectedIndex;
  selectorOptions.clear();
  selectorValues.clear();
  selectorOptions.emplace_back("Refresh");
  selectorValues.emplace_back(kSleepImageRefreshValue);
  selectorOptions.emplace_back("Random");
  selectorValues.emplace_back("");
  loadSleepImageIndexRows();

  selectorSelectedIndex = 1;
  for (size_t i = 0; i < selectorValues.size(); ++i) {
    if (selectorValues[i] == SETTINGS.sleepCustomBmp) {
      selectorSelectedIndex = static_cast<int>(i);
      break;
    }
  }
  selectorScrollOffset = std::max(0, selectorSelectedIndex - 2);
  selectorOpen = true;
  updateRequired = true;
}

void CategorySettingsActivity::applySleepImageSelection() {
  if (selectorSelectedIndex < 0 || selectorSelectedIndex >= static_cast<int>(selectorValues.size())) {
    return;
  }
  const std::string value = selectorValues[selectorSelectedIndex];
  SETTINGS.setSleepCustomBmpFromInput(value.c_str());
  SETTINGS.saveToFile();
}

void CategorySettingsActivity::moveSelector(const int delta) {
  if (!selectorOpen || selectorOptions.empty()) {
    return;
  }
  selectorSelectedIndex += delta;
  if (selectorSelectedIndex < 0) {
    selectorSelectedIndex = static_cast<int>(selectorOptions.size()) - 1;
  }
  if (selectorSelectedIndex >= static_cast<int>(selectorOptions.size())) {
    selectorSelectedIndex = 0;
  }
  constexpr int visibleRows = 5;
  if (selectorSelectedIndex < selectorScrollOffset) {
    selectorScrollOffset = selectorSelectedIndex;
  } else if (selectorSelectedIndex >= selectorScrollOffset + visibleRows) {
    selectorScrollOffset = selectorSelectedIndex - visibleRows + 1;
  }
  updateRequired = true;
}

void CategorySettingsActivity::selectorPage(const int delta) {
  constexpr int pageRows = 5;
  moveSelector(delta * pageRows);
}

void CategorySettingsActivity::closeSelector(const bool save) {
  if (!selectorOpen) {
    return;
  }
  if (save && selectorMode == kSelectorModeSleepImage) {
    if (selectorSelectedIndex >= 0 && selectorSelectedIndex < static_cast<int>(selectorValues.size()) &&
        selectorValues[selectorSelectedIndex] == kSleepImageRefreshValue) {
      rebuildSleepImageIndex();
      openSleepImageSelector();
      return;
    }
    applySleepImageSelection();
  } else if (save && selectorSourceIndex >= 0 && selectorSourceIndex < static_cast<int>(menuItems.size())) {
    applySelectedOption(menuItems[selectorSourceIndex], selectorSelectedIndex);
  }
  selectorOpen = false;
  selectorMode = kSelectorModeSetting;
  selectorSourceIndex = -1;
  selectorSelectedIndex = 0;
  selectorScrollOffset = 0;
  selectorOptions.clear();
  selectorValues.clear();
  updateRequired = true;
}

/**
 * @brief Main loop handling input and state updates
 */
void CategorySettingsActivity::loop() {
  if (subActivity) {
    subActivity->loop();
    return;
  }

  if (selectorOpen) {
    if (mappedInput.hasTouch() && (mappedInput.wasTouchSwipeUp() || mappedInput.wasTouchSwipeDown())) {
      const int visibleRows =
          embedded && !groupOpen
              ? std::max(1, std::min(static_cast<int>(selectorOptions.size()),
                                    (renderer.getScreenHeight() - SettingsListLayout::kHeaderContentTop - 10) /
                                        SettingsListLayout::kRowHeight))
              : PopUp::bounds(renderer, static_cast<int>(selectorOptions.size()),
                              SettingsListLayout::kHeaderContentTop + UiPage::LIST_ITEM_HEIGHT + 10 + kEmbeddedListTopExtra)
                    .rows;
      const int maxScroll = std::max(0, static_cast<int>(selectorOptions.size()) - visibleRows);
      const int page = std::max(1, visibleRows);
      if (mappedInput.wasTouchSwipeUp()) {
        selectorScrollOffset = std::min(selectorScrollOffset + page, maxScroll);
      } else {
        selectorScrollOffset = std::max(0, selectorScrollOffset - page);
      }
      selectorSelectedIndex = std::min(selectorScrollOffset, static_cast<int>(selectorOptions.size()) - 1);
      updateRequired = true;
      return;
    }

    if (embedded && !groupOpen && mappedInput.hasTouch()) {
      float tapNx = 0.0f;
      float tapNy = 0.0f;
      if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
        const int pageWidth = renderer.getScreenWidth();
        const int pageHeight = renderer.getScreenHeight();
        const int tapX = static_cast<int>(tapNx * pageWidth);
        const int tapY = static_cast<int>(tapNy * pageHeight);
        const int listTop = SettingsListLayout::kHeaderContentTop;
        const int rowHeight = SettingsListLayout::kRowHeight;
        const int rows = std::max(0, std::min(static_cast<int>(selectorOptions.size()),
                                              (pageHeight - listTop - 10) / rowHeight));

        const int closeLeft = pageWidth - navigation::Menu::leftMargin - navigation::Menu::iconSize;
        if (tapX >= closeLeft && tapX < closeLeft + navigation::Menu::iconSize && tapY >= navigation::Menu::headerContentTop &&
            tapY < navigation::Menu::headerContentTop + navigation::Menu::iconSize) {
          closeSelector(false);
          return;
        }
        if (tapY >= listTop && tapY < listTop + rows * rowHeight) {
          const int optionIndex = selectorScrollOffset + (tapY - listTop) / rowHeight;
          if (optionIndex >= 0 && optionIndex < static_cast<int>(selectorOptions.size())) {
            selectorSelectedIndex = optionIndex;
            closeSelector(true);
            return;
          }
        }

        closeSelector(false);
        return;
      }
    }

    if (mappedInput.hasTouch()) {
      float tapNx = 0.0f, tapNy = 0.0f;
      if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
        const int pageWidth = renderer.getScreenWidth();
        const int pageHeight = renderer.getScreenHeight();
        const int contentTop = SettingsListLayout::kHeaderContentTop + UiPage::LIST_ITEM_HEIGHT + 10 + kEmbeddedListTopExtra;
        const PopUpBounds box = PopUp::bounds(renderer, static_cast<int>(selectorOptions.size()), contentTop);
        const int tapX = static_cast<int>(tapNx * pageWidth);
        const int tapY = static_cast<int>(tapNy * pageHeight);
        const int maxScroll = std::max(0, static_cast<int>(selectorOptions.size()) - box.rows);
        selectorScrollOffset = std::max(0, std::min(selectorScrollOffset, maxScroll));
        const int optionY = tapY - box.y - box.header;
        if (tapX >= box.x && tapX < box.x + box.width && optionY >= 0 && optionY < box.rows * box.row) {
          const int optionIndex = selectorScrollOffset + optionY / box.row;
          if (optionIndex >= 0 && optionIndex < static_cast<int>(selectorOptions.size())) {
            selectorSelectedIndex = optionIndex;
            closeSelector(true);
            return;
          }
        }
        closeSelector(false);
        return;
      }
    }
    if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
      closeSelector(false);
      return;
    }
    if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      closeSelector(true);
      return;
    }
    if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
      moveSelector(-1);
      return;
    }
    if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
      moveSelector(1);
      return;
    }
    if (mappedInput.wasPressed(MappedInputManager::Button::Left)) {
      selectorPage(-1);
      return;
    }
    if (mappedInput.wasPressed(MappedInputManager::Button::Right)) {
      selectorPage(1);
      return;
    }
    return;
  }

  if (groupOpen) {
    groupInput();
    return;
  }

  const bool leftPressed = mappedInput.wasPressed(tabPrevButton());
  const bool rightPressed = mappedInput.wasPressed(tabNextButton());
  bool confirmPressed = false;
  const bool backPressed = mappedInput.wasPressed(MappedInputManager::Button::Back);
  bool touchItem = false;

  if (mappedInput.hasTouch()) {
    if (mappedInput.wasTouchSwipeUp()) {
      const int maxScroll = std::max(0, static_cast<int>(menuItems.size()) - itemsPerPage);
      scrollOffset = std::min(scrollOffset + itemsPerPage, maxScroll);
      selectedIndex = -1;
      updateRequired = true;
      return;
    }
    if (mappedInput.wasTouchSwipeDown()) {
      scrollOffset = std::max(0, scrollOffset - itemsPerPage);
      selectedIndex = -1;
      updateRequired = true;
      return;
    }
  }

  if (mappedInput.hasTouch()) {
    float tapNx = 0.0f, tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
      const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
      const int startY = SettingsListLayout::kHeaderContentTop + UiPage::LIST_ITEM_HEIGHT + 10 + kEmbeddedListTopExtra;
      const int tappedIndex =
          TouchHitTest::uniformListIndex(tapY, startY, SettingsListLayout::kRowHeight, itemsPerPage, scrollOffset,
                                         static_cast<int>(menuItems.size()));
      if (tappedIndex >= 0) {
        const MenuEntry& entry = menuItems[static_cast<size_t>(tappedIndex)];
        if (entry.type == SettingType::ENUM && entry.name && strcmp(entry.name, "Font Size") == 0) {
          constexpr int iconSize = 30;
          constexpr int gap = 8;
          const int textX = entry.group == GroupType::NONE ? 20 : 28;
          const int valueLeft = std::max(textX + 88, renderer.getScreenWidth() * 38 / 100);
          const int valueRight = renderer.getScreenWidth() - 24;
          const char* value = entry.getValueText();
          const int valueWidth = renderer.text.getWidth(systemFontId(), value, EpdFontFamily::REGULAR);
          const int width = iconSize + gap + valueWidth + gap + iconSize;
          const int x = std::max(valueLeft, valueRight - width);
          const int rightX = x + iconSize + gap + valueWidth + gap;

          if (tapX >= x && tapX < x + iconSize) {
            entry.change(-1);
            selectedIndex = -1;
            updateRequired = true;
            return;
          }
          if (tapX >= rightX && tapX < rightX + iconSize) {
            entry.change(1);
            selectedIndex = -1;
            updateRequired = true;
            return;
          }
        }
        selectedIndex = tappedIndex;
        confirmPressed = true;
        touchItem = true;
      }
    }
  }

  if (leftPressed) {
    int newTabIndex = (tabSelectorIndex - 1 + tabCount) % tabCount;
    tabSelectorIndex = newTabIndex;

    if (newTabIndex != 2) {
      navigateToSelectedMenu();
      return;
    }

    updateRequired = true;
    return;
  }

  if (rightPressed) {
    int newTabIndex = (tabSelectorIndex + 1) % tabCount;
    tabSelectorIndex = newTabIndex;

    if (newTabIndex != 2) {
      navigateToSelectedMenu();
      return;
    }
    updateRequired = true;
    return;
  }

  if (handleTabBarTouch(mappedInput, renderer)) {
    return;
  }

  if (backPressed) {
    if (onHardwareBack) {
      onHardwareBack();
    } else {
      onGoBack();
    }
    return;
  }

  bool needRedraw = false;

  if (confirmPressed) {
    if (selectedIndex >= 0 && selectedIndex < (int)menuItems.size()) {
      const auto& selected = menuItems[selectedIndex];
      if (selected.type == SettingType::SEPARATOR) {
        toggleGroup(selected.group);
        needRedraw = true;
      } else if (selected.type == SettingType::ACTION) {
        selected.change(0);
        needRedraw = true;
      } else if (selected.type == SettingType::INFO) {
      } else if (selected.type == SettingType::TOGGLE) {
        selected.change(0);
        needRedraw = true;
      } else if (selected.type == SettingType::ENUM || selected.type == SettingType::VALUE) {
        openSelectorForSelected();
      } else {
        applyChange(1);
        needRedraw = true;
      }
      if (touchItem) {
        selectedIndex = -1;
      }
    }
  }

  if (needRedraw) {
    updateRequired = true;
  }
}

void CategorySettingsActivity::renderEmbedded() {
  if (!embedded || subActivity) return;
  render();
  updateRequired = false;
}

bool CategorySettingsActivity::takeRenderRequest() {
  if (!embedded || subActivity || !updateRequired) return false;
  updateRequired = false;
  return true;
}

/**
 * @brief Display task loop for periodic rendering
 */
void CategorySettingsActivity::displayTaskLoop() {
  while (true) {
    if (updateRequired && !subActivity) {
      updateRequired = false;
      if (renderingMutex) {
        xSemaphoreTake(renderingMutex, portMAX_DELAY);
        render();
        if (!halfRefreshOnLoadApplied_) {
          halfRefreshOnLoadApplied_ = true;
          SETTINGS.runHalfRefreshOnLoadIfEnabled(renderer, SystemSetting::RefreshOnLoadPage::Settings);
        }
        xSemaphoreGive(renderingMutex);
      }
    }
    vTaskDelay(10 / portTICK_PERIOD_MS);
  }
}

void CategorySettingsActivity::renderSelectorOverlay() {
  if (!selectorOpen || selectorOptions.empty()) {
    return;
  }

  if (embedded && !groupOpen) {
    const int pageWidth = renderer.getScreenWidth();
    const int pageHeight = renderer.getScreenHeight();
    const int titleFont = systemFontId();
    const int itemFont = systemFontId();
    constexpr int rowHeight = SettingsListLayout::kRowHeight;
    const int listTop = SettingsListLayout::kHeaderContentTop;
    const int rows = std::max(0, std::min(static_cast<int>(selectorOptions.size()),
                                          (pageHeight - listTop - 10) / rowHeight));
    const int maxScroll = std::max(0, static_cast<int>(selectorOptions.size()) - rows);
    selectorScrollOffset = std::max(0, std::min(selectorScrollOffset, maxScroll));

    const char* title = "Select";
    if (selectorSourceIndex >= 0 && selectorSourceIndex < static_cast<int>(menuItems.size()) &&
        menuItems[selectorSourceIndex].name) {
      title = menuItems[selectorSourceIndex].name;
    }
    const char* translatedTitle = LanguageManager::translateText(title);
    const std::string shownTitle = renderer.text.truncate(titleFont, translatedTitle ? translatedTitle : "",
                                                           std::max(8, pageWidth - 100), EpdFontFamily::BOLD);
    constexpr int headerTop = navigation::Menu::headerContentTop;
    constexpr int headerSize = navigation::Menu::iconSize;
    const int titleY = headerTop + (headerSize - renderer.text.getLineHeight(titleFont)) / 2 - 2;
    renderer.text.render(titleFont, navigation::Menu::leftMargin, titleY, shownTitle.c_str(), true,
                         EpdFontFamily::BOLD);
    renderer.bitmap.iconScaled(Close, pageWidth - navigation::Menu::leftMargin - headerSize, headerTop, 40, 40,
                               headerSize, headerSize);

    for (int i = 0; i < rows; ++i) {
      const int optionIndex = selectorScrollOffset + i;
      const int rowY = listTop + i * rowHeight;
      const bool selected = optionIndex == selectorSelectedIndex;
      if (selected) {
        renderer.rectangle.fill(0, rowY, pageWidth, rowHeight, static_cast<int>(GfxRenderer::FillTone::Ink));
      }
      const int textY = rowY + (rowHeight - renderer.text.getLineHeight(itemFont)) / 2;
      const char* option = LanguageManager::translateText(selectorOptions[optionIndex].c_str());
      const std::string shownOption = renderer.text.truncate(itemFont, option ? option : "",
                                                             std::max(8, pageWidth - 40),
                                                             EpdFontFamily::REGULAR);
      renderer.text.render(itemFont, SettingsListLayout::kDividerInset, textY, shownOption.c_str(), !selected,
                           EpdFontFamily::REGULAR);
      if (i + 1 < rows) {
        renderer.line.render(SettingsListLayout::kDividerInset, rowY + rowHeight - 1,
                             pageWidth - SettingsListLayout::kDividerInset, rowY + rowHeight - 1, !selected,
                             LineRender::Style::Dotted);
      }
    }
    return;
  }

  const int contentTop = SettingsListLayout::kHeaderContentTop + UiPage::LIST_ITEM_HEIGHT + 10 + kEmbeddedListTopExtra;
  const PopUpBounds box = PopUp::bounds(renderer, static_cast<int>(selectorOptions.size()), contentTop);
  const int maxScroll = std::max(0, static_cast<int>(selectorOptions.size()) - box.rows);
  selectorScrollOffset = std::max(0, std::min(selectorScrollOffset, maxScroll));

  const char* title = "Select";
  if (selectorSourceIndex >= 0 && selectorSourceIndex < static_cast<int>(menuItems.size()) &&
      menuItems[selectorSourceIndex].name) {
    title = menuItems[selectorSourceIndex].name;
  }
  const char* translatedTitle = LanguageManager::translateText(title);
  std::vector<std::string> options;
  options.reserve(selectorOptions.size());
  for (const std::string& option : selectorOptions) {
    const char* translatedOption = LanguageManager::translateText(option.c_str());
    options.emplace_back(translatedOption ? translatedOption : "");
  }
  PopUp::background(renderer, box);
  PopUp::title(renderer, box, translatedTitle ? translatedTitle : "");
  PopUp::list(renderer, box, options, selectorSelectedIndex, selectorScrollOffset);
  PopUp::border(renderer, box);
}

/**
 * @brief Render the category settings screen
 */
void CategorySettingsActivity::render() {
  renderer.clearScreen();

  if (embedded && selectorOpen) {
    if (groupOpen) {
      renderGroupPage();
    }
    renderSelectorOverlay();
    return;
  }

  if (embedded && groupOpen) {
    renderGroupPage();
    return;
  }

  const auto pageWidth = renderer.getScreenWidth();

  int startY = SettingsListLayout::kHeaderContentTop + UiPage::LIST_ITEM_HEIGHT + 10 +
               kEmbeddedListTopExtra;

  const char* backLbl = selectorOpen ? "Cancel" : (backButtonLabel ? backButtonLabel : "\xC2\xAB Back");
  const char* confirmLbl = selectorOpen ? "Select" : "Open";
  const char* prevLbl = selectorOpen ? "Page -" : "";
  const char* nextLbl = selectorOpen ? "Page +" : "";
  const auto labels = mappedInput.mapLabels(backLbl, confirmLbl, prevLbl, nextLbl);

  constexpr int itemHeight = SettingsListLayout::kRowHeight;

  int visibleCount = 0;
  for (int i = 0; i < itemsPerPage && (i + scrollOffset) < (int)menuItems.size(); i++) {
    int index = i + scrollOffset;
    const auto& entry = menuItems[index];

    if (entry.type == SettingType::SEPARATOR && (entry.name == nullptr || entry.name[0] == '\0')) {
      continue;
    }

    int itemY = startY + (visibleCount * itemHeight);
    const bool hasNextItem = index + 1 < static_cast<int>(menuItems.size());

    if (entry.type == SettingType::SEPARATOR) {
      int textX = SettingsListLayout::kDividerInset;
      const int headingFont = systemFontId();
      const char* translatedName = LanguageManager::translateText(entry.name ? entry.name : "");
      const std::string shownName = renderer.text.truncate(headingFont, translatedName ? translatedName : "",
                                                           std::max(8, pageWidth - textX - 76),
                                                           EpdFontFamily::REGULAR);
      const int textY = centeredHeadingY(renderer, headingFont, itemY, itemHeight, shownName.c_str());
      renderer.text.render(headingFont, textX, textY, shownName.c_str(), true);

      constexpr int caretWidth = 32;
      constexpr int caretHeight = 30;
      renderer.bitmap.icon(LibraryFilterRight, pageWidth - 24 - caretWidth,
                           itemY + (itemHeight - caretHeight) / 2, caretWidth, caretHeight);

      if (hasNextItem) {
        renderer.line.render(SettingsListLayout::kDividerInset, itemY + itemHeight - 1,
                             pageWidth - SettingsListLayout::kDividerInset, itemY + itemHeight - 1, true,
                             LineRender::Style::Dotted);
      }
      visibleCount++;
      continue;
    }

    int textX = entry.group == GroupType::NONE ? SettingsListLayout::kDividerInset
                                               : SettingsListLayout::kDividerInset + 8;
    int textY = itemY + (itemHeight - renderer.text.getLineHeight(systemFontId())) / 2;
    const char* translatedName = LanguageManager::translateText(entry.name ? entry.name : "");
    const char* rawValue = entry.getValueText ? entry.getValueText() : "";
    const char* translatedValue = LanguageManager::translateText(rawValue ? rawValue : "");
    const bool useCheckbox = (entry.type == SettingType::TOGGLE && entry.valuePtr);
    const bool isFontFamily = entry.type == SettingType::ENUM && entry.name && strcmp(entry.name, "Font Family") == 0;
    const bool isFontSize = entry.type == SettingType::ENUM && entry.name && strcmp(entry.name, "Font Size") == 0;
    const int valueRight = pageWidth - SettingsListLayout::kDividerInset;
    int valueLeft = valueRight;
    int valueFont = systemFontId();
    std::string shownValue;
    if (useCheckbox) {
      valueLeft = valueRight - Toggle::width;
    } else if (isFontSize) {
      valueLeft = std::max(textX + 88, pageWidth * 38 / 100);
    } else if (translatedValue && translatedValue[0] != '\0') {
      valueFont = isFontFamily ? systemFontIdForPointSize(8) : systemFontId();
      shownValue = renderer.text.truncate(valueFont, translatedValue, std::max(8, pageWidth / 2 - 20),
                                           EpdFontFamily::REGULAR);
      valueLeft = valueRight - renderer.text.getWidth(valueFont, shownValue.c_str(), EpdFontFamily::REGULAR);
    }
    const int labelMaxWidth = std::max(8, valueLeft - 20 - textX);
    const std::string shownName = renderer.text.truncate(systemFontId(), translatedName ? translatedName : "",
                                                         labelMaxWidth, EpdFontFamily::REGULAR);
    renderer.text.render(systemFontId(), textX, textY, shownName.c_str(), true);

    if (useCheckbox) {
      ReaderFontSettingsDraw::drawToggleCheckbox(renderer, pageWidth - SettingsListLayout::kDividerInset, itemY,
                                                  itemHeight, false,
                                                 SETTINGS.*(entry.valuePtr) != 0);
    } else if (isFontFamily) {
      if (!shownValue.empty()) {
        ReaderFontSettingsDraw::drawFontFamilyRowValue(renderer, READER_SETTINGS.fontFamily,
                                                       pageWidth - SettingsListLayout::kDividerInset, itemY,
                                                       itemHeight, false, shownValue.c_str());
      }
    } else if (isFontSize) {
      const int valueAreaLeft = std::max(textX + 88, pageWidth * 38 / 100);
      drawValueStepper(renderer, entry.getValueText(), valueAreaLeft,
                       pageWidth - SettingsListLayout::kDividerInset, itemY, itemHeight);
    } else {
      if (!shownValue.empty()) {
        const int valW = renderer.text.getWidth(systemFontId(), shownValue.c_str(), EpdFontFamily::REGULAR);
        const int valY = itemY + (itemHeight - renderer.text.getLineHeight(systemFontId())) / 2;
        renderer.text.render(systemFontId(), pageWidth - valW - SettingsListLayout::kDividerInset, valY,
                             shownValue.c_str(), true);
      }
    }

    if (hasNextItem) {
      renderer.line.render(SettingsListLayout::kDividerInset, itemY + itemHeight - 1,
                           pageWidth - SettingsListLayout::kDividerInset, itemY + itemHeight - 1, true,
                           LineRender::Style::Dotted);
    }
    visibleCount++;
  }

  if ((int)menuItems.size() > itemsPerPage) {
    int listHeight = itemsPerPage * itemHeight;
    int thumbH = (itemsPerPage * listHeight) / menuItems.size();
    int thumbY = startY + (scrollOffset * listHeight) / menuItems.size();
    renderer.rectangle.fill(pageWidth - 4, thumbY, 2, thumbH, true);
  }

  if (selectorOpen) {
    renderSelectorOverlay();
  }

}
