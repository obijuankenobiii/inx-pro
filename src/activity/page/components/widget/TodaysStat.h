#pragma once

#include "state/HomeTheme.h"

class GfxRenderer;

class TodaysStat final {
 public:
  explicit TodaysStat(GfxRenderer& renderer) : renderer_(renderer) {}

  void render(int x, int y, int width, int height, bool compact = false, bool compact20 = false,
              bool compact30 = false,
              HomeTheme::TodaysReadingStyle style = HomeTheme::TodaysReadingStyle::Activity,
              bool showProgress = true) const;
  void preview(int x, int y, int width, int height, bool compact = false, bool compact20 = false,
               bool compact30 = false,
               HomeTheme::TodaysReadingStyle style = HomeTheme::TodaysReadingStyle::Activity,
               bool showProgress = true) const;
  bool buttonHitTest(int tapX, int tapY, int areaX, int areaY, int areaWidth, int areaHeight,
                     bool compact = false, bool compact20 = false) const;
  bool needsRefresh() const;

 private:
  void renderContent(int x, int y, int width, int height, bool sample, bool compact, bool compact20,
                     bool compact30, HomeTheme::TodaysReadingStyle style, bool showProgress) const;

  GfxRenderer& renderer_;
  mutable unsigned long long renderedKey_ = 0;
};

