#include "StoreActivity.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <string>
#include <vector>

#include "activity/page/SubPage.h"
#include "activity/page/components/global/PopUp.h"
#include "activity/settings/DictionaryManagerActivity.h"
#include "activity/settings/FontManagerActivity.h"
#include "activity/settings/PluginManagerActivity.h"
#include "activity/settings/SettingsListLayout.h"
#include "images/BookAtlas.h"
#include "images/Language.h"
#include "images/Plugins.h"
#include "images/PresetFont.h"
#include "system/Fonts.h"
#include "system/MappedInputManager.h"
#include "system/UiLayout.h"

namespace {
struct StoreItem {
  const char* label;
  const char* subtitle;
  const uint8_t* icon;
};

constexpr StoreItem kMenuItems[] = {
    {"Font", "Browse and install reading fonts", PresetFont},
    {"Language", "Add translations and system languages", Language},
    {"Dictionary", "Browse and install dictionaries", BookAtlas},
    {"Plugins", "Explore optional reading extensions", Plugins},
};
constexpr int kIconSize = UiLayout::ICON_SIZE;
constexpr int kSideMargin = UiLayout::PAGE_INSET;
constexpr int kIconX = kSideMargin;
constexpr int kTextX = 88;
constexpr int kSubtitleGap = 4;

bool comingSoonItem(const int index) { return index == 1; }
}

int StoreActivity::bodyTop() const {
  const int titleFont = systemFontId();
  // Match Theme's described rows: the title stays on the shared tab text
  // anchor while the description extends below it within the row.
  return SettingsListLayout::centeredRowTop(renderer, SettingsListLayout::kRowHeight, titleFont);
}

void StoreActivity::onEnter() {
  ActivityWithSubactivity::onEnter();
  selectedIndex_ = 0;
  subActivityFinished_ = false;
  comingSoonPopup_ = false;
  render();
}

void StoreActivity::openSelected() {
  if (selectedIndex_ == 0) {
    enterNewActivity(new FontManagerActivity(renderer, mappedInput, [this] { subActivityFinished_ = true; }));
  } else if (selectedIndex_ == 2) {
    enterNewActivity(new DictionaryManagerActivity(renderer, mappedInput, [this] { subActivityFinished_ = true; }));
  } else if (selectedIndex_ == 3) {
    enterNewActivity(new PluginManagerActivity(renderer, mappedInput, [this] { subActivityFinished_ = true; }));
  } else if (comingSoonItem(selectedIndex_)) {
    comingSoonPopup_ = true;
    renderComingSoon();
  }
}

void StoreActivity::loop() {
  if (comingSoonPopup_) {
    float tapNx = 0.0f;
    float tapNy = 0.0f;
    if (mappedInput.wasPressed(MappedInputManager::Button::Back) ||
        mappedInput.wasPressed(MappedInputManager::Button::Confirm) ||
        (mappedInput.hasTouch() && mappedInput.wasTouchTapInScreen(renderer, tapNx, tapNy))) {
      comingSoonPopup_ = false;
      render();
    }
    return;
  }

  if (subActivity) {
    ActivityWithSubactivity::loop();
    if (subActivityFinished_) {
      exitActivity();
      subActivityFinished_ = false;
      render();
    }
    return;
  }



  if (SubPage::closeInput(renderer, mappedInput, onBack_)) return;

  if (mappedInput.hasTouch() &&
      (mappedInput.wasTouchSwipeUpForRenderer(renderer) || mappedInput.wasTouchSwipeDownForRenderer(renderer))) {
    return;
  }

  if (mappedInput.hasTouch()) {
    float nx = 0.0f;
    float ny = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, nx, ny)) {
      const int y = static_cast<int>(ny * renderer.getScreenHeight());
      const int top = bodyTop();
      const int rowHeight = SettingsListLayout::describedRowHeight(renderer, systemFontIdForPointSize(8));
      if (y >= top && y < top + kMenuItemCount * rowHeight) {
        selectedIndex_ = (y - top) / rowHeight;
        openSelected();
      }
      return;
    }
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Up)) {
    selectedIndex_ = (selectedIndex_ + kMenuItemCount - 1) % kMenuItemCount;
    render();
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Down)) {
    selectedIndex_ = (selectedIndex_ + 1) % kMenuItemCount;
    render();
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
    openSelected();
    return;
  }
}

void StoreActivity::render() {
  renderer.clearScreen();
  SubPage::header(renderer, "Store");
  const int font = systemFontId();
  const int screenW = renderer.getScreenWidth();
  const int maxTextWidth = std::max(1, screenW - kTextX - kSideMargin);

  const int firstRowY = bodyTop();
  const int subtitleFont = systemFontIdForPointSize(8);
  const int rowHeight = SettingsListLayout::describedRowHeight(renderer, subtitleFont);
  const int titleTopPadding = std::max(0, (SettingsListLayout::kRowHeight - renderer.text.getLineHeight(font)) / 2);
  for (int i = 0; i < kMenuItemCount; ++i) {
    const int y = firstRowY + i * rowHeight;
    const bool disabled = comingSoonItem(i);
    renderer.bitmap.iconScaled(kMenuItems[i].icon, kIconX, y + (rowHeight - kIconSize) / 2,
                               40, 40, kIconSize, kIconSize);
    const int titleY = y + titleTopPadding;
    if (disabled) {
      renderer.text.renderGray(font, kTextX, titleY, kMenuItems[i].label, true, EpdFontFamily::REGULAR);
    } else {
      renderer.text.render(font, kTextX, titleY, kMenuItems[i].label, true, EpdFontFamily::REGULAR);
    }
    const int subtitleY = titleY + renderer.text.getLineHeight(font) + kSubtitleGap;
    const std::string subtitle = renderer.text.truncate(subtitleFont, kMenuItems[i].subtitle, maxTextWidth);
    if (disabled) {
      renderer.text.renderGray(subtitleFont, kTextX, subtitleY, subtitle.c_str(), true,
                               EpdFontFamily::REGULAR);
    } else {
      renderer.text.render(subtitleFont, kTextX, subtitleY, subtitle.c_str(), true,
                           EpdFontFamily::REGULAR);
    }
    if (i + 1 < kMenuItemCount) {
      renderer.line.render(kSideMargin, y + rowHeight - 1, screenW - kSideMargin, y + rowHeight - 1, true,
                           LineRender::Style::Dotted);
    }
  }
  mappedInput.mapLabels("\xC2\xAB Back", "Open", "Up", "Down");
  renderer.displayBuffer();
}

void StoreActivity::renderComingSoon() {
  renderer.clearScreen();
  const PopUpBounds box = PopUp::bounds(renderer, 1);
  PopUp::background(renderer, box);
  PopUp::title(renderer, box, "Coming soon...");
  PopUp::list(renderer, box, std::vector<std::string>{"OK"}, 0, 0);
  PopUp::border(renderer, box);
  renderer.displayBuffer();
}
