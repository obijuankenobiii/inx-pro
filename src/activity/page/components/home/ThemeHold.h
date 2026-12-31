#pragma once

#include <cstdint>

namespace home {
class ThemeHold {
 public:
  static constexpr uint32_t thresholdMs = 1000;
  bool pending() const { return tracking_ && !canceled_; }
  bool update(bool pressed, bool eligible, int x, int y, uint32_t now, int slop = 24) {
    if (!pressed) { tracking_ = canceled_ = false; return false; }
    if (!tracking_) { tracking_ = true; started_ = now; x_ = x; y_ = y; }
    if (!eligible || (x - x_) * (x - x_) + (y - y_) * (y - y_) > slop * slop) canceled_ = true;
    if (canceled_ || uint32_t(now - started_) < thresholdMs) return false;
    canceled_ = true;
    return true;
  }
 private:
  bool tracking_ = false, canceled_ = false;
  uint32_t started_ = 0;
  int x_ = 0, y_ = 0;
};
}
