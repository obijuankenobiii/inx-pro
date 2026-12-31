#include "ProgressiveJpegDecode.h"
#include <Arduino.h>
#include <SDCardManager.h>
#include <ProgressiveJpeg.h>
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <cstring>
#include <limits>

namespace ProgressiveJpegDecode {
namespace {
struct Context {
  FsFile& file;
  uint8_t* pixels = nullptr;
  uint16_t width = 0;
  uint32_t lastService = millis();
  void service() {
    if (millis() - lastService < 16) return;
    esp_task_wdt_reset();
    vTaskDelay(pdMS_TO_TICKS(1));
    lastService = millis();
  }
};
int32_t read(void* user, uint8_t* bytes, uint32_t count) {
  auto& c = *static_cast<Context*>(user);
  const int32_t n = c.file.read(bytes, count);
  c.service();
  return n;
}
bool row(void* user, uint16_t y, const uint8_t* bytes, uint16_t width) {
  auto& c = *static_cast<Context*>(user);
  if (width != c.width) return false;
  std::memcpy(c.pixels + static_cast<size_t>(y) * width, bytes, width);
  c.service();
  return true;
}
}
uint8_t* load(FsFile& file, int* width, int* height) {
  *width = *height = 0;
  file.seek(0);
  Context c{file};
  freeink::ProgressiveJpeg decoder;
  using Status = freeink::ProgressiveJpeg::Status;
  if (decoder.begin(read, &c) != Status::Ok) return nullptr;
  if (!decoder.width() || !decoder.height() ||
      static_cast<size_t>(decoder.width()) > std::numeric_limits<size_t>::max() / decoder.height()) return nullptr;
  const size_t count = static_cast<size_t>(decoder.width()) * decoder.height();
  c.pixels = static_cast<uint8_t*>(heap_caps_malloc(count, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!c.pixels) return nullptr;
  c.width = decoder.width();
  file.seek(0);
  if (decoder.decode(read, &c, row, &c) != Status::Ok) {
    heap_caps_free(c.pixels);
    return nullptr;
  }
  *width = decoder.width();
  *height = decoder.height();
  return c.pixels;
}
}
