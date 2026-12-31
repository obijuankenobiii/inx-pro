#pragma once

#include <algorithm>

namespace quick_theme {
struct Rect {
  int x, y, width, height;
  bool contains(int px, int py) const { return px >= x && py >= y && px < x + width && py < y + height; }
};
struct Layout {
  Rect center, previous, next, customize, add, close, trash;
  int nameY, dotsY;
};
inline Layout layout(int width, int height, int headerBottom, int textHeight, int inset) {
  const int buttonHeight = std::clamp(height / 13, 44, 64);
  const int buttonY = height - inset - buttonHeight;
  const int dotsY = buttonY - 22;
  const int top = headerBottom + textHeight + 16;
  const int available = std::max(24, dotsY - 22 - top);
  const int cardWidth = std::max(16, std::min(width * 74 / 100, available * width / std::max(1, height)));
  const int cardHeight = std::max(16, cardWidth * height / std::max(1, width));
  const Rect center{(width - cardWidth) / 2, top + (available - cardHeight) / 2, cardWidth, cardHeight};
  const int sideW = cardWidth, sideH = cardHeight;
  const int sideY = center.y + (cardHeight - sideH) / 2;
  const int gap = 20;
  const int trashSize = std::max(1, std::min(44, std::min(cardWidth, cardHeight) - 20));
  return {center, {center.x - gap - sideW, sideY, sideW, sideH},
          {center.x + cardWidth + gap, sideY, sideW, sideH},
          {inset + buttonHeight + 16, buttonY,
           std::max(1, width - inset * 2 - buttonHeight * 2 - 32), buttonHeight},
          {width - inset - buttonHeight, buttonY, buttonHeight, buttonHeight},
          {inset, buttonY, buttonHeight, buttonHeight},
          {center.x + cardWidth - trashSize - 10, center.y + 10, trashSize, trashSize}, headerBottom, dotsY};
}
}
