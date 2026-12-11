#if FREEINK_DEVICE_METALIO_EINK4_PLUS && defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
// Keep minimp4's single-header implementation in the application build.
// The upstream package also contains two desktop test programs; those must
// not be linked into the firmware.
#include <esp_heap_caps.h>

// Long M4B audiobooks contain millions of AAC samples.  minimp4 keeps the
// sample-size/timestamp/chunk tables for the whole container, so using the
// default heap here consumes Metalio's internal SRAM before playback starts.
// Route only minimp4's allocations to PSRAM; its caller-owned demux/PCM
// buffers are already PSRAM-backed as well.
static void* minimp4PsramMalloc(const size_t bytes) {
  return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static void* minimp4PsramRealloc(void* pointer, const size_t bytes) {
  return heap_caps_realloc(pointer, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

static void minimp4PsramFree(void* pointer) { heap_caps_free(pointer); }

#define malloc minimp4PsramMalloc
#define realloc minimp4PsramRealloc
#define free minimp4PsramFree
#define MINIMP4_IMPLEMENTATION
#include <minimp4.h>
#undef free
#undef realloc
#undef malloc
#endif

#ifdef SIMULATOR
#define MINIMP4_IMPLEMENTATION
#include <minimp4.h>
#endif
