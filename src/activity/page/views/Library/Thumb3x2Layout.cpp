#include "Thumb3x2Layout.h"

#include <algorithm>

namespace views {
namespace library {

namespace {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
constexpr int kThreeByTwoRowGap = 20;
constexpr int kLabelAllowance = 120;
#else
constexpr int kThreeByTwoRowGap = 15;
constexpr int kLabelAllowance = 90;
#endif
constexpr int kPortraitCoverNumerator = 3;
constexpr int kPortraitCoverDenominator = 2;
// Two title lines sit below the cover in this layout. This is deliberately
// not clamped to fullHeight: the last row may continue below the viewport.

int threeByTwoCellHeight(const int cellWidth, const int) {
  const int coverHeight = (cellWidth * kPortraitCoverNumerator + kPortraitCoverDenominator / 2) /
                          kPortraitCoverDenominator;
  return std::max(40, coverHeight + kLabelAllowance);
}
}

ThumbLayout thumb3x2Layout() {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // The Plus panel has enough vertical room for a third row. Keep the same
  // cover treatment, but use 3x3 instead of the small-device 3x2 layout.
  // Keep both 20pt side margins: the cell width must be calculated without
  // an extra-width adjustment when the column gap is also 20pt.
  return {3, 3, threeByTwoCellHeight, kThreeByTwoRowGap, true, true, 2, 0, 20, 0, 0, 10, 0, 0, 0, false, 0};
#else
  // Let the cover fill the runtime-sized cell.  The previous fixed 223 px
  // image height was another small-device constant and left unused space on
  // the larger Metalio display.
  return {3, 2, threeByTwoCellHeight, kThreeByTwoRowGap, true, true, 2, 10, 5, 0, 0, 10, 0, 0, 0, false, 0};
#endif
}

}
}
