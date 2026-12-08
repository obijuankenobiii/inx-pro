/**
 * @file SubPage.cpp
 * @brief Shared title, close button, and touch behavior for sub-pages.
 */

#include "SubPage.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <string>

#include "images/Close.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/MappedInputManager.h"
#include "activity/settings/SettingsListLayout.h"

namespace {
constexpr float kBottomEdgeSwipeStartNy = 0.95f;
}

void SubPage::closeIcon(const GfxRenderer& renderer, const int x, const int y, const int size) {
  constexpr int sourceSize = 40;
  renderer.bitmap.iconScaled(Close, x, y, sourceSize, sourceSize, size, size);
}

int SubPage::header(const GfxRenderer& renderer, const char* name) {
  constexpr int top = navigation::Menu::headerContentTop;
  constexpr int size = navigation::Menu::iconSize;
  const int font = systemFontIdForPointSize(SettingsListLayout::kHeaderFontSize);
  const int textY = top + (size - renderer.text.getLineHeight(font)) / 2 - 2;
  const char* translatedName = LanguageManager::translateText(name ? name : "");
  const int closeLeft = renderer.getScreenWidth() - navigation::Menu::leftMargin - size;
  const int titleWidth = std::max(8, closeLeft - UiLayout::PAGE_INSET - navigation::Menu::leftMargin);
  const std::string shownName = renderer.text.truncate(font, translatedName ? translatedName : "", titleWidth,
                                                       EpdFontFamily::BOLD);
  renderer.text.render(font, SettingsListLayout::kListTextInset, textY, shownName.c_str(), true,
                       EpdFontFamily::BOLD);
  closeIcon(renderer, renderer.getScreenWidth() - navigation::Menu::leftMargin - size, top, size);
  // Align the first standard row's text with the main Settings tab label.
  // The row text uses the regular system font, while the page title uses the
  // larger header font.  Use the row font for the geometry calculation so the
  // first row's glyphs, rather than its row box, align with the main tab label.
  return SettingsListLayout::centeredRowTop(renderer, SettingsListLayout::kRowHeight, systemFontId());
}

int SubPage::header(const GfxRenderer& renderer, const char* name, const char* mode) {
  const int contentTop = header(renderer, name);
  if (!mode || mode[0] == '\0') return contentTop;

  constexpr int top = navigation::Menu::headerContentTop;
  constexpr int size = navigation::Menu::iconSize;
  const int titleFont = systemFontIdForPointSize(SettingsListLayout::kHeaderFontSize);
  const int modeFont = systemFontIdForPointSize(12);
  const char* translatedName = LanguageManager::translateText(name ? name : "");
  const int closeLeft = renderer.getScreenWidth() - navigation::Menu::leftMargin - size;
  const int titleMaxWidth = std::max(8, closeLeft - UiLayout::PAGE_INSET - navigation::Menu::leftMargin);
  const std::string shownName = renderer.text.truncate(titleFont, translatedName ? translatedName : "",
                                                       titleMaxWidth, EpdFontFamily::BOLD);
  const int titleWidth = renderer.text.getWidth(titleFont, shownName.c_str(), EpdFontFamily::BOLD);
  const int modeY = top + (size - renderer.text.getLineHeight(modeFont)) / 2 - 2;
  const char* translatedMode = LanguageManager::translateText(mode);
  const int modeX = navigation::Menu::leftMargin + titleWidth + 10;
  const int modeWidth = std::max(8, closeLeft - UiLayout::PAGE_INSET - modeX);
  const std::string shownMode = renderer.text.truncate(modeFont, translatedMode ? translatedMode : "", modeWidth,
                                                       EpdFontFamily::BOLD);
  renderer.text.renderGray(modeFont, modeX, modeY, shownMode.c_str(), true, EpdFontFamily::BOLD);
  return contentTop;
}

