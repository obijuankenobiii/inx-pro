#include "WifiManagerActivity.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <string>

#include "activity/network/WifiSelectionActivity.h"
#include "activity/page/SubPage.h"
#include "activity/settings/SettingsListLayout.h"
#include "images/LibraryFilterRight.h"
#include "images/Trash.h"
#include "state/NetworkCredential.h"
#include "state/SystemSetting.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"
#include "system/UiLayout.h"

namespace {
constexpr int kSideMargin = UiLayout::PAGE_INSET;
constexpr int kCardGap = 12;
constexpr int kCardPadding = 20;
constexpr int kTrashSize = 40;
constexpr int kTrashTouchWidth = 60;
constexpr int kCardHeight = UiLayout::LIST_ITEM_HEIGHT + 34;

int listTop(const GfxRenderer& renderer) {
  // Cards draw their title at cardTop + kCardPadding.  Place that title on
  // the same anchor as the System tab label.
  return SettingsListLayout::tabTextTop(renderer) - kCardPadding;
}

int visibleCardCount(const GfxRenderer& renderer) {
  return std::max(1, (renderer.getScreenHeight() - listTop(renderer) - 20 + kCardGap) /
                         (kCardHeight + kCardGap));
}

void renderCard(GfxRenderer& renderer, const int x, const int y, const int width, const std::string& title,
                const char* subtitle, const bool addCard) {
  const int font = systemFontId();
  const int smallFont = systemFontIdForPointSize(8);
  const int titleY = y + kCardPadding;
  const int subtitleY = titleY + renderer.text.getLineHeight(font) + 4;
  const int textLeft = x;
  constexpr int caretSize = 30;
  const int rightInset = addCard ? kSideMargin + caretSize + 8 : kTrashSize + 12;
  const std::string shownTitle = renderer.text.truncate(
      font, title.c_str(), std::max(1, width - rightInset), EpdFontFamily::REGULAR);
  renderer.text.render(font, textLeft, titleY, shownTitle.c_str(), true, EpdFontFamily::REGULAR);

  const char* translatedSubtitle = LanguageManager::translateText(subtitle ? subtitle : "");
  const int subtitleWidth = std::max(1, width - rightInset);
  const std::string shownSubtitle = renderer.text.truncate(
      smallFont, translatedSubtitle ? translatedSubtitle : "", subtitleWidth, EpdFontFamily::REGULAR);
  renderer.text.renderGray(smallFont, textLeft, subtitleY, shownSubtitle.c_str(), true,
                           EpdFontFamily::REGULAR);

  if (addCard) {
    renderer.bitmap.icon(LibraryFilterRight, x + width - caretSize,
                         y + (kCardHeight - caretSize) / 2, caretSize, caretSize);
  } else {
    renderer.bitmap.icon(Trash, x + width - kTrashSize, y + (kCardHeight - kTrashSize) / 2,
                         kTrashSize, kTrashSize);
  }
}
}

void WifiManagerActivity::onEnter() {
  ActivityWithSubactivity::onEnter();
  WIFI_STORE.loadFromFile();
  scrollOffset_ = 0;
  render();
}

void WifiManagerActivity::onExit() {
  ActivityWithSubactivity::onExit();
}

void WifiManagerActivity::startAddNetwork() {
  enterNewActivity(new WifiSelectionActivity(renderer, mappedInput, [this](const bool) {
    exitActivity();
    WIFI_STORE.loadFromFile();
    scrollOffset_ = 0;
    render();
  }, "Wifi", "", false));
}

void WifiManagerActivity::setDefault(const int index) {
  const auto& credentials = WIFI_STORE.getCredentials();
  if (index < 0 || index >= static_cast<int>(credentials.size()) || index == 0) return;
  WIFI_STORE.setDefaultCredential(credentials[static_cast<size_t>(index)].ssid);
  scrollOffset_ = 0;
  render();
}

void WifiManagerActivity::removeNetwork(const int index) {
  const auto& credentials = WIFI_STORE.getCredentials();
  if (index < 0 || index >= static_cast<int>(credentials.size())) return;
  WIFI_STORE.removeCredential(credentials[static_cast<size_t>(index)].ssid);
  const int maxScroll = std::max(0, static_cast<int>(WIFI_STORE.getCredentials().size()) + 1 -
                                      visibleCardCount(renderer));
  scrollOffset_ = std::min(scrollOffset_, maxScroll);
  render();
}

