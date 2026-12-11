#pragma once
#include "AudioMetadata.h"
#include <cstddef>

namespace mp4_metadata {
using Read = int (*)(int64_t offset, void* buffer, size_t bytes, void* context);
struct Cover {
  uint64_t offset = 0;
  uint32_t bytes = 0;
  bool png = false;
};
struct TimingRun { uint32_t samples = 0, ticksPerSample = 0; };
struct Timing {
  uint32_t timescale = 0;
  std::vector<TimingRun> runs;
  bool valid() const { return timescale && !runs.empty(); }
  uint32_t sampleAt(uint32_t milliseconds) const;
  uint32_t millisecondsAt(uint32_t sample) const;
};
struct Result {
  AudioMetadata metadata;
  Cover cover;
  Timing timing;
};
// Walk declared atom boundaries. Media payloads and sample tables are skipped,
// and cover bytes stay on disk until streamed into the artwork cache.
bool read(Read reader, void* context, uint64_t fileBytes, Result& result);
}
