#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include "state/HomeTheme.h"
#include "system/UiLayout.h"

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

inline int projectedCarouselCardCount(HomeTheme::Layout layout, int slot, HomeTheme::CarouselStyle style) {
  using Layout = HomeTheme::Layout;
  if ((style == HomeTheme::CarouselStyle::Panorama || style == HomeTheme::CarouselStyle::SlideFront) &&
      slot >= 0 && slot < 4) {
    // Half-height rows keep the selected cover plus both neighbors. Height-led
    // sizing can push the row just past the adaptive half-cover clipping limit.
    if (slideUsesThreeCards(layout, slot)) return 3;
    unsigned fourRows = 0;
    switch (layout) {
      case Layout::OneByThree: fourRows = 0b111; break;
      case Layout::HalfTop: fourRows = 0b110; break;
      case Layout::HalfMiddle: fourRows = 0b101; break;
      case Layout::HalfBottom: fourRows = 0b011; break;
      case Layout::HalfTop50Middle30: fourRows = 0b010; break;
      case Layout::HalfTop50Bottom30: fourRows = 0b100; break;
      case Layout::HalfMiddle50Top30: fourRows = 0b001; break;
      case Layout::HalfMiddle50Bottom30: fourRows = 0b100; break;
      case Layout::HalfBottom50Top30: fourRows = 0b001; break;
      case Layout::HalfBottom50Middle30: fourRows = 0b010; break;
      case Layout::OneByFourFirstSecond30: fourRows = 0b0011; break;
      case Layout::OneByFourFirstThird30: fourRows = 0b0101; break;
      case Layout::OneByFourFirstBottom30: fourRows = 0b1001; break;
      case Layout::OneByFourSecondThird30: fourRows = 0b0110; break;
      case Layout::OneByFourSecondBottom30: fourRows = 0b1010; break;
      case Layout::OneByFourThirdBottom30: fourRows = 0b1100; break;
      default: break;
    }
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
    {
      // EEGO's wider 40% rows keep two flat middle covers and both neighbors.
      switch (layout) {
        case Layout::HalfTop: fourRows |= 0b001; break;
        case Layout::HalfMiddle: fourRows |= 0b010; break;
        case Layout::HalfBottom: fourRows |= 0b100; break;
        case Layout::HalfTopMiddle40: fourRows |= 0b011; break;
        case Layout::HalfTopBottom40: fourRows |= 0b101; break;
        case Layout::HalfMiddleBottom40: fourRows |= 0b110; break;
        case Layout::OneByFourTop40: fourRows |= 0b0001; break;
        case Layout::OneByFourSecond40: fourRows |= 0b0010; break;
        case Layout::OneByFourThird40: fourRows |= 0b0100; break;
        case Layout::OneByFourBottom40: fourRows |= 0b1000; break;
        default: break;
      }
    }
#endif
    if (fourRows & (1u << slot)) return 4;
  }
  // Other rows choose count from the actual container width.
  if (style == HomeTheme::CarouselStyle::Panorama || style == HomeTheme::CarouselStyle::SlideFront ||
      style == HomeTheme::CarouselStyle::Stack) return 0;
  return slideUsesThreeCards(layout, slot) ? 3 : 5;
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
  std::array<SlideCarouselCard, 10> cards{};
  int count = 0;
  int clipLeft = 0, clipTop = 0, clipRight = 0, clipBottom = 0;
};

