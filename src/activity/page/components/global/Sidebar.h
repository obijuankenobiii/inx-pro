#pragma once

#include <cstddef>
#include "system/UiLayout.h"

class GfxRenderer;

/** Shared left sidebar frame and simple text-list layout used by top-level pages. */
class Sidebar final {
 public:
  // Keep the text vertically centered, but give every sidebar item 10pt of
  // additional breathing room above and below the shared list row.
  static constexpr int rowHeight = UiLayout::LIST_ITEM_HEIGHT + 20;

  static int width(const GfxRenderer& renderer);
  static int listTop();
  static int visibleRows(const GfxRenderer& renderer);
  static void renderFrame(const GfxRenderer& renderer, const char* title);
  static void renderTextList(const GfxRenderer& renderer, const char* const* labels, size_t count,
                             int scrollOffset = 0);
  static bool closeHitTest(const GfxRenderer& renderer, int tapX, int tapY);
  static int hitTest(const GfxRenderer& renderer, int tapX, int tapY, size_t count, int scrollOffset = 0);
};
