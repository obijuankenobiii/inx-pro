#pragma once

/** Shared geometry for every settings list, including nested settings pages. */
#include <GfxRenderer.h>
#include "system/UiLayout.h"
#include "activity/page/components/global/Button.h"
#include "activity/page/navigation/Menu.h"
#include "system/Fonts.h"

namespace SettingsListLayout {

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
// Metalio's larger 1216x684 panel has room for a less compressed settings list.
// Keep this compile-time so every other device keeps the existing geometry.
constexpr int kMetalioRowExtra = 40;
constexpr int kHeaderFontSize = 20;
#else
constexpr int kMetalioRowExtra = 0;
constexpr int kHeaderFontSize = 16;
#endif

constexpr int kRowHeight = UiLayout::LIST_ITEM_HEIGHT + 10 + kMetalioRowExtra;
constexpr int kPageRowHeight = 100 + kMetalioRowExtra;
constexpr int kCompactPageRowHeight = 92 + kMetalioRowExtra;
constexpr int kDividerInset = UiLayout::PAGE_INSET;
// The left edge of every Settings row label. This is also the start of the
// first tab label ("System").
constexpr int kListTextInset = UiLayout::PAGE_INSET;
// This is the actual top edge of the System/Reader/Presets tab strip.
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
constexpr int kTabStripTop = navigation::Menu::headerContentTop + navigation::Menu::iconSize;
#else
constexpr int kTabStripTop = navigation::Menu::topPadding + navigation::Menu::iconSize + UiLayout::PAGE_INSET +
                             UiLayout::HEADER_EXTRA_HEIGHT;
#endif

// The visible text in each settings row is vertically centered. Offset the
// row box so that its text top aligns with the tab label's text top.
constexpr int kPanelTabHeight = Button::height + 25;
constexpr int kHeaderContentTop = kTabStripTop + (kPanelTabHeight - kRowHeight) / 2;
constexpr int kPageContentTop = kTabStripTop;
// Rows begin at the tab divider; their own line height supplies text spacing.
constexpr int kPanelListTop = kTabStripTop + kPanelTabHeight + 5;

// A description adds its own line beneath the title; it must not consume
// the regular row's padding above and below the text.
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
