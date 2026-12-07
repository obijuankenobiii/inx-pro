#pragma once

/** Shared geometry for every settings list, including nested settings pages. */
#include "system/UiLayout.h"
#include "activity/page/navigation/Menu.h"

namespace SettingsListLayout {

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
// Metalio's larger 1216x684 panel has room for a less compressed settings list.
// Keep this compile-time so every other device keeps the existing geometry.
constexpr int kMetalioRowExtra = 40;
constexpr int kHeaderFontSize = 20;
constexpr int kPageContentTop = navigation::Menu::topPadding + navigation::Menu::iconSize + UiLayout::PAGE_INSET +
                                UiLayout::HEADER_EXTRA_HEIGHT;
#else
constexpr int kMetalioRowExtra = 0;
constexpr int kHeaderFontSize = 16;
constexpr int kPageContentTop = 70 + UiLayout::HEADER_EXTRA_HEIGHT;
#endif

constexpr int kRowHeight = UiLayout::LIST_ITEM_HEIGHT + 10 + kMetalioRowExtra;
constexpr int kPageRowHeight = 100 + kMetalioRowExtra;
constexpr int kCompactPageRowHeight = 92 + kMetalioRowExtra;
constexpr int kDividerInset = UiLayout::PAGE_INSET;
// Extra space between the Settings System/Reader/Presets tab strip and its list.
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr int kPanelTabToListGap = 30;
#else
constexpr int kPanelTabToListGap = 0;
#endif
constexpr int kHeaderToContentGap = 10;
constexpr int kHeaderContentTop = navigation::Menu::topPadding + navigation::Menu::iconSize + UiLayout::PAGE_INSET +
                                  UiLayout::HEADER_EXTRA_HEIGHT + kHeaderToContentGap;

}
