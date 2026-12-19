#pragma once

#include <cstddef>
#include "system/UiLayout.h"

class GfxRenderer;

/** Shared left sidebar frame and simple text-list layout used by top-level pages. */
class Sidebar final {
 public:
  // Metalio keeps its taller sidebar rows; other devices use the standard row
  // height so adjacent items do not have an oversized gap.
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  static constexpr int rowHeight = UiLayout::LIST_ITEM_HEIGHT + 30;
#else
  static constexpr int rowHeight = UiLayout::LIST_ITEM_HEIGHT;
#endif

  static int width(const GfxRenderer& renderer);
  static int listTop();
  static int visibleRows(const GfxRenderer& renderer);
  static void renderFrame(const GfxRenderer& renderer, const char* title, bool rightAligned = false);
  static void renderTextList(const GfxRenderer& renderer, const char* const* labels, size_t count,
                             int scrollOffset = 0, bool rightAligned = false);
  static bool closeHitTest(const GfxRenderer& renderer, int tapX, int tapY, bool rightAligned = false);
  static int hitTest(const GfxRenderer& renderer, int tapX, int tapY, size_t count, int scrollOffset = 0,
                     bool rightAligned = false);
};
