#include "Thumb3x2Layout.h"

#include <algorithm>

namespace views {
namespace library {

namespace {
constexpr int kThreeByTwoRowGap = 15;
constexpr int kLabelAllowance = 90;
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
  // Restore the original 3x2 geometry and spacing.  The only change is that
  // the cell height is calculated from the cover width, so the cover remains
  // a proper portrait rectangle on larger panels too.
  return {3, 2, threeByTwoCellHeight, kThreeByTwoRowGap, true, true, 2, 10, 5, 0, 0, 10, 0, 0, 0, false, 0};
}

}
}
