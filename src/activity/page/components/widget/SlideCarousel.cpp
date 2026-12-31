#include "SlideCarousel.h"

#include <GfxRenderer.h>
#include <esp_heap_caps.h>
#include <cstring>
#include <memory>

#include "state/SystemSetting.h"

namespace SlideCarousel {
void render(GfxRenderer& renderer, const SlideCarouselLayout& layout,
            HomeTheme::CarouselShadowStyle shadow, const DrawCover& drawCover) {
  if (!layout.count) return;
  size_t capacity = 0;
  for (int i = 0; i < layout.count; ++i) {
    const auto& card = layout.cards[i];
    capacity = std::max(capacity, size_t((card.sourceWidth + 7) / 8) * card.height);
  }
  auto* allocation = static_cast<uint8_t*>(heap_caps_malloc(capacity * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!allocation) allocation = static_cast<uint8_t*>(heap_caps_malloc(capacity * 2, MALLOC_CAP_8BIT));
  std::unique_ptr<uint8_t, decltype(&heap_caps_free)> buffer(allocation, heap_caps_free);
  if (!buffer) {
    const auto& center = layout.cards[layout.count - 1];
    drawCover(0, center.x, center.y, center.width, center.height);
    return;
  }
  auto* background = buffer.get();
  auto* image = background + capacity;
  for (int i = 0; i < layout.count; ++i) {
    const auto& card = layout.cards[i];
    const int sourceX = std::clamp(card.x, 0, std::max(0, renderer.getScreenWidth() - card.sourceWidth));
    const int rowBytes = (card.sourceWidth + 7) / 8;
    for (int row = 0; row < card.height; ++row)
      renderer.readPackedRow1bpp(sourceX, card.y + row, card.sourceWidth, background + row * rowBytes);
    drawCover(card.offset, sourceX, card.y, card.sourceWidth, card.height);
    for (int row = 0; row < card.height; ++row)
      renderer.readPackedRow1bpp(sourceX, card.y + row, card.sourceWidth, image + row * rowBytes);

    // Snapshot bits are physical ink, so do not apply dark-mode inversion twice.
    const bool previousImageRendering = renderer.isImageRendering();
    renderer.setImageRendering(true);
    for (int row = 0; row < card.height; ++row)
      renderer.drawPackedRow1bpp(sourceX, card.y + row, card.sourceWidth, background + row * rowBytes);
    // Keep a silhouette after restoring the scratch rectangle. Its boundary
    // gets a continuous one-pixel frame instead of aliasing into dotted edges.
    std::memset(background, 0, size_t(rowBytes) * card.height);
    for (int py = 0; py < card.height; ++py) {
      for (int px = 0; px < card.width; ++px) {
        int sx, sy;
        if (card.sourceAt(card.x + px, card.y + py, sx, sy, SETTINGS.bitmapRoundedCorners))
          background[py * rowBytes + px / 8] |= 0x80 >> (px % 8);
      }
    }
    const auto inside = [&](int px, int py) {
      return px >= 0 && py >= 0 && px < card.width && py < card.height &&
             (background[py * rowBytes + px / 8] & (0x80 >> (px % 8))) != 0;
    };
    const bool frameInk = (image[(card.sourceWidth / 2) / 8] & (0x80 >> ((card.sourceWidth / 2) % 8))) != 0;
    const auto paint = [&](int dx, int dy, bool isShadow) {
      for (int py = card.y; py < card.y + card.height; ++py) {
        for (int px = card.x; px < card.x + card.width; ++px) {
          const int cx = px - card.x, cy = py - card.y;
          if (!inside(cx, cy)) continue;
          bool ink;
          if (isShadow) {
            ink = shadow == HomeTheme::CarouselShadowStyle::Black || ((px + dx + py + dy) & 1) == 0;
          } else if (!inside(cx - 1, cy) || !inside(cx + 1, cy) || !inside(cx, cy - 1) || !inside(cx, cy + 1)) {
            ink = frameInk;
          } else {
            int sx, sy;
            card.sourceAt(px, py, sx, sy);
            ink = (image[sy * rowBytes + sx / 8] & (0x80 >> (sx % 8))) != 0;
          }
          renderer.drawPixel(px + dx, py + dy, ink);
        }
      }
    };
    if (shadow != HomeTheme::CarouselShadowStyle::None) paint(4, 4, true);
    paint(0, 0, false);
    renderer.setImageRendering(previousImageRendering);
  }
}

int hitTest(const SlideCarouselLayout& layout, int x, int y, int rounding) {
  for (int i = layout.count - 1; i >= 0; --i) {
    int sx, sy;
    if (layout.cards[i].sourceAt(x, y, sx, sy, rounding)) return layout.cards[i].offset;
  }
  return 100; // Outside every card; zero is the center book.
}
}
