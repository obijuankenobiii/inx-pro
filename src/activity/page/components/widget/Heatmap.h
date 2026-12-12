#pragma once

#include "state/HomeTheme.h"

class GfxRenderer;

class Heatmap final {
 public:
  explicit Heatmap(GfxRenderer& renderer) : renderer_(renderer) {}

  void render(int x, int y, int width, int height, HomeTheme::HeatmapView view, bool showLabel = true,
              HomeTheme::CarouselLabelColor labelColor = HomeTheme::CarouselLabelColor::Black,
              bool compact = false, bool moveStatsBarDown = false, bool compact20 = false,
              bool oneByThreeBottomBar = false, bool sideBySideStats = false,
              bool oneByThreeLayout = false, int verticalInset = -1) const;
  void preview(int x, int y, int width, int height, HomeTheme::HeatmapView view, bool showLabel = true,
               HomeTheme::CarouselLabelColor labelColor = HomeTheme::CarouselLabelColor::Black,
               bool compact = false, bool moveStatsBarDown = false, bool compact20 = false,
               bool oneByThreeBottomBar = false, bool sideBySideStats = false,
               bool oneByThreeLayout = false, int verticalInset = -1) const;
  /** Returns the RTC date represented by a touched cell, or 0 outside the grid. */
  uint32_t hitTestDateKey(int px, int py, int x, int y, int width, int height, HomeTheme::HeatmapView view,
                          bool showLabel = true, bool compact = false) const;
  bool needsRefresh(HomeTheme::HeatmapView view) const;

 private:
  void renderContent(int x, int y, int width, int height, HomeTheme::HeatmapView view, bool sample, bool showLabel,
                     HomeTheme::CarouselLabelColor labelColor, bool compact, bool moveStatsBarDown,
                     bool compact20, bool oneByThreeBottomBar, bool sideBySideStats,
                     bool oneByThreeLayout, int verticalInset) const;

  GfxRenderer& renderer_;
  mutable uint64_t renderedKey_ = 0;
};
