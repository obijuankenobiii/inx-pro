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

constexpr int kThreeByTwoCellWidthExtra = 0;
#endif
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4

constexpr int kEegoThumbnailWidthReduction = 3;
#else
constexpr int kEegoThumbnailWidthReduction = 0;
#endif



int threeByTwoCellHeight(const int cellWidth, const int) {
  const int coverHeight = (cellWidth * kPortraitCoverNumerator + kPortraitCoverDenominator / 2) /
                          kPortraitCoverDenominator;
  return std::max(40, coverHeight + kLabelAllowance + kMetalioThumbnailHeightExtra);
}
}

ThumbLayout thumb3x2Layout() {


  return {3, 2, threeByTwoCellHeight, kThreeByTwoRowGap, true, true, 2, kThreeByTwoCellWidthExtra,
          5, 0, 0, 10, 0, kEegoThumbnailWidthReduction, kEegoThumbnailWidthReduction, false, 0};
}

}
}
