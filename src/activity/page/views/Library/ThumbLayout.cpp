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

#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
// Eego's short, wide panel benefits from using the full centered cell width
// and leaving less unused space between the two rows.
constexpr int kEegoThumbnailWidthReduction = 10;
constexpr int kEegoRowGap = 10;
constexpr int kEegoBottomGap = 0;
constexpr int kEegoThumbnailHeightExpansion = -10;
#else
constexpr int kEegoThumbnailWidthReduction = 0;
constexpr int kEegoRowGap = 25;
constexpr int kEegoBottomGap = 15;
constexpr int kEegoThumbnailHeightExpansion = 0;
#endif
}

ThumbLayout standardThumbLayout() {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Move the 2x2 grid 20pt farther below the library header on Metalio.
  constexpr int topGap = -30;
#else
  constexpr int topGap = -5;
#endif
  return {2, 2, standardCellHeight, kEegoRowGap, false, false, 1, 0, 20, topGap, 0, 2,
          kEegoThumbnailHeightExpansion,
          kEegoThumbnailWidthReduction, kEegoThumbnailWidthReduction, true, kEegoBottomGap};
}

}
}
