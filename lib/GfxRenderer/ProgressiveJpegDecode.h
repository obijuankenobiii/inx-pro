#pragma once
#include <cstdint>
#ifdef SIMULATOR
#include <HalStorage.h>
#else
class FsFile;
#endif

namespace ProgressiveJpegDecode {
// Full-detail luma. Caller releases pixels with heap_caps_free; nullptr also
// means the stream is not a supported progressive JPEG (e.g. a GIF/baseline).
uint8_t* load(FsFile& file, int* width, int* height);
}
