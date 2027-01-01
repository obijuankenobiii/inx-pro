#pragma once

/** Shared geometry for every settings list, including nested settings pages. */
#include <GfxRenderer.h>
#include "system/UiLayout.h"
#include "activity/page/components/global/Button.h"
#include "activity/page/navigation/Menu.h"
#include "system/Fonts.h"

namespace SettingsListLayout {

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS


constexpr int kMetalioRowExtra = 40;
constexpr int kHeaderFontSize = 20;
#elif defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
constexpr int kMetalioRowExtra = 0;
constexpr int kHeaderFontSize = 14;
#else
constexpr int kMetalioRowExtra = 0;
constexpr int kHeaderFontSize = 16;
#endif

constexpr int kRowHeight = UiLayout::LIST_ITEM_HEIGHT + 10 + kMetalioRowExtra;
constexpr int kPageRowHeight = 100 + kMetalioRowExtra;
constexpr int kCompactPageRowHeight = 92 + kMetalioRowExtra;
constexpr int kDividerInset = UiLayout::PAGE_INSET;


constexpr int kListTextInset = UiLayout::PAGE_INSET;

#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
constexpr int kTabStripTop = navigation::Menu::headerContentTop + navigation::Menu::iconSize;
#else
constexpr int kTabStripTop = navigation::Menu::topPadding + navigation::Menu::iconSize + UiLayout::PAGE_INSET +
                             UiLayout::HEADER_EXTRA_HEIGHT;
#endif



constexpr int kPanelTabHeight = Button::height + 25;
constexpr int kHeaderContentTop = kTabStripTop + (kPanelTabHeight - kRowHeight) / 2;
constexpr int kPageContentTop = kTabStripTop;

constexpr int kPanelListTop = kTabStripTop + kPanelTabHeight + 5;



inline int describedRowHeight(const GfxRenderer& renderer, const int descriptionFont) {
  return kRowHeight + 4 + renderer.text.getLineHeight(descriptionFont);
}

inline int rowTextTop(const GfxRenderer& renderer, const int rowY, const int font) {
  return rowY + (kRowHeight - renderer.text.getLineHeight(font)) / 2;
}

inline int tabTextTop(const GfxRenderer& renderer) {
  const int font = systemFontId();
  return kTabStripTop + (kPanelTabHeight - renderer.text.getLineHeight(font)) / 2;
}

inline int centeredRowTop(const GfxRenderer& renderer, const int rowHeight, const int font) {
  return tabTextTop(renderer) - (rowHeight - renderer.text.getLineHeight(font)) / 2;
}

}
