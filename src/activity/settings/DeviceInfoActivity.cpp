/**
 * @file DeviceInfoActivity.cpp
 * @brief Definitions for DeviceInfoActivity.
 */

#include "DeviceInfoActivity.h"

#include <esp_idf_version.h>
#include <esp_mac.h>
#include <esp_system.h>

#include <GfxRenderer.h>
#include <WiFi.h>
#include <BoardConfig.h>

#include <algorithm>
#include <cstdio>

#include "activity/page/SubPage.h"
#include "system/Fonts.h"
#include "system/MappedInputManager.h"
#include "activity/settings/SettingsListLayout.h"
#include "images/LibraryFilterRight.h"

namespace {

constexpr int kRowHeight = SettingsListLayout::kPageRowHeight;
constexpr int kSideMargin = UiLayout::PAGE_INSET;
constexpr int kSubtitleGap = 5;
constexpr int kBottomMargin = 44;
constexpr int kScrollCaretSize = 40;

ButtonBounds scrollCaretBounds(const GfxRenderer& renderer) {
  return {renderer.getScreenWidth() - kSideMargin - kScrollCaretSize,
          renderer.getScreenHeight() - kBottomMargin + 2, kScrollCaretSize, kScrollCaretSize};
}

bool contains(const ButtonBounds& bounds, const int x, const int y) {
  return x >= bounds.x && x < bounds.x + bounds.width && y >= bounds.y && y < bounds.y + bounds.height;
}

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

int listTop(const GfxRenderer& renderer) {
  const int labelFont = systemFontIdForPointSize(8);
  const int valueFont = systemFontId();
  const int contentHeight = renderer.text.getLineHeight(labelFont) + kSubtitleGap +
                            renderer.text.getLineHeight(valueFont);
  return SettingsListLayout::tabTextTop(renderer) - (kRowHeight - contentHeight) / 2;
}
std::string formatBytes(const size_t bytes) {
  char buffer[24];
  if (bytes >= 1024 * 1024) {
    snprintf(buffer, sizeof(buffer), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
  } else if (bytes >= 1024) {
    snprintf(buffer, sizeof(buffer), "%.1f KB", static_cast<double>(bytes) / 1024.0);
  } else {
    snprintf(buffer, sizeof(buffer), "%u B", static_cast<unsigned>(bytes));
  }
  return std::string(buffer);
}

const char* displayControllerName(const BoardConfig::DisplayController controller) {
  switch (controller) {
    case BoardConfig::DisplayController::SSD1677:
      return "SSD1677";
    case BoardConfig::DisplayController::UC8179:
      return "UC8179";
    case BoardConfig::DisplayController::UC8279:
      return "UC8279";
    case BoardConfig::DisplayController::UC8253:
      return "UC8253";
    case BoardConfig::DisplayController::ED2208:
      return "ED2208";
    case BoardConfig::DisplayController::LgfxEpd:
      return "LGFX EPD";
    case BoardConfig::DisplayController::IT8951:
      return "IT8951";
    default:
      return "Unknown";
  }
}

}

void DeviceInfoActivity::buildRows() {
  rows.clear();
  rows.push_back({"FIRMWARE", INX_VERSION});
  rows.push_back({"BOARD", BoardConfig::ACTIVE.name});

  char displayLine[64];
  const uint8_t displayVariant = BoardConfig::ACTIVE.displayControllerVariant;
  if (BoardConfig::ACTIVE.displayController == BoardConfig::DisplayController::UC8279 ||
      BoardConfig::ACTIVE.displayController == BoardConfig::DisplayController::UC8179) {
    snprintf(displayLine, sizeof(displayLine), "%s %ux%u, LUT_VER 0x%02X", displayControllerName(BoardConfig::ACTIVE.displayController),
             BoardConfig::ACTIVE.displayWidth, BoardConfig::ACTIVE.displayHeight, displayVariant);
  } else {
    snprintf(displayLine, sizeof(displayLine), "%s %ux%u", displayControllerName(BoardConfig::ACTIVE.displayController),
             BoardConfig::ACTIVE.displayWidth, BoardConfig::ACTIVE.displayHeight);
  }
  rows.push_back({"DISPLAY", displayLine});

  INX_SERIAL.printf("[%lu] [DEVICE-INFO] display controller=%s variant=0x%02X resolution=%ux%u\n", millis(),
                    displayControllerName(BoardConfig::ACTIVE.displayController), displayVariant,
                    BoardConfig::ACTIVE.displayWidth, BoardConfig::ACTIVE.displayHeight);

  char chipLine[64];
#if FREEINK_DEVICE_X4PRO
  constexpr const char* chipModel = "Espressif ESP32-S3R8";
#else
  const char* chipModel = ESP.getChipModel();
#endif
  snprintf(chipLine, sizeof(chipLine), "%s rev %d, %d cores @ %d MHz", chipModel, ESP.getChipRevision(),
           ESP.getChipCores(), ESP.getCpuFreqMHz());
  rows.push_back({"CHIP", chipLine});

  rows.push_back({"FLASH", formatBytes(ESP.getFlashChipSize())});
  rows.push_back({"PSRAM", formatBytes(ESP.getPsramSize())});
  rows.push_back({"FREE HEAP", formatBytes(ESP.getFreeHeap())});
  rows.push_back({"ESP-IDF", esp_get_idf_version()});



  uint8_t mac[6] = {};
  char macLine[18] = "Unavailable";
  if (esp_read_mac(mac, ESP_MAC_WIFI_STA) == ESP_OK) {
    snprintf(macLine, sizeof(macLine), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4],
             mac[5]);
  }
  rows.push_back({"MAC ADDRESS", macLine});
}

