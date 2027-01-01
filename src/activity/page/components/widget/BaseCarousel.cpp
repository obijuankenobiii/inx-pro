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





  const int minimumDimension = std::min(width, height);
  int thumbnailRadius = minimumDimension < 5 ? 1 : minimumDimension / 14;
  if (thumbnailRadius < 2) thumbnailRadius = 2;
  if (2 * thumbnailRadius > minimumDimension) thumbnailRadius = minimumDimension / 2;
  int radius = thumbnailRadius;
  if (SETTINGS.bitmapRoundedCorners == 2) {
    radius = minimumDimension < 5 ? 1 : minimumDimension / 25;
    if (radius < 2) radius = 2;
    if (2 * radius > minimumDimension) radius = minimumDimension / 2;
  }
  radius = std::max(1, radius);
  const bool gray = style == HomeTheme::CarouselShadowStyle::Gray;
  for (int py = y; py < y + height; ++py) {
    for (int px = x; px < x + width; ++px) {
      const int lx = px - x;
      const int ly = py - y;


      if (rounded) {
        const int cx = lx < radius ? radius : (lx >= width - radius ? width - radius - 1 : lx);
        const int cy = ly < radius ? radius : (ly >= height - radius ? height - radius - 1 : ly);
        const int dx = lx - cx;
        const int dy = ly - cy;
        if (dx * dx + dy * dy > radius * radius) continue;
      }
      renderer.drawPixel(px, py, gray ? (((px + py) & 1) == 0) : true);
    }
  }
}

void BaseCarousel::restoreDitheredCorners(GfxRenderer& renderer, const int x, const int y, const int width,
                                          const int height) {
  if (width < 3 || height < 3 || SETTINGS.bitmapRoundedCorners == 0) return;
  const int minimumDimension = std::min(width, height);
  int radius = minimumDimension < 5 ? 1 : minimumDimension / 14;
  if (SETTINGS.bitmapRoundedCorners == 2) {
    radius = minimumDimension < 5 ? 1 : minimumDimension / 25;
  }
  if (radius < 2) radius = 2;
  if (2 * radius > minimumDimension) radius = minimumDimension / 2;

  for (int cy = 0; cy < radius; ++cy) {
    const int span = static_cast<int>(std::sqrt(radius * radius - (radius - cy) * (radius - cy)));
    for (int px = x + width - radius + span; px < x + width; ++px) {
      renderer.drawPixel(px, y + height - 1 - cy, ((px + y + height - 1 - cy) & 1) == 0);
    }
  }
}

void BaseCarousel::restoreDitheredShadowCorners(GfxRenderer& renderer, const int x, const int y, const int width,
                                                const int height, const bool shadowEnabled) {
  if (!shadowEnabled || width < 3 || height < 3 || SETTINGS.bitmapRoundedCorners == 0) return;
  const int minimumDimension = std::min(width, height);
  int radius = minimumDimension < 5 ? 1 : minimumDimension / 14;
  if (SETTINGS.bitmapRoundedCorners == 2) radius = minimumDimension < 5 ? 1 : minimumDimension / 25;
  if (radius < 2) radius = 2;
  if (2 * radius > minimumDimension) radius = minimumDimension / 2;
  for (int cy = 0; cy < radius; ++cy) {
    const int span = static_cast<int>(std::sqrt(radius * radius - (radius - cy) * (radius - cy)));
    for (int px = x + width - radius + span; px < x + width; ++px) {
      renderer.drawPixel(px, y + height - 1 - cy, ((px + y + height - 1 - cy) & 1) == 0);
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
