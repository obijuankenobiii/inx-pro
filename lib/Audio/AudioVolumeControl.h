#pragma once
#include <cstdint>

class AudioVolumeControl {
 public:
  struct Result { bool consumed; int delta; };
  Result poll(bool up, bool down, uint32_t now) {
    const bool active = up || down;
    const bool consumed = active || active_;
    const int direction = up == down ? 0 : up ? 1 : -1;
    active_ = active;
    if (direction != direction_) {
      direction_ = direction;
      next_ = now + 400;
      return {consumed, direction * 5};
    }
    if (direction && static_cast<int32_t>(now - next_) >= 0) {
      next_ = now + 120;
      return {consumed, direction * 5};
    }
    return {consumed, 0};
  }
 private:
  bool active_ = false;
  int direction_ = 0;
  uint32_t next_ = 0;
};