void DeviceInfoActivity::onEnter() {
  buildRows();
  scrollOffset = 0;
  updateRequired = true;
}

void DeviceInfoActivity::loop() {
  if (SubPage::closeInput(renderer, mappedInput, onClose)) return;
  const int visibleRows = std::max(1, (renderer.getScreenHeight() - listTop(renderer) - kBottomMargin) / kRowHeight);
  const int maxScroll = std::max(0, static_cast<int>(rows.size()) - visibleRows);
  if (mappedInput.hasTouch()) {
    if (mappedInput.wasTouchSwipeUpForRenderer(renderer)) {
      scrollOffset = std::min(maxScroll, scrollOffset + 1);
      updateRequired = true;
    } else if (mappedInput.wasTouchSwipeDownForRenderer(renderer)) {
      scrollOffset = std::max(0, scrollOffset - 1);
      updateRequired = true;
    }

    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy) && maxScroll > 0) {
      const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
      const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
      if (contains(scrollCaretBounds(renderer), tapX, tapY)) {
        scrollOffset = scrollOffset >= maxScroll ? 0 : maxScroll;
        updateRequired = true;
      }
    }
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
    scrollOffset = std::max(0, scrollOffset - 1);
    updateRequired = true;
  } else if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
    scrollOffset = std::min(maxScroll, scrollOffset + 1);
    updateRequired = true;
  }
  if (updateRequired) {
    updateRequired = false;
    render();
  }
}

void DeviceInfoActivity::render() {
  renderer.clearScreen();
  SubPage::header(renderer, "Device Information");
  const int screenWidth = renderer.getScreenWidth();
  const int labelFont = systemFontIdForPointSize(8);
  const int valueFont = systemFontId();
  const int labelHeight = renderer.text.getLineHeight(labelFont);
  const int valueHeight = renderer.text.getLineHeight(valueFont);
  const int contentHeight = labelHeight + kSubtitleGap + valueHeight;
  const int startY = listTop(renderer);
  const int visibleRows = std::max(1, (renderer.getScreenHeight() - startY - kBottomMargin) / kRowHeight);
  const int maxScroll = std::max(0, static_cast<int>(rows.size()) - visibleRows);

  for (int visible = 0; visible < visibleRows; ++visible) {
    const size_t index = static_cast<size_t>(scrollOffset + visible);
    if (index >= rows.size()) break;
    const int itemY = startY + visible * kRowHeight;
    const int labelY = itemY + (kRowHeight - contentHeight) / 2;
    const int valueY = labelY + labelHeight + kSubtitleGap;
    const int valueMaxW = screenWidth - 2 * kSideMargin - (maxScroll > 0 ? kScrollCaretSize + 8 : 0);
    const std::string clippedValue = renderer.text.truncate(valueFont, rows[index].value.c_str(), valueMaxW);

    renderer.text.render(labelFont, kSideMargin, labelY, rows[index].label.c_str(), true, EpdFontFamily::BOLD);
    renderer.text.render(valueFont, kSideMargin, valueY, clippedValue.c_str(), true, EpdFontFamily::REGULAR);
    if (visible + 1 < visibleRows && index + 1 < rows.size()) {
      renderer.line.render(kSideMargin, itemY + kRowHeight - 1, screenWidth - kSideMargin,
                           itemY + kRowHeight - 1, true, LineRender::Style::Dotted);
    }
  }

  if (maxScroll > 0) {
    drawScrollBar(renderer, screenWidth - 8, startY, visibleRows * kRowHeight, static_cast<int>(rows.size()),
                  visibleRows, scrollOffset);
    const auto caretOrientation = scrollOffset >= maxScroll ? BitmapRender::Orientation::Rotate270CW
                                                             : BitmapRender::Orientation::Rotate90CW;
    const ButtonBounds caretBounds = scrollCaretBounds(renderer);
    renderer.bitmap.iconScaled(LibraryFilterRight, caretBounds.x, caretBounds.y, 30, 30, kScrollCaretSize,
                               kScrollCaretSize, caretOrientation);
  }

  mappedInput.mapLabels("\xC2\xAB Back", "", "Up", "Down");
  renderer.displayBuffer();
}
