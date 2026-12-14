#include "BaseCarousel.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <cmath>

#include "system/Fonts.h"
#include "system/UiLayout.h"
#include "state/SystemSetting.h"

void BaseCarousel::renderBackground(const int x, const int y, const int width, const int height,
                                    const bool background) const {
  if (background) {
    for (int py = (y + 1) & ~1; py < y + height; py += 2) {
      for (int px = (x + 1) & ~1; px < x + width; px += 2) renderer_.drawPixel(px, py, true);
    }
  } else {
    renderer_.rectangle.fill(x, y, width, height, false);
  }
}

void BaseCarousel::renderShadow(GfxRenderer& renderer, const int x, const int y, const int width, const int height,
                                const HomeTheme::CarouselShadowStyle style) {
  if (width <= 0 || height <= 0) return;
  if (style == HomeTheme::CarouselShadowStyle::None) return;
  const bool rounded = SETTINGS.bitmapRoundedCorners != 0;
  if (!rounded) {
    renderer.rectangle.fill(x, y, width, height,
                            style == HomeTheme::CarouselShadowStyle::Black
                                ? static_cast<int>(GfxRenderer::FillTone::Ink)
                                : static_cast<int>(GfxRenderer::FillTone::Gray));
    return;
  }

  // The shadow is offset from the cover. Give its outer silhouette a radius
  // larger than the cover radius so the offset never forms a square step at
  // the lower/right corners.
  const int baseRadius = std::max(1, std::min(width, height) / (SETTINGS.bitmapRoundedCorners == 2 ? 25 : 14));
  const int radius = std::min(std::min(width, height) / 2, baseRadius + 20);
  const bool gray = style == HomeTheme::CarouselShadowStyle::Gray;
  for (int py = y; py < y + height; ++py) {
    for (int px = x; px < x + width; ++px) {
      const int lx = px - x;
      const int ly = py - y;
      const int cx = lx < radius ? radius : (lx >= width - radius ? width - radius - 1 : lx);
      const int cy = ly < radius ? radius : (ly >= height - radius ? height - radius - 1 : ly);
      const int dx = lx - cx;
      const int dy = ly - cy;
      if (dx * dx + dy * dy > radius * radius) continue;
      renderer.drawPixel(px, py, gray ? (((px + py) & 1) == 0) : true);
    }
  }
}

BaseCarousel::ContentArea BaseCarousel::contentArea(const int y, const int height, const bool showLabel,
                                                   const int bottomInset) const {
  if (!showLabel) return {y, std::max(1, height - bottomInset)};


  const int labelBandHeight = std::max(24, renderer_.text.getLineHeight(systemFontId()) + 10);
  return {y + labelBandHeight, std::max(1, height - labelBandHeight - bottomInset)};
}

void BaseCarousel::renderLabel(const int x, const int y, const char* label,
                               const HomeTheme::CarouselLabelColor color) const {
  constexpr int leftPadding = UiLayout::PAGE_INSET;
  constexpr int topPadding = 5;
  if (color == HomeTheme::CarouselLabelColor::Gray) {
    renderer_.text.renderGray(systemFontId(), x + leftPadding, y + topPadding, label, true, EpdFontFamily::BOLD);
  } else {
    renderer_.text.render(systemFontId(), x + leftPadding, y + topPadding, label, true, EpdFontFamily::BOLD);
  }
}
