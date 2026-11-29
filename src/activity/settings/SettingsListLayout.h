#pragma once

/** Shared geometry for every settings list, including nested settings pages. */
#include "system/UiLayout.h"
#include "activity/page/navigation/Menu.h"

namespace SettingsListLayout {

constexpr int kRowHeight = UiLayout::LIST_ITEM_HEIGHT + 10;
constexpr int kDividerInset = 20;
constexpr int kHeaderToContentGap = 10;
constexpr int kHeaderContentTop = navigation::Menu::topPadding + navigation::Menu::iconSize + 20 +
                                  kHeaderToContentGap;

}
