#include "BaseTodaysReadingActivity.h"

#include <GfxRenderer.h>

#include <string>
#include <vector>

#include "activity/page/SubPage.h"
#include "activity/page/components/global/Toggle.h"
#include "activity/page/components/global/PopUp.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"

namespace {
bool inside(const int x, const int y, const int left, const int top, const int width, const int height) {
  return x >= left && x < left + width && y >= top && y < top + height;
}
}

void BaseTodaysReadingActivity::onEnter() { render(); }

void BaseTodaysReadingActivity::render() {
  renderer.clearScreen();
  contentTop_ = SubPage::header(renderer, "Today's Reading");
  const int font = systemFontId();
  const int width = renderer.getScreenWidth();
  const int lineHeight = renderer.text.getLineHeight(font);
  renderer.rectangle.fill(0, contentTop_, width, SettingsListLayout::kRowHeight,
                          static_cast<int>(GfxRenderer::FillTone::Paper));
  renderer.text.render(font, SettingsListLayout::kDividerInset,
                       contentTop_ + (SettingsListLayout::kRowHeight - lineHeight) / 2,
                       LanguageManager::translateText("Styles"), true, EpdFontFamily::REGULAR);
  const char* value = HomeTheme::todaysReadingStyleLabel(style_);
  const char* translatedValue = LanguageManager::translateText(value);
  renderer.text.render(font, width - renderer.text.getWidth(font, translatedValue) - SettingsListLayout::kDividerInset,
                       contentTop_ + (SettingsListLayout::kRowHeight - lineHeight) / 2, translatedValue, true,
                       EpdFontFamily::REGULAR);
  if (style_ == HomeTheme::TodaysReadingStyle::GoalSummary) {
    const int rowY = contentTop_ + SettingsListLayout::kRowHeight;
    renderer.rectangle.fill(0, rowY, width, SettingsListLayout::kRowHeight,
                            static_cast<int>(GfxRenderer::FillTone::Paper));
    renderer.text.render(font, SettingsListLayout::kDividerInset,
                         rowY + (SettingsListLayout::kRowHeight - lineHeight) / 2,
                         LanguageManager::translateText("Show progress bar"), true, EpdFontFamily::REGULAR);
    Toggle::render(renderer, width - SettingsListLayout::kDividerInset, rowY, SettingsListLayout::kRowHeight,
                   showProgress_);
    renderer.line.render(SettingsListLayout::kDividerInset, rowY - 1,
                         width - SettingsListLayout::kDividerInset, rowY - 1, true,
                         LineRender::Style::Dotted);
  }
  if (stylePopup_) renderStylePopup();
  renderer.displayBuffer();
}

void BaseTodaysReadingActivity::renderStylePopup() {
  const std::vector<std::string> values = {LanguageManager::translateText("Activity"),
                                          LanguageManager::translateText("Goal summary")};
  const PopUpBounds box = PopUp::bounds(renderer, static_cast<int>(values.size()));
  PopUp::background(renderer, box);
  PopUp::title(renderer, box, LanguageManager::translateText("Styles"));
  PopUp::list(renderer, box, values, static_cast<int>(style_), 0);
  PopUp::border(renderer, box);
}

void BaseTodaysReadingActivity::close() {
  if (onApply_) onApply_(style_, showProgress_);
  if (onBack_) onBack_();
}

void BaseTodaysReadingActivity::handleTouch(const int x, const int y) {
  if (style_ == HomeTheme::TodaysReadingStyle::GoalSummary &&
      inside(x, y, 0, contentTop_ + SettingsListLayout::kRowHeight, renderer.getScreenWidth(),
             SettingsListLayout::kRowHeight)) {
    showProgress_ = !showProgress_;
    render();
    return;
  }
  if (stylePopup_) {
    const PopUpBounds box = PopUp::bounds(renderer, 2);
    if (!inside(x, y, box.x, box.y, box.width, box.height)) {
      stylePopup_ = false;
      render();
      return;
    }
    const int optionY = y - box.y - box.header;
    if (optionY >= 0 && optionY < box.rows * box.row) {
      style_ = optionY / box.row == 1 ? HomeTheme::TodaysReadingStyle::GoalSummary
                                      : HomeTheme::TodaysReadingStyle::Activity;
      stylePopup_ = false;
      render();
    }
    return;
  }
  if (!inside(x, y, 0, contentTop_, renderer.getScreenWidth(), SettingsListLayout::kRowHeight)) return;
  stylePopup_ = true;
  render();
}

void BaseTodaysReadingActivity::loop() {
  if (stylePopup_) {
    if (mappedInput.wasPressed(MappedInputManager::Button::Back) ||
        mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
      stylePopup_ = false;
      render();
      return;
    }
    if (mappedInput.wasPressed(MappedInputManager::Button::Up) ||
        mappedInput.wasPressed(MappedInputManager::Button::Down)) {
      style_ = style_ == HomeTheme::TodaysReadingStyle::Activity
                    ? HomeTheme::TodaysReadingStyle::GoalSummary
                    : HomeTheme::TodaysReadingStyle::Activity;
      stylePopup_ = false;
      render();
      return;
    }
    if (mappedInput.hasTouch()) {
      float nx = 0.0f;
      float ny = 0.0f;
      if (mappedInput.wasTouchTapInScreen(renderer, nx, ny)) {
        handleTouch(static_cast<int>(nx * renderer.getScreenWidth()),
                    static_cast<int>(ny * renderer.getScreenHeight()));
        return;
      }
    }
    return;
  }
  if (SubPage::closeInput(renderer, mappedInput, [this] { close(); })) return;
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    close();
    return;
  }
  if (mappedInput.hasTouch()) {
    float nx = 0.0f;
    float ny = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, nx, ny)) {
      handleTouch(static_cast<int>(nx * renderer.getScreenWidth()),
                  static_cast<int>(ny * renderer.getScreenHeight()));
    }
  }
}
