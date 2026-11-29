#include "ThumbLayout.h"

namespace views {
namespace library {

namespace {
int standardCellHeight(const int, const int fullHeight) { return fullHeight; }
}

ThumbLayout standardThumbLayout() {
  return {2, 2, standardCellHeight, 25, false, false, 1, 0, 20, -5, 0, 2, 0, 10, 0, true, 15};
}

}
}
