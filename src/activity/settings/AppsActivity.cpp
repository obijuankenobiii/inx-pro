#include "AppsActivity.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <string>
#include <utility>

#include "activity/OpdsServerListActivity.h"
#include "activity/page/HomeSubPage.h"
#include "activity/page/Statistics.h"
#include "activity/settings/StoreActivity.h"
#include "images/BookAtlas.h"
#include "images/BookmarkIcon.h"
#include "images/FavoriteIcon.h"
#include "images/HighlightIcon.h"
#include "images/Search.h"
#include "images/StatisticsIcon.h"
#include "images/Store.h"
#include "state/SystemSetting.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"
#include "system/UiLayout.h"

namespace {
struct AppItem {
  const char* label;
  const char* subtitle;
  const uint8_t* icon;
};

constexpr AppItem kMenuItems[] = {
    {"Bookmarks", "Browse saved bookmarks", BookmarkIcon},
    {"Highlights", "Review highlighted passages", HighlightIcon},
    {"Favorites", "Open your favorite books", FavoriteIcon},
    {"Statistics", "View reading progress and insights", StatisticsIcon},
    {"Dictionary", "Look up saved words and definitions", BookAtlas},
    {"Store", "Install fonts, languages, dictionaries, and plugins", Store},
    {"OPDS", "Browse books from OPDS catalogs", Search},
};

constexpr int kSideMargin = UiLayout::PAGE_INSET;
constexpr int kGridColumns = 3;
// Keep the row spacing fixed instead of distributing the remaining screen
// height. EEGO keeps its current inset; the shorter-panel devices get a little
// more breathing room between rows.
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
constexpr int kGridGap = UiLayout::PAGE_INSET;
#else
constexpr int kGridGap = UiLayout::PAGE_INSET + UiLayout::PAGE_INSET / 2;
#endif
constexpr int kGridHeaderGap = UiLayout::PAGE_INSET * 2;
}


int AppsActivity::bodyTop() const {
  const int titleFont = systemFontId();
  const int contentHeight = renderer.text.getLineHeight(titleFont);
  return SettingsListLayout::tabTextTop(renderer) - (rowHeight() - contentHeight) / 2;
}

int AppsActivity::rowHeight() const {
  return SETTINGS.hiddenMenu == 0 ? kCompactRowHeight : kRowHeight;
}

int AppsActivity::visibleItemCount() const {
  return SETTINGS.disableStatistics != 0 ? kMenuItemCount - 1 : kMenuItemCount;
}

int AppsActivity::itemIndex(const int visibleIndex) const {
  return SETTINGS.disableStatistics != 0 && visibleIndex >= 3 ? visibleIndex + 1 : visibleIndex;
}

void AppsActivity::onEnter() {
  UiPage::onEnter();
  selectedIndex_ = 0;
  subActivityFinished_ = false;
  renderPage();
}

void AppsActivity::onExit() {
  if (subActivity_) {
    subActivity_->onExit();
    subActivity_.reset();
  }
  UiPage::onExit();
}

bool AppsActivity::back() {
  if (onBack_) onBack_();
  return true;
}

void AppsActivity::enterChild(Activity* activity) {
  subActivity_.reset(activity);
  subActivity_->onEnter();
}

void AppsActivity::openSelected() {
  const int item = itemIndex(selectedIndex_);
  if (SETTINGS.disableStatistics != 0 && item == 3) return;
  const auto close = [this] { subActivityFinished_ = true; };
  switch (item) {
    case 0:
      enterChild(new HomeSubPage(renderer, mappedInput, HomeSubPage::Section::Bookmarks, close));
      break;
    case 1:
      enterChild(new HomeSubPage(renderer, mappedInput, HomeSubPage::Section::Highlights, close));
      break;
    case 2:
      enterChild(new HomeSubPage(renderer, mappedInput, HomeSubPage::Section::Favorites, close));
      break;
    case 3:
      enterChild(new Statistics(renderer, mappedInput, close));
      break;
    case 4:
      enterChild(new HomeSubPage(renderer, mappedInput, HomeSubPage::Section::Dictionary, close));
      break;
    case 5:
      enterChild(new StoreActivity(renderer, mappedInput, close));
      break;
    case 6:
      enterChild(new OpdsServerListActivity(renderer, mappedInput, close));
      break;
    default:
      break;
  }
}

