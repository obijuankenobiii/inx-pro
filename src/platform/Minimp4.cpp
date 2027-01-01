#if FREEINK_DEVICE_METALIO_EINK4_PLUS && defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)



#include <Arduino.h>
#include <esp_heap_caps.h>






static void logMinimp4AllocationFailure(const size_t bytes) {
  INX_SERIAL.printf("[%lu] [AUDIO][MP4] allocation failed bytes=%u psram=%u largest=%u\n",
                    static_cast<unsigned long>(millis()), static_cast<unsigned>(bytes),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
                    static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
}

static void* minimp4PsramMalloc(const size_t bytes) {
  void* result = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!result && bytes) logMinimp4AllocationFailure(bytes);
  return result;
}

static void* minimp4PsramRealloc(void* pointer, const size_t bytes) {
  void* result = heap_caps_realloc(pointer, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!result && bytes) logMinimp4AllocationFailure(bytes);
  return result;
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
