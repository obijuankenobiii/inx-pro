#pragma once

#include "system/UiLayout.h"

class GfxRenderer;

struct ButtonBounds {
  int x;
  int y;
  int width;
  int height;
};

class Button {
 public:
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  static constexpr int horizontalPadding = 30;
#else
  static constexpr int horizontalPadding = 25;
#endif
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Match Metalio's enlarged popup/list controls; the other devices retain
  // the original compact action-button height.
  static constexpr int height = UiLayout::LIST_ITEM_HEIGHT + 20;
#else
  static constexpr int height = UiLayout::LIST_ITEM_HEIGHT;
#endif

  static int width(const GfxRenderer& renderer, const char* label, int font);
  static void render(const GfxRenderer& renderer, const ButtonBounds& bounds, const char* label, bool fill,
                     int font);
};
