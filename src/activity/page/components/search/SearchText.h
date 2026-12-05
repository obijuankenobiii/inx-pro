#pragma once

#include <string>

class GfxRenderer;

class SearchText {
 public:
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  static constexpr int height = 86;
#else
  static constexpr int height = 56;
#endif

  static int top();
  static void render(const GfxRenderer& renderer, const std::string& value, const char* placeholder = "Search books");
};
