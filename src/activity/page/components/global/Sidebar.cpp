#include "Sidebar.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <string>

#include "../../navigation/Menu.h"
#include "activity/page/SubPage.h"
#include "system/Fonts.h"
#include "system/LanguageManager.h"
#include "system/ScreenComponents.h"
#include "system/UiLayout.h"

namespace {
constexpr int kTopPadding = 24;
constexpr int kRowGap = 8;
constexpr int kHeaderIconSize = UiLayout::ICON_SIZE;
constexpr int kHeaderRightPadding = 16;
}

int Sidebar::width(const GfxRenderer& renderer) {
  return std::min(320, renderer.getScreenWidth() * 2 / 4);
}

namespace {
int drawerX(const GfxRenderer& renderer, const bool rightAligned) {
  return rightAligned ? renderer.getScreenWidth() - Sidebar::width(renderer) : 0;
}
}

int Sidebar::listTop() { return navigation::Menu::height + 34; }

int Sidebar::visibleRows(const GfxRenderer& renderer) {
  const int contentTop = listTop() + kTopPadding;
  const int contentBottom = renderer.getScreenHeight() - UiLayout::PAGE_INSET;
  return std::max(1, (contentBottom - contentTop + kRowGap) / (rowHeight + kRowGap));
}

void Sidebar::renderFrame(const GfxRenderer& renderer, const char* title, const bool rightAligned) {
  const int drawerWidth = width(renderer);
  const int x = drawerX(renderer, rightAligned);
  // Keep the drawer surface consistent across devices: the checkerboard white
  // overlay prevents a solid white block on e-ink panels.
  ScreenComponents::drawWhiteOverlay(renderer, 0);
  renderer.rectangle.fill(x, 0, drawerWidth, renderer.getScreenHeight(), false);
  renderer.line.render(rightAligned ? x : drawerWidth - 1, 0, rightAligned ? x : drawerWidth - 1,
                       renderer.getScreenHeight(), true);
  const int font = systemFontIdForPointSize(16);
  const int textY = navigation::Menu::headerContentTop +
                    (navigation::Menu::iconSize - renderer.text.getLineHeight(font)) / 2;
  const char* translatedTitle = LanguageManager::translateText(title ? title : "");
  const int closeX = x + drawerWidth - kHeaderRightPadding - kHeaderIconSize;
  const int titleWidth = std::max(8, closeX - 20 - (x + navigation::Menu::leftMargin));
  const std::string shownTitle = renderer.text.truncate(font, translatedTitle ? translatedTitle : "", titleWidth,
                                                        EpdFontFamily::BOLD);
  renderer.text.render(font, x + navigation::Menu::leftMargin, textY, shownTitle.c_str(), true,
                       EpdFontFamily::BOLD);
  const int closeY = navigation::Menu::headerContentTop + (navigation::Menu::iconSize - kHeaderIconSize) / 2;
  SubPage::closeIcon(renderer, closeX, closeY, kHeaderIconSize);
}

void Sidebar::renderTextList(const GfxRenderer& renderer, const char* const* labels, const size_t count,
                             int scrollOffset, const bool rightAligned) {
  const int font = systemFontId();
  const int lineHeight = renderer.text.getLineHeight(font);
  const int x = drawerX(renderer, rightAligned) + UiLayout::PAGE_INSET;
  const int drawerWidth = width(renderer);
  const int rows = visibleRows(renderer);
  scrollOffset = std::max(0, std::min(scrollOffset, std::max(0, static_cast<int>(count) - rows)));
  for (int row = 0; row < rows && scrollOffset + row < static_cast<int>(count); ++row) {
    const int y = listTop() + kTopPadding + row * (rowHeight + kRowGap);
    const char* label = LanguageManager::translateText(labels[scrollOffset + row]);
    const int maxWidth = std::max(8, drawerWidth - 2 * UiLayout::PAGE_INSET);
    const std::string shown = renderer.text.truncate(font, label ? label : "", maxWidth,
                                                     EpdFontFamily::REGULAR);
    renderer.text.render(font, x, y + (rowHeight - lineHeight) / 2, shown.c_str(), true);
  }
  if (static_cast<int>(count) > rows) {
    const int top = listTop() + kTopPadding;
    const int height = rows * (rowHeight + kRowGap) - kRowGap;
    const int thumbHeight = std::max(12, height * rows / static_cast<int>(count));
    const int maxScroll = static_cast<int>(count) - rows;
    const int thumbY = top + (height - thumbHeight) * scrollOffset / maxScroll;
    renderer.rectangle.fill(drawerX(renderer, rightAligned) + drawerWidth - 4, thumbY, 2, thumbHeight, true);
  }
}

bool Sidebar::closeHitTest(const GfxRenderer& renderer, const int tapX, const int tapY, const bool rightAligned) {
  constexpr int touchPadding = 10;
  const int closeX = drawerX(renderer, rightAligned) + width(renderer) - kHeaderRightPadding - kHeaderIconSize;
  const int closeY = navigation::Menu::headerContentTop + (navigation::Menu::iconSize - kHeaderIconSize) / 2;
  return tapX >= closeX - touchPadding && tapX < closeX + kHeaderIconSize + touchPadding &&
         tapY >= closeY - touchPadding && tapY < closeY + kHeaderIconSize + touchPadding;
}

int Sidebar::hitTest(const GfxRenderer& renderer, const int tapX, const int tapY, const size_t count,
                     const int scrollOffset, const bool rightAligned) {
  const int drawerWidth = width(renderer);
  const int x = drawerX(renderer, rightAligned);
  const int contentTop = listTop() + kTopPadding;
  const int contentBottom = renderer.getScreenHeight() - UiLayout::PAGE_INSET;


  if (tapX < x || tapX >= x + drawerWidth || tapY < contentTop || tapY >= contentBottom) {
    return -1;
  }
  const int index = (tapY - contentTop) / (rowHeight + kRowGap);
  if (index < 0 || index >= visibleRows(renderer) ||
      static_cast<size_t>(scrollOffset + index) >= count) return -1;
  const int rowY = contentTop + index * (rowHeight + kRowGap);
  return tapY < rowY + rowHeight ? scrollOffset + index : -1;
}
