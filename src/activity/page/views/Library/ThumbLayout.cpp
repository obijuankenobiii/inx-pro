#include "ThumbLayout.h"

#include <algorithm>

namespace views {
namespace library {

namespace {
int standardCellHeight(const int cellWidth, const int) {
  // Keep portrait covers tall; the grid is intentionally allowed to extend
  // below the viewport so the final row is clipped naturally.
  return std::max(40, (cellWidth * 3) / 2);
}
}

ThumbLayout standardThumbLayout() {
  // Keep the original 2x2 style; the cell height is the only responsive part.
  return {2, 2, standardCellHeight, 25, false, false, 1, 0, 20, -5, 0, 2, 0, 10, 0, true, 15};
}

}
}
