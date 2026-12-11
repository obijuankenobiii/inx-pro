#pragma once
#include <algorithm>
#include <cstdint>

namespace PlaybackSpeed {
// Fifth-speed units keep each 0.2x step exact without floating-point state.
constexpr uint8_t kDefault = 5;
constexpr uint8_t kMaximum = 10;
inline uint8_t next(uint8_t current) {
  return current < kDefault || current >= kMaximum ? kDefault : current + 1;
}
inline uint32_t sourceRate(uint32_t rate, uint8_t fifths) {
  const auto bounded = std::clamp(fifths, kDefault, kMaximum);
  return static_cast<uint32_t>(std::max<uint64_t>(1, uint64_t(rate) * bounded / 5));
}

class TapControl {
 public:
  uint8_t tap(uint32_t nowMs, uint8_t current) {
    if (armed_ && nowMs - lastTapMs_ <= 350) {
      armed_ = false;
      return kDefault;
    }
    lastTapMs_ = nowMs;
    armed_ = true;
    return next(current);
  }
 private:
  uint32_t lastTapMs_ = 0;
  bool armed_ = false;
};
}
