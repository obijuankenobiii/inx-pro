#include "SlideCarousel.h"

#include <GfxRenderer.h>
#include <esp_heap_caps.h>
#include <cstring>
#include <memory>
#ifdef SIMULATOR
#include <cstdlib>
#endif

#include "state/SystemSetting.h"

namespace SlideCarousel {
namespace {
// A perspective column has the same horizontal source coordinate and vertical
// span on every row. Cache that work once, preserving sourceAt's float operation
// order and nearest-pixel rounding. This does not change the image or hit test.
struct ProjectionColumn {
  float top;
  float span;
  int sourceX;
};

}
void render(GfxRenderer& renderer, const SlideCarouselLayout& layout,
            HomeTheme::CarouselShadowStyle shadow, const DrawCover& drawCover) {
  if (!layout.count) return;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const unsigned long renderStarted = millis();
  unsigned long coversMs = 0;
#endif
#ifdef SIMULATOR
  if (std::getenv("CROSSPOINT_SIM_PROFILE_SLIDE")) {
    for (int i = 0; i < layout.count; ++i) {
      const auto& card = layout.cards[i];
      INX_SERIAL.printf("[SLIDE-PREVIEW] offset=%d rect=%d,%d %dx%d clip=%d,%d..%d,%d tilt=%d\n",
                        card.offset, card.x, card.y, card.width, card.height,
                        layout.clipLeft, layout.clipTop, layout.clipRight, layout.clipBottom, card.tilt);
    }
  }
#endif
  size_t capacity = 0;
  int maxWidth = 0;
  for (int i = 0; i < layout.count; ++i) {
    const auto& card = layout.cards[i];
    capacity = std::max(capacity, size_t((card.sourceWidth + 7) / 8) * card.height);
    maxWidth = std::max(maxWidth, card.width);
  }
  const size_t columnOffset = (capacity * 2 + alignof(ProjectionColumn) - 1) & ~(alignof(ProjectionColumn) - 1);
  const size_t allocationSize = columnOffset + size_t(maxWidth) * sizeof(ProjectionColumn);
  auto* allocation = static_cast<uint8_t*>(heap_caps_malloc(allocationSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!allocation) allocation = static_cast<uint8_t*>(heap_caps_malloc(allocationSize, MALLOC_CAP_8BIT));
  std::unique_ptr<uint8_t, decltype(&heap_caps_free)> buffer(allocation, heap_caps_free);
  if (!buffer) {
    const auto& center = layout.cards[layout.count - 1];
    drawCover(0, center.x, center.y, center.width, center.height);
    return;
  }
  auto* background = buffer.get();
  auto* image = background + capacity;
  auto* columns = reinterpret_cast<ProjectionColumn*>(buffer.get() + columnOffset);
  for (int i = 0; i < layout.count; ++i) {
    const auto& card = layout.cards[i];
    const int taper = std::abs(card.tilt);
    const float leftTaper = card.tilt < 0 ? taper : 0;
    const float rightTaper = card.tilt > 0 ? taper : 0;
    const float rightSpan = card.height - 1 - 2 * rightTaper;
    for (int px = 0; px < card.width; ++px) {
      const float u = card.width > 1 ? float(px) / (card.width - 1) : 0.0f;
      auto& column = columns[px];
      column.top = leftTaper + (rightTaper - leftTaper) * u;
      column.span = card.height - 1 - 2 * column.top;
      column.sourceX = column.span > 0
          ? std::clamp(int(std::lround(u * rightSpan / column.span * (card.sourceWidth - 1))), 0, card.sourceWidth - 1)
          : 0;
    }
    const int rounding = SETTINGS.bitmapRoundedCorners;
    const int minimum = std::min(card.sourceWidth, card.height);
    const int radius = std::min((minimum - 1) / 2, std::max(2, minimum / (rounding == 2 ? 25 : 14)));
    const auto sourceY = [&](const ProjectionColumn& column, int py) {
      // A flat card's row is an exact identity after nearest-pixel rounding.
      return card.tilt == 0 ? py : std::clamp(
          int(std::lround((py - column.top) / column.span * (card.height - 1))), 0, card.height - 1);
    };
    const int sourceX = std::clamp(card.x, 0, std::max(0, renderer.getScreenWidth() - card.sourceWidth));
    const int rowBytes = (card.sourceWidth + 7) / 8;
    for (int row = 0; row < card.height; ++row)
      renderer.readPackedRow1bpp(sourceX, card.y + row, card.sourceWidth, background + row * rowBytes);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    const unsigned long coverStarted = millis();
#endif
    drawCover(card.offset, sourceX, card.y, card.sourceWidth, card.height);
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
    coversMs += millis() - coverStarted;
#endif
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
        const auto& column = columns[px];
        if (column.span <= 0 || py < column.top || py > card.height - 1 - column.top) continue;
        // Interior columns cannot intersect a rounded corner. Avoid per-pixel
        // division/rounding there; the silhouette is identical to sourceAt.
        if (rounding && (column.sourceX < radius || column.sourceX >= card.sourceWidth - radius)) {
          const int sx = column.sourceX, sy = sourceY(column, py);
          const int cx = std::clamp(sx, radius, card.sourceWidth - radius - 1);
          const int cy = std::clamp(sy, radius, card.height - radius - 1);
          if ((sx - cx) * (sx - cx) + (sy - cy) * (sy - cy) > radius * radius) continue;
        }
        background[py * rowBytes + px / 8] |= 0x80 >> (px % 8);
      }
    }
    const auto inside = [&](int px, int py) {
      return px >= 0 && py >= 0 && px < card.width && py < card.height &&
             (background[py * rowBytes + px / 8] & (0x80 >> (px % 8))) != 0;
    };
    const bool frameInk = (image[(card.sourceWidth / 2) / 8] & (0x80 >> ((card.sourceWidth / 2) % 8))) != 0;
    // Later opaque faces overwrite these conservative interior rectangles.
    // Skip their hidden pixels, but retain the complete silhouette above so
    // exposed edges, rounded corners and shadows keep exactly the same frame.
    struct OpaqueRect { int left, top, right, bottom; };
    std::array<OpaqueRect, 10> opaque{};
    int opaqueCount = 0;
    for (int later = i + 1; later < layout.count; ++later) {
      const auto& face = layout.cards[later];
      const int faceTaper = std::abs(face.tilt);
      const int span = face.height - 1 - 2 * faceTaper;
      if (span <= 0 || face.sourceWidth <= 1) continue;
      const int size = std::min(face.sourceWidth, face.height);
      const int corner = rounding ? std::min((size - 1) / 2, std::max(2, size / (rounding == 2 ? 25 : 14))) : 0;
      // Bound both perspective scales, with a two-pixel rounding margin.
      const int insetX = corner ? static_cast<int>(std::ceil(
          double(corner) * (face.width - 1) * (face.height - 1) / (double(face.sourceWidth - 1) * span))) + 2 : 0;
      const int insetY = faceTaper + (corner ? corner + 2 : 0);
      const OpaqueRect rect = {
          std::max({face.x + insetX, layout.clipLeft, 0}), std::max(face.y + insetY, layout.clipTop),
          std::min({face.x + face.width - insetX, layout.clipRight, renderer.getScreenWidth()}),
          std::min(face.y + face.height - insetY, layout.clipBottom)};
      if (rect.left < rect.right && rect.top < rect.bottom) opaque[opaqueCount++] = rect;
    }
    const auto paint = [&](int dx, int dy, bool isShadow) {
      const int left = std::max(card.x, std::max(0, layout.clipLeft) - dx);
      const int right = std::min(card.x + card.width,
                                  std::min(renderer.getScreenWidth(), layout.clipRight) - dx);
      const int top = std::max(card.y, layout.clipTop - dy);
      const int bottom = std::min(card.y + card.height, layout.clipBottom - dy);
      for (int py = top; py < bottom; ++py) {
        std::array<std::pair<int, int>, 10> hidden{};
        int hiddenCount = 0;
        for (int face = 0; face < opaqueCount; ++face) {
          const auto& rect = opaque[face];
          if (py + dy >= rect.top && py + dy < rect.bottom)
            hidden[hiddenCount++] = {rect.left - dx, rect.right - dx};
        }
        std::sort(hidden.begin(), hidden.begin() + hiddenCount);
        int nextHidden = 0;
        for (int px = left; px < right; ++px) {
          while (nextHidden < hiddenCount && hidden[nextHidden].second <= px) ++nextHidden;
          if (nextHidden < hiddenCount && hidden[nextHidden].first <= px) {
            px = hidden[nextHidden].second - 1;
            continue;
          }
          const int cx = px - card.x, cy = py - card.y;
          if (!inside(cx, cy)) continue;
          bool ink;
          if (isShadow) {
            ink = shadow == HomeTheme::CarouselShadowStyle::Black || ((px + dx + py + dy) & 1) == 0;
          } else if (!inside(cx - 1, cy) || !inside(cx + 1, cy) || !inside(cx, cy - 1) || !inside(cx, cy + 1)) {
            ink = frameInk;
          } else {
            const auto& column = columns[cx];
            const int sx = column.sourceX, sy = sourceY(column, cy);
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
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  INX_SERIAL.printf("[%lu] [CAROUSEL][TIMING] cards=%d covers_ms=%lu composite_ms=%lu total_ms=%lu\n", millis(),
                    layout.count, coversMs, millis() - renderStarted - coversMs, millis() - renderStarted);
#endif
}

int hitTest(const SlideCarouselLayout& layout, int x, int y, int rounding) {
  if (x < layout.clipLeft || x >= layout.clipRight || y < layout.clipTop || y >= layout.clipBottom) return 100;
  for (int i = layout.count - 1; i >= 0; --i) {
    int sx, sy;
    if (layout.cards[i].sourceAt(x, y, sx, sy, rounding)) return layout.cards[i].offset;
  }
  return 100; // Outside every card; zero is the center book.
}
}
