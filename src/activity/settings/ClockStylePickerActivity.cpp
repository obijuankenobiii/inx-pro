/**
 * @file ClockStylePickerActivity.cpp
 * @brief Picker for date/time sleep screen clock designs.
 */

#include "ClockStylePickerActivity.h"

#include <GfxRenderer.h>

#include <algorithm>

#include "activity/page/SubPage.h"
#include "activity/page/components/global/Paginator.h"
#include "activity/settings/SettingsListLayout.h"
#include "state/SystemSetting.h"
#include "system/Fonts.h"
#include "system/MappedInputManager.h"
#include <ClockRender.h>

namespace {
constexpr int kPickerSideInset = UiLayout::PAGE_INSET;
constexpr int kPickerBottomInset = 20;
constexpr int kPickerRowGap = 10;
constexpr int kItemsPerPage = 3;

int pickerContentTop(const GfxRenderer& renderer) {
  // The preview row's label is drawn two pixels below its row box.
  return SettingsListLayout::tabTextTop(renderer) - 2;
}

int pickerRowHeight(const int screenHeight, const int contentTop) {
  return std::max(1, (screenHeight - contentTop - kPickerBottomInset -
                      kPickerRowGap * (kItemsPerPage - 1)) /
                         kItemsPerPage);
}

ClockRender::DateTimeView previewDateTime() {
  ClockRender::DateTimeView dt;
  dt.year = 2026;
  dt.month = 6;
  dt.day = 2;
  dt.hour = 10;
  dt.minute = 24;
  dt.weekday = 2;
  return dt;
}
}

void ClockStylePickerActivity::taskTrampoline(void* param) {
  auto* self = static_cast<ClockStylePickerActivity*>(param);
  self->displayTaskLoop();
}

void ClockStylePickerActivity::onEnter() {
  ActivityWithSubactivity::onEnter();
  renderingMutex = xSemaphoreCreateMutex();

  selectedIndex = SETTINGS.sleepClockStyle;
  if (selectedIndex >= ClockRender::styleCount()) {
    selectedIndex = 0;
  }
  itemsPerPage = kItemsPerPage;
  pageIndex = selectedIndex / itemsPerPage;

  updateRequired = true;



  xTaskCreate(&ClockStylePickerActivity::taskTrampoline, "ClockStylePickerTask", 8192, this, 1, &displayTaskHandle);
}

void ClockStylePickerActivity::onExit() {
  ActivityWithSubactivity::onExit();

  xSemaphoreTake(renderingMutex, portMAX_DELAY);
  if (displayTaskHandle) {
    vTaskDelete(displayTaskHandle);
    displayTaskHandle = nullptr;
  }
  vSemaphoreDelete(renderingMutex);
  renderingMutex = nullptr;
}

void ClockStylePickerActivity::displayTaskLoop() {
  while (true) {
    if (updateRequired && !subActivity) {
      updateRequired = false;
      xSemaphoreTake(renderingMutex, portMAX_DELAY);
      render();
      xSemaphoreGive(renderingMutex);
    }
    vTaskDelay(10 / portTICK_PERIOD_MS);
  }
}

