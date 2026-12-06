#include "ThumbLayout.h"

#include <algorithm>

namespace views {
namespace library {

namespace {
int standardCellHeight(const int cellWidth, const int) {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  constexpr int kMetalioHeightExtra = 20;
#else
  constexpr int kMetalioHeightExtra = 0;
#endif
  return std::max(40, (cellWidth * 3) / 2 + kMetalioHeightExtra);
}
}

ThumbLayout standardThumbLayout() {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  constexpr int topGap = -60;
#else
  constexpr int topGap = -5;
#endif
  return {2, 2, standardCellHeight, 25, false, false, 1, 0, 20, topGap, 0, 2, 0, 10, 0, true, 15};
}

}
}
