#include "ReaderAnimationActivity.h"

#include <BoardConfig.h>

#if FREEINK_DEVICE_METALIO_EINK4_PLUS

#include <GfxRenderer.h>

#include <algorithm>

#include "SettingsListLayout.h"
#include "activity/page/SubPage.h"
#include "activity/page/components/global/PopUp.h"
#include "state/ReaderSetting.h"
#include "system/Fonts.h"

namespace {
const char* styleLabel(const uint8_t value) {
  switch (value) {
    case ReaderSetting::TEXT_AA_ANIMATION_TOP_TO_BOTTOM: return "Top to Bottom";
    case ReaderSetting::TEXT_AA_ANIMATION_LEFT_TO_RIGHT: return "Left to Right";
    default: return "None";
  }
}

const char* speedLabel(const uint8_t value) {
  switch (value) {
    case ReaderSetting::TEXT_AA_ANIMATION_SPEED_SLOW: return "Slow";
    case ReaderSetting::TEXT_AA_ANIMATION_SPEED_FAST: return "Fast";
    default: return "Normal";
  }
}
}

ReaderAnimationActivity::ReaderAnimationActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                 std::function<void()> onClose)
    : ActivityWithSubactivity("ReaderAnimation", renderer, mappedInput), onClose_(std::move(onClose)) {}

void ReaderAnimationActivity::onEnter() { render(); }

void ReaderAnimationActivity::renderPage() {
  renderer.clearScreen();
  const int contentTop = SubPage::header(renderer, "Animation");
  const int width = renderer.getScreenWidth();
  const int font = systemFontId();
  const int lineHeight = renderer.text.getLineHeight(font);
  const char* labels[] = {"Style", "Speed"};
  const char* values[] = {styleLabel(READER_SETTINGS.textAaAnimation),
                          speedLabel(READER_SETTINGS.textAaAnimationSpeed)};

  for (int row = 0; row < 2; ++row) {
    const int y = contentTop + row * SettingsListLayout::kRowHeight;
    if (row > 0) {
      renderer.line.render(SettingsListLayout::kDividerInset, y - 1,
                           width - SettingsListLayout::kDividerInset, y - 1, true,
                           LineRender::Style::Dotted);
    }
    const int textY = y + (SettingsListLayout::kRowHeight - lineHeight) / 2;
    renderer.text.render(font, SettingsListLayout::kDividerInset, textY, labels[row], true,
                         EpdFontFamily::REGULAR);
    const int valueWidth = renderer.text.getWidth(font, values[row], EpdFontFamily::REGULAR);
    renderer.text.render(font, width - SettingsListLayout::kDividerInset - valueWidth, textY,
                         values[row], true, EpdFontFamily::REGULAR);
  }
}

void ReaderAnimationActivity::render() {
  renderPage();
  renderer.displayBuffer();
}

void ReaderAnimationActivity::openSelector(const int row) {
  selectorTitle_ = row == 0 ? "Style" : "Speed";
  selectorOptions_ = row == 0 ? std::vector<std::string>{"None", "Top to Bottom", "Left to Right"}
                              : std::vector<std::string>{"Slow", "Normal", "Fast"};
  selectorSelected_ = row == 0 ? READER_SETTINGS.textAaAnimation : READER_SETTINGS.textAaAnimationSpeed;
  selectorSelected_ = std::min(selectorSelected_, static_cast<int>(selectorOptions_.size()) - 1);
  selectorScroll_ = 0;
  selectorCommit_ = [row](const int chosen) {
    if (row == 0) {
      READER_SETTINGS.textAaAnimation = static_cast<uint8_t>(chosen);
    } else {
      READER_SETTINGS.textAaAnimationSpeed = static_cast<uint8_t>(chosen);
    }
    READER_SETTINGS.saveToFile();
  };
  selectorOpen_ = true;
  renderSelector();
}

void ReaderAnimationActivity::renderSelector() {
  // Rebuild the subpage first. The popup must overlay Animation, never the
  // parent Reader Presets page left in the framebuffer.
  renderPage();
  const PopUpBounds box = PopUp::bounds(renderer, static_cast<int>(selectorOptions_.size()),
                                       SettingsListLayout::kPanelListTop);
  PopUp::background(renderer, box);
  PopUp::title(renderer, box, selectorTitle_);
  PopUp::list(renderer, box, selectorOptions_, selectorSelected_, selectorScroll_);
  PopUp::border(renderer, box);
  renderer.displayBuffer();
}

void ReaderAnimationActivity::handleSelectorInput() {
  const int count = static_cast<int>(selectorOptions_.size());
  const PopUpBounds box = PopUp::bounds(renderer, count, SettingsListLayout::kPanelListTop);
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    selectorOpen_ = false;
    render();
    return;
  }
  if (mappedInput.hasTouch() && (mappedInput.wasTouchSwipeUp() || mappedInput.wasTouchSwipeDown())) {
    const int maxScroll = std::max(0, count - box.rows);
    selectorScroll_ = mappedInput.wasTouchSwipeUp()
                          ? std::min(selectorScroll_ + box.rows, maxScroll)
                          : std::max(0, selectorScroll_ - box.rows);
    selectorSelected_ = std::min(selectorScroll_, count - 1);
    renderSelector();
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::Confirm)) {
    selectorCommit_(selectorSelected_);
    selectorOpen_ = false;
    render();
    return;
  }
  if (mappedInput.hasTouch()) {
    float nx = 0.0f, ny = 0.0f;
    if (mappedInput.wasTouchTapInScreen(renderer, nx, ny)) {
      const int x = static_cast<int>(nx * renderer.getScreenWidth());
      const int y = static_cast<int>(ny * renderer.getScreenHeight());
      const int optionY = y - box.y - box.header;
      if (x >= box.x && x < box.x + box.width && optionY >= 0 && optionY < box.rows * box.row) {
        const int chosen = selectorScroll_ + optionY / box.row;
        if (chosen < count) selectorCommit_(chosen);
      }
      selectorOpen_ = false;
      render();
      return;
    }
  }
}

void ReaderAnimationActivity::close() {
  if (onClose_) onClose_();
}

void ReaderAnimationActivity::loop() {
  if (selectorOpen_) {
    handleSelectorInput();
    return;
  }
  if (SubPage::closeInput(renderer, mappedInput, [this] { close(); })) return;
  if (!mappedInput.hasTouch()) return;
  float nx = 0.0f, ny = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, nx, ny)) return;
  const int y = static_cast<int>(ny * renderer.getScreenHeight());
  const int contentTop = SettingsListLayout::centeredRowTop(renderer, SettingsListLayout::kRowHeight,
                                                            systemFontId());
  if (y >= contentTop && y < contentTop + 2 * SettingsListLayout::kRowHeight) {
    openSelector((y - contentTop) / SettingsListLayout::kRowHeight);
  }
}

#endif  // FREEINK_DEVICE_METALIO_EINK4_PLUS
