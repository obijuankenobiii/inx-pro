#pragma once

/**
 * @file UiLayout.h
 * @brief The one definition of the shared chrome geometry.
 *
 * Plain constants, no class and no dependencies, so ANY file can include it — including the
 * reader, where including Page.h is impossible because lib/Epub/Epub/Page.h declares a
 * different `class Page` and the two collide.
 *
 * Page re-exposes these as Page::LIST_ITEM_HEIGHT and friends, so page code can keep using
 * the shorter names. Both spellings resolve to the values here; there is no second copy.
 */

namespace UiLayout {

// Shared page-edge inset. Metalio's larger panel uses a wider visual margin;
// all other devices retain the existing 20pt geometry.
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
constexpr int PAGE_INSET = 40;
#elif defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr int PAGE_INSET = 30;
#else
constexpr int PAGE_INSET = 20;
#endif

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr int ICON_SIZE = 40;
#else
constexpr int ICON_SIZE = 30;
#endif

// EEGO's taller panel needs more breathing room below the shared header while
// keeping the title and header controls at their existing positions.
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
constexpr int HEADER_EXTRA_HEIGHT = 20;
#else
constexpr int HEADER_EXTRA_HEIGHT = 0;
#endif

constexpr int LIST_ITEM_HEIGHT = 66;
constexpr int HEADER_HEIGHT = 66 + HEADER_EXTRA_HEIGHT;
constexpr int PAGE_HEADER_HEIGHT = 79 + HEADER_EXTRA_HEIGHT;
constexpr int TAB_BAR_HEIGHT = 60;
constexpr int LIBRARY_BOTTOM_BAR_HEIGHT = 70;
constexpr int CONTENT_TOP = 36;
constexpr int CONTENT_BOTTOM_PADDING = 5;
constexpr int LIST_BOTTOM_PADDING = 12;

}