inline SlideCarouselLayout slideCarouselLayout(int x, int y, int width, int height, int books, bool fullHeight,
                                               bool threeCards = false) {
  SlideCarouselLayout result;
  if (books <= 0 || width < 8 || height < 8) return result;
  result.clipLeft = x;
  result.clipTop = y;
  result.clipRight = x + width;
  result.clipBottom = y + height;
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
  constexpr bool wideSlide = true;
#else
  constexpr bool wideSlide = false;
#endif
  // EEGO has room for five Slide covers even in the 50% widget rows.
  if (wideSlide) threeCards = false;
  const int inset = std::min(20, width / 24);
  const int available = width - inset * 2;
  const int cardHeight = std::max(4, height - (fullHeight ? 8 : 20));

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

inline SlideCarouselLayout stackCarouselLayout(int x, int y, int width, int height, int books, bool fullHeight) {
  SlideCarouselLayout result;
  if (books <= 0 || width < 8 || height < 8) return result;
  result.clipLeft = x;
  result.clipTop = y;
  result.clipRight = x + width;
  result.clipBottom = y + height;
  const int verticalInset = std::min(fullHeight ? 10 : 20, (height - 4) / 2);
  const int horizontalInset = std::min(UiLayout::PAGE_INSET, (width - 4) / 2);
  const int available = width - horizontalInset * 2;
  const int availableHeight = height - verticalInset * 2;
  // Preserve the height-derived front face; reduce the number of rear books
  // instead of shrinking all covers to force a fixed six-book stack.
  const int coverWidth = std::max(4, std::min(availableHeight * 2 / 3, available));
  const int coverHeight = std::min(availableHeight, coverWidth * 3 / 2);
  const int rearWidth = std::max(4, coverWidth * 4 / 5);
  const int step = std::min(20, std::max(1, rearWidth - 1));
  const int count = std::min({books, 6, 1 + (available - coverWidth) / step});
  const int behind = count - 1;
  const int spread = available - coverWidth;
  const int left = x + horizontalInset;
  const int frontX = behind ? left + spread : x + (width - coverWidth) / 2;
  const int frontY = y + (height - coverHeight) / 2;
  const int rearHeight = std::max(4, coverHeight * 94 / 100);
  const int rearY = y + (height - rearHeight) / 2;
  const int tilt = std::max(1, rearHeight / 30);
  // Distribute all spare width over the visible layers. Integer interpolation
  // puts the first and front covers exactly on the global page insets, even
  // when the distance is not divisible by the number of rear books.
  for (int offset = -behind; offset < 0; ++offset) {
    const int cardX = left + spread * (offset + behind) / behind;
    result.cards[result.count++] = {cardX, rearY, rearWidth,
                                    rearHeight, coverWidth, offset, tilt};
  }
  result.cards[result.count++] = {frontX, frontY, coverWidth, coverHeight, coverWidth, 0, 0};
  return result;
}

inline SlideCarouselLayout panoramaCarouselLayout(int x, int y, int width, int height, int books, bool fullHeight,
                                                  int requestedCards = 0) {
  SlideCarouselLayout result;
  if (books <= 0 || width < 8 || height < 8) return result;
  result.clipLeft = x;
  result.clipTop = y;
  result.clipRight = x + width;
  result.clipBottom = y + height;
  constexpr int gap = 20;
  const int inset = std::min(fullHeight ? 10 : 20, (height - 4) / 2);
  const int availableHeight = height - inset * 2;
  const bool four = requestedCards == 4 && books >= 4 && width >= gap * 3 + 12;
  const bool three = requestedCards == 3 && width >= gap * 2 + 12;
  const int neighborVisible = std::min(UiLayout::PAGE_INSET, std::max(4, width / 6));
  const int widthLimit = four ? std::max(4, (width - gap * 3) * 100 / 294)
                             : three ? std::max(4, width - gap * 2 - neighborVisible * 2) : width;
  const int coverWidth = std::max(4, std::min(widthLimit, availableHeight * 2 / 3));
  const int coverHeight = std::min(availableHeight, coverWidth * 3 / 2);
  const int sideWidth = std::max(4, coverWidth * 94 / 100);
  if (four) {
    const int span = coverWidth * 2 + sideWidth * 2 + gap * 3;
    const int left = x + (width - span) / 2;
    const int top = y + (height - coverHeight) / 2;
    const int middleLeft = left + sideWidth + gap;
    const int middleRight = middleLeft + coverWidth + gap;
    const int tilt = std::max(1, coverHeight / 16);
    result.cards[result.count++] = {left, top, sideWidth, coverHeight, coverWidth, -2, tilt};
    result.cards[result.count++] = {middleRight + coverWidth + gap, top, sideWidth, coverHeight, coverWidth, 1, -tilt};
    result.cards[result.count++] = {middleLeft, top, coverWidth, coverHeight, coverWidth, -1, 0};
    result.cards[result.count++] = {middleRight, top, coverWidth, coverHeight, coverWidth, 0, 0};
    return result;
  }
  if (three) {
    // Keep the center fully visible, with equal 20px gaps and deliberately
    // clipped side covers. Never duplicate titles in a one/two-book library.
    const int centerX = x + (width - coverWidth) / 2;
    const int top = y + (height - coverHeight) / 2;
    const int tilt = std::max(1, coverHeight / 22);
    if (books >= 2) {
      result.cards[result.count++] = {centerX - gap - sideWidth, top, sideWidth, coverHeight, coverWidth, -1, tilt};
    }
    if (books >= 3) {
      result.cards[result.count++] = {centerX + coverWidth + gap, top, sideWidth, coverHeight, coverWidth, 1, -tilt};
    }
    result.cards[result.count++] = {centerX, top, coverWidth, coverHeight, coverWidth, 0, 0};
    return result;
  }
  int count = 1;
  // Center the complete row and allow at most half of either end cover to
  // leave the viewport. The selected face always remains fully visible.
  for (int candidate = 2; candidate <= std::min(books, static_cast<int>(result.cards.size())); ++candidate) {
    const int span = coverWidth + (candidate - 1) * (sideWidth + gap);
    if (span > width + sideWidth) break;
    const int selectedX = (width - span) / 2 + (candidate / 2) * (sideWidth + gap);
    if (selectedX >= 0 && selectedX + coverWidth <= width) count = candidate;
  }
  count = std::min(count, books);
  // Four-cover rows use the same two flat middle faces in the image and
  // outline preview, including when the width selected the count adaptively.
  if (count == 4) return panoramaCarouselLayout(x, y, width, height, books, fullHeight, 4);
  const int leftCount = count / 2;
  const int span = coverWidth + (count - 1) * (sideWidth + gap);
  const int left = x + (width - span) / 2;
  const int selectedX = left + leftCount * (sideWidth + gap);
  for (int index = 0; index < count; ++index) {
    const int offset = index - leftCount;
    if (!offset) continue;
    const int cardX = index < leftCount ? left + index * (sideWidth + gap)
                                       : selectedX + coverWidth + gap + (index - leftCount - 1) * (sideWidth + gap);
    const int tilt = std::max(1, coverHeight / std::max(8, 28 - std::abs(offset) * 6));
    result.cards[result.count++] = {cardX, y + (height - coverHeight) / 2, sideWidth,
                                    coverHeight, coverWidth, offset, offset < 0 ? tilt : -tilt};
  }
  result.cards[result.count++] = {selectedX, y + (height - coverHeight) / 2, coverWidth,
                                  coverHeight, coverWidth, 0, 0};
  return result;
}

inline SlideCarouselLayout slideFrontCarouselLayout(int x, int y, int width, int height, int books, bool fullHeight,
                                                    int requestedCards = 0) {
  auto result = panoramaCarouselLayout(x, y, width, height, books, fullHeight, requestedCards);
  for (int index = 0; index < result.count; ++index) result.cards[index].tilt = -result.cards[index].tilt;
  return result;
}

inline SlideCarouselLayout projectedCarouselLayout(int x, int y, int width, int height, int books, bool fullHeight,
                                                   int cardCount, HomeTheme::CarouselStyle style) {
  if (style == HomeTheme::CarouselStyle::Panorama)
    return panoramaCarouselLayout(x, y, width, height, books, fullHeight, cardCount);
  if (style == HomeTheme::CarouselStyle::SlideFront)
    return slideFrontCarouselLayout(x, y, width, height, books, fullHeight, cardCount);
  return style == HomeTheme::CarouselStyle::Stack
             ? stackCarouselLayout(x, y, width, height, books, fullHeight)
             : slideCarouselLayout(x, y, width, height, books, fullHeight, cardCount == 1 || cardCount == 3);
}
