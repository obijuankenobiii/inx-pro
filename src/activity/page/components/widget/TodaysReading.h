#pragma once

#include <cstdint>

class GfxRenderer;

class TodaysReading final {
 public:
  explicit TodaysReading(GfxRenderer& renderer) : renderer_(renderer) {}

  void render(int x, int y, int width, int height, bool compact = false, bool compact20 = false,
              bool compact30 = false, int verticalInset = -1) const;
  void preview(int x, int y, int width, int height, bool compact = false, bool compact20 = false,
               bool compact30 = false, int verticalInset = -1) const;
  bool buttonHitTest(int tapX, int tapY, int areaX, int areaY, int areaWidth, int areaHeight,
                     bool compact = false, bool compact20 = false, int verticalInset = -1) const;
  bool needsRefresh() const;

 private:
  void renderContent(int x, int y, int width, int height, bool sample, bool compact, bool compact20,
                     bool compact30, int verticalInset) const;

  GfxRenderer& renderer_;
  mutable uint64_t renderedKey_ = 0;
};

