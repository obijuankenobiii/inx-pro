#include "BaseTodaysReadingActivity.h"

#include <GfxRenderer.h>

#include "activity/page/SubPage.h"
#include "system/Fonts.h"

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
  renderer.rectangle.fill(0, contentTop_, width, SettingsListLayout::kRowHeight,
                          static_cast<int>(GfxRenderer::FillTone::Paper));
  renderer.text.render(font, 20, contentTop_ + (SettingsListLayout::kRowHeight - renderer.text.getLineHeight(font)) / 2,
                       "Style", true, EpdFontFamily::REGULAR);
  const char* value = HomeTheme::todaysReadingStyleLabel(style_);
  const int valueWidth = renderer.text.getWidth(font, value);
  renderer.text.render(font, width - valueWidth - 20,
                       contentTop_ + (SettingsListLayout::kRowHeight - renderer.text.getLineHeight(font)) / 2, value,
                       true, EpdFontFamily::REGULAR);
  renderer.displayBuffer();
}

void BaseTodaysReadingActivity::close() {
  if (onApply_) onApply_(style_);
  if (onBack_) onBack_();
}

void BaseTodaysReadingActivity::handleTouch(const int x, const int y) {
  if (inside(x, y, 0, contentTop_, renderer.getScreenWidth(), SettingsListLayout::kRowHeight)) {
    style_ = HomeTheme::TodaysReadingStyle::Activity;
    render();
  }
}

void BaseTodaysReadingActivity::loop() {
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
