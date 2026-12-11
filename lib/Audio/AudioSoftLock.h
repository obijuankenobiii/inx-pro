#pragma once
#include <cstdint>

// Power gestures are independent of touch and other held keys. A long press
// can lock immediately, but its release must never immediately unlock again.
class AudioSoftLock {
 public:
  enum class Event { None, Lock, Unlock, ShortAction };
  static constexpr uint32_t kLongPressMs = 400;
  bool locked() const { return locked_; }
  void forceLock(bool consumePowerRelease) {
    locked_ = true;
    tracking_ = consumed_ = consumePowerRelease;
  }
  Event update(bool down, bool pressed, bool released, uint32_t now, uint32_t releasedHeldMs,
               bool hasShortAction) {
    if (pressed || (down && !tracking_)) {
      tracking_ = true;
      consumed_ = false;
      pressedAt_ = now;
    }
    if (released) {
      const bool wasConsumed = consumed_;
      const bool longPress = (tracking_ && now - pressedAt_ >= kLongPressMs) || releasedHeldMs >= kLongPressMs;
      tracking_ = consumed_ = false;
      if (wasConsumed) return Event::None;
      if (locked_) { locked_ = false; return Event::Unlock; }
      if (longPress || !hasShortAction) { locked_ = true; return Event::Lock; }
      return Event::ShortAction;
    }
    if (down && tracking_ && !consumed_ && !locked_ && now - pressedAt_ >= kLongPressMs) {
      consumed_ = true;
      locked_ = true;
      return Event::Lock;
    }
    return Event::None;
  }
 private:
  uint32_t pressedAt_ = 0;
  bool tracking_ = false;
  bool consumed_ = false;
  bool locked_ = false;
};
