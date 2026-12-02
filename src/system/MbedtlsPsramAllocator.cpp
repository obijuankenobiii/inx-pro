/**
 * Keep mbedTLS's variable-sized working buffers out of internal DRAM on
 * PSRAM-capable targets. The Arduino ESP32-S3 framework is built with
 * CONFIG_MBEDTLS_INTERNAL_MEM_ALLOC, which is a poor fit for Picco: the
 * display and reader already use PSRAM, but a TLS handshake can still consume
 * most of the remaining internal heap.
 *
 * heap_caps_free() accepts both PSRAM and internal-capability allocations, so
 * the matching free path does not need an allocation-type side table.
 */

#if defined(ARDUINO_ARCH_ESP32) && defined(BOARD_HAS_PSRAM)

#include <stddef.h>

#include <esp_heap_caps.h>

extern "C" void* esp_mbedtls_mem_calloc(const size_t count, const size_t size) {
  const size_t bytes = count > 0 && size > static_cast<size_t>(-1) / count ? 0 : count * size;

  // Keep small mbedTLS contexts, counters, and crypto metadata in internal
  // RAM. The ESP-IDF TLS path is sensitive to those objects being directly
  // accessible during the handshake. The large record/work buffers are the
  // allocations that materially pressure Picco's internal heap, so move those
  // to PSRAM first.
  constexpr size_t kLargeTlsBufferBytes = 4096;
  if (bytes >= kLargeTlsBufferBytes) {
    if (void* memory = heap_caps_calloc(count, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)) {
      return memory;
    }
  }

  if (void* memory = heap_caps_calloc(count, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)) {
    return memory;
  }
  return heap_caps_calloc(count, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

extern "C" void esp_mbedtls_mem_free(void* memory) {
  heap_caps_free(memory);
}

#endif
