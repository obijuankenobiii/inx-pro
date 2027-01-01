#include "SlideCarousel.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

#include "state/SystemSetting.h"

namespace SlideCarousel {
namespace {
struct Point { int x, y; };
struct Face {
  std::array<Point, 24> points{};
  int count = 0;
  int top = 0, bottom = -1;
};
struct Span {
  int left = 0, right = -1;
  bool empty() const { return left > right; }
};

// Project just the outline vertices. A builder preview has no source image and
// does not need the image compositor's inverse mapping, scratch buffers or SD.
Face outline(const SlideCarouselCard& card, int rounding) {
  Face face;
  if (card.width < 2 || card.height < 2 || card.sourceWidth < 2) return face;
  const int taper = std::abs(card.tilt);
  const double left = card.tilt < 0 ? taper : 0;
  const double right = card.tilt > 0 ? taper : 0;
  const double leftSpan = card.height - 1 - 2 * left;
  const double rightSpan = card.height - 1 - 2 * right;
  if (leftSpan <= 0 || rightSpan <= 0) return face;
  const auto add = [&](double sx, double sy) {
    const double v = sx / (card.sourceWidth - 1);
    const double u = v * leftSpan / (rightSpan * (1 - v) + leftSpan * v);
    const double top = left + (right - left) * u;
    const Point point = {card.x + static_cast<int>(std::lround(u * (card.width - 1))),
                         card.y + static_cast<int>(std::lround(top + sy * (card.height - 1 - 2 * top) /
                                                                     (card.height - 1)))};
    face.points[face.count++] = point;
    if (face.count == 1) face.top = face.bottom = point.y;
    else { face.top = std::min(face.top, point.y); face.bottom = std::max(face.bottom, point.y); }
  };
  if (!rounding) {
    add(0, 0); add(card.sourceWidth - 1, 0);
    add(card.sourceWidth - 1, card.height - 1); add(0, card.height - 1);
    return face;
  }
  const int minimum = std::min(card.sourceWidth, card.height);
  const int radius = std::min((minimum - 1) / 2, std::max(2, minimum / (rounding == 2 ? 25 : 14)));
  const Point centers[] = {{radius, radius}, {card.sourceWidth - radius - 1, radius},
                            {card.sourceWidth - radius - 1, card.height - radius - 1},
                            {radius, card.height - radius - 1}};
  constexpr double pi = 3.14159265358979323846;
  for (int corner = 0; corner < 4; ++corner) {
    for (int step = 0; step <= 5; ++step) {
      const double angle = pi + corner * pi / 2 + step * pi / 10;
      add(centers[corner].x + radius * std::cos(angle), centers[corner].y + radius * std::sin(angle));
    }
  }
  return face;
}

Span spanAt(const Face& face, int y) {
  if (!face.count || y < face.top || y > face.bottom) return {};
  Span span{std::numeric_limits<int>::max(), std::numeric_limits<int>::min()};
  const auto add = [&](int x) { span.left = std::min(span.left, x); span.right = std::max(span.right, x); };
  for (int i = 0; i < face.count; ++i) {
    const auto a = face.points[i], b = face.points[(i + 1) % face.count];
    if (y < std::min(a.y, b.y) || y > std::max(a.y, b.y)) continue;
    if (a.y == b.y) { add(a.x); add(b.x); }
    else add(a.x + static_cast<int>(int64_t(y - a.y) * (b.x - a.x) / (b.y - a.y)));
  }
  return span;
}


}

void preview(GfxRenderer& renderer, const SlideCarouselLayout& layout, HomeTheme::CarouselShadowStyle shadow) {
  if (!layout.count) return;
  const int left = std::max(0, layout.clipLeft);
  const int right = std::min(renderer.getScreenWidth(), layout.clipRight);
  const int top = std::max(0, layout.clipTop), bottom = layout.clipBottom;
  if (left >= right || top >= bottom) return;
  std::array<Face, 10> faces{};
  const int count = std::min(layout.count, static_cast<int>(faces.size()));
  for (int i = 0; i < count; ++i) faces[i] = outline(layout.cards[i], SETTINGS.bitmapRoundedCorners);
  // Paint only visible spans. Later paper faces are opaque, so hidden layers
  // need no fill at all. Storage is bounded outline geometry on the stack.
  for (int y = top; y < bottom; ++y) {
    std::array<Span, 10> opaque{};
    for (int i = 0; i < count; ++i) opaque[i] = spanAt(faces[i], y);
    for (int i = 0; i < count; ++i) {
      std::array<Span, 10> hidden{};
      int hiddenCount = 0;
      for (int later = i + 1; later < count; ++later)
        if (!opaque[later].empty()) hidden[hiddenCount++] = opaque[later];
      std::sort(hidden.begin(), hidden.begin() + hiddenCount, [](const Span& a, const Span& b) { return a.left < b.left; });
      const Span above = spanAt(faces[i], y - 1), below = spanAt(faces[i], y + 1);
      const auto paint = [&](bool isShadow) {
        const int shift = isShadow ? 4 : 0;
        const Span span = isShadow ? spanAt(faces[i], y - shift) : opaque[i];
        if (span.empty()) return;
        const int begin = std::max(left, span.left + shift), end = std::min(right - 1, span.right + shift);
        const int innerLeft = above.empty() || below.empty() ? span.right + 1
            : std::max({span.left, above.left, below.left}) + 1;
        const int innerRight = above.empty() || below.empty() ? span.left - 1
            : std::min({span.right, above.right, below.right}) - 1;
        int nextHidden = 0;
        for (int x = begin; x <= end; ++x) {
          if (isShadow && !opaque[i].empty() && x >= opaque[i].left && x <= opaque[i].right) {
            x = opaque[i].right;
            continue;
          }
          while (nextHidden < hiddenCount && hidden[nextHidden].right < x) ++nextHidden;
          if (nextHidden < hiddenCount && hidden[nextHidden].left <= x) {
            x = hidden[nextHidden].right;
            continue;
          }
          bool ink = isShadow ? shadow == HomeTheme::CarouselShadowStyle::Black || ((x + y) & 1) == 0
                              : x < innerLeft || x > innerRight;
          renderer.drawPixel(x, y, ink);
        }
      };
      if (shadow != HomeTheme::CarouselShadowStyle::None) paint(true);
      paint(false);
    }
  }
}
}
