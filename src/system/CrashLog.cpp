#include "CrashLog.h"

#include <Arduino.h>

#include <cstdio>
#include <cstdarg>
#include <cstring>

#include "util/SdIoMutex.h"

#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <soc/rtc.h>
#include <SDCardManager.h>

namespace {
constexpr uint32_t kBreadcrumbMagic = 0x43524153;  // "CRAS"
constexpr char kLogPath[] = "/usb_audio_crash.log";
constexpr size_t kMaxLogBytes = 64 * 1024;

struct Breadcrumb {
  uint32_t magic;
  char stage[96];
};

RTC_NOINIT_ATTR Breadcrumb gBreadcrumb{};

const char* resetReasonName(const esp_reset_reason_t reason) {
  switch (reason) {
    case ESP_RST_POWERON: return "poweron";
    case ESP_RST_EXT: return "external";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "panic";
    case ESP_RST_INT_WDT: return "interrupt-watchdog";
    case ESP_RST_TASK_WDT: return "task-watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep-sleep";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_SDIO: return "sdio";
    case ESP_RST_USB: return "usb";
    case ESP_RST_JTAG: return "jtag";
    case ESP_RST_EFUSE: return "efuse";
    case ESP_RST_PWR_GLITCH: return "power-glitch";
    case ESP_RST_CPU_LOCKUP: return "cpu-lockup";
    default: return "unknown";
  }
}

bool appendLine(const char* line) {
  if (!line || !SdMan.ready()) return false;
  SdIoMutex::Lock lock;
  FsFile file = SdMan.open(kLogPath, O_RDWR | O_CREAT);
  if (!file) return false;
  if (file.size() >= kMaxLogBytes) {
    file.close();
    return false;
  }
  if (!file.seekEnd()) {
    file.close();
    return false;
  }
  const size_t length = std::strlen(line);
  const bool written = file.write(reinterpret_cast<const uint8_t*>(line), length) == length;
  const bool closed = file.close();
  return written && closed;
}
}  // namespace

namespace CrashLog {

void begin() {
  if (!SdMan.ready()) return;

  char report[512];
  const esp_reset_reason_t reason = esp_reset_reason();
  const bool hasBreadcrumb = gBreadcrumb.magic == kBreadcrumbMagic && gBreadcrumb.stage[0] != '\0';
  const int length = std::snprintf(
      report, sizeof(report),
      "\n--- boot %lu ---\nreset_reason=%u (%s)\ninternal_heap=%u\npsram=%u\nlast_stage=%s\n",
      static_cast<unsigned long>(millis()), static_cast<unsigned>(reason), resetReasonName(reason),
      static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
      static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
      hasBreadcrumb ? gBreadcrumb.stage : "none");
  if (length > 0) appendLine(report);
  stage("boot:ready");
}

void stage(const char* name) {
  if (!name) return;
  gBreadcrumb.magic = kBreadcrumbMagic;
  std::strncpy(gBreadcrumb.stage, name, sizeof(gBreadcrumb.stage) - 1);
  gBreadcrumb.stage[sizeof(gBreadcrumb.stage) - 1] = '\0';
}

void append(const char* line) { appendLine(line); }

void trace(const char* format, ...) {
  if (!format) return;
  char message[256];
  va_list args;
  va_start(args, format);
  const int messageLength = std::vsnprintf(message, sizeof(message), format, args);
  va_end(args);
  if (messageLength <= 0) return;

  char line[300];
  std::snprintf(line, sizeof(line), "[%lu] %s\n", static_cast<unsigned long>(millis()), message);
  appendLine(line);
}

}  // namespace CrashLog

#else

namespace CrashLog {
void begin() {}
void stage(const char*) {}
void append(const char*) {}
void trace(const char*, ...) {}
}  // namespace CrashLog

#endif
