#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <new>

// One decoder producer and one output consumer. Neither holds the SD mutex
// while waiting for the other. Storage lives in PSRAM, away from the task stacks.
class PcmPlaybackBuffer {
 public:
  static constexpr size_t kSlots = 96;
  static constexpr size_t kSamples = 4096;
  struct Block {
    int16_t samples[kSamples];
    uint32_t count = 0, rate = 0, fromMs = 0, toMs = 0, generation = 0;
    uint8_t channels = 0;
  };
  static constexpr size_t storageBytes() { return sizeof(Block) * kSlots; }
  void bind(void* storage) {
    blocks_ = static_cast<Block*>(storage);
    if (blocks_) for (size_t i = 0; i < kSlots; ++i) new (&blocks_[i]) Block;
    read_.store(0); write_.store(0);
  }
  size_t size() const { return write_.load(std::memory_order_acquire) - read_.load(std::memory_order_acquire); }
  Block* producerSlot() {
    const size_t write = write_.load(std::memory_order_relaxed);
    return blocks_ && write - read_.load(std::memory_order_acquire) < kSlots ? &blocks_[write % kSlots] : nullptr;
  }
  void publish() { write_.fetch_add(1, std::memory_order_release); }
  const Block* consumerSlot() const {
    const size_t read = read_.load(std::memory_order_relaxed);
    return blocks_ && read != write_.load(std::memory_order_acquire) ? &blocks_[read % kSlots] : nullptr;
  }
  void release() { read_.fetch_add(1, std::memory_order_release); }
 private:
  Block* blocks_ = nullptr;
  std::atomic<size_t> read_{0}, write_{0};
};
