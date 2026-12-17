#include "Thumb3x2Layout.h"

#include <algorithm>

namespace views {
namespace library {

namespace {
constexpr int kLabelAllowance = 90;
constexpr int kPortraitCoverNumerator = 3;
constexpr int kPortraitCoverDenominator = 2;
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr int kThreeByTwoRowGap = 25;
constexpr int kMetalioThumbnailHeightExtra = 40;
constexpr int kThreeByTwoCellWidthExtra = 0;
#elif defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
constexpr int kThreeByTwoRowGap = 5;
constexpr int kMetalioThumbnailHeightExtra = 0;
constexpr int kThreeByTwoCellWidthExtra = 0;
#else
constexpr int kThreeByTwoRowGap = 15;
constexpr int kMetalioThumbnailHeightExtra = 0;
// Keep the grid inside the shared 20pt page inset on non-Metalio devices.
constexpr int kThreeByTwoCellWidthExtra = 0;
#endif
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
// Narrow the cover itself on Eego's wide panel without changing the 3x2 cells.
constexpr int kEegoThumbnailWidthReduction = 5;
#else
constexpr int kEegoThumbnailWidthReduction = 0;
#endif
// Two title lines sit below the cover in this layout. This is deliberately
// not clamped to fullHeight: the last row may continue below the viewport.

int threeByTwoCellHeight(const int cellWidth, const int) {
  const int coverHeight = (cellWidth * kPortraitCoverNumerator + kPortraitCoverDenominator / 2) /
                          kPortraitCoverDenominator;
  return std::max(40, coverHeight + kLabelAllowance + kMetalioThumbnailHeightExtra);
}
}

ThumbLayout thumb3x2Layout() {
  // Keep the cover portrait-shaped; Metalio gets an additional 20pt of cover
  // height while every other device retains the established 3x2 geometry.
  return {3, 2, threeByTwoCellHeight, kThreeByTwoRowGap, true, true, 2, kThreeByTwoCellWidthExtra,
          5, 0, 0, 10, 0, kEegoThumbnailWidthReduction, kEegoThumbnailWidthReduction, false, 0};
}

}
}