void WifiManagerActivity::loop() {
  if (subActivity) {
    subActivity->loop();
    return;
  }

  if (SubPage::closeInput(renderer, mappedInput, onBack_)) return;

  const int itemCount = static_cast<int>(WIFI_STORE.getCredentials().size()) + 1;
  const int visible = visibleCardCount(renderer);
  const int maxScroll = std::max(0, itemCount - visible);

  if (mappedInput.hasTouch()) {
    if (mappedInput.wasTouchSwipeUpForRenderer(renderer)) {
      scrollOffset_ = std::min(maxScroll, scrollOffset_ + 1);
      render();
      return;
    }
    if (mappedInput.wasTouchSwipeDownForRenderer(renderer)) {
      scrollOffset_ = std::max(0, scrollOffset_ - 1);
      render();
      return;
    }

    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy)) {
      const int tapX = static_cast<int>(tapNx * renderer.getScreenWidth());
      const int tapY = static_cast<int>(tapNy * renderer.getScreenHeight());
      const int top = listTop(renderer);
      if (tapY >= top && tapY < top + visible * (kCardHeight + kCardGap)) {
        const int row = (tapY - top) / (kCardHeight + kCardGap);
        const int cardY = top + row * (kCardHeight + kCardGap);
        if (tapY < cardY + kCardHeight) {
          const int index = scrollOffset_ + row;
          if (index == 0) {
            startAddNetwork();
          } else if (index > 0 && tapX >= renderer.getScreenWidth() - kTrashTouchWidth) {
            removeNetwork(index - 1);
          } else if (index > 0) {
            setDefault(index - 1);
          }
          return;
        }
      }
      mappedInput.restoreTouchTapInScreen(renderer, tapNx, tapNy);
    }
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
    scrollOffset_ = std::max(0, scrollOffset_ - 1);
    render();
  } else if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
    scrollOffset_ = std::min(maxScroll, scrollOffset_ + 1);
    render();
  } else if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
    startAddNetwork();
  }
}

void WifiManagerActivity::render() {
  WIFI_STORE.loadFromFile();
  renderer.syncWriteBufferFromActive();
  renderer.clearScreen();
  const int top = SubPage::header(renderer, "Wifi");
  const int width = renderer.getScreenWidth() - 2 * kSideMargin;
  const int visible = visibleCardCount(renderer);
  const int itemCount = static_cast<int>(WIFI_STORE.getCredentials().size()) + 1;
  const int maxScroll = std::max(0, itemCount - visible);
  scrollOffset_ = std::max(0, std::min(scrollOffset_, maxScroll));
  for (int row = 0; row < visible; ++row) {
    const int index = scrollOffset_ + row;
    if (index >= itemCount) break;
    const int y = top + row * (kCardHeight + kCardGap);
    if (index == 0) {
      renderCard(renderer, kSideMargin, y, width, LanguageManager::translateText("Add WiFi network"),
                 "Select a WiFi network", true);
      if (row + 1 < visible && index + 1 < itemCount) {
        renderer.line.render(kSideMargin, y + kCardHeight + kCardGap / 2, renderer.getScreenWidth() - kSideMargin,
                             y + kCardHeight + kCardGap / 2, true, LineRender::Style::Dotted);
      }
      continue;
    }

    const auto& credential = WIFI_STORE.getCredentials()[static_cast<size_t>(index - 1)];
    const char* subtitle = index == 1 ? "Default" : "Set default";
    renderCard(renderer, kSideMargin, y, width, credential.ssid, subtitle, false);
    if (row + 1 < visible && index + 1 < itemCount) {
      renderer.line.render(kSideMargin, y + kCardHeight + kCardGap / 2, renderer.getScreenWidth() - kSideMargin,
                           y + kCardHeight + kCardGap / 2, true, LineRender::Style::Dotted);
    }
  }

  if (itemCount > visible) {
    const int listHeight = visible * (kCardHeight + kCardGap) - kCardGap;
    const int thumbHeight = std::max(12, visible * listHeight / itemCount);
    const int thumbY = top + scrollOffset_ * std::max(1, listHeight - thumbHeight) / maxScroll;
    renderer.rectangle.fill(renderer.getScreenWidth() - 4, thumbY, 2, thumbHeight, true);
  }

  mappedInput.mapLabels("« Back", "Add", "Up", "Down");
  renderer.displayBuffer();
}