bool SubPage::closeInput(GfxRenderer& renderer, MappedInputManager& mappedInput,
                         const std::function<void()>& close, const bool closeOnSwipeUp) {
  if (closeOnSwipeUp && mappedInput.hasTouch()) {
    float swipeStartNx = 0.0f;
    float swipeStartNy = 0.0f;
    if (mappedInput.wasTouchSwipeUpInScreen(renderer, swipeStartNx, swipeStartNy) &&
        swipeStartNy >= kBottomEdgeSwipeStartNy) {
      if (close) close();
      return true;
    }
  }

  if (mappedInput.hasTouch()) {
    float startX = 0.0f;
    float startY = 0.0f;
    if (mappedInput.wasTouchSwipeRightInScreen(renderer, startX, startY) && startX <= 0.30f) {
      if (close) close();
      return true;
    }
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    if (close) close();
    return true;
  }

  if (!mappedInput.hasTouch()) return false;

  float tapX = 0.0f;
  float tapY = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, tapX, tapY)) return false;

  const int x = static_cast<int>(tapX * renderer.getScreenWidth());
  const int y = static_cast<int>(tapY * renderer.getScreenHeight());
  constexpr int headerTop = navigation::Menu::headerContentTop;
  constexpr int closeSize = navigation::Menu::iconSize;
  constexpr int closeTouchPadding = 10;
  const int closeIconLeft = renderer.getScreenWidth() - navigation::Menu::leftMargin - closeSize;
  const int closeLeft = closeIconLeft - closeTouchPadding;
  const int closeRight = closeIconLeft + closeSize + closeTouchPadding;
  const int closeTop = headerTop - closeTouchPadding;
  const int closeBottom = headerTop + closeSize + closeTouchPadding;
  if (x >= closeLeft && x < closeRight && y >= closeTop && y < closeBottom) {
    if (close) close();
    return true;
  }

  mappedInput.restoreTouchTapInScreen(renderer, tapX, tapY);
  return false;
}

SubPage::SubPage(const char* name, GfxRenderer& renderer, MappedInputManager& mappedInput,
                 std::function<void()> close)
    : UiPage(name, renderer, mappedInput), close(std::move(close)) {}

void SubPage::menu() {
  title();
  closeIcon(renderer, renderer.getScreenWidth() - navigation::Menu::leftMargin - navigation::Menu::iconSize,
            navigation::Menu::headerContentTop, navigation::Menu::iconSize);
}

bool SubPage::closeInput(const bool closeOnSwipeUp, const bool closeOnSwipeRight) {
  if (closeOnSwipeUp && mappedInput.hasTouch()) {
    float swipeStartNx = 0.0f;
    float swipeStartNy = 0.0f;
    if (mappedInput.wasTouchSwipeUpInScreen(renderer, swipeStartNx, swipeStartNy) &&
        swipeStartNy >= kBottomEdgeSwipeStartNy) {
      dismiss();
      return true;
    }
  }

  if (closeOnSwipeRight && mappedInput.hasTouch()) {
    float startX = 0.0f;
    float startY = 0.0f;
    if (mappedInput.wasTouchSwipeRightInScreen(renderer, startX, startY) && startX <= 0.30f) {
      dismiss();
      return true;
    }
  }

  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    dismiss();
    return true;
  }

  if (!mappedInput.hasTouch()) return false;

  float tapX = 0.0f;
  float tapY = 0.0f;
  if (!mappedInput.wasTouchTapInScreen(renderer, tapX, tapY)) return false;

  const int x = static_cast<int>(tapX * renderer.getScreenWidth());
  const int y = static_cast<int>(tapY * renderer.getScreenHeight());
  const int closeLeft = renderer.getScreenWidth() - navigation::Menu::leftMargin - navigation::Menu::iconSize;
  if (x >= closeLeft && x < closeLeft + navigation::Menu::iconSize && y >= navigation::Menu::headerContentTop &&
      y < navigation::Menu::headerContentTop + navigation::Menu::iconSize) {
    dismiss();
    return true;
  }

  mappedInput.restoreTouchTapInScreen(renderer, tapX, tapY);
  return false;
}

void SubPage::dismiss() {
  if (close) close();
}

void SubPage::loop() {
  if (closeInput()) return;
  renderPage();
}
