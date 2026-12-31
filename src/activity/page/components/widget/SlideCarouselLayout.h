#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include "state/HomeTheme.h"

inline bool slideUsesThreeCards(HomeTheme::Layout layout, int slot) {
  using Layout = HomeTheme::Layout;
  if (layout == Layout::OneByTwo) return true;
  switch (layout) {
    case Layout::HalfTop50:
    case Layout::HalfTop50Middle30:
    case Layout::HalfTop50Bottom30: return slot == 0;
    case Layout::HalfMiddle50:
    case Layout::HalfMiddle50Top30:
    case Layout::HalfMiddle50Bottom30: return slot == 1;
    case Layout::HalfBottom50:
    case Layout::HalfBottom50Top30:
    case Layout::HalfBottom50Middle30: return slot == 2;
    default: return false;
  }
}

struct SlideCarouselCard {
  int x, y, width, height, sourceWidth, offset, tilt;

  // Inverse projective mapping. The tilt sign selects the receding edge;
  // both the image and its rounded silhouette use this mapping.
  bool sourceAt(int px, int py, int& sx, int& sy, int rounding = 0) const {
    if (px < x || px >= x + width || py < y || py >= y + height) return false;
    const float u = width > 1 ? float(px - x) / (width - 1) : 0.0f;
    const int taper = std::abs(tilt);
    const float left = tilt < 0 ? taper : 0;
    const float right = tilt > 0 ? taper : 0;
    const float top = left + (right - left) * u;
    const float span = height - 1 - 2 * top;
    if (span <= 0 || py - y < top || py - y > height - 1 - top) return false;
    const float rightSpan = height - 1 - 2 * right;
    sx = std::clamp(int(std::lround(u * rightSpan / span * (sourceWidth - 1))), 0, sourceWidth - 1);
    sy = std::clamp(int(std::lround((py - y - top) / span * (height - 1))), 0, height - 1);
    if (!rounding) return true;
    const int minimum = std::min(sourceWidth, height);
    const int radius = std::min((minimum - 1) / 2, std::max(2, minimum / (rounding == 2 ? 25 : 14)));
    const int cx = std::clamp(sx, radius, sourceWidth - radius - 1);
    const int cy = std::clamp(sy, radius, height - radius - 1);
    return (sx - cx) * (sx - cx) + (sy - cy) * (sy - cy) <= radius * radius;
  }
};

struct SlideCarouselLayout {
  std::array<SlideCarouselCard, 5> cards{};
  int count = 0;
  int clipLeft = 0, clipTop = 0, clipRight = 0, clipBottom = 0;
};

inline SlideCarouselLayout slideCarouselLayout(int x, int y, int width, int height, int books, bool fullHeight,
                                               bool threeCards = false, bool front = false) {
  SlideCarouselLayout result;
  if (books <= 0 || width < 8 || height < 8) return result;
  result.clipLeft = x;
  result.clipTop = y;
  result.clipRight = x + width;
  result.clipBottom = y + height;
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
  const bool wideSlide = !front;
#else
  constexpr bool wideSlide = false;
#endif
  // EEGO has room for five Slide covers even in the 50% widget rows.
  // Slide Front keeps its separate three-cover layout.
  if (wideSlide) threeCards = false;
  const int inset = std::min(20, width / 24);
  const int available = width - inset * 2;
  const int cardHeight = std::max(4, height - (fullHeight ? 8 : 20));
  if (front) {
    // Height drives the size; only the center must fit the viewport. Side
    // cards intentionally extend beyond it and are clipped by the compositor.
    const int verticalInset = std::min(fullHeight ? 10 : 20, (height - 4) / 2);
    const int availableHeight = height - verticalInset * 2;
    const int coverWidth = std::min(width, std::max(4, (availableHeight * 2 + 1) / 3));
    const int coverHeight = std::min(availableHeight, coverWidth * 3 / 2);
    const int projectedWidth = std::max(4, coverWidth * 64 / 100);
    const int sideHeight = coverHeight;
    constexpr int gap = 20;
    const int centerX = x + (width - coverWidth) / 2;
    const int centerY = y + (height - coverHeight) / 2;
    const int sideY = y + (height - sideHeight) / 2;
    const int tilt = std::max(1, sideHeight / 20);
    if (books >= 3)
      result.cards[result.count++] = {centerX - gap - projectedWidth, sideY, projectedWidth,
                                      sideHeight, coverWidth, -1, -tilt};
    if (books >= 2)
      result.cards[result.count++] = {centerX + coverWidth + gap, sideY, projectedWidth,
                                      sideHeight, coverWidth, 1, tilt};
    result.cards[result.count++] = {centerX, centerY, coverWidth, coverHeight, coverWidth, 0, 0};
    return result;
  }
  const int centerWidth = std::max(4, std::min(cardHeight * 2 / 3,
                                             available * (books == 1 ? 70 : threeCards ? 52 : wideSlide ? 42 : 38) / 100));
  const int centerHeight = std::min(cardHeight, centerWidth * 3 / 2);
  const int centerX = x + (width - centerWidth) / 2;
  const int centerY = y + (height - centerHeight) / 2;
  const int sideWidth = std::max(4, centerWidth * 4 / 5);
  const int sideHeight = std::max(4, centerHeight * 9 / 10);
  const int sideY = y + (height - sideHeight) / 2;
  const int overlap = sideWidth * 9 / 20;
  const int tilt = std::max(1, sideHeight / 12);
  const auto add = [&](int cardX, int offset) {
    result.cards[result.count++] = {cardX, sideY, sideWidth, sideHeight, centerWidth, offset,
                                    offset < 0 ? tilt : -tilt};
  };
  // Painter order also defines tap priority: nearer cards cover farther cards.
  if (books >= 5 && !threeCards) {
    // Continue the near-card spacing on EEGO instead of squeezing both ends
    // inside the viewport. The compositor and hit test clip the outer covers.
    add(wideSlide ? centerX - 2 * (sideWidth - overlap) : x + inset, -2);
    add(wideSlide ? centerX + centerWidth + sideWidth - 2 * overlap : x + width - inset - sideWidth, 2);
  }
  if (books >= 3) add(centerX - sideWidth + overlap, -1);
  if (books >= 2) add(centerX + centerWidth - overlap, 1);
  result.cards[result.count++] = {centerX, centerY, centerWidth, centerHeight, centerWidth, 0, 0};
  return result;
}
