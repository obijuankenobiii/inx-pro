#pragma once

#include <functional>
#include "SlideCarouselLayout.h"
#include "state/HomeTheme.h"

class GfxRenderer;

namespace SlideCarousel {
// Draw a flat source card; the shared compositor applies perspective afterward.
using DrawCover = std::function<void(int offset, int x, int y, int width, int height)>;
void render(GfxRenderer& renderer, const SlideCarouselLayout& layout,
            HomeTheme::CarouselShadowStyle shadow, const DrawCover& drawCover);
int hitTest(const SlideCarouselLayout& layout, int x, int y, int rounding);
}
