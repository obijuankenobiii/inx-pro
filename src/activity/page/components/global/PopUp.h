#pragma once

#include <string>
#include <vector>

class GfxRenderer;

struct PopUpBounds {
  int x;
  int y;
  int width;
  int height;
  int header;
  int row;
  int rows;
};

class PopUp {
 public:


  static constexpr int maxRows = 7;

  // contentTop is retained for callers; popups center on the full device screen.
  static PopUpBounds bounds(const GfxRenderer& renderer, int count, int contentTop = 0,
                            int rowHeightOverride = 0);
  static void background(GfxRenderer& renderer, const PopUpBounds& box);
  static void title(GfxRenderer& renderer, const PopUpBounds& box, const std::string& value);
  static void list(GfxRenderer& renderer, const PopUpBounds& box, const std::vector<std::string>& values,
                   int selected, int scroll);
  static void border(GfxRenderer& renderer, const PopUpBounds& box);
};