void ClockStylePickerActivity::render() {
  const int pageWidth = renderer.getScreenWidth();
  const int pageHeight = renderer.getScreenHeight();
  const int styleCount = ClockRender::styleCount();
  const int pageCount = std::max(1, (styleCount + itemsPerPage - 1) / itemsPerPage);
  pageIndex = std::max(0, std::min(pageCount - 1, pageIndex));
  const int pageStart = pageIndex * itemsPerPage;
  const int pageItems = std::min(itemsPerPage, styleCount - pageStart);
  const int contentTop = pickerContentTop(renderer);
  const int rowHeight = pickerRowHeight(pageHeight, contentTop);

  renderer.clearScreen();
  SubPage::header(renderer, "Clock face");
  const auto dt = previewDateTime();
  for (int row = 0; row < pageItems; ++row) {
    const int index = pageStart + row;
    const int rowY = contentTop + row * (rowHeight + kPickerRowGap);
    const bool selected = index == selectedIndex;
    const char* name = ClockRender::styleName(static_cast<uint8_t>(index));
    const int labelFont = systemFontId();
    const int labelLineHeight = renderer.text.getLineHeight(labelFont);
    const int labelY = rowY + rowHeight - labelLineHeight - 2;
    const int previewY = rowY + 2;
    const int previewHeight = std::max(1, labelY - previewY - 2);

    if (row + 1 < pageItems) {
      const int dividerY = rowY + rowHeight + kPickerRowGap / 2;
      renderer.line.render(kPickerSideInset, dividerY, pageWidth - kPickerSideInset - 1, dividerY, true,
                           LineRender::Style::Dotted);
    }
    const int labelWidth = renderer.text.getWidth(labelFont, name);
    renderer.text.render(labelFont, (pageWidth - labelWidth) / 2, labelY, name, true, EpdFontFamily::REGULAR);
    if (selected) {
      constexpr int tagHorizontalPadding = 8;
      const char* activeText = "Active";
      const int tagHeight = labelLineHeight + 4;
      const int tagWidth = renderer.text.getWidth(labelFont, activeText) + tagHorizontalPadding * 2;
      const int tagX = pageWidth - kPickerSideInset - tagWidth;
      const int tagY = rowY;
      renderer.rectangle.fill(tagX, tagY, tagWidth, tagHeight, false);
      renderer.rectangle.render(tagX, tagY, tagWidth, tagHeight, true);
      renderer.text.render(labelFont, tagX + tagHorizontalPadding, tagY + 2, activeText, true,
                           EpdFontFamily::REGULAR);
    }
    int clockY = previewY;
    int clockHeight = previewHeight;
    constexpr int compactClockPadding = 20;
    if (clockHeight > compactClockPadding * 2) {
      clockY += compactClockPadding;
      clockHeight -= compactClockPadding * 2;
    }
    ClockRender::render(renderer, static_cast<uint8_t>(index), dt, true, kPickerSideInset, clockY,
                         std::max(1, pageWidth - kPickerSideInset * 2), clockHeight, true);
  }

  const int listHeight = rowHeight * itemsPerPage + kPickerRowGap * (itemsPerPage - 1);
  Paginator::render(renderer, pageIndex, pageCount, pageWidth - 10, contentTop, listHeight);

  renderer.displayBuffer();
}

void ClockStylePickerActivity::applySelection() {
  SETTINGS.sleepClockStyle = static_cast<uint8_t>(selectedIndex);
  SETTINGS.saveToFile();
  onBack();
}

void ClockStylePickerActivity::loop() {
  if (subActivity) {
    subActivity->loop();
    return;
  }


  if (SubPage::closeInput(renderer, mappedInput, onBack, false)) return;

  if (mappedInput.hasTouch()) {
    const bool swipeUp = mappedInput.wasTouchSwipeUpForRenderer(renderer);
    const bool swipeDown = mappedInput.wasTouchSwipeDownForRenderer(renderer);
    const bool swipeHorizontal = mappedInput.wasTouchSwipeLeftForRenderer(renderer) ||
                                 mappedInput.wasTouchSwipeRightForRenderer(renderer);
    if (swipeUp || swipeDown) {
      const int pageCount = std::max(1, (ClockRender::styleCount() + itemsPerPage - 1) / itemsPerPage);
      pageIndex = std::max(0, std::min(pageCount - 1, pageIndex + (swipeUp ? 1 : -1)));
      selectedIndex = std::min(ClockRender::styleCount() - 1, pageIndex * itemsPerPage);
      updateRequired = true;
      return;
    }
    if (swipeHorizontal) return;

    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int screenWidth = renderer.getScreenWidth();
      const int screenHeight = renderer.getScreenHeight();
      const int tapX = static_cast<int>(tapNx * screenWidth);
      const int tapY = static_cast<int>(tapNy * screenHeight);
      const int contentTop = pickerContentTop(renderer);
      const int rowHeight = pickerRowHeight(screenHeight, contentTop);
      if (tapX >= kPickerSideInset && tapX < screenWidth - kPickerSideInset && tapY >= contentTop) {
        const int row = (tapY - contentTop) / (rowHeight + kPickerRowGap);
        const int rowY = contentTop + row * (rowHeight + kPickerRowGap);
        const int pageStart = pageIndex * itemsPerPage;
        if (row >= 0 && row < itemsPerPage && pageStart + row < ClockRender::styleCount() &&
            tapY < rowY + rowHeight) {
          selectedIndex = pageStart + row;
          applySelection();
        }
      }
      return;
    }
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    onBack();
    return;
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
    applySelection();
    return;
  }

  bool needRedraw = false;

  if (mappedInput.wasPressed(MappedInputManager::Button::Up) || mappedInput.wasPressed(MappedInputManager::Button::Left)) {
    selectedIndex = (selectedIndex + ClockRender::styleCount() - 1) % ClockRender::styleCount();
    pageIndex = selectedIndex / itemsPerPage;
    needRedraw = true;
  } else if (mappedInput.wasPressed(MappedInputManager::Button::Down) || mappedInput.wasPressed(MappedInputManager::Button::Right)) {
    selectedIndex = (selectedIndex + 1) % ClockRender::styleCount();
    pageIndex = selectedIndex / itemsPerPage;
    needRedraw = true;
  }

  if (needRedraw) {
    updateRequired = true;
  }
}