void AppsActivity::loop() {
  if (subActivity_) {
    subActivity_->loop();
    if (subActivityFinished_) {
      subActivity_->onExit();
      subActivity_.reset();
      subActivityFinished_ = false;
      updateRequired = true;
      renderPage();
    }
    return;
  }

  if (menuInput()) return;

  if (mappedInput.hasTouch()) {
    float nx = 0.0f;
    float ny = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, nx, ny)) {
      const int screenW = renderer.getScreenWidth();
      const int y = static_cast<int>(ny * renderer.getScreenHeight());
      const int top = bodyTop() + kGridHeaderGap;
      const int cellWidth = std::max(1, (screenW - kSideMargin * 2) / kGridColumns);
      const int circleRadius = std::min(56, std::max(28, cellWidth / 4));
      const int labelHeight = renderer.text.getLineHeight(systemFontIdForPointSize(10));
      const int cellHeight = circleRadius * 2 + labelHeight + 18;
      const int col = std::min(kGridColumns - 1,
                               std::max(0, (static_cast<int>(nx * screenW) - kSideMargin) / cellWidth));
      const int rowStride = cellHeight + kGridGap;
      const int row = std::max(0, (y - top) / rowStride);
      const int index = row * kGridColumns + col;
      const int rowOffset = y - top - row * rowStride;
      if (y >= top && rowOffset >= 0 && rowOffset < cellHeight && index < visibleItemCount()) {
        selectedIndex_ = index;
        openSelected();
      }
      renderPage();
      return;
    }
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
    const int rows = (visibleItemCount() + kGridColumns - 1) / kGridColumns;
    const int col = selectedIndex_ % kGridColumns;
    const int row = selectedIndex_ / kGridColumns;
    selectedIndex_ = ((row + rows - 1) % rows) * kGridColumns + col;
    if (selectedIndex_ >= visibleItemCount()) selectedIndex_ = visibleItemCount() - 1;
    updateRequired = true;
    renderPage();
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
    const int rows = (visibleItemCount() + kGridColumns - 1) / kGridColumns;
    const int col = selectedIndex_ % kGridColumns;
    const int row = selectedIndex_ / kGridColumns;
    selectedIndex_ = ((row + 1) % rows) * kGridColumns + col;
    if (selectedIndex_ >= visibleItemCount()) selectedIndex_ = visibleItemCount() - 1;
    updateRequired = true;
    renderPage();
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Left) ||
      mappedInput.wasPressed(MappedInputManager::Button::Right)) {
    const int delta = mappedInput.wasPressed(MappedInputManager::Button::Left) ? -1 : 1;
    const int col = selectedIndex_ % kGridColumns;
    const int row = selectedIndex_ / kGridColumns;
    const int nextCol = (col + kGridColumns + delta) % kGridColumns;
    const int candidate = row * kGridColumns + nextCol;
    if (candidate < visibleItemCount()) selectedIndex_ = candidate;
    updateRequired = true;
    renderPage();
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
    openSelected();
    return;
  }

  renderPage();
}

void AppsActivity::content() {
  const int top = bodyTop() + kGridHeaderGap;
  const int labelFont = systemFontIdForPointSize(10);
  const int screenW = renderer.getScreenWidth();
  const int itemCount = visibleItemCount();
  const int cellWidth = std::max(1, (screenW - kSideMargin * 2) / kGridColumns);
  const int circleRadius = std::min(56, std::max(28, cellWidth / 4));
  const int labelHeight = renderer.text.getLineHeight(labelFont);
  const int cellHeight = circleRadius * 2 + labelHeight + 18;
  // Keep the artwork at the shared UI default size. The larger grid cell and
  // outline provide the visual emphasis without scaling the source icon.
  const int iconSize = UiLayout::ICON_SIZE;

  for (int visible = 0; visible < itemCount; ++visible) {
    const AppItem& item = kMenuItems[itemIndex(visible)];
    const int row = visible / kGridColumns;
    const int col = visible % kGridColumns;
    const int cellX = kSideMargin + col * cellWidth;
    const int cellY = top + row * (cellHeight + kGridGap);
    const int centerX = cellX + cellWidth / 2;
    const int circleY = cellY + circleRadius + 10;
    renderer.circle.render(centerX, circleY, circleRadius, true);
    renderer.circle.render(centerX, circleY, std::max(1, circleRadius - 2), false);
    renderer.bitmap.iconScaled(item.icon, centerX - iconSize / 2, circleY - iconSize / 2,
                               40, 40, iconSize, iconSize);

    const char* label = LanguageManager::translateText(item.label);
    const std::string title = renderer.text.truncate(labelFont, label ? label : "", cellWidth - 8,
                                                     EpdFontFamily::REGULAR);
    const int titleWidth = renderer.text.getWidth(labelFont, title.c_str());
    const int titleY = circleY + circleRadius + 8;
    renderer.text.render(labelFont, centerX - titleWidth / 2, titleY, title.c_str(), true, EpdFontFamily::REGULAR);
  }

  mappedInput.mapLabels("\xC2\xAB Back", "Open", "Up/Down", "Left/Right");
}
