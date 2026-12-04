#pragma once

/** Shared geometry for every settings list, including nested settings pages. */
#include "system/UiLayout.h"
#include "activity/page/navigation/Menu.h"

namespace SettingsListLayout {

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
// Metalio's larger 1216x684 panel has room for a less compressed settings list.
// Keep this compile-time so every other device keeps the existing geometry.
constexpr int kMetalioRowExtra = 20;
#else
constexpr int kMetalioRowExtra = 0;
#endif

constexpr int kRowHeight = UiLayout::LIST_ITEM_HEIGHT + 10 + kMetalioRowExtra;
constexpr int kDividerInset = 20;
constexpr int kHeaderToContentGap = 10;
constexpr int kHeaderContentTop = navigation::Menu::topPadding + navigation::Menu::iconSize + 20 +
                                  kHeaderToContentGap;

}
