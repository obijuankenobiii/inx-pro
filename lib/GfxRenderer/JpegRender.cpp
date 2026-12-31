/**
 * @file JpegRender.cpp
 * @brief Definitions for JpegRender.
 */

#include "JpegRender.h"

#include <SDCardManager.h>
#ifdef SIMULATOR
#include "../../src/simulator/JPEGDEC.h"
#else
#include <JPEGDEC.h>
#endif
#include <picojpeg.h>
#include <toojpeg.h>
#include <BoardConfig.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <freertos/semphr.h>
#endif
static void* stbiTransientAlloc(const size_t bytes) { return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static void* stbiTransientRealloc(void* pointer, const size_t bytes) {
  return heap_caps_realloc(pointer, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
static void stbiTransientFree(void* pointer) { heap_caps_free(pointer); }

#ifndef SIMULATOR
#define STBI_ONLY_JPEG
#define STBI_ONLY_GIF
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#define STBI_MALLOC(bytes) stbiTransientAlloc(bytes)
#define STBI_REALLOC(pointer, bytes) stbiTransientRealloc(pointer, bytes)
#define STBI_FREE(pointer) stbiTransientFree(pointer)
#define STB_IMAGE_IMPLEMENTATION
#include <stb_image.h>
#undef STB_IMAGE_IMPLEMENTATION
#undef STBI_FREE
#undef STBI_REALLOC
#undef STBI_MALLOC
#undef STBI_NO_STDIO
#undef STBI_ONLY_GIF
#undef STBI_ONLY_GIF
#undef STBI_ONLY_JPEG
#else
#include <stb_image.h>
#endif

#include "BitmapUtil.h"
#include "StbImageDecode.h"
#include "ProgressiveJpegDecode.h"
#include "GfxRenderer.h"
#include "../../src/system/EpubPerf.h"
#include "../../src/util/SdIoMutex.h"

#pragma GCC optimize("O2")

namespace {
constexpr uint32_t kImageServiceTimeBudgetMs = 16;

class ImageServiceBudget {
 public:
  void service() {
    if (millis() - lastServiceAt_ < kImageServiceTimeBudgetMs) {
      return;
    }
    esp_task_wdt_reset();
    vTaskDelay(pdMS_TO_TICKS(1));
    lastServiceAt_ = millis();
  }

 private:
  uint32_t lastServiceAt_ = millis();
};

uint8_t* allocateJpegIoBuffer(const size_t bytes) {
  if (auto* internal = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT))) {
    return internal;
  }
  return static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_8BIT));
}

void freeJpegIoBuffer(uint8_t* buffer) {
  heap_caps_free(buffer);
}

struct JpegReadContext {
  FsFile& file;
  uint8_t* buffer;
  size_t bufferSize;
  size_t bufferPos;
  size_t bufferFilled;
};

struct PicoJpegDecodeGuard {
  bool active = true;
  void release() {
    if (active) {
      pjpeg_decode_deinit();
      active = false;
    }
  }
  ~PicoJpegDecodeGuard() { release(); }
};

unsigned char jpegReadCallback(unsigned char* pBuf, unsigned char bufSize, unsigned char* pBytesActRead,
                               void* pCallbackData) {
  auto* context = static_cast<JpegReadContext*>(pCallbackData);
  if (!context || !context->file || !context->buffer) {
    return PJPG_STREAM_READ_ERROR;
  }
  if (context->bufferPos >= context->bufferFilled) {
    context->bufferFilled = context->file.read(context->buffer, context->bufferSize);
    context->bufferPos = 0;
    if (context->bufferFilled == 0) {
      *pBytesActRead = 0;
      return 0;
    }
  }
  const size_t available = context->bufferFilled - context->bufferPos;
  const size_t toRead = std::min(static_cast<size_t>(bufSize), available);
  memcpy(pBuf, context->buffer + context->bufferPos, toRead);
  context->bufferPos += toRead;
  *pBytesActRead = static_cast<unsigned char>(toRead);
  return 0;
}

bool scanJpegHeader(FsFile& file, int* outWidth = nullptr, int* outHeight = nullptr,
                    bool* outProgressive = nullptr) {
  const uint32_t originalPos = file.position();
  file.seek(0);

  uint8_t buf[256];
  size_t bufLen = 0;
  size_t bufPos = 0;
  bool foundSof = false;

  auto logicalPos = [&]() -> uint32_t { return file.position() - static_cast<uint32_t>(bufLen - bufPos); };
  auto nextByte = [&](uint8_t& out) -> bool {
    if (bufPos >= bufLen) {
      bufLen = file.read(buf, sizeof(buf));
      bufPos = 0;
      if (bufLen == 0) return false;
    }
    out = buf[bufPos++];
    return true;
  };
  auto skip = [&](const uint32_t count) {
    file.seek(logicalPos() + count);
    bufLen = 0;
    bufPos = 0;
  };

  uint8_t b;
  size_t bytesSinceYield = 0;
  while (nextByte(b)) {
    // Header probing can run on the background EPUB prefetch task.  A
    // malformed or unusually large JPEG header may otherwise keep that task
    // on the core long enough to starve the idle task watchdog.  Yield only
    // while scanning; decoding and display paths are unchanged.
#if defined(ARDUINO_ARCH_ESP32)
    if (++bytesSinceYield >= 256) {
      bytesSinceYield = 0;
      esp_task_wdt_reset();
      vTaskDelay(pdMS_TO_TICKS(1));
    }
#endif
    if (b != 0xFF) continue;
    if (!nextByte(b)) break;
    while (b == 0xFF) {
      if (!nextByte(b)) break;
    }
    const uint8_t marker = b;
    const bool isSof = (marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC);
    if (isSof) {
      uint8_t lenHi;
      uint8_t lenLo;
      uint8_t precision;
      uint8_t heightHi;
      uint8_t heightLo;
      uint8_t widthHi;
      uint8_t widthLo;
      if (!nextByte(lenHi) || !nextByte(lenLo) || !nextByte(precision) || !nextByte(heightHi) ||
          !nextByte(heightLo) || !nextByte(widthHi) || !nextByte(widthLo)) {
        break;
      }
      (void)precision;
      const uint16_t segmentLength = (static_cast<uint16_t>(lenHi) << 8) | lenLo;
      const int width = (static_cast<int>(widthHi) << 8) | widthLo;
      const int height = (static_cast<int>(heightHi) << 8) | heightLo;
      if (segmentLength < 7 || width <= 0 || height <= 0) break;
      if (outWidth) *outWidth = width;
      if (outHeight) *outHeight = height;
      if (outProgressive) *outProgressive = marker == 0xC2 || marker == 0xC9 || marker == 0xCA;
      foundSof = true;
      break;
    }
    if (marker != 0xD8 && marker != 0xD9 && marker != 0x01 && !(marker >= 0xD0 && marker <= 0xD7)) {
      uint8_t lenHi;
      uint8_t lenLo;
      if (!nextByte(lenHi) || !nextByte(lenLo)) break;
      const uint16_t len = (static_cast<uint16_t>(lenHi) << 8) | lenLo;
      if (len < 2) break;
      skip(len - 2);
    }
  }
  file.seek(originalPos);
  return foundSof;
}

bool isUnsupportedJpeg(FsFile& file) {
  bool progressive = false;
  scanJpegHeader(file, nullptr, nullptr, &progressive);
  return progressive;
}

inline uint8_t grayFromRgb(uint8_t r, uint8_t g, uint8_t b) {
  return static_cast<uint8_t>((77 * static_cast<int>(r) + 150 * static_cast<int>(g) + 29 * static_cast<int>(b) + 128) >>
                              8);
}

constexpr int kJpegDitherSolidBlackMax = 20;
constexpr int kJpegDitherSolidWhiteMin = 255;
constexpr int kJpegTwoBitSolidBlackMax = 10;
constexpr int kJpegTwoBitSolidWhiteMin = 224;
constexpr int kJpegTwoBitContrastPercent = 120;
constexpr int kJpegTwoBitSharpenThreshold = 18;
constexpr int kJpegTwoBitSharpenPercent = 80;
constexpr int kJpegTwoBitSharpenMax = 130;
constexpr int kJpegTwoBitEdgeThreshold = 0;
constexpr int kJpegTwoBitEdgeMaxDarken = 0;
constexpr int kJpegTwoBitHighlightThreshold = 5;
constexpr int kJpegTwoBitHighlightMaxLift = 50;
constexpr int kJpegTwoBitShadowStart = 1;
constexpr int kJpegTwoBitShadowMaxDarken = 0;
constexpr int kJpegTwoBitShadowTextureLiftMin = 42;
constexpr int kJpegTwoBitShadowTextureLiftMax = 126;
constexpr int kJpegTwoBitShadowTextureLift = 10;
constexpr int kJpegTwoBitMidtoneLiftMin = 96;
constexpr int kJpegTwoBitMidtoneLiftMax = 184;
constexpr int kJpegTwoBitMidtoneLift = 8;
constexpr int kJpegTwoBitFlatShadowTextureLift = 4;
constexpr int kJpegTwoBitMediumMixStart = 96;
constexpr int kJpegTwoBitMediumMixFull = 148;
constexpr int kJpegTwoBitMediumMixDetailMin = 2;
constexpr int kJpegTwoBitMediumMixDetailFull = 28;
constexpr int kJpegTwoBitQualitySolidBlackMax = 12;
constexpr int kJpegTwoBitQualitySolidWhiteMin = 218;
constexpr int kJpegTwoBitQualityContrastPercent = 162;
constexpr int kJpegTwoBitQualityShadowContrastPercent = 122;
constexpr int kJpegTwoBitQualitySharpenThreshold = 3;
constexpr int kJpegTwoBitQualitySharpenPercent = 105;
constexpr int kJpegTwoBitQualitySharpenMax = 38;
constexpr int kJpegTwoBitQualityShadowKnee = 96;
constexpr int kJpegTwoBitQualityShadowDarkenMax = 6;
constexpr int kJpegTwoBitQualityMicroDither = 8;

int jpegTwoBitTone(const int gray) {
  const int adjusted = ((gray - 128) * kJpegTwoBitContrastPercent) / 100 + 128;
  return std::max(0, std::min(255, adjusted));
}

int jpegTwoBitDetailTone(const int gray, const int leftGray, const int rightGray, const int x, const int y) {
  const int neighbor = (leftGray + rightGray) / 2;
  const int detail = gray - neighbor;
  const int darkEdge = neighbor - gray;
  const int lightEdge = gray - neighbor;
  int sharpenedGray = gray;
  if (std::abs(detail) > kJpegTwoBitSharpenThreshold) {
    const int boost =
        std::max(-kJpegTwoBitSharpenMax, std::min(kJpegTwoBitSharpenMax, (detail * kJpegTwoBitSharpenPercent) / 100));
    sharpenedGray = std::max(0, std::min(255, gray + boost));
  }

  int tone = jpegTwoBitTone(sharpenedGray);
  if (gray < kJpegTwoBitShadowStart) {
    const int shadowDarken = ((kJpegTwoBitShadowStart - gray) * kJpegTwoBitShadowMaxDarken) / kJpegTwoBitShadowStart;
    tone = std::max(0, tone - shadowDarken);
  }
  if (lightEdge > kJpegTwoBitHighlightThreshold) {
    const int lift = std::min(kJpegTwoBitHighlightMaxLift, (lightEdge - kJpegTwoBitHighlightThreshold) * 3);
    tone = std::max(tone, jpegTwoBitTone(std::min(255, gray + lift)));
  }
  if (darkEdge > kJpegTwoBitEdgeThreshold) {
    const int edgeDarken = std::min(kJpegTwoBitEdgeMaxDarken, darkEdge - kJpegTwoBitEdgeThreshold);
    tone = std::max(0, tone - edgeDarken);
  }
  if (gray >= kJpegTwoBitShadowTextureLiftMin && gray <= kJpegTwoBitShadowTextureLiftMax) {
    tone = std::min(255, tone + kJpegTwoBitShadowTextureLift);
    if (std::abs(detail) <= kJpegTwoBitMediumMixDetailFull) {
      const int lattice = (x * 37 + y * 17 + ((x ^ y) * 11)) & 15;
      const int flatness = kJpegTwoBitMediumMixDetailFull - std::max(std::abs(detail), kJpegTwoBitMediumMixDetailMin);
      const int lift = (lattice * kJpegTwoBitFlatShadowTextureLift * flatness) /
                       (15 * (kJpegTwoBitMediumMixDetailFull - kJpegTwoBitMediumMixDetailMin));
      tone = std::min(255, tone + lift);
    }
  }
  if (gray >= kJpegTwoBitMidtoneLiftMin && gray <= kJpegTwoBitMidtoneLiftMax) {
    tone = std::min(255, tone + kJpegTwoBitMidtoneLift);
  }
  return std::max(0, std::min(255, tone));
}

int jpegQualityToneCommon(const int gray, const int leftGray, const int rightGray, const int x, const int y,
                          const int shadowLiftPerKnee) {
  if (gray <= kJpegTwoBitQualitySolidBlackMax) {
    return 0;
  }
  if (gray >= kJpegTwoBitQualitySolidWhiteMin) {
    return 255;
  }

  const int neighbor = (leftGray + rightGray) / 2;
  const int detail = gray - neighbor;
  int sharpenedGray = gray;
  if (std::abs(detail) > kJpegTwoBitQualitySharpenThreshold) {
    const int boost =
        std::max(-kJpegTwoBitQualitySharpenMax,
                 std::min(kJpegTwoBitQualitySharpenMax, (detail * kJpegTwoBitQualitySharpenPercent) / 100));
    sharpenedGray = std::max(0, std::min(255, gray + boost));
  }

  int tone;
  if (sharpenedGray < 128) {
    tone = ((sharpenedGray - 64) * kJpegTwoBitQualityShadowContrastPercent) / 100 + 64;
  } else {
    tone = ((sharpenedGray - 128) * kJpegTwoBitQualityContrastPercent) / 100 + 128;
  }
  if (gray < kJpegTwoBitQualityShadowKnee) {
    const int kneeDepth = kJpegTwoBitQualityShadowKnee - gray;
    tone += (kneeDepth * shadowLiftPerKnee) / kJpegTwoBitQualityShadowKnee;
  }

  if (tone <= 8) {
    return 0;
  }
  if (tone >= 238) {
    return 255;
  }

  if (gray > kJpegTwoBitQualitySolidBlackMax + 10 && gray < kJpegTwoBitQualitySolidWhiteMin - 10) {
    const int latticeA = ((x * 13 + y * 7 + ((x ^ y) * 3)) & 15) - 8;
    const int latticeB = (((x + y * 3) * 5) & 7) - 4;
    tone += ((latticeA + latticeB) * kJpegTwoBitQualityMicroDither) / 12;
  }

  return std::max(0, std::min(255, tone));
}

int jpegTone(const int gray, const int leftGray, const int rightGray, const int x, const int y, const bool quality) {
  const int tone = quality ? jpegQualityToneCommon(gray, leftGray, rightGray, x, y,
                                                   -kJpegTwoBitQualityShadowDarkenMax)
                           : jpegTwoBitDetailTone(gray, leftGray, rightGray, x, y);
  if (quality && BoardConfig::ACTIVE.displayController == BoardConfig::DisplayController::UC8179) {
    return tone;
  }
  return applyDeviceToneCurve(tone);
}

int darkenOneBitJpegGray(const int gray) { return std::max(0, gray - 22); }

int quantizeGray(const int corrected, const ImageRenderMode mode) {
  if (mode == ImageRenderMode::TwoBit) {
    return quantizeTwoBitImage(corrected).value;
  }
  return corrected < 128 ? 0 : 255;
}

int gray16Tone(const int gray) {
  int tone = std::max(0, std::min(255, gray));
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS



  if (tone <= 12) return 0;
  if (tone >= 218) return 255;
  if (tone < 128) {
    tone = ((tone - 64) * 122) / 100 + 64;
  } else {
    tone = ((tone - 128) * 162) / 100 + 128;
  }
  if (tone <= 8) return 0;
  if (tone >= 238) return 255;
#endif
  return std::max(0, std::min(255, tone));
}

uint8_t gray16Level(const int gray) {
  const int toned = gray16Tone(gray);

  return static_cast<uint8_t>(((255 - toned) * 15 + 127) / 255);
}

void storeGray16(JpegLevelCapture* capture, const size_t pixelIndex, const int gray) {
  if (!capture || !capture->gray16Captured || !capture->gray16Values) return;
  const size_t byteIndex = pixelIndex / 2;
  if (byteIndex >= capture->gray16Capacity) return;
  const uint8_t level = gray16Level(gray);
  if ((pixelIndex & 1u) == 0u) {
    capture->gray16Values[byteIndex] = static_cast<uint8_t>((level << 4) | (capture->gray16Values[byteIndex] & 0x0F));
  } else {
    capture->gray16Values[byteIndex] = static_cast<uint8_t>((capture->gray16Values[byteIndex] & 0xF0) | level);
  }
}

void drawPixelForLevel(const GfxRenderer& renderer, const int x, const int y, const uint8_t level) {
  const GfxRenderer::RenderMode renderMode = renderer.getRenderMode();
  const uint8_t grayscaleCode = grayscaleCodeTable()[level & 3];
  if (renderMode == GfxRenderer::BW) {
    if (level > 0) {
      renderer.drawPixel(x, y, true);
    }
  } else if (renderMode == GfxRenderer::GRAYSCALE_MSB && ((grayscaleCode & 0b10) != 0)) {
    renderer.drawPixel(x, y, false);
  } else if (renderMode == GfxRenderer::GRAYSCALE_LSB && ((grayscaleCode & 0b01) != 0)) {
    renderer.drawPixel(x, y, false);
  } else if (renderMode == GfxRenderer::GRAY2_LSB || renderMode == GfxRenderer::GRAY2_MSB) {
    const uint8_t bit = (renderMode == GfxRenderer::GRAY2_LSB) ? 0b01 : 0b10;
    const bool bitSet = (mapQualityGray2Level(level) & bit) != 0;
    const bool invert =
        BoardConfig::ACTIVE.displayController == BoardConfig::DisplayController::UC8179;
    if (bitSet == invert) {
      renderer.drawPixel(x, y, true);
    }
  }
}

void drawQuantizedPixel(const GfxRenderer& renderer, const int x, const int y, const int q,
                        const ImageRenderMode mode) {
  if (mode == ImageRenderMode::OneBit) {
    if (q == 0) {
      renderer.drawPixel(x, y, true);
    }
    return;
  }
  drawPixelForLevel(renderer, x, y, adjustTwoBitImageLevelForDisplay(FourToneImageDitherer::levelFromValue(q)));
}

struct ProgressiveHuffman {
  uint8_t counts[17] = {};
  uint16_t firstCode[17] = {};
  uint16_t firstIndex[17] = {};
  uint8_t symbols[256] = {};
  bool ready = false;
};

struct ProgressiveJpeg {
  FsFile& file;
  uint8_t buffer[512] = {};
  uint32_t bufferLength = 0;
  uint32_t bufferPosition = 0;
  uint32_t bitBuffer = 0;
  int bitCount = 0;
  int pendingMarker = 0;
  bool ioError = false;

  int rawByte() {
    if (bufferPosition >= bufferLength) {
      const size_t n = file.read(buffer, sizeof(buffer));
      if (n == 0) {
        ioError = true;
        return -1;
      }
      bufferLength = static_cast<uint32_t>(n);
      bufferPosition = 0;
    }
    return buffer[bufferPosition++];
  }

  int nextBit() {
    if (bitCount == 0) {
      int value = rawByte();
      if (value < 0) return -1;
      if (value == 0xFF) {
        int marker = rawByte();
        while (marker == 0xFF) marker = rawByte();
        if (marker < 0) return -1;
        if (marker != 0x00) {
          pendingMarker = marker;
          return -1;
        }
        value = 0xFF;
      }
      bitBuffer = static_cast<uint32_t>(value);
      bitCount = 8;
    }
    --bitCount;
    return static_cast<int>((bitBuffer >> bitCount) & 1u);
  }

  int decodeHuffman(const ProgressiveHuffman& table) {
    uint32_t code = 0;
    for (int length = 1; length <= 16; ++length) {
      const int value = nextBit();
      if (value < 0) return -1;
      code = (code << 1) | static_cast<uint32_t>(value);
      if (table.counts[length] != 0 &&
          code < static_cast<uint32_t>(table.firstCode[length]) + table.counts[length]) {
        return table.symbols[table.firstIndex[length] + (code - table.firstCode[length])];
      }
    }
    return -1;
  }

  int32_t receiveExtend(const int size, bool& ok) {
    int32_t value = 0;
    for (int i = 0; i < size; ++i) {
      const int bitValue = nextBit();
      if (bitValue < 0) {
        ok = false;
        return 0;
      }
      value = (value << 1) | bitValue;
    }
    if (size > 0 && value < (1 << (size - 1))) value -= (1 << size) - 1;
    return value;
  }
};

void buildProgressiveHuffman(ProgressiveHuffman& table) {
  uint16_t code = 0;
  uint16_t index = 0;
  for (int length = 1; length <= 16; ++length) {
    table.firstCode[length] = code;
    table.firstIndex[length] = index;
    code = static_cast<uint16_t>(code + table.counts[length]);
    index = static_cast<uint16_t>(index + table.counts[length]);
    code = static_cast<uint16_t>(code << 1);
  }
  table.ready = true;
}

using ProgressiveRowCallback = bool (*)(void* context, uint16_t row, const uint8_t* pixels, uint16_t width);

struct ProgressiveResampler {
  uint16_t sourceWidth = 0;
  uint16_t sourceHeight = 0;
  uint16_t outputWidth = 0;
  uint16_t outputHeight = 0;
  uint8_t* previousRow = nullptr;
  uint8_t* currentRow = nullptr;
  uint8_t* outputRow = nullptr;
  int32_t previousSourceY = -1;
  uint32_t nextOutputRow = 0;
  ProgressiveRowCallback callback = nullptr;
  void* callbackContext = nullptr;
  bool stopped = false;

  static uint32_t stepFp(const uint16_t source, const uint16_t output) {
    return (source <= 1 || output <= 1) ? 0 : ((static_cast<uint32_t>(source - 1) << 16) / (output - 1));
  }

  void scaleRow(const uint8_t* source, uint8_t* output) const {
    const uint32_t step = stepFp(sourceWidth, outputWidth);
    for (uint32_t x = 0; x < outputWidth; ++x) {
      const uint32_t fp = x + 1 == outputWidth ? static_cast<uint32_t>(sourceWidth - 1) << 16 : x * step;
      const uint32_t x0 = fp >> 16;
      const uint32_t x1 = x0 + 1 < sourceWidth ? x0 + 1 : x0;
      const uint32_t fraction = fp & 0xFFFFu;
      output[x] = static_cast<uint8_t>((source[x0] * (0x10000u - fraction) + source[x1] * fraction) >> 16);
    }
  }

  bool feed(const uint8_t* sourceRow, const uint32_t sourceY) {
    scaleRow(sourceRow, currentRow);
    const uint32_t step = stepFp(sourceHeight, outputHeight);
    while (nextOutputRow < outputHeight) {
      const uint32_t fp = nextOutputRow + 1 == outputHeight
                              ? static_cast<uint32_t>(sourceHeight - 1) << 16
                              : nextOutputRow * step;
      const uint32_t y0 = fp >> 16;
      const uint32_t y1 = y0 + 1 < sourceHeight ? y0 + 1 : y0;
      if (y1 > sourceY) break;
      const uint8_t* row0 = y0 == sourceY ? currentRow : previousRow;
      const uint8_t* row1 = y1 == sourceY ? currentRow : previousRow;
      const uint32_t fraction = fp & 0xFFFFu;
      for (uint32_t x = 0; x < outputWidth; ++x) {
        outputRow[x] = static_cast<uint8_t>((row0[x] * (0x10000u - fraction) + row1[x] * fraction) >> 16);
      }
      if (!callback(callbackContext, static_cast<uint16_t>(nextOutputRow), outputRow, outputWidth)) {
        stopped = true;
        return false;
      }
      ++nextOutputRow;
    }
    std::swap(previousRow, currentRow);
    previousSourceY = static_cast<int32_t>(sourceY);
    return true;
  }

  bool finish() {
    while (nextOutputRow < outputHeight && previousSourceY >= 0) {
      if (!callback(callbackContext, static_cast<uint16_t>(nextOutputRow), previousRow, outputWidth)) {
        stopped = true;
        return false;
      }
      ++nextOutputRow;
    }
    return true;
  }
};

struct ProgressiveRenderOutput {
  GfxRenderer& renderer;
  int drawX;
  int drawY;
  ImageRenderMode mode;
  bool quality;
  bool fastQuality;
  FourToneImageDitherer* twoBitDitherer;
  Atkinson1BitDitherer* oneBitDitherer;
  JpegLevelCapture* capture;
  uint8_t* packedOneBitRow;
  bool yieldDuringEmit = true;

  static bool emit(void* context, const uint16_t row, const uint8_t* pixels, const uint16_t width) {
    auto* output = static_cast<ProgressiveRenderOutput*>(context);
    if (output->yieldDuringEmit && (row & 7u) == 0u) {
      esp_task_wdt_reset();
      yield();
    } else if ((row & 31u) == 0u) {
      esp_task_wdt_reset();
    }
    const int screenY = output->drawY + row;
    if (output->capture && output->capture->gray16Captured) {
      for (uint16_t x = 0; x < width; ++x) {
        storeGray16(output->capture, static_cast<size_t>(row) * width + x, pixels[x]);
      }
      return true;
    }
    if (output->mode == ImageRenderMode::OneBit && output->packedOneBitRow) {
      memset(output->packedOneBitRow, 0, (static_cast<size_t>(width) + 7u) / 8u);
    }
    for (uint16_t x = 0; x < width; ++x) {
      const int gray = pixels[x];
      int quantized = 0;
      if (gray <= (output->mode == ImageRenderMode::TwoBit ? kJpegTwoBitSolidBlackMax : kJpegDitherSolidBlackMax)) {
        quantized = 0;
      } else if (gray >=
                 (output->mode == ImageRenderMode::TwoBit ? kJpegTwoBitSolidWhiteMin : kJpegDitherSolidWhiteMin)) {
        quantized = 255;
      } else if (output->mode == ImageRenderMode::TwoBit) {
        const int left = x > 0 ? pixels[x - 1] : gray;
        const int right = x + 1 < width ? pixels[x + 1] : gray;
        const int tone = jpegTone(gray, left, right, output->drawX + x, screenY, output->quality);
        quantized = output->quality ? output->twoBitDitherer->processQuality(tone, x).value
                                    : output->twoBitDitherer->process(tone, x).value;
      } else {
        quantized = output->oneBitDitherer->processPixel(darkenOneBitJpegGray(gray), x) ? 255 : 0;
      }

      if (output->mode == ImageRenderMode::TwoBit) {
        const uint8_t level = adjustTwoBitImageLevelForDisplay(FourToneImageDitherer::levelFromValue(quantized));
        if (output->capture && output->capture->captured) {
          const size_t pixelIndex = static_cast<size_t>(row) * width + x;
          output->capture->values[pixelIndex / 4] |= static_cast<uint8_t>((level & 3) << ((pixelIndex % 4) * 2));
        }
        drawPixelForLevel(output->renderer, output->drawX + x, screenY, level);
      } else if (quantized == 0) {
        if (output->packedOneBitRow) {
          output->packedOneBitRow[x / 8] |= static_cast<uint8_t>(0x80u >> (x & 7u));
        } else {
          output->renderer.drawPixel(output->drawX + x, screenY, true);
        }
      }
    }
    if (output->mode == ImageRenderMode::OneBit && output->packedOneBitRow) {
      output->renderer.drawPackedRow1bpp(output->drawX, screenY, width, output->packedOneBitRow);
    }
    if (output->mode == ImageRenderMode::TwoBit) {
      output->twoBitDitherer->nextRow();
    } else {
      output->oneBitDitherer->nextRow();
    }
    return true;
  }
};

struct StbiFileContext {
  FsFile& file;
};

int stbiRead(void* user, char* data, int size);
void stbiSkip(void* user, int count);
int stbiEof(void* user);

struct ProgressiveDecodeJob {
  FsFile* file = nullptr;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  SemaphoreHandle_t completion = nullptr;
#else
  TaskHandle_t waiter = nullptr;
#endif
  stbi_uc* pixels = nullptr;
  int width = 0;
  int height = 0;
  int components = 0;
  bool ok = false;
};

constexpr uint32_t kStbDecodeTaskStackBytes = 48 * 1024;

void decodeProgressiveJpegTask(void* argument) {
  auto* job = static_cast<ProgressiveDecodeJob*>(argument);
  if (job && job->file) {
    StbiFileContext context{*job->file};
    stbi_io_callbacks callbacks = {stbiRead, stbiSkip, stbiEof};
    // Keep all progressive AC/refinement scans, while storing luma only.
    // stb remains the fallback for GIFs and non-progressive/other JPEGs.
    job->pixels = ProgressiveJpegDecode::load(*job->file, &job->width, &job->height);
    if (job->pixels) job->components = 1;
    else {
      job->file->seek(0);
      job->pixels = stbi_load_from_callbacks(&callbacks, &context, &job->width, &job->height, &job->components, 1);
    }
    job->ok = job->pixels != nullptr && job->width > 0 && job->height > 0;
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (job && job->completion) xSemaphoreGive(job->completion);
  vTaskDeleteWithCaps(nullptr);
#else
  if (job && job->waiter) {
    xTaskNotifyGive(job->waiter);
  }
  vTaskDelete(nullptr);
#endif
}

int stbiRead(void* user, char* data, const int size) {
  auto* context = static_cast<StbiFileContext*>(user);
  if (!context || size <= 0) return 0;
  const int bytesRead = static_cast<int>(context->file.read(reinterpret_cast<uint8_t*>(data), static_cast<size_t>(size)));
  esp_task_wdt_reset();
  yield();
  return bytesRead;
}

void stbiSkip(void* user, const int count) {
  auto* context = static_cast<StbiFileContext*>(user);
  if (!context || count == 0) return;
  const int64_t current = static_cast<int64_t>(context->file.position());
  const int64_t destination = std::max<int64_t>(0, current + count);
  context->file.seek(static_cast<uint32_t>(destination));
}

int stbiEof(void* user) {
  auto* context = static_cast<StbiFileContext*>(user);
  return !context || context->file.position() >= context->file.size();
}

bool decodeProgressivePixels(ProgressiveDecodeJob& job) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // The reader may not have a contiguous 48 KiB of internal RAM left. GIF
  // decoding needs the large stack, but it does not need DMA-capable memory.
  // Keep completion private: display notifications must not wake this waiter
  // before the decoder has finished using the stack-local job and file.
  StaticSemaphore_t completionStorage;
  job.completion = xSemaphoreCreateBinaryStatic(&completionStorage);
  if (!job.completion) return false;
#else
  job.waiter = xTaskGetCurrentTaskHandle();
#endif
  TaskHandle_t worker = nullptr;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  const BaseType_t created =
      xTaskCreatePinnedToCoreWithCaps(decodeProgressiveJpegTask, "StbDecode", kStbDecodeTaskStackBytes, &job, 0,
                                      &worker, ARDUINO_RUNNING_CORE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  const BaseType_t created =
      xTaskCreatePinnedToCore(decodeProgressiveJpegTask, "StbDecode", kStbDecodeTaskStackBytes, &job, 0, &worker,
                              ARDUINO_RUNNING_CORE);
#endif
  if (created != pdPASS) {
    INX_SERIAL.printf("[IMAGE][STB] decoder task allocation failed stack=%lu internal_largest=%u psram_largest=%u\n",
                      static_cast<unsigned long>(kStbDecodeTaskStackBytes),
                      static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
                      static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
    return false;
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  xSemaphoreTake(job.completion, portMAX_DELAY);
  vSemaphoreDelete(job.completion);
#else
  ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
#endif

  return true;
}

bool renderGrayscaleBuffer(uint8_t* decoded, const int sourceWidth, const int sourceHeight, GfxRenderer& renderer,
                           const int x, const int y, const int targetWidth, const int targetHeight, const bool cropToFill,
                           const ImageRenderMode mode, const bool quality, JpegLevelCapture* capture,
                           const float cropAnchorX, const float cropAnchorY, const bool fastQuality,
                           const bool yieldDuringRender = true, const bool yieldDuringEmit = true) {
  int outputWidth = sourceWidth;
  int outputHeight = sourceHeight;
  int cropX = 0;
  int cropY = 0;
  int cropWidth = sourceWidth;
  int cropHeight = sourceHeight;
  const float sx = static_cast<float>(targetWidth) / static_cast<float>(sourceWidth);
  const float sy = static_cast<float>(targetHeight) / static_cast<float>(sourceHeight);
  if (cropToFill) {
    const float scale = std::max(sx, sy);
    cropWidth = std::max(1, static_cast<int>(targetWidth / scale));
    cropHeight = std::max(1, static_cast<int>(targetHeight / scale));
    const float anchorX = std::max(0.0f, std::min(1.0f, cropAnchorX));
    const float anchorY = std::max(0.0f, std::min(1.0f, cropAnchorY));
    cropX = std::max(0, static_cast<int>((sourceWidth - cropWidth) * anchorX));
    cropY = std::max(0, static_cast<int>((sourceHeight - cropHeight) * anchorY));
    outputWidth = targetWidth;
    outputHeight = targetHeight;
  } else {
    const float scale = std::min(sx, sy);
    outputWidth = std::max(1, static_cast<int>(std::lround(sourceWidth * scale)));
    outputHeight = std::max(1, static_cast<int>(std::lround(sourceHeight * scale)));
  }

  ProgressiveRenderOutput output{renderer,
                                 x + (targetWidth - outputWidth) / 2,
                                 y + (targetHeight - outputHeight) / 2,
                                 mode,
                                 quality,
                                 fastQuality,
                                 nullptr,
                                 nullptr,
                                 capture,
                                 nullptr};
  output.yieldDuringEmit = yieldDuringEmit;
  std::unique_ptr<FourToneImageDitherer> twoBitDitherer;
  std::unique_ptr<Atkinson1BitDitherer> oneBitDitherer;
  if (mode == ImageRenderMode::TwoBit) {
    twoBitDitherer.reset(new (std::nothrow) FourToneImageDitherer(outputWidth));
    if (!twoBitDitherer || !twoBitDitherer->ok()) return false;
    output.twoBitDitherer = twoBitDitherer.get();
  } else {
    oneBitDitherer.reset(new (std::nothrow) Atkinson1BitDitherer(outputWidth));
    if (!oneBitDitherer) return false;
    output.oneBitDitherer = oneBitDitherer.get();
  }
  std::unique_ptr<uint8_t[]> packedOneBitRow;
  if (mode == ImageRenderMode::OneBit) {
    packedOneBitRow.reset(new (std::nothrow) uint8_t[(static_cast<size_t>(outputWidth) + 7u) / 8u]);
    if (!packedOneBitRow) return false;
    output.packedOneBitRow = packedOneBitRow.get();
  }

  if (capture && mode == ImageRenderMode::TwoBit) {
    const size_t pixels = static_cast<size_t>(outputWidth) * outputHeight;
    const size_t needed = (pixels + 3) / 4;
    if (needed > 0 && needed <= capture->capacity) {
      capture->width = outputWidth;
      capture->height = outputHeight;
      capture->drawOffsetX = output.drawX;
      capture->drawOffsetY = output.drawY;
      capture->captured = true;
      memset(capture->values, 0, needed);
    } else {
      output.capture = nullptr;
    }
  }
  if (capture && capture->gray16Values) {
    const size_t pixels = static_cast<size_t>(outputWidth) * outputHeight;
    const size_t needed = (pixels + 1u) / 2u;
    if (needed > 0 && needed <= capture->gray16Capacity) {
      capture->width = outputWidth;
      capture->height = outputHeight;
      capture->drawOffsetX = output.drawX;
      capture->drawOffsetY = output.drawY;
      capture->gray16Captured = true;
      memset(capture->gray16Values, 0, needed);
    } else {
      output.capture = nullptr;
    }
  }

  const bool horizontalUpscale = outputWidth > cropWidth;
  const bool verticalUpscale = outputHeight > cropHeight;
  const uint32_t scaleX_fp = static_cast<uint32_t>((static_cast<uint64_t>(cropWidth) << 16) /
                                                   static_cast<uint32_t>(outputWidth));
  const uint32_t scaleY_fp = static_cast<uint32_t>((static_cast<uint64_t>(cropHeight) << 16) /
                                                   static_cast<uint32_t>(outputHeight));
  std::unique_ptr<uint8_t[]> tempRow(new (std::nothrow) uint8_t[outputWidth]);
  std::unique_ptr<uint8_t[]> cachedRow0(new (std::nothrow) uint8_t[outputWidth]);
  std::unique_ptr<uint8_t[]> cachedRow1(new (std::nothrow) uint8_t[outputWidth]);
  std::unique_ptr<uint8_t[]> outputRow(new (std::nothrow) uint8_t[outputWidth]);
  std::unique_ptr<uint32_t[]> rowAccum(new (std::nothrow) uint32_t[outputWidth]);
  if (!tempRow || !cachedRow0 || !cachedRow1 || !outputRow || !rowAccum) return false;

  std::unique_ptr<uint16_t[]> xStartMap;
  std::unique_ptr<uint16_t[]> xEndMap;
  std::unique_ptr<uint16_t[]> yStartMap;
  std::unique_ptr<uint16_t[]> yEndMap;
  if (!horizontalUpscale) {
    xStartMap.reset(new (std::nothrow) uint16_t[outputWidth]);
    xEndMap.reset(new (std::nothrow) uint16_t[outputWidth]);
    if (xStartMap && xEndMap) {
      for (int outputX = 0; outputX < outputWidth; ++outputX) {
        int start = static_cast<int>((static_cast<uint64_t>(outputX) * scaleX_fp) >> 16);
        int end = static_cast<int>((static_cast<uint64_t>(outputX + 1) * scaleX_fp) >> 16);
        start = std::max(0, std::min(cropWidth - 1, start));
        end = std::max(start + 1, std::min(cropWidth, end));
        xStartMap[outputX] = static_cast<uint16_t>(start);
        xEndMap[outputX] = static_cast<uint16_t>(end);
      }
    }
  }
  if (!verticalUpscale) {
    yStartMap.reset(new (std::nothrow) uint16_t[outputHeight]);
    yEndMap.reset(new (std::nothrow) uint16_t[outputHeight]);
    if (yStartMap && yEndMap) {
      for (int outputY = 0; outputY < outputHeight; ++outputY) {
        int start = static_cast<int>((static_cast<uint64_t>(outputY) * scaleY_fp) >> 16);
        int end = static_cast<int>((static_cast<uint64_t>(outputY + 1) * scaleY_fp) >> 16);
        start = std::max(0, std::min(cropHeight - 1, start));
        end = std::max(start + 1, std::min(cropHeight, end));
        yStartMap[outputY] = static_cast<uint16_t>(start);
        yEndMap[outputY] = static_cast<uint16_t>(end);
      }
    }
  }

  auto scaleRowX = [&](const uint8_t* sourceRow, uint8_t* row) {
    for (int outputX = 0; outputX < outputWidth; ++outputX) {
      if (horizontalUpscale) {
        const uint32_t sourcePosition = static_cast<uint32_t>(static_cast<uint64_t>(outputX) * scaleX_fp);
        const int lower = std::min(static_cast<int>(sourcePosition >> 16), cropWidth - 1);
        const int upper = std::min(lower + 1, cropWidth - 1);
        const uint32_t fraction = sourcePosition & 0xFFFFu;
        row[outputX] = static_cast<uint8_t>((sourceRow[lower] * (0x10000u - fraction) +
                                             sourceRow[upper] * fraction) >> 16);
      } else {
        const int start = xStartMap ? xStartMap[outputX]
                                    : std::max(0, std::min(cropWidth - 1,
                                                           static_cast<int>((static_cast<uint64_t>(outputX) * scaleX_fp) >> 16)));
        const int end = xEndMap ? xEndMap[outputX]
                                : std::max(start + 1, std::min(cropWidth,
                                                               static_cast<int>((static_cast<uint64_t>(outputX + 1) * scaleX_fp) >> 16)));
        if (end == start + 1) {
          row[outputX] = sourceRow[start];
        } else {
          uint32_t sum = 0;
          for (int sourceX = start; sourceX < end; ++sourceX) sum += sourceRow[sourceX];
          row[outputX] = static_cast<uint8_t>(sum / static_cast<uint32_t>(end - start));
        }
      }
    }
  };

  int cachedIndex0 = -1;
  int cachedIndex1 = -1;
  auto horizontallyScaledRow = [&](const int sourceY) -> uint8_t* {
    if (sourceY == cachedIndex0) return cachedRow0.get();
    if (sourceY == cachedIndex1) return cachedRow1.get();
    const uint8_t* sourceRow = decoded + static_cast<size_t>(cropY + sourceY) * sourceWidth + cropX;
    uint8_t* slot = cachedIndex1 <= cachedIndex0 ? cachedRow1.get() : cachedRow0.get();
    scaleRowX(sourceRow, slot);
    if (slot == cachedRow1.get()) cachedIndex1 = sourceY;
    else cachedIndex0 = sourceY;
    return slot;
  };

  bool ok = true;
  for (int outputY = 0; outputY < outputHeight && ok; ++outputY) {
    if (yieldDuringRender && (outputY & 15) == 0) {
      esp_task_wdt_reset();
      yield();
    } else if ((outputY & 31) == 0) {
      esp_task_wdt_reset();
    }
    if (verticalUpscale) {
      const uint32_t sourcePosition = static_cast<uint32_t>(static_cast<uint64_t>(outputY) * scaleY_fp);
      const int lower = std::min(static_cast<int>(sourcePosition >> 16), cropHeight - 1);
      const int upper = std::min(lower + 1, cropHeight - 1);
      const uint32_t fraction = sourcePosition & 0xFFFFu;
      const uint8_t* row0 = horizontallyScaledRow(lower);
      const uint8_t* row1 = horizontallyScaledRow(upper);
      if (fraction == 0) {
        memcpy(outputRow.get(), row0, static_cast<size_t>(outputWidth));
      } else {
        for (int outputX = 0; outputX < outputWidth; ++outputX) {
          outputRow[outputX] = static_cast<uint8_t>((row0[outputX] * (0x10000u - fraction) +
                                                    row1[outputX] * fraction) >> 16);
        }
      }
    } else {
      const int start = yStartMap ? yStartMap[outputY]
                                  : std::max(0, std::min(cropHeight - 1,
                                                         static_cast<int>((static_cast<uint64_t>(outputY) * scaleY_fp) >> 16)));
      const int end = yEndMap ? yEndMap[outputY]
                              : std::max(start + 1, std::min(cropHeight,
                                                             static_cast<int>((static_cast<uint64_t>(outputY + 1) * scaleY_fp) >> 16)));
      const uint32_t rowCount = static_cast<uint32_t>(end - start);
      const uint8_t* sourceRow = decoded + static_cast<size_t>(cropY + start) * sourceWidth + cropX;
      scaleRowX(sourceRow, outputRow.get());
      if (rowCount == 2) {
        sourceRow = decoded + static_cast<size_t>(cropY + start + 1) * sourceWidth + cropX;
        scaleRowX(sourceRow, tempRow.get());
        for (int outputX = 0; outputX < outputWidth; ++outputX) {
          outputRow[outputX] = static_cast<uint8_t>((outputRow[outputX] + tempRow[outputX]) / 2u);
        }
      } else if (rowCount > 2) {
        std::fill(rowAccum.get(), rowAccum.get() + outputWidth, 0u);
        for (int sourceY = start; sourceY < end; ++sourceY) {
          sourceRow = decoded + static_cast<size_t>(cropY + sourceY) * sourceWidth + cropX;
          scaleRowX(sourceRow, tempRow.get());
          for (int outputX = 0; outputX < outputWidth; ++outputX) rowAccum[outputX] += tempRow[outputX];
        }
        for (int outputX = 0; outputX < outputWidth; ++outputX) {
          outputRow[outputX] = static_cast<uint8_t>(rowAccum[outputX] / rowCount);
        }
      }
    }
    ok = ProgressiveRenderOutput::emit(&output, static_cast<uint16_t>(outputY), outputRow.get(),
                                       static_cast<uint16_t>(outputWidth));
  }
  return ok;
}

struct JpegDecRenderContext {
  uint8_t* pixels = nullptr;
  int width = 0;
  int height = 0;
};

int32_t jpegDecRead(JPEGFILE* jpegFile, uint8_t* buffer, const int32_t length) {
  if (!jpegFile || !jpegFile->fHandle || !buffer || length <= 0) return 0;
  auto* file = static_cast<FsFile*>(jpegFile->fHandle);
  const int32_t bytesRead = static_cast<int32_t>(file->read(buffer, static_cast<size_t>(length)));
  jpegFile->iPos += bytesRead;
  return bytesRead;
}

int32_t jpegDecSeek(JPEGFILE* jpegFile, int32_t position) {
  if (!jpegFile || !jpegFile->fHandle) return -1;
  auto* file = static_cast<FsFile*>(jpegFile->fHandle);
  position = std::max<int32_t>(0, std::min<int32_t>(jpegFile->iSize - 1, position));
  if (!file->seek(static_cast<uint32_t>(position))) return -1;
  jpegFile->iPos = position;
  return position;
}

int jpegDecDraw(JPEGDRAW* draw) {
  if (!draw || !draw->pUser || !draw->pPixels) return 0;
  auto* context = static_cast<JpegDecRenderContext*>(draw->pUser);
  const int width = std::max(0, std::min(draw->iWidthUsed, context->width - draw->x));
  const int height = std::max(0, std::min(draw->iHeight, context->height - draw->y));
  if (!context->pixels || draw->x < 0 || draw->y < 0 || width <= 0 || height <= 0) return 0;
  const uint8_t* source = reinterpret_cast<const uint8_t*>(draw->pPixels);
  for (int row = 0; row < height; ++row) {
    memcpy(context->pixels + static_cast<size_t>(draw->y + row) * context->width + draw->x,
           source + static_cast<size_t>(row) * draw->iWidth, static_cast<size_t>(width));
  }
  return 1;
}

// JPEGDEC delivers grayscale MCU strips in raster order.  Keep only the
// current strip, resample it directly into the destination rows, and hand
// those rows to the normal renderer.  The old JPEGDEC path decoded the whole
// image first and then made a second full pass over it; that was especially
// expensive for large comic/page images.
struct JpegDecDirectContext {
  ProgressiveRenderOutput* output = nullptr;
  int decodedWidth = 0;
  int decodedHeight = 0;
  int cropX = 0;
  int cropY = 0;
  int cropWidth = 0;
  int cropHeight = 0;
  int outputWidth = 0;
  int outputHeight = 0;
  uint32_t xStepFp = 0;
  uint16_t* yMap = nullptr;
  uint8_t* strip = nullptr;
  uint8_t* outputRow = nullptr;
  int stripY = -1;
  int stripHeight = 0;
  int nextOutputRow = 0;
  GfxRenderer* nativeRenderer = nullptr;
  int nativeX = 0;
  int nativeY = 0;
  bool failed = false;

  bool processStrip() {
    if (stripY < 0 || stripHeight <= 0) return true;
    esp_task_wdt_reset();
    yield();
    const int firstY = std::max(stripY, cropY);
    const int lastY = std::min(stripY + stripHeight, cropY + cropHeight);
    for (int sourceY = firstY; sourceY < lastY; ++sourceY) {
      const int localY = sourceY - cropY;
      while (nextOutputRow < outputHeight && yMap[nextOutputRow] < localY) {
        // A nearest-neighbour map can skip source rows when downscaling.
        ++nextOutputRow;
      }
      if (nextOutputRow >= outputHeight || yMap[nextOutputRow] != localY) continue;

      const uint8_t* sourceRow = strip + static_cast<size_t>(sourceY - stripY) * decodedWidth + cropX;
      for (int outputX = 0; outputX < outputWidth; ++outputX) {
        const uint32_t sourcePosition = static_cast<uint32_t>(static_cast<uint64_t>(outputX) * xStepFp);
        const int lower = std::min(static_cast<int>(sourcePosition >> 16), cropWidth - 1);
        const int upper = std::min(lower + 1, cropWidth - 1);
        const uint32_t fraction = sourcePosition & 0xFFFFu;
        outputRow[outputX] = static_cast<uint8_t>((sourceRow[lower] * (0x10000u - fraction) +
                                                   sourceRow[upper] * fraction) >> 16);
      }

      while (nextOutputRow < outputHeight && yMap[nextOutputRow] == localY) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
        if (nativeRenderer) {
          for (int outputX = 0; outputX < outputWidth; ++outputX) {
            nativeRenderer->drawGrayscale16Pixel(nativeX + outputX, nativeY + nextOutputRow,
                                                 gray16Level(outputRow[outputX]));
          }
          ++nextOutputRow;
        } else {
#endif
          if (!ProgressiveRenderOutput::emit(output, static_cast<uint16_t>(nextOutputRow), outputRow,
                                             static_cast<uint16_t>(outputWidth))) {
            failed = true;
            return false;
          }
          ++nextOutputRow;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
        }
#endif
      }
    }
    return true;
  }
};

int jpegDecDrawDirect(JPEGDRAW* draw) {
  if (!draw || !draw->pUser || !draw->pPixels) return 0;
  auto* context = static_cast<JpegDecDirectContext*>(draw->pUser);
  if (context->failed || draw->x < 0 || draw->y < 0 || draw->x >= context->decodedWidth ||
      draw->y >= context->decodedHeight) {
    context->failed = true;
    return 0;
  }

  if (context->stripY != draw->y) {
    if (context->stripY >= 0 && !context->processStrip()) return 0;
    context->stripY = -1;
    context->stripHeight = 0;
    context->stripY = draw->y;
    context->stripHeight = std::max(0, std::min(draw->iHeight, context->decodedHeight - draw->y));
    if (context->stripHeight <= 0) {
      context->failed = true;
      return 0;
    }
    memset(context->strip, 255, static_cast<size_t>(context->stripHeight) * context->decodedWidth);
  }

  const int width = std::max(0, std::min(draw->iWidthUsed, context->decodedWidth - draw->x));
  const int height = std::max(0, std::min(draw->iHeight, context->stripHeight));
  if (width <= 0 || height <= 0) {
    context->failed = true;
    return 0;
  }
  const uint8_t* source = reinterpret_cast<const uint8_t*>(draw->pPixels);
  for (int row = 0; row < height; ++row) {
    memcpy(context->strip + static_cast<size_t>(row) * context->decodedWidth + draw->x,
           source + static_cast<size_t>(row) * draw->iWidth, static_cast<size_t>(width));
  }

  // JPEGDEC emits all horizontal blocks for a strip before advancing y.
  // Processing at the right edge keeps the callback streaming and avoids a
  // second image-sized buffer.
  if (draw->x + width >= context->decodedWidth) {
    if (!context->processStrip()) return 0;
    context->stripY = -1;
    context->stripHeight = 0;
  }
  return 1;
}

bool renderWithJpegDecDirect(FsFile& file, GfxRenderer& renderer, const int x, const int y, const int targetWidth,
                             const int targetHeight, const bool cropToFill, const ImageRenderMode mode,
                             const bool quality, JpegLevelCapture* capture, const float cropAnchorX,
                             const float cropAnchorY, const bool fastQuality, GfxRenderer* nativeRenderer) {
  constexpr size_t kMaxJpegDecRamSourceBytes = 8u * 1024u * 1024u;
  constexpr int kMaxDirectDimension = 4096;
  const uint32_t start = millis();
  const size_t fileSize = static_cast<size_t>(file.size());
  ImageServiceBudget imageService;
  std::unique_ptr<uint8_t, decltype(&heap_caps_free)> compressedSource(
      fileSize > 0 && fileSize <= kMaxJpegDecRamSourceBytes
          ? static_cast<uint8_t*>(heap_caps_malloc(fileSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))
          : nullptr,
      heap_caps_free);
  if (compressedSource) {
    file.seek(0);
    size_t loaded = 0;
    while (loaded < fileSize) {
      const size_t bytesRead = file.read(compressedSource.get() + loaded, fileSize - loaded);
      if (bytesRead == 0) break;
      loaded += bytesRead;
      imageService.service();
    }
    if (loaded != fileSize) compressedSource.reset();
  }

  file.seek(0);
  void* decoderStorage = heap_caps_malloc(sizeof(JPEGDEC), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!decoderStorage) return false;
  auto* jpeg = new (decoderStorage) JPEGDEC();
  bool decoderOpened = false;
  const auto cleanupDecoder = [&] {
    if (decoderOpened) jpeg->close();
    jpeg->~JPEGDEC();
    heap_caps_free(decoderStorage);
  };
  const bool opened = compressedSource
                          ? jpeg->openRAM(compressedSource.get(), static_cast<int>(fileSize), jpegDecDrawDirect) != 0
                          : jpeg->open(&file, static_cast<int>(fileSize), nullptr, jpegDecRead, jpegDecSeek,
                                       jpegDecDrawDirect) != 0;
  if (!opened) {
    cleanupDecoder();
    return false;
  }
  decoderOpened = true;

  const int sourceWidth = jpeg->getWidth();
  const int sourceHeight = jpeg->getHeight();
  int decodeScale = 1;
  int decodeOptions = 0;
  if (sourceWidth >= targetWidth * 8 && sourceHeight >= targetHeight * 8) {
    decodeScale = 8;
    decodeOptions = JPEG_SCALE_EIGHTH;
  } else if (sourceWidth >= targetWidth * 3 && sourceHeight >= targetHeight * 3) {
    decodeScale = 4;
    decodeOptions = JPEG_SCALE_QUARTER;
  } else if (sourceWidth >= targetWidth * 2 && sourceHeight >= targetHeight * 2) {
    decodeScale = 2;
    decodeOptions = JPEG_SCALE_HALF;
  }
  const int decodedWidth = sourceWidth > 0 ? (sourceWidth + decodeScale - 1) / decodeScale : 0;
  const int decodedHeight = sourceHeight > 0 ? (sourceHeight + decodeScale - 1) / decodeScale : 0;
  if (sourceWidth <= 0 || sourceHeight <= 0 || decodedWidth > kMaxDirectDimension ||
      decodedHeight > kMaxDirectDimension) {
    cleanupDecoder();
    return false;
  }

  int outputWidth = decodedWidth;
  int outputHeight = decodedHeight;
  int cropX = 0;
  int cropY = 0;
  int cropWidth = decodedWidth;
  int cropHeight = decodedHeight;
  const float sx = static_cast<float>(targetWidth) / static_cast<float>(decodedWidth);
  const float sy = static_cast<float>(targetHeight) / static_cast<float>(decodedHeight);
  if (cropToFill) {
    const float scale = std::max(sx, sy);
    cropWidth = std::max(1, static_cast<int>(decodedWidth * (static_cast<float>(targetWidth) /
                                                             (scale * decodedWidth))));
    cropHeight = std::max(1, static_cast<int>(decodedHeight * (static_cast<float>(targetHeight) /
                                                               (scale * decodedHeight))));
    const float anchorX = std::max(0.0f, std::min(1.0f, cropAnchorX));
    const float anchorY = std::max(0.0f, std::min(1.0f, cropAnchorY));
    cropX = std::max(0, static_cast<int>((decodedWidth - cropWidth) * anchorX));
    cropY = std::max(0, static_cast<int>((decodedHeight - cropHeight) * anchorY));
    outputWidth = targetWidth;
    outputHeight = targetHeight;
  } else {
    const float scale = std::min(sx, sy);
    outputWidth = std::max(1, static_cast<int>(std::lround(decodedWidth * scale)));
    outputHeight = std::max(1, static_cast<int>(std::lround(decodedHeight * scale)));
  }
  if (outputWidth <= 0 || outputHeight <= 0 || outputWidth > 65535 || outputHeight > 65535) {
    cleanupDecoder();
    return false;
  }

  ProgressiveRenderOutput output{renderer,
                                 x + (targetWidth - outputWidth) / 2,
                                 y + (targetHeight - outputHeight) / 2,
                                 mode,
                                 quality,
                                 fastQuality,
                                 nullptr,
                                 nullptr,
                                 capture,
                                 nullptr};
  output.yieldDuringEmit = true;
  std::unique_ptr<FourToneImageDitherer> twoBitDitherer;
  std::unique_ptr<Atkinson1BitDitherer> oneBitDitherer;
  if (mode == ImageRenderMode::TwoBit) {
    twoBitDitherer.reset(new (std::nothrow) FourToneImageDitherer(outputWidth));
    if (!twoBitDitherer || !twoBitDitherer->ok()) {
      cleanupDecoder();
      return false;
    }
    output.twoBitDitherer = twoBitDitherer.get();
  } else {
    oneBitDitherer.reset(new (std::nothrow) Atkinson1BitDitherer(outputWidth));
    if (!oneBitDitherer) {
      cleanupDecoder();
      return false;
    }
    output.oneBitDitherer = oneBitDitherer.get();
  }
  std::unique_ptr<uint8_t[]> packedOneBitRow;
  if (mode == ImageRenderMode::OneBit) {
    packedOneBitRow.reset(new (std::nothrow) uint8_t[(static_cast<size_t>(outputWidth) + 7u) / 8u]);
    if (!packedOneBitRow) {
      cleanupDecoder();
      return false;
    }
    output.packedOneBitRow = packedOneBitRow.get();
  }

  if (capture && mode == ImageRenderMode::TwoBit) {
    const size_t pixels = static_cast<size_t>(outputWidth) * outputHeight;
    const size_t needed = (pixels + 3u) / 4u;
    if (needed > 0 && needed <= capture->capacity) {
      capture->width = outputWidth;
      capture->height = outputHeight;
      capture->drawOffsetX = output.drawX;
      capture->drawOffsetY = output.drawY;
      capture->captured = true;
      memset(capture->values, 0, needed);
    } else {
      output.capture = nullptr;
    }
  }
  if (capture && capture->gray16Values) {
    const size_t pixels = static_cast<size_t>(outputWidth) * outputHeight;
    const size_t needed = (pixels + 1u) / 2u;
    if (needed > 0 && needed <= capture->gray16Capacity) {
      capture->width = outputWidth;
      capture->height = outputHeight;
      capture->drawOffsetX = output.drawX;
      capture->drawOffsetY = output.drawY;
      capture->gray16Captured = true;
      memset(capture->gray16Values, 0, needed);
    } else {
      output.capture = nullptr;
    }
  }

  std::unique_ptr<uint16_t[]> yMap(new (std::nothrow) uint16_t[outputHeight]);
  std::unique_ptr<uint8_t[]> strip(new (std::nothrow) uint8_t[static_cast<size_t>(decodedWidth) * 16u]);
  std::unique_ptr<uint8_t[]> outputRow(new (std::nothrow) uint8_t[outputWidth]);
  if (!yMap || !strip || !outputRow) {
    cleanupDecoder();
    return false;
  }
  const uint32_t xStepFp = static_cast<uint32_t>((static_cast<uint64_t>(cropWidth) << 16) /
                                                  static_cast<uint32_t>(outputWidth));
  const uint32_t yStepFp = static_cast<uint32_t>((static_cast<uint64_t>(cropHeight) << 16) /
                                                  static_cast<uint32_t>(outputHeight));
  for (int outputY = 0; outputY < outputHeight; ++outputY) {
    const uint32_t sourcePosition = static_cast<uint32_t>(static_cast<uint64_t>(outputY) * yStepFp);
    yMap[outputY] = static_cast<uint16_t>(std::min(static_cast<int>(sourcePosition >> 16), cropHeight - 1));
  }

  JpegDecDirectContext context{&output,
                               decodedWidth,
                               decodedHeight,
                               cropX,
                               cropY,
                               cropWidth,
                               cropHeight,
                               outputWidth,
                               outputHeight,
                               xStepFp,
                               yMap.get(),
                               strip.get(),
                               outputRow.get(),
                               -1,
                               0,
                               0,
                               nativeRenderer,
                               output.drawX,
                               output.drawY};
  jpeg->setPixelType(EIGHT_BIT_GRAYSCALE);
  jpeg->setUserPointer(&context);
  const uint32_t decodeStart = millis();
  const bool decoded = jpeg->decode(0, 0, decodeOptions) != 0;
  const uint32_t decodeMs = millis() - decodeStart;
  bool rendered = decoded && !context.failed;
  if (rendered && context.stripY >= 0 && context.nextOutputRow < outputHeight) {
    rendered = context.processStrip() && context.nextOutputRow == outputHeight;
  }
  const int error = jpeg->getLastError();
  cleanupDecoder();
  if (!decoded || !rendered) {
    INX_SERIAL.printf("[%lu] [JPEGDEC-DIRECT] failed decode=%d rendered=%d error=%d source=%dx%d decoded=%dx%d\n",
                      millis(), decoded ? 1 : 0, rendered ? 1 : 0, error, sourceWidth, sourceHeight, decodedWidth,
                      decodedHeight);
    return false;
  }
  INX_SERIAL.printf("[%lu] [JPEGDEC-DIRECT] source=%s bytes=%lu decode+render=%lums source=%dx%d decoded=%dx%d "
                    "output=%dx%d scale=%d mode=%d quality=%d\n",
                    millis(), compressedSource ? "ram" : "file", static_cast<unsigned long>(fileSize),
                    static_cast<unsigned long>(millis() - start), sourceWidth, sourceHeight, decodedWidth,
                    decodedHeight, outputWidth, outputHeight, decodeScale, static_cast<int>(mode), quality ? 1 : 0);
  return true;
}

bool renderWithJpegDec(FsFile& file, GfxRenderer& renderer, const int x, const int y, const int targetWidth,
                       const int targetHeight, const bool cropToFill, const ImageRenderMode mode, const bool quality,
                       JpegLevelCapture* capture, const float cropAnchorX, const float cropAnchorY,
                       const bool fastQuality) {
  constexpr size_t kMaxJpegDecPixels = 4000000u;
  constexpr size_t kMaxJpegDecRamSourceBytes = 8u * 1024u * 1024u;
  const uint32_t openStart = millis();
  const size_t fileSize = static_cast<size_t>(file.size());
  ImageServiceBudget imageService;
  std::unique_ptr<uint8_t, decltype(&heap_caps_free)> compressedSource(
      fileSize > 0 && fileSize <= kMaxJpegDecRamSourceBytes
          ? static_cast<uint8_t*>(heap_caps_malloc(fileSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT))
          : nullptr,
      heap_caps_free);
  if (compressedSource) {
    file.seek(0);
    size_t loaded = 0;
    while (loaded < fileSize) {
      size_t requested = fileSize - loaded;
#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4
      requested = std::min<size_t>(requested, 16384u);
#endif
      const size_t bytesRead = file.read(compressedSource.get() + loaded, requested);
      if (bytesRead == 0) break;
      loaded += bytesRead;
      imageService.service();
    }
    if (loaded != fileSize) compressedSource.reset();
  }
  file.seek(0);
  void* decoderStorage = heap_caps_malloc(sizeof(JPEGDEC), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!decoderStorage) return false;
  auto* jpeg = new (decoderStorage) JPEGDEC();
  bool decoderOpened = false;
  const auto cleanupDecoder = [&] {
    if (decoderOpened) jpeg->close();
    jpeg->~JPEGDEC();
    heap_caps_free(decoderStorage);
  };
  const bool opened = compressedSource
                          ? jpeg->openRAM(compressedSource.get(), static_cast<int>(fileSize), jpegDecDraw) != 0
                          : jpeg->open(&file, static_cast<int>(fileSize), nullptr, jpegDecRead, jpegDecSeek, jpegDecDraw) != 0;
  if (!opened) {
    cleanupDecoder();
    return false;
  }
  decoderOpened = true;
  const uint32_t openMs = millis() - openStart;
  const int sourceWidth = jpeg->getWidth();
  const int sourceHeight = jpeg->getHeight();
  int decodeScale = 1;
  int decodeOptions = 0;
  if (sourceWidth >= targetWidth * 8 && sourceHeight >= targetHeight * 8) {
    decodeScale = 8;
    decodeOptions = JPEG_SCALE_EIGHTH;
  } else if (sourceWidth >= targetWidth * 3 && sourceHeight >= targetHeight * 3) {
    decodeScale = 4;
    decodeOptions = JPEG_SCALE_QUARTER;
  } else if (sourceWidth >= targetWidth * 2 && sourceHeight >= targetHeight * 2) {
    decodeScale = 2;
    decodeOptions = JPEG_SCALE_HALF;
  }
  const int decodedWidth = sourceWidth > 0 ? (sourceWidth + decodeScale - 1) / decodeScale : 0;
  const int decodedHeight = sourceHeight > 0 ? (sourceHeight + decodeScale - 1) / decodeScale : 0;
  const size_t pixelCount = decodedWidth > 0 && decodedHeight > 0
                                ? static_cast<size_t>(decodedWidth) * static_cast<size_t>(decodedHeight)
                                : 0;
  if (sourceWidth <= 0 || sourceHeight <= 0 || pixelCount > kMaxJpegDecPixels) {
    if (sourceWidth > 0 && sourceHeight > 0 && pixelCount > kMaxJpegDecPixels) {
      INX_SERIAL.printf("[%lu] [JPEGDEC-SPEED] skipped source=%dx%d pixels=%lu limit=%lu\n", millis(), sourceWidth,
                        sourceHeight, static_cast<unsigned long>(pixelCount),
                        static_cast<unsigned long>(kMaxJpegDecPixels));
    }
    cleanupDecoder();
    return false;
  }
  auto* pixels = static_cast<uint8_t*>(heap_caps_malloc(pixelCount, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!pixels) {
    cleanupDecoder();
    return false;
  }
  JpegDecRenderContext context{pixels, decodedWidth, decodedHeight};
  jpeg->setPixelType(EIGHT_BIT_GRAYSCALE);
  jpeg->setUserPointer(&context);
  const uint32_t decodeStart = millis();
  const bool decoded = jpeg->decode(0, 0, decodeOptions) != 0;
  const uint32_t decodeMs = millis() - decodeStart;
  const int error = jpeg->getLastError();
  cleanupDecoder();
  if (!decoded) {
    INX_SERIAL.printf("[%lu] [JPEGDEC-SPEED] decode-failed open=%lums decode=%lums error=%d source=%dx%d\n",
                      millis(), static_cast<unsigned long>(openMs), static_cast<unsigned long>(decodeMs), error,
                      sourceWidth, sourceHeight);
    heap_caps_free(pixels);
    return false;
  }
  const uint32_t renderStart = millis();
  const bool rendered = renderGrayscaleBuffer(pixels, decodedWidth, decodedHeight, renderer, x, y, targetWidth,
                                              targetHeight, cropToFill, mode, quality, capture, cropAnchorX,
                                              cropAnchorY, fastQuality, false, false);
  const uint32_t renderMs = millis() - renderStart;
  INX_SERIAL.printf("[%lu] [JPEGDEC-SPEED] source=%s bytes=%lu open=%lums decode=%lums render=%lums total=%lums "
                    "source=%dx%d decoded=%dx%d output=%dx%d scale=%d mode=%d quality=%d ok=%d\n",
                    millis(), compressedSource ? "ram" : "file", static_cast<unsigned long>(fileSize),
                    static_cast<unsigned long>(openMs),
                    static_cast<unsigned long>(decodeMs), static_cast<unsigned long>(renderMs),
                    static_cast<unsigned long>(millis() - openStart), sourceWidth, sourceHeight, decodedWidth,
                    decodedHeight, targetWidth, targetHeight, decodeScale, static_cast<int>(mode), quality ? 1 : 0,
                    rendered ? 1 : 0);
  heap_caps_free(pixels);
  return rendered;
}

bool renderProgressiveJpegFull(FsFile& file, GfxRenderer& renderer, int x, int y, int targetWidth, int targetHeight,
                               bool cropToFill, ImageRenderMode mode, bool quality, JpegLevelCapture* capture,
                               const float cropAnchorX = 0.5f, const float cropAnchorY = 0.5f,
                               const bool fastQuality = false) {
  ProgressiveDecodeJob job;
  job.file = &file;
  const uint32_t decodeStartedAt = millis();
  if (!decodeProgressivePixels(job)) return false;

  stbi_uc* decoded = job.pixels;
  const int sourceWidth = job.width;
  const int sourceHeight = job.height;
  if (!job.ok || !decoded || sourceWidth <= 0 || sourceHeight <= 0) {
    INX_SERIAL.printf("[IMAGE][STB] decode failed reason=%s elapsed=%lu\n",
                      stbi_failure_reason() ? stbi_failure_reason() : "decoder did not complete",
                      static_cast<unsigned long>(millis() - decodeStartedAt));
    if (decoded) stbi_image_free(decoded);
    return false;
  }
  INX_SERIAL.printf("[IMAGE][STB] decoded=%dx%d components=%d elapsed=%lu\n", sourceWidth, sourceHeight,
                    job.components, static_cast<unsigned long>(millis() - decodeStartedAt));

  int outputWidth = sourceWidth;
  int outputHeight = sourceHeight;
  int cropX = 0;
  int cropY = 0;
  int cropWidth = sourceWidth;
  int cropHeight = sourceHeight;
  const float sx = static_cast<float>(targetWidth) / static_cast<float>(sourceWidth);
  const float sy = static_cast<float>(targetHeight) / static_cast<float>(sourceHeight);
  if (cropToFill) {
    const float scale = std::max(sx, sy);
    cropWidth = std::max(1, static_cast<int>(targetWidth / scale));
    cropHeight = std::max(1, static_cast<int>(targetHeight / scale));
    const float anchorX = std::max(0.0f, std::min(1.0f, cropAnchorX));
    const float anchorY = std::max(0.0f, std::min(1.0f, cropAnchorY));
    cropX = std::max(0, static_cast<int>((sourceWidth - cropWidth) * anchorX));
    cropY = std::max(0, static_cast<int>((sourceHeight - cropHeight) * anchorY));
    outputWidth = targetWidth;
    outputHeight = targetHeight;
  } else {
    const float scale = std::min(sx, sy);
    outputWidth = std::max(1, static_cast<int>(std::lround(sourceWidth * scale)));
    outputHeight = std::max(1, static_cast<int>(std::lround(sourceHeight * scale)));
  }

  ProgressiveRenderOutput output{renderer,
                                 x + (targetWidth - outputWidth) / 2,
                                 y + (targetHeight - outputHeight) / 2,
                                 mode,
                                 quality,
                                 fastQuality,
                                 nullptr,
                                 nullptr,
                                 capture,
                                 nullptr};
  std::unique_ptr<FourToneImageDitherer> twoBitDitherer;
  std::unique_ptr<Atkinson1BitDitherer> oneBitDitherer;
  if (mode == ImageRenderMode::TwoBit) {
    twoBitDitherer.reset(new (std::nothrow) FourToneImageDitherer(outputWidth));
    if (!twoBitDitherer || !twoBitDitherer->ok()) {
      stbi_image_free(decoded);
      return false;
    }
    output.twoBitDitherer = twoBitDitherer.get();
  } else {
    oneBitDitherer.reset(new (std::nothrow) Atkinson1BitDitherer(outputWidth));
    if (!oneBitDitherer) {
      stbi_image_free(decoded);
      return false;
    }
    output.oneBitDitherer = oneBitDitherer.get();
  }
  std::unique_ptr<uint8_t[]> packedOneBitRow;
  if (mode == ImageRenderMode::OneBit) {
    packedOneBitRow.reset(new (std::nothrow) uint8_t[(static_cast<size_t>(outputWidth) + 7u) / 8u]);
    if (!packedOneBitRow) {
      stbi_image_free(decoded);
      return false;
    }
    output.packedOneBitRow = packedOneBitRow.get();
  }

  if (capture && mode == ImageRenderMode::TwoBit) {
    const size_t pixels = static_cast<size_t>(outputWidth) * outputHeight;
    const size_t needed = (pixels + 3) / 4;
    if (needed > 0 && needed <= capture->capacity) {
      capture->width = outputWidth;
      capture->height = outputHeight;
      capture->drawOffsetX = output.drawX;
      capture->drawOffsetY = output.drawY;
      capture->captured = true;
      memset(capture->values, 0, needed);
    } else {
      output.capture = nullptr;
    }
  }
  if (capture && capture->gray16Values) {
    const size_t pixels = static_cast<size_t>(outputWidth) * outputHeight;
    const size_t needed = (pixels + 1u) / 2u;
    if (needed > 0 && needed <= capture->gray16Capacity) {
      capture->width = outputWidth;
      capture->height = outputHeight;
      capture->drawOffsetX = output.drawX;
      capture->drawOffsetY = output.drawY;
      capture->gray16Captured = true;
      memset(capture->gray16Values, 0, needed);
    } else {
      output.capture = nullptr;
    }
  }

  const bool horizontalUpscale = outputWidth > cropWidth;
  const bool verticalUpscale = outputHeight > cropHeight;
  const uint32_t scaleX_fp =
      static_cast<uint32_t>((static_cast<uint64_t>(cropWidth) << 16) / static_cast<uint32_t>(outputWidth));
  const uint32_t scaleY_fp =
      static_cast<uint32_t>((static_cast<uint64_t>(cropHeight) << 16) / static_cast<uint32_t>(outputHeight));

  std::unique_ptr<uint8_t[]> tempRow(new (std::nothrow) uint8_t[outputWidth]);
  std::unique_ptr<uint8_t[]> cachedRow0(new (std::nothrow) uint8_t[outputWidth]);
  std::unique_ptr<uint8_t[]> cachedRow1(new (std::nothrow) uint8_t[outputWidth]);
  std::unique_ptr<uint8_t[]> outputRow(new (std::nothrow) uint8_t[outputWidth]);
  std::unique_ptr<uint32_t[]> rowAccum(new (std::nothrow) uint32_t[outputWidth]);
  if (!tempRow || !cachedRow0 || !cachedRow1 || !outputRow || !rowAccum) {
    stbi_image_free(decoded);
    return false;
  }

  auto scaleRowX = [&](const uint8_t* srcRow, uint8_t* outRow) {
    for (int ox = 0; ox < outputWidth; ox++) {
      if (horizontalUpscale) {
        const uint32_t srcFp = static_cast<uint32_t>(static_cast<uint64_t>(ox) * scaleX_fp);
        const int sx0 = std::min(static_cast<int>(srcFp >> 16), cropWidth - 1);
        const int sx1 = std::min(sx0 + 1, cropWidth - 1);
        const uint32_t frac = srcFp & 0xFFFFu;
        outRow[ox] = static_cast<uint8_t>((srcRow[sx0] * (0x10000u - frac) + srcRow[sx1] * frac) >> 16);
      } else {
        int sxStart = static_cast<int>((static_cast<uint64_t>(ox) * scaleX_fp) >> 16);
        int sxEnd = static_cast<int>((static_cast<uint64_t>(ox + 1) * scaleX_fp) >> 16);
        sxStart = std::max(0, std::min(cropWidth - 1, sxStart));
        sxEnd = std::max(sxStart + 1, std::min(cropWidth, sxEnd));
        uint32_t sum = 0;
        for (int sx = sxStart; sx < sxEnd; sx++) sum += srcRow[sx];
        outRow[ox] = static_cast<uint8_t>(sum / static_cast<uint32_t>(sxEnd - sxStart));
      }
    }
  };

  int cachedIndex0 = -1;
  int cachedIndex1 = -1;
  auto horizontallyScaledRow = [&](const int srcY) -> uint8_t* {
    if (srcY == cachedIndex0) return cachedRow0.get();
    if (srcY == cachedIndex1) return cachedRow1.get();
    const uint8_t* sourceRow = decoded + static_cast<size_t>(cropY + srcY) * sourceWidth + cropX;
    uint8_t* slot = cachedIndex1 <= cachedIndex0 ? cachedRow1.get() : cachedRow0.get();
    scaleRowX(sourceRow, slot);
    if (slot == cachedRow1.get()) {
      cachedIndex1 = srcY;
    } else {
      cachedIndex0 = srcY;
    }
    return slot;
  };

  bool ok = true;
  for (int oy = 0; oy < outputHeight && ok; ++oy) {
    if ((oy & 15) == 0) {
      esp_task_wdt_reset();
      yield();
    }
    if (verticalUpscale) {
      const uint32_t srcFp = static_cast<uint32_t>(static_cast<uint64_t>(oy) * scaleY_fp);
      const int sy0 = std::min(static_cast<int>(srcFp >> 16), cropHeight - 1);
      const int sy1 = std::min(sy0 + 1, cropHeight - 1);
      const uint32_t frac = srcFp & 0xFFFFu;
      const uint8_t* row0 = horizontallyScaledRow(sy0);
      const uint8_t* row1 = horizontallyScaledRow(sy1);
      if (frac == 0) {
        memcpy(outputRow.get(), row0, static_cast<size_t>(outputWidth));
      } else {
        for (int ox = 0; ox < outputWidth; ox++) {
          outputRow[ox] = static_cast<uint8_t>((row0[ox] * (0x10000u - frac) + row1[ox] * frac) >> 16);
        }
      }
    } else {
      int syStart = static_cast<int>((static_cast<uint64_t>(oy) * scaleY_fp) >> 16);
      int syEnd = static_cast<int>((static_cast<uint64_t>(oy + 1) * scaleY_fp) >> 16);
      syStart = std::max(0, std::min(cropHeight - 1, syStart));
      syEnd = std::max(syStart + 1, std::min(cropHeight, syEnd));
      std::fill(rowAccum.get(), rowAccum.get() + outputWidth, 0u);
      for (int sy = syStart; sy < syEnd; sy++) {
        const uint8_t* sourceRow = decoded + static_cast<size_t>(cropY + sy) * sourceWidth + cropX;
        scaleRowX(sourceRow, tempRow.get());
        for (int ox = 0; ox < outputWidth; ox++) rowAccum[ox] += tempRow[ox];
      }
      const uint32_t count = static_cast<uint32_t>(syEnd - syStart);
      for (int ox = 0; ox < outputWidth; ox++) {
        outputRow[ox] = static_cast<uint8_t>(rowAccum[ox] / count);
      }
    }
    ok = ProgressiveRenderOutput::emit(&output, static_cast<uint16_t>(oy), outputRow.get(),
                                       static_cast<uint16_t>(outputWidth));
  }
  stbi_image_free(decoded);
  return ok;
}

bool renderProgressiveJpegDc(FsFile& file, GfxRenderer* renderer, int x, int y, int targetWidth, int targetHeight,
                             bool cropToFill, ImageRenderMode mode, bool quality, JpegLevelCapture* capture,
                             ProgressiveRowCallback rowCallback = nullptr, void* rowCallbackContext = nullptr,
                             const float cropAnchorX = 0.5f, const float cropAnchorY = 0.5f,
                             const bool fastQuality = false) {
  file.seek(0);
  ProgressiveJpeg jpeg{file};
  auto readBytes = [&](uint8_t* destination, const uint32_t count) {
    for (uint32_t i = 0; i < count; ++i) {
      const int value = jpeg.rawByte();
      if (value < 0) return false;
      destination[i] = static_cast<uint8_t>(value);
    }
    return true;
  };

  uint8_t soi[2];
  if (!readBytes(soi, 2) || soi[0] != 0xFF || soi[1] != 0xD8) return false;

  auto huffmanTables = std::unique_ptr<ProgressiveHuffman[]>(new (std::nothrow) ProgressiveHuffman[4]);
  if (!huffmanTables) return false;
  uint16_t width = 0;
  uint16_t height = 0;
  uint16_t restartInterval = 0;
  uint16_t dcQuant[4] = {1, 1, 1, 1};
  struct Component {
    uint8_t id = 0;
    uint8_t horizontal = 1;
    uint8_t vertical = 1;
    uint8_t quantTable = 0;
    uint8_t dcTable = 0;
  } components[4];
  uint8_t componentCount = 0;
  uint8_t scanComponents[4] = {};
  uint8_t scanCount = 0;
  uint8_t successiveLow = 0;

  for (;;) {
    int marker = jpeg.rawByte();
    while (marker == 0xFF) marker = jpeg.rawByte();
    if (marker < 0) return false;
    if (marker == 0xD8 || (marker >= 0xD0 && marker <= 0xD7) || marker == 0x01) continue;

    uint8_t lengthBytes[2];
    if (!readBytes(lengthBytes, 2)) return false;
    uint32_t segmentLength = (static_cast<uint32_t>(lengthBytes[0]) << 8) | lengthBytes[1];
    if (segmentLength < 2) return false;
    segmentLength -= 2;

    if (marker == 0xDB) {
      while (segmentLength > 0) {
        uint8_t tableInfo;
        if (!readBytes(&tableInfo, 1)) return false;
        const uint8_t precision = tableInfo >> 4;
        const uint8_t tableIndex = tableInfo & 0x0F;
        const uint32_t tableBytes = precision ? 128 : 64;
        if (tableIndex > 3 || segmentLength < tableBytes + 1) return false;
        uint8_t first[2] = {};
        if (!readBytes(first, precision ? 2 : 1)) return false;
        dcQuant[tableIndex] = precision ? static_cast<uint16_t>((first[0] << 8) | first[1]) : first[0];
        for (uint32_t i = precision ? 2u : 1u; i < tableBytes; ++i) {
          uint8_t ignored;
          if (!readBytes(&ignored, 1)) return false;
        }
        segmentLength -= tableBytes + 1;
      }
    } else if (marker == 0xC4) {
      while (segmentLength > 0) {
        uint8_t tableInfo;
        uint8_t counts[16];
        if (!readBytes(&tableInfo, 1) || !readBytes(counts, sizeof(counts))) return false;
        uint32_t symbolCount = 0;
        for (uint8_t count : counts) symbolCount += count;
        if (symbolCount > 256 || segmentLength < 17 + symbolCount) return false;
        if ((tableInfo >> 4) == 0 && (tableInfo & 0x0F) < 4) {
          ProgressiveHuffman& table = huffmanTables[tableInfo & 0x0F];
          for (int i = 0; i < 16; ++i) table.counts[i + 1] = counts[i];
          if (!readBytes(table.symbols, symbolCount)) return false;
          buildProgressiveHuffman(table);
        } else {
          for (uint32_t i = 0; i < symbolCount; ++i) {
            uint8_t ignored;
            if (!readBytes(&ignored, 1)) return false;
          }
        }
        segmentLength -= 17 + symbolCount;
      }
    } else if (marker == 0xC2) {
      uint8_t sof[6];
      if (!readBytes(sof, sizeof(sof))) return false;
      height = static_cast<uint16_t>((sof[1] << 8) | sof[2]);
      width = static_cast<uint16_t>((sof[3] << 8) | sof[4]);
      componentCount = sof[5];
      if (componentCount == 0 || componentCount > 4 || segmentLength != 6u + componentCount * 3u) return false;
      for (uint8_t i = 0; i < componentCount; ++i) {
        uint8_t component[3];
        if (!readBytes(component, sizeof(component))) return false;
        components[i].id = component[0];
        components[i].horizontal = component[1] >> 4;
        components[i].vertical = component[1] & 0x0F;
        components[i].quantTable = component[2] & 3;
        if (components[i].horizontal == 0 || components[i].vertical == 0) return false;
      }
    } else if (marker == 0xDD) {
      uint8_t restart[2];
      if (segmentLength != 2 || !readBytes(restart, sizeof(restart))) return false;
      restartInterval = static_cast<uint16_t>((restart[0] << 8) | restart[1]);
    } else if (marker == 0xDA) {
      uint8_t count;
      if (!readBytes(&count, 1) || count == 0 || count > 4 || segmentLength != 1u + count * 2u + 3u) return false;
      scanCount = count;
      for (uint8_t i = 0; i < count; ++i) {
        uint8_t scan[2];
        if (!readBytes(scan, sizeof(scan))) return false;
        uint8_t componentIndex = 0xFF;
        for (uint8_t c = 0; c < componentCount; ++c) {
          if (components[c].id == scan[0]) componentIndex = c;
        }
        if (componentIndex == 0xFF) return false;
        components[componentIndex].dcTable = scan[1] >> 4;
        scanComponents[i] = componentIndex;
      }
      uint8_t progressiveParams[3];
      if (!readBytes(progressiveParams, sizeof(progressiveParams))) return false;
      if (progressiveParams[0] != 0 || progressiveParams[1] != 0 || (progressiveParams[2] >> 4) != 0) return false;
      successiveLow = progressiveParams[2] & 0x0F;
      break;
    } else if (marker == 0xC0 || marker == 0xC1) {
      return false;
    } else {
      for (uint32_t i = 0; i < segmentLength; ++i) {
        uint8_t ignored;
        if (!readBytes(&ignored, 1)) return false;
      }
    }
  }

  if (width == 0 || height == 0 || componentCount == 0) return false;
  uint8_t maxHorizontal = 1;
  uint8_t maxVertical = 1;
  for (uint8_t i = 0; i < componentCount; ++i) {
    maxHorizontal = std::max(maxHorizontal, components[i].horizontal);
    maxVertical = std::max(maxVertical, components[i].vertical);
  }
  const Component& luma = components[0];
  if (luma.horizontal != maxHorizontal || luma.vertical != maxVertical) return false;
  const bool interleaved = scanCount > 1;
  if (!interleaved && scanComponents[0] != 0) return false;

  const uint16_t blocksWidth = static_cast<uint16_t>((width + 7) / 8);
  const uint16_t blocksHeight = static_cast<uint16_t>((height + 7) / 8);
  const uint16_t mcusX = static_cast<uint16_t>((width + 8 * maxHorizontal - 1) / (8 * maxHorizontal));
  const uint16_t mcusY = static_cast<uint16_t>((height + 8 * maxVertical - 1) / (8 * maxVertical));
  const uint16_t paddedBlocksWidth = interleaved ? static_cast<uint16_t>(mcusX * luma.horizontal) : blocksWidth;

  int outWidth = width;
  int outHeight = height;
  int cropSourceX = 0;
  int cropSourceY = 0;
  int cropSourceWidth = width;
  int cropSourceHeight = height;
  const float sx = static_cast<float>(targetWidth) / static_cast<float>(width);
  const float sy = static_cast<float>(targetHeight) / static_cast<float>(height);
  if (cropToFill) {
    const float scale = std::max(sx, sy);
    cropSourceWidth = std::max(1, static_cast<int>(targetWidth / scale));
    cropSourceHeight = std::max(1, static_cast<int>(targetHeight / scale));
    const float anchorX = std::max(0.0f, std::min(1.0f, cropAnchorX));
    const float anchorY = std::max(0.0f, std::min(1.0f, cropAnchorY));
    cropSourceX = std::max(0, static_cast<int>((static_cast<int>(width) - cropSourceWidth) * anchorX));
    cropSourceY = std::max(0, static_cast<int>((static_cast<int>(height) - cropSourceHeight) * anchorY));
    outWidth = targetWidth;
    outHeight = targetHeight;
  } else {
    const float scale = std::min(sx, sy);
    outWidth = std::max(1, static_cast<int>(std::lround(width * scale)));
    outHeight = std::max(1, static_cast<int>(std::lround(height * scale)));
  }

  const int blockOffsetX = std::min<int>(blocksWidth - 1, cropSourceX / 8);
  const int blockOffsetY = std::min<int>(blocksHeight - 1, cropSourceY / 8);
  const int blockEndX = std::min<int>(blocksWidth, (cropSourceX + cropSourceWidth + 7) / 8);
  const int blockEndY = std::min<int>(blocksHeight, (cropSourceY + cropSourceHeight + 7) / 8);
  const int sourceBlockWidth = std::max(1, blockEndX - blockOffsetX);
  const int sourceBlockHeight = std::max(1, blockEndY - blockOffsetY);
  const int drawX = x + (targetWidth - outWidth) / 2;
  const int drawY = y + (targetHeight - outHeight) / 2;

  std::unique_ptr<ProgressiveRenderOutput> output;
  std::unique_ptr<FourToneImageDitherer> twoBitDitherer;
  std::unique_ptr<Atkinson1BitDitherer> oneBitDitherer;
  std::unique_ptr<uint8_t[]> packedOneBitRow;
  if (!rowCallback) {
    if (!renderer) return false;
    output.reset(new (std::nothrow) ProgressiveRenderOutput{*renderer, drawX, drawY, mode, quality, fastQuality,
                                                             nullptr, nullptr, capture, nullptr});
    if (!output) return false;
    if (mode == ImageRenderMode::TwoBit) {
      twoBitDitherer.reset(new (std::nothrow) FourToneImageDitherer(outWidth));
      if (!twoBitDitherer || !twoBitDitherer->ok()) return false;
      output->twoBitDitherer = twoBitDitherer.get();
    } else {
      oneBitDitherer.reset(new (std::nothrow) Atkinson1BitDitherer(outWidth));
      if (!oneBitDitherer) return false;
      output->oneBitDitherer = oneBitDitherer.get();
    }
    if (mode == ImageRenderMode::OneBit) {
      packedOneBitRow.reset(new (std::nothrow) uint8_t[(static_cast<size_t>(outWidth) + 7u) / 8u]);
      if (!packedOneBitRow) return false;
      output->packedOneBitRow = packedOneBitRow.get();
    }
  }

  if (!rowCallback && capture && mode == ImageRenderMode::TwoBit) {
    const size_t pixels = static_cast<size_t>(outWidth) * outHeight;
    const size_t needed = (pixels + 3) / 4;
    if (needed > 0 && needed <= capture->capacity) {
      capture->width = outWidth;
      capture->height = outHeight;
      capture->drawOffsetX = drawX;
      capture->drawOffsetY = drawY;
      capture->captured = true;
      memset(capture->values, 0, needed);
    } else {
      output->capture = nullptr;
    }
  }

  ProgressiveResampler resampler;
  resampler.sourceWidth = static_cast<uint16_t>(sourceBlockWidth);
  resampler.sourceHeight = static_cast<uint16_t>(sourceBlockHeight);
  resampler.outputWidth = static_cast<uint16_t>(outWidth);
  resampler.outputHeight = static_cast<uint16_t>(outHeight);
  resampler.previousRow = new (std::nothrow) uint8_t[outWidth];
  resampler.currentRow = new (std::nothrow) uint8_t[outWidth];
  resampler.outputRow = new (std::nothrow) uint8_t[outWidth];
  auto freeResamplerRows = [&] {
    delete[] resampler.previousRow;
    delete[] resampler.currentRow;
    delete[] resampler.outputRow;
    resampler.previousRow = nullptr;
    resampler.currentRow = nullptr;
    resampler.outputRow = nullptr;
  };
  if (!resampler.previousRow || !resampler.currentRow || !resampler.outputRow) {
    freeResamplerRows();
    return false;
  }
  resampler.callback = rowCallback ? rowCallback : ProgressiveRenderOutput::emit;
  resampler.callbackContext = rowCallback ? rowCallbackContext : output.get();
  std::unique_ptr<uint8_t[]> rowBuffer(new (std::nothrow) uint8_t[static_cast<size_t>(paddedBlocksWidth) * luma.vertical]);
  if (!rowBuffer) {
    freeResamplerRows();
    return false;
  }

  int32_t predictors[4] = {0, 0, 0, 0};
  uint32_t blocksSinceRestart = 0;
  const uint16_t lumaQuant = dcQuant[luma.quantTable];
  uint32_t emittedBlockRows = 0;
  const uint32_t rows = interleaved ? mcusY : blocksHeight;
  const uint32_t columns = interleaved ? mcusX : blocksWidth;
  bool decoded = true;
  for (uint32_t row = 0; row < rows && decoded; ++row) {
    memset(rowBuffer.get(), 128, static_cast<size_t>(paddedBlocksWidth) * luma.vertical);
    for (uint32_t column = 0; column < columns && decoded; ++column) {
      if (restartInterval != 0 && blocksSinceRestart == restartInterval) {
        jpeg.bitCount = 0;
        int marker = jpeg.pendingMarker;
        jpeg.pendingMarker = 0;
        if (marker == 0) {
          marker = jpeg.rawByte();
          while (marker == 0xFF) marker = jpeg.rawByte();
        }
        if (marker < 0xD0 || marker > 0xD7) {
          decoded = false;
          break;
        }
        predictors[0] = predictors[1] = predictors[2] = predictors[3] = 0;
        blocksSinceRestart = 0;
      }
      const uint8_t scanComponentCount = interleaved ? scanCount : 1;
      for (uint8_t scanIndex = 0; scanIndex < scanComponentCount && decoded; ++scanIndex) {
        const uint8_t componentIndex = scanComponents[scanIndex];
        const Component& component = components[componentIndex];
        if (!huffmanTables[component.dcTable].ready) {
          decoded = false;
          break;
        }
        const uint8_t horizontal = interleaved ? component.horizontal : 1;
        const uint8_t vertical = interleaved ? component.vertical : 1;
        for (uint8_t by = 0; by < vertical && decoded; ++by) {
          for (uint8_t bx = 0; bx < horizontal; ++bx) {
            const int category = jpeg.decodeHuffman(huffmanTables[component.dcTable]);
            if (category < 0 || category > 15) {
              decoded = false;
              break;
            }
            bool receiveOk = true;
            predictors[componentIndex] += jpeg.receiveExtend(category, receiveOk);
            if (!receiveOk) {
              decoded = false;
              break;
            }
            if (componentIndex == 0) {
              const int32_t dc = (predictors[componentIndex] << successiveLow) * static_cast<int32_t>(lumaQuant);
              const int gray = std::max(0, std::min(255, 128 + static_cast<int>(dc / 8)));
              const uint32_t pixelX = interleaved ? column * luma.horizontal + bx : column;
              const uint32_t pixelY = static_cast<uint32_t>(by) * paddedBlocksWidth;
              if (pixelX < paddedBlocksWidth && pixelY < static_cast<uint32_t>(paddedBlocksWidth) * luma.vertical) {
                rowBuffer[pixelY + pixelX] = static_cast<uint8_t>(gray);
              }
            }
          }
        }
      }
      ++blocksSinceRestart;
    }

    const uint8_t rowsHere = interleaved ? luma.vertical : 1;
    for (uint8_t by = 0; by < rowsHere && emittedBlockRows < blocksHeight && decoded; ++by) {
      if (emittedBlockRows >= static_cast<uint32_t>(blockOffsetY) &&
          emittedBlockRows < static_cast<uint32_t>(blockEndY)) {
        const uint8_t* sourceRow = rowBuffer.get() + static_cast<size_t>(by) * paddedBlocksWidth + blockOffsetX;
        if (!resampler.feed(sourceRow, emittedBlockRows - blockOffsetY)) decoded = false;
      }
      ++emittedBlockRows;
    }
  }
  if (decoded && !resampler.stopped) resampler.finish();
  freeResamplerRows();
  if (!decoded || jpeg.ioError) return false;
  return resampler.nextOutputRow == static_cast<uint32_t>(outHeight);
}

struct ProgressiveThumbnailOutput {
  uint8_t* pixels = nullptr;
  uint16_t width = 0;
  uint16_t height = 0;
};

bool emitProgressiveThumbnailRow(void* context, const uint16_t row, const uint8_t* pixels, const uint16_t width) {
  auto* output = static_cast<ProgressiveThumbnailOutput*>(context);
  if (!output || !output->pixels || row >= output->height || width != output->width) return false;
  uint8_t* destination = output->pixels + static_cast<size_t>(row) * output->width * 3u;
  for (uint16_t x = 0; x < width; ++x) {
    const uint8_t gray = pixels[x];
    destination[x * 3u] = gray;
    destination[x * 3u + 1] = gray;
    destination[x * 3u + 2] = gray;
  }
  return true;
}

Print* gProgressiveThumbnailOut = nullptr;
Print* gJpegDecThumbnailOut = nullptr;
uint32_t gJpegDecThumbnailBytesSinceService = 0;

void writeProgressiveThumbnailByte(unsigned char byte) {
  if (gProgressiveThumbnailOut) gProgressiveThumbnailOut->write(static_cast<uint8_t>(byte));
}

void writeJpegDecThumbnailByte(unsigned char byte) {
  if (!gJpegDecThumbnailOut) return;
  gJpegDecThumbnailOut->write(static_cast<uint8_t>(byte));
  if ((++gJpegDecThumbnailBytesSinceService & 0x1FFu) == 0) {
    esp_task_wdt_reset();
    vTaskDelay(pdMS_TO_TICKS(1));
  }
}

}

bool JpegRender::writeProgressiveThumbnailJpeg(FsFile& jpegFile, Print& jpegOut, const int targetMaxWidth,
                                               const int targetMaxHeight, uint8_t quality) {
  SdIoMutex::Lock ioLock; // Own the encoder's shared output callback through its last byte.
  if (!jpegFile || targetMaxWidth <= 0 || targetMaxHeight <= 0) return false;

  int sourceWidth = 0;
  int sourceHeight = 0;
  if (!getDimensions(jpegFile, &sourceWidth, &sourceHeight) || sourceWidth <= 0 || sourceHeight <= 0) return false;

  const float scaleX = static_cast<float>(targetMaxWidth) / static_cast<float>(sourceWidth);
  const float scaleY = static_cast<float>(targetMaxHeight) / static_cast<float>(sourceHeight);
  const float scale = std::min(1.0f, std::min(scaleX, scaleY));
  const int outputWidth = std::max(1, static_cast<int>(std::lround(sourceWidth * scale)));
  const int outputHeight = std::max(1, static_cast<int>(std::lround(sourceHeight * scale)));
  if (outputWidth > 65535 || outputHeight > 65535) return false;

  const size_t outputBytes = static_cast<size_t>(outputWidth) * static_cast<size_t>(outputHeight) * 3u;
  auto* thumbnail = static_cast<uint8_t*>(stbiTransientAlloc(outputBytes));
  if (!thumbnail) return false;

  ProgressiveThumbnailOutput output{thumbnail, static_cast<uint16_t>(outputWidth),
                                    static_cast<uint16_t>(outputHeight)};
  ProgressiveDecodeJob job;
  job.file = &jpegFile;
  const bool completed = decodeProgressivePixels(job);
  const int decodedWidth = job.width, decodedHeight = job.height;
  std::unique_ptr<uint8_t, decltype(&heap_caps_free)> pixels(job.pixels, heap_caps_free);
  bool decoded = completed && job.ok && pixels && decodedWidth == sourceWidth && decodedHeight == sourceHeight;
  std::unique_ptr<uint8_t[]> row0(new (std::nothrow) uint8_t[outputWidth]);
  std::unique_ptr<uint8_t[]> row1(new (std::nothrow) uint8_t[outputWidth]);
  std::unique_ptr<uint8_t[]> scaled(new (std::nothrow) uint8_t[outputWidth]);
  if (!row0 || !row1 || !scaled) decoded = false;
  ProgressiveResampler resampler;
  resampler.sourceWidth = sourceWidth;resampler.sourceHeight = sourceHeight;
  resampler.outputWidth = outputWidth;resampler.outputHeight = outputHeight;
  resampler.previousRow = row0.get();resampler.currentRow = row1.get();resampler.outputRow = scaled.get();
  resampler.callback = emitProgressiveThumbnailRow;resampler.callbackContext = &output;
  ImageServiceBudget service;
  for (int y = 0; y < decodedHeight && decoded; ++y) {
    service.service();
    decoded = resampler.feed(pixels.get() + static_cast<size_t>(y) * decodedWidth, y);
  }
  if (decoded) decoded = resampler.finish();
#if !FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)
  // Boards without sufficient PSRAM keep their existing last-resort preview.
  // Metalio and the verification simulator never store an enlarged DC cover.
  if (!decoded)
    decoded = renderProgressiveJpegDc(jpegFile, nullptr, 0, 0, targetMaxWidth, targetMaxHeight, false,
                                      ImageRenderMode::OneBit, false, nullptr, emitProgressiveThumbnailRow, &output);
#endif
  if (!decoded) {
    stbiTransientFree(thumbnail);
    return false;
  }

  quality = std::max<uint8_t>(1, std::min<uint8_t>(100, quality));
  gProgressiveThumbnailOut = &jpegOut;
  const bool encoded = TooJpeg::writeJpeg(writeProgressiveThumbnailByte, thumbnail,
                                          static_cast<unsigned short>(outputWidth),
                                          static_cast<unsigned short>(outputHeight), true, quality, true);
  gProgressiveThumbnailOut = nullptr;
  stbiTransientFree(thumbnail);
  return encoded;
}

bool JpegRender::writeJpegDecThumbnailJpeg(const uint8_t* jpegBytes, const size_t jpegSize, Print& jpegOut,
                                           const int targetMaxWidth, const int targetMaxHeight, uint8_t quality) {
  constexpr size_t kMaxSourceBytes = 4u * 1024u * 1024u;
  constexpr size_t kMaxDecodedPixels = 4u * 1024u * 1024u;
  if (!jpegBytes || jpegSize == 0 || jpegSize > kMaxSourceBytes || targetMaxWidth <= 0 || targetMaxHeight <= 0) {
    return false;
  }

  const uint32_t start = millis();
  void* decoderStorage = heap_caps_malloc(sizeof(JPEGDEC), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!decoderStorage) return false;
  auto* jpeg = new (decoderStorage) JPEGDEC();
  bool decoderOpened = false;
  const auto cleanupDecoder = [&] {
    if (decoderOpened) jpeg->close();
    jpeg->~JPEGDEC();
    heap_caps_free(decoderStorage);
  };

  if (jpeg->openRAM(const_cast<uint8_t*>(jpegBytes), static_cast<int>(jpegSize), jpegDecDraw) == 0) {
    cleanupDecoder();
    return false;
  }
  decoderOpened = true;
  const uint32_t openMs = millis() - start;
  const int sourceWidth = jpeg->getWidth();
  const int sourceHeight = jpeg->getHeight();
  if (sourceWidth <= 0 || sourceHeight <= 0) {
    cleanupDecoder();
    return false;
  }

  const float fitScale = std::min(1.0f, std::min(static_cast<float>(targetMaxWidth) / sourceWidth,
                                                  static_cast<float>(targetMaxHeight) / sourceHeight));
  const int outputWidth = std::max(1, static_cast<int>(std::lround(sourceWidth * fitScale)));
  const int outputHeight = std::max(1, static_cast<int>(std::lround(sourceHeight * fitScale)));
  int decodeScale = 1;
  int decodeOptions = 0;
  if (sourceWidth >= outputWidth * 8 && sourceHeight >= outputHeight * 8) {
    decodeScale = 8;
    decodeOptions = JPEG_SCALE_EIGHTH;
  } else if (sourceWidth >= outputWidth * 4 && sourceHeight >= outputHeight * 4) {
    decodeScale = 4;
    decodeOptions = JPEG_SCALE_QUARTER;
  } else if (sourceWidth >= outputWidth * 2 && sourceHeight >= outputHeight * 2) {
    decodeScale = 2;
    decodeOptions = JPEG_SCALE_HALF;
  }
  const int decodedWidth = (sourceWidth + decodeScale - 1) / decodeScale;
  const int decodedHeight = (sourceHeight + decodeScale - 1) / decodeScale;
  const size_t decodedPixels = static_cast<size_t>(decodedWidth) * static_cast<size_t>(decodedHeight);
  if (decodedPixels == 0 || decodedPixels > kMaxDecodedPixels) {
    cleanupDecoder();
    return false;
  }

  auto* decoded = static_cast<uint8_t*>(heap_caps_malloc(decodedPixels, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!decoded) {
    cleanupDecoder();
    return false;
  }
  JpegDecRenderContext context{decoded, decodedWidth, decodedHeight};
  jpeg->setPixelType(EIGHT_BIT_GRAYSCALE);
  jpeg->setUserPointer(&context);
  const uint32_t decodeStart = millis();
  const bool decodedOk = jpeg->decode(0, 0, decodeOptions) != 0;
  const uint32_t decodeMs = millis() - decodeStart;
  const int error = jpeg->getLastError();
  cleanupDecoder();
  if (!decodedOk) {
    INX_SERIAL.printf("[%lu] [JPEGDEC-THUMB-SPEED] decode-failed decode=%lums error=%d source=%dx%d\n", millis(),
                      static_cast<unsigned long>(decodeMs), error, sourceWidth, sourceHeight);
    heap_caps_free(decoded);
    return false;
  }

  auto* output = static_cast<uint8_t*>(heap_caps_malloc(static_cast<size_t>(outputWidth) * outputHeight,
                                                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!output) {
    heap_caps_free(decoded);
    return false;
  }
  const uint32_t scaleX = (static_cast<uint32_t>(decodedWidth) << 16) / static_cast<uint32_t>(outputWidth);
  const uint32_t scaleY = (static_cast<uint32_t>(decodedHeight) << 16) / static_cast<uint32_t>(outputHeight);
  for (int y = 0; y < outputHeight; ++y) {
    const uint32_t sourceY = static_cast<uint32_t>(y) * scaleY;
    const int y0 = std::min(decodedHeight - 1, static_cast<int>(sourceY >> 16));
    const int y1 = std::min(decodedHeight - 1, y0 + 1);
    const uint32_t fy = sourceY & 0xFFFFu;
    for (int x = 0; x < outputWidth; ++x) {
      const uint32_t sourceX = static_cast<uint32_t>(x) * scaleX;
      const int x0 = std::min(decodedWidth - 1, static_cast<int>(sourceX >> 16));
      const int x1 = std::min(decodedWidth - 1, x0 + 1);
      const uint32_t fx = sourceX & 0xFFFFu;
      const uint8_t p00 = decoded[static_cast<size_t>(y0) * decodedWidth + x0];
      const uint8_t p01 = decoded[static_cast<size_t>(y0) * decodedWidth + x1];
      const uint8_t p10 = decoded[static_cast<size_t>(y1) * decodedWidth + x0];
      const uint8_t p11 = decoded[static_cast<size_t>(y1) * decodedWidth + x1];
      const uint32_t top = p00 * (0x10000u - fx) + p01 * fx;
      const uint32_t bottom = p10 * (0x10000u - fx) + p11 * fx;
      const uint64_t blended = static_cast<uint64_t>(top) * (0x10000u - fy) +
                                static_cast<uint64_t>(bottom) * fy;
      output[static_cast<size_t>(y) * outputWidth + x] = static_cast<uint8_t>(blended >> 32);
    }
  }

  const uint32_t encodeStart = millis();
  quality = std::max<uint8_t>(1, std::min<uint8_t>(100, quality));
  gJpegDecThumbnailBytesSinceService = 0;
  gJpegDecThumbnailOut = &jpegOut;
  const bool encoded = TooJpeg::writeJpeg(writeJpegDecThumbnailByte, output, static_cast<unsigned short>(outputWidth),
                                          static_cast<unsigned short>(outputHeight), false, quality, false);
  gJpegDecThumbnailOut = nullptr;
  const uint32_t encodeMs = millis() - encodeStart;
  INX_SERIAL.printf("[%lu] [JPEGDEC-THUMB-SPEED] source=ram bytes=%lu open=%lums decode=%lums encode=%lums total=%lums "
                    "source=%dx%d decoded=%dx%d output=%dx%d scale=%d ok=%d\n",
                    millis(), static_cast<unsigned long>(jpegSize), static_cast<unsigned long>(openMs),
                    static_cast<unsigned long>(decodeMs), static_cast<unsigned long>(encodeMs),
                    static_cast<unsigned long>(millis() - start), sourceWidth, sourceHeight, decodedWidth,
                    decodedHeight, outputWidth, outputHeight, decodeScale, encoded ? 1 : 0);
  heap_caps_free(output);
  heap_caps_free(decoded);
  return encoded;
}

bool JpegRender::writeJpegDecThumbnailJpeg(FsFile& jpegFile, Print& jpegOut, const int targetMaxWidth,
                                           const int targetMaxHeight, const uint8_t quality) {
  constexpr size_t kMaxSourceBytes = 4u * 1024u * 1024u;
  if (!jpegFile || jpegFile.size() == 0 || static_cast<size_t>(jpegFile.size()) > kMaxSourceBytes) return false;
  const size_t size = static_cast<size_t>(jpegFile.size());
  auto* bytes = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!bytes) return false;
  jpegFile.seek(0);
  size_t loaded = 0;
  while (loaded < size) {
    const size_t count = jpegFile.read(bytes + loaded, size - loaded);
    if (count == 0) break;
    loaded += count;
  }
  const bool ok = loaded == size && writeJpegDecThumbnailJpeg(bytes, size, jpegOut, targetMaxWidth, targetMaxHeight,
                                                              quality);
  heap_caps_free(bytes);
  jpegFile.seek(0);
  return ok;
}

bool JpegRender::render(FsFile& jpegFile, int x, int y, int targetWidth, int targetHeight, bool cropToFill,
                        const ImageRenderMode mode, const bool quality, JpegLevelCapture* capture,
                        const float cropAnchorX, const float cropAnchorY, const bool fastQuality) const {
  const uint32_t tRenderStart = millis();
  if (!jpegFile || targetWidth <= 0 || targetHeight <= 0) {
    return false;
  }
  int sourceWidth = 0;
  int sourceHeight = 0;
  bool progressive = false;
  const bool haveHeader = scanJpegHeader(jpegFile, &sourceWidth, &sourceHeight, &progressive);
  if (progressive) {
    // A DC-only preview has one sample per 8x8 block. Even a 2x reduction
    // needs the AC coefficients; scaling that preview up destroys fine lines.
    const bool usedFull = renderProgressiveJpegFull(jpegFile, renderer_, x, y, targetWidth, targetHeight, cropToFill,
                                                    mode, quality, capture, cropAnchorX, cropAnchorY, fastQuality);
    bool ok = usedFull;
    bool allowPreviewFallback = targetWidth <= (sourceWidth + 7) / 8 && targetHeight <= (sourceHeight + 7) / 8;
#if !FREEINK_DEVICE_METALIO_EINK4_PLUS && !defined(SIMULATOR)
    allowPreviewFallback = true; // Preserve the last-resort path on memory-limited boards.
#endif
    if (!ok && allowPreviewFallback) {
      ok = renderProgressiveJpegDc(jpegFile, &renderer_, x, y, targetWidth, targetHeight, cropToFill, mode, quality,
                                   capture, nullptr, nullptr, cropAnchorX, cropAnchorY, fastQuality);
    }
    EPUB_PERF_LOG("[%lu] [IMG-TIMING] progressive JPEG render=%lums ok=%d full=%d\n", millis(),
                  static_cast<unsigned long>(millis() - tRenderStart), ok ? 1 : 0, usedFull ? 1 : 0);
    return ok;
  }
  const bool haveHeaderDimensions = haveHeader && sourceWidth > 0 && sourceHeight > 0;
  const uint32_t tAfterHeaderScan = millis();
  if (renderWithJpegDecDirect(jpegFile, renderer_, x, y, targetWidth, targetHeight, cropToFill, mode, quality,
                              capture, cropAnchorX, cropAnchorY, fastQuality, nullptr)) {
    return true;
  }
  if (renderWithJpegDec(jpegFile, renderer_, x, y, targetWidth, targetHeight, cropToFill, mode, quality, capture,
                        cropAnchorX, cropAnchorY, fastQuality)) {
    return true;
  }
  jpegFile.seek(0);
  constexpr size_t kJpegDecodeBufferSize = 16 * 1024;


  constexpr int kPicoJpegReduceFactor = 8;
  const bool useReducedDecoder = haveHeaderDimensions &&
                                 sourceWidth >= targetWidth * kPicoJpegReduceFactor &&
                                 sourceHeight >= targetHeight * kPicoJpegReduceFactor;
  const unsigned char decoderReduce = useReducedDecoder ? 1 : 0;
  std::unique_ptr<uint8_t, decltype(&freeJpegIoBuffer)> readBuffer(allocateJpegIoBuffer(kJpegDecodeBufferSize),
                                                                    freeJpegIoBuffer);
  if (!readBuffer) {
    return false;
  }
  JpegReadContext context = {jpegFile, readBuffer.get(), kJpegDecodeBufferSize, 0, 0};
  pjpeg_image_info_t imageInfo;
  PicoJpegDecodeGuard picoJpegGuard;
  if (pjpeg_decode_init(&imageInfo, jpegReadCallback, &context, decoderReduce) != 0) {
    return false;
  }
  const uint32_t tAfterInit = millis();

  if (!haveHeaderDimensions) {
    sourceWidth = imageInfo.m_width;
    sourceHeight = imageInfo.m_height;
  }

  const int decodedMcuWidth = useReducedDecoder ? std::max(1, imageInfo.m_MCUWidth / kPicoJpegReduceFactor)
                                                : imageInfo.m_MCUWidth;
  const int decodedMcuHeight = useReducedDecoder ? std::max(1, imageInfo.m_MCUHeight / kPicoJpegReduceFactor)
                                                 : imageInfo.m_MCUHeight;
  const int decodedWidth = useReducedDecoder ? imageInfo.m_MCUSPerRow * decodedMcuWidth : imageInfo.m_width;
  const int decodedHeight = useReducedDecoder ? imageInfo.m_MCUSPerCol * decodedMcuHeight : imageInfo.m_height;

  int outWidth = sourceWidth;
  int outHeight = sourceHeight;
  uint32_t scaleX_fp = 65536;
  uint32_t scaleY_fp = 65536;
  int srcOffsetX = 0;
  int srcOffsetY = 0;
  int cropSrcWidth = decodedWidth;
  int cropSrcHeight = decodedHeight;

  {
    const float sx = static_cast<float>(targetWidth) / static_cast<float>(sourceWidth);
    const float sy = static_cast<float>(targetHeight) / static_cast<float>(sourceHeight);
    if (cropToFill) {
      const float scale = std::max(sx, sy);
      const int fullCropWidth = std::max(1, static_cast<int>(targetWidth / scale));
      const int fullCropHeight = std::max(1, static_cast<int>(targetHeight / scale));
      const float anchorX = std::max(0.0f, std::min(1.0f, cropAnchorX));
      const float anchorY = std::max(0.0f, std::min(1.0f, cropAnchorY));
      if (useReducedDecoder) {
        cropSrcWidth = std::max(1, (fullCropWidth + kPicoJpegReduceFactor - 1) / kPicoJpegReduceFactor);
        cropSrcHeight = std::max(1, (fullCropHeight + kPicoJpegReduceFactor - 1) / kPicoJpegReduceFactor);
        srcOffsetX = std::max(0, static_cast<int>((decodedWidth - cropSrcWidth) * anchorX));
        srcOffsetY = std::max(0, static_cast<int>((decodedHeight - cropSrcHeight) * anchorY));
      } else {
        cropSrcWidth = fullCropWidth;
        cropSrcHeight = fullCropHeight;
        srcOffsetX = std::max(0, static_cast<int>((sourceWidth - cropSrcWidth) * anchorX));
        srcOffsetY = std::max(0, static_cast<int>((sourceHeight - cropSrcHeight) * anchorY));
      }
      outWidth = targetWidth;
      outHeight = targetHeight;
    } else {
      float scale = std::min(sx, sy);
      outWidth = std::max(1, static_cast<int>(std::lround(sourceWidth * scale)));
      outHeight = std::max(1, static_cast<int>(std::lround(sourceHeight * scale)));
    }
    scaleX_fp = static_cast<uint32_t>((static_cast<uint64_t>(cropSrcWidth) << 16) / static_cast<uint32_t>(outWidth));
    scaleY_fp = static_cast<uint32_t>((static_cast<uint64_t>(cropSrcHeight) << 16) / static_cast<uint32_t>(outHeight));
  }

  const int drawOffsetX = x + (targetWidth - outWidth) / 2;
  const int drawOffsetY = y + (targetHeight - outHeight) / 2;
  const int srcYEnd = srcOffsetY + cropSrcHeight;
  const bool verticalUpscale = outHeight > cropSrcHeight;
  const bool horizontalUpscale = outWidth > cropSrcWidth;

  const bool captureRequested = capture != nullptr &&
                                (mode == ImageRenderMode::TwoBit || capture->gray16Values != nullptr);
  if (captureRequested) {
    const size_t pixelCount = static_cast<size_t>(outWidth) * static_cast<size_t>(outHeight);
    const bool gray16 = capture->gray16Values != nullptr;
    const size_t needed = gray16 ? (pixelCount + 1u) / 2u : (pixelCount + 3u) / 4u;
    const size_t capacity = gray16 ? capture->gray16Capacity : capture->capacity;
    if (needed > 0 && needed <= capacity) {
      capture->width = outWidth;
      capture->height = outHeight;
      capture->drawOffsetX = drawOffsetX;
      capture->drawOffsetY = drawOffsetY;
      if (gray16) {
        capture->gray16Captured = true;
        memset(capture->gray16Values, 0, needed);
      } else {
        capture->captured = true;
        memset(capture->values, 0, needed);
      }
    } else {
      capture = nullptr;
    }
  } else {
    capture = nullptr;
  }

  uint8_t* mcuRowBuffer = static_cast<uint8_t*>(malloc(static_cast<size_t>(decodedWidth) * decodedMcuHeight));
  uint8_t* scaledRow = static_cast<uint8_t*>(malloc(static_cast<size_t>(outWidth)));
  uint8_t* prevScaledRow = verticalUpscale ? static_cast<uint8_t*>(malloc(static_cast<size_t>(outWidth))) : nullptr;
  uint8_t* blendedRow = verticalUpscale ? static_cast<uint8_t*>(malloc(static_cast<size_t>(outWidth))) : nullptr;
  uint32_t* rowAccum = new (std::nothrow) uint32_t[outWidth]();
  uint16_t* rowCount = new (std::nothrow) uint16_t[outWidth]();
  FourToneImageDitherer* twoBitDitherer = nullptr;
  Atkinson1BitDitherer* oneBitDitherer = nullptr;
  std::unique_ptr<uint8_t[]> packedOneBitRow;
  std::unique_ptr<uint8_t[]> packedTwoBitPlaneRow;
  if (mode == ImageRenderMode::TwoBit) {
    twoBitDitherer = new (std::nothrow) FourToneImageDitherer(outWidth);
    if (renderer_.getRenderMode() == GfxRenderer::GRAY2_LSB || renderer_.getRenderMode() == GfxRenderer::GRAY2_MSB) {
      packedTwoBitPlaneRow.reset(new (std::nothrow) uint8_t[(static_cast<size_t>(outWidth) + 7u) / 8u]);
    }
  } else {
    oneBitDitherer = new (std::nothrow) Atkinson1BitDitherer(outWidth);
    packedOneBitRow.reset(new (std::nothrow) uint8_t[(static_cast<size_t>(outWidth) + 7u) / 8u]);
  }
  if (!mcuRowBuffer || !scaledRow || (verticalUpscale && (!prevScaledRow || !blendedRow)) || !rowAccum || !rowCount ||
      (mode == ImageRenderMode::TwoBit && (!twoBitDitherer || !twoBitDitherer->ok())) ||
      (mode == ImageRenderMode::OneBit && (!oneBitDitherer || !packedOneBitRow)) ||
      ((renderer_.getRenderMode() == GfxRenderer::GRAY2_LSB || renderer_.getRenderMode() == GfxRenderer::GRAY2_MSB) &&
       !packedTwoBitPlaneRow)) {
    free(mcuRowBuffer);
    free(scaledRow);
    free(prevScaledRow);
    free(blendedRow);
    delete[] rowAccum;
    delete[] rowCount;
    delete twoBitDitherer;
    delete oneBitDitherer;
    return false;
  }



  const bool qualityTone = quality;

  int currentOutY = 0;
  uint32_t nextOutY_srcStart = scaleY_fp;
  bool hasPrevScaledRow = false;

  auto buildScaledRow = [&](const uint8_t* srcRow, uint8_t* row) {
    for (int ox = 0; ox < outWidth; ox++) {
      if (horizontalUpscale) {
        const uint32_t srcFp = static_cast<uint32_t>((static_cast<uint64_t>(ox) * scaleX_fp));
        int sx0 = srcOffsetX + static_cast<int>(srcFp >> 16);
        if (sx0 < srcOffsetX) sx0 = srcOffsetX;
        if (sx0 >= srcOffsetX + cropSrcWidth) sx0 = srcOffsetX + cropSrcWidth - 1;
        const int sx1 = std::min(srcOffsetX + cropSrcWidth - 1, sx0 + 1);
        const uint32_t frac = srcFp & 0xFFFFu;
        const uint32_t invFrac = 65536u - frac;
        row[ox] = static_cast<uint8_t>((srcRow[sx0] * invFrac + srcRow[sx1] * frac + 32768u) >> 16);
      } else {
        int sxStart = srcOffsetX + static_cast<int>((static_cast<uint64_t>(ox) * scaleX_fp) >> 16);
        int sxEnd = srcOffsetX + static_cast<int>((static_cast<uint64_t>(ox + 1) * scaleX_fp) >> 16);
        sxStart = std::max(srcOffsetX, std::min(srcOffsetX + cropSrcWidth - 1, sxStart));
        sxEnd = std::max(sxStart + 1, std::min(srcOffsetX + cropSrcWidth, sxEnd));
        uint32_t sum = 0;
        for (int sx = sxStart; sx < sxEnd; sx++) {
          sum += srcRow[sx];
        }
        row[ox] = static_cast<uint8_t>(sum / static_cast<uint32_t>(sxEnd - sxStart));
      }
    }
  };

  auto blendScaledRows = [&](const uint8_t* upper, const uint8_t* lower, uint32_t frac, uint8_t* row) {
    if (frac == 0) {
      memcpy(row, upper, static_cast<size_t>(outWidth));
      return;
    }
    if (frac >= 65536u) {
      memcpy(row, lower, static_cast<size_t>(outWidth));
      return;
    }
    const uint32_t invFrac = 65536u - frac;
    for (int ox = 0; ox < outWidth; ox++) {
      row[ox] = static_cast<uint8_t>((upper[ox] * invFrac + lower[ox] * frac + 32768u) >> 16);
    }
  };

  ImageServiceBudget imageService;
  auto emitOutputRow = [&](const int screenY, const uint8_t* row) {
    imageService.service();
    if (mode == ImageRenderMode::OneBit) {
      memset(packedOneBitRow.get(), 0, (static_cast<size_t>(outWidth) + 7u) / 8u);
    }
    const GfxRenderer::RenderMode renderMode = renderer_.getRenderMode();
    const bool packedTwoBitPlane = renderMode == GfxRenderer::GRAY2_LSB || renderMode == GfxRenderer::GRAY2_MSB;
    if (packedTwoBitPlane) {
      memset(packedTwoBitPlaneRow.get(), 0, (static_cast<size_t>(outWidth) + 7u) / 8u);
    }
    for (int step = 0; step < outWidth; step++) {
      const int ox = step;
      const int gray = row[ox];

      int q;
      const int solidBlackMax = mode == ImageRenderMode::TwoBit ? kJpegTwoBitSolidBlackMax : kJpegDitherSolidBlackMax;
      const int solidWhiteMin = mode == ImageRenderMode::TwoBit ? kJpegTwoBitSolidWhiteMin : kJpegDitherSolidWhiteMin;
      if (gray <= solidBlackMax) {
        q = 0;
      } else if (gray >= solidWhiteMin) {
        q = 255;
      } else {
        if (mode == ImageRenderMode::TwoBit) {
          const int leftGray = ox > 0 ? row[ox - 1] : gray;
          const int rightGray = ox + 1 < outWidth ? row[ox + 1] : gray;
          const int tone = jpegTone(gray, leftGray, rightGray, drawOffsetX + ox, screenY, qualityTone);
          q = (qualityTone ? twoBitDitherer->processQuality(tone, step) : twoBitDitherer->process(tone, step)).value;
        } else if (oneBitDitherer) {
          q = oneBitDitherer->processPixel(darkenOneBitJpegGray(gray), step) ? 255 : 0;
        } else {
          q = quantizeGray(darkenOneBitJpegGray(gray), mode);
        }
      }
      if (mode == ImageRenderMode::TwoBit) {
        const uint8_t level = adjustTwoBitImageLevelForDisplay(FourToneImageDitherer::levelFromValue(q));
        if (capture) {
          const size_t pixelIndex = static_cast<size_t>(screenY - drawOffsetY) * outWidth + ox;
          capture->values[pixelIndex / 4] |= static_cast<uint8_t>((level & 0x3) << ((pixelIndex % 4) * 2));
        }
        if (packedTwoBitPlane) {
          const uint8_t bit = renderMode == GfxRenderer::GRAY2_LSB ? 0b01 : 0b10;
          const bool bitSet = (mapQualityGray2Level(level) & bit) != 0;
          const bool invert = BoardConfig::ACTIVE.displayController == BoardConfig::DisplayController::UC8179;
          if (bitSet == invert) packedTwoBitPlaneRow[ox / 8] |= static_cast<uint8_t>(0x80u >> (ox & 7));
        } else {
          drawPixelForLevel(renderer_, drawOffsetX + ox, screenY, level);
        }
      } else if (q == 0) {
        packedOneBitRow[ox / 8] |= static_cast<uint8_t>(0x80u >> (ox & 7));
      }
    }
    if (mode == ImageRenderMode::OneBit) {
      renderer_.drawPackedRow1bpp(drawOffsetX, screenY, outWidth, packedOneBitRow.get());
    }
    if (packedTwoBitPlane) {
      renderer_.drawPackedRow1bpp(drawOffsetX, screenY, outWidth, packedTwoBitPlaneRow.get());
    }
    if (mode == ImageRenderMode::TwoBit) {
      twoBitDitherer->nextRow();
    } else if (oneBitDitherer) {
      oneBitDitherer->nextRow();
    }
  };

  uint32_t mcuDecodeMs = 0;
  uint32_t rowProcessMs = 0;
  bool decodeComplete = true;
  for (int mcuY = 0; mcuY < imageInfo.m_MCUSPerCol && decodeComplete; mcuY++) {
    const uint32_t tMcuStart = millis();
    for (int mcuX = 0; mcuX < imageInfo.m_MCUSPerRow; mcuX++) {
      imageService.service();
      if (pjpeg_decode_mcu() != 0) {
        decodeComplete = false;
        break;
      }
      for (int bY = 0; bY < decodedMcuHeight; bY++) {
        for (int bX = 0; bX < decodedMcuWidth; bX++) {
          const int pX = mcuX * decodedMcuWidth + bX;
          if (pX >= decodedWidth) continue;
          const int fullBlockX = useReducedDecoder ? bX * kPicoJpegReduceFactor : bX;
          const int fullBlockY = useReducedDecoder ? bY * kPicoJpegReduceFactor : bY;
          const int off = (fullBlockY / 8 * (imageInfo.m_MCUWidth / 8) + fullBlockX / 8) * 64 +
                          (fullBlockY % 8) * 8 + (fullBlockX % 8);
          uint8_t gray = (imageInfo.m_comps == 1) ? imageInfo.m_pMCUBufR[off]
                                                  : grayFromRgb(imageInfo.m_pMCUBufR[off], imageInfo.m_pMCUBufG[off],
                                                                imageInfo.m_pMCUBufB[off]);
          mcuRowBuffer[bY * decodedWidth + pX] = gray;
        }
      }
    }
    const uint32_t tMcuEnd = millis();
    mcuDecodeMs += tMcuEnd - tMcuStart;

    for (int yInMcu = 0; yInMcu < decodedMcuHeight &&
                         (mcuY * decodedMcuHeight + yInMcu) < decodedHeight;
         yInMcu++) {
      const uint32_t tRowStart = millis();
      const int srcY = mcuY * decodedMcuHeight + yInMcu;
      if (srcY < srcOffsetY || srcY >= srcYEnd) continue;
      const uint8_t* srcRow = mcuRowBuffer + yInMcu * decodedWidth;

      buildScaledRow(srcRow, scaledRow);

      if (verticalUpscale) {
        const int cropY = srcY - srcOffsetY;
        if (!hasPrevScaledRow || cropY == 0) {
          while (currentOutY < outHeight) {
            const uint32_t srcFp = static_cast<uint32_t>(static_cast<uint64_t>(currentOutY) * scaleY_fp);
            if ((srcFp >> 16) > 0) {
              break;
            }
            emitOutputRow(drawOffsetY + currentOutY, scaledRow);
            currentOutY++;
          }
        } else {
          const uint32_t prevBase = static_cast<uint32_t>(cropY - 1) << 16;
          const uint32_t currBase = static_cast<uint32_t>(cropY) << 16;
          while (currentOutY < outHeight) {
            const uint32_t srcFp = static_cast<uint32_t>(static_cast<uint64_t>(currentOutY) * scaleY_fp);
            if (srcFp > currBase) {
              break;
            }
            const uint32_t frac = srcFp <= prevBase ? 0u : std::min<uint32_t>(65536u, srcFp - prevBase);
            blendScaledRows(prevScaledRow, scaledRow, frac, blendedRow);
            emitOutputRow(drawOffsetY + currentOutY, blendedRow);
            currentOutY++;
          }
        }
        memcpy(prevScaledRow, scaledRow, static_cast<size_t>(outWidth));
        hasPrevScaledRow = true;
        rowProcessMs += millis() - tRowStart;
        continue;
      }

      for (int ox = 0; ox < outWidth; ox++) {
        rowAccum[ox] += scaledRow[ox];
        rowCount[ox]++;
      }
      bool emittedOutputRow = false;
      const uint32_t cropRowsSeen = static_cast<uint32_t>(srcY - srcOffsetY + 1);
      while ((cropRowsSeen << 16) >= nextOutY_srcStart && currentOutY < outHeight) {
        const int screenY = drawOffsetY + currentOutY;
        for (int ox = 0; ox < outWidth; ox++) {
          scaledRow[ox] = rowCount[ox] ? static_cast<uint8_t>(rowAccum[ox] / rowCount[ox]) : 0;
        }
        emitOutputRow(screenY, scaledRow);
        currentOutY++;
        emittedOutputRow = true;
        nextOutY_srcStart = static_cast<uint32_t>(currentOutY + 1) * scaleY_fp;
      }
      if (emittedOutputRow) {
        memset(rowAccum, 0, static_cast<size_t>(outWidth) * sizeof(uint32_t));
        memset(rowCount, 0, static_cast<size_t>(outWidth) * sizeof(uint16_t));
      }
      rowProcessMs += millis() - tRowStart;
    }
    imageService.service();
  }

  while (verticalUpscale && hasPrevScaledRow && currentOutY < outHeight) {
    emitOutputRow(drawOffsetY + currentOutY, prevScaledRow);
    currentOutY++;
  }

  const bool baselineOk = decodeComplete && currentOutY == outHeight;
  free(mcuRowBuffer);
  free(scaledRow);
  free(prevScaledRow);
  free(blendedRow);
  delete[] rowAccum;
  delete[] rowCount;
  delete twoBitDitherer;
  delete oneBitDitherer;
  const uint32_t tEnd = millis();
  INX_SERIAL.printf(
      "[%lu] [JPEG-SPEED] decoder=picojpeg decode=%lums render=%lums total=%lums source=%dx%d output=%dx%d "
      "reduce=%d mode=%d quality=%d ok=%d\n",
      tEnd, static_cast<unsigned long>(mcuDecodeMs), static_cast<unsigned long>(rowProcessMs),
      static_cast<unsigned long>(tEnd - tAfterInit), sourceWidth, sourceHeight, outWidth, outHeight,
      useReducedDecoder ? 1 : 0, static_cast<int>(mode), quality ? 1 : 0, baselineOk ? 1 : 0);
  EPUB_PERF_LOG(
      "[%lu] [IMG-TIMING] JPEG %dx%d->%dx%d mode=%d quality=%d capture=%d: headerScan=%lums init=%lums "
      "mcuDecode=%lums rowProcess=%lums decode+draw=%lums total=%lums\n",
      tEnd, sourceWidth, sourceHeight, outWidth, outHeight, static_cast<int>(mode),
      static_cast<int>(quality), capture ? 1 : 0, static_cast<unsigned long>(tAfterHeaderScan - tRenderStart),
      static_cast<unsigned long>(tAfterInit - tAfterHeaderScan), static_cast<unsigned long>(mcuDecodeMs),
      static_cast<unsigned long>(rowProcessMs), static_cast<unsigned long>(tEnd - tAfterInit),
      static_cast<unsigned long>(tEnd - tRenderStart));
#if defined(FREEINK_DEVICE_PICCO)
  INX_SERIAL.printf("[PICCO][HQ-JPEG] fast=%d reduce=%d decoded=%dx%d mode=%d quality=%d capture=%d mcu_decode=%lu ms row_dither=%lu ms total=%lu ms\n",
                    fastQuality ? 1 : 0, useReducedDecoder ? 1 : 0, decodedWidth, decodedHeight,
                    static_cast<int>(mode), quality ? 1 : 0, capture ? 1 : 0,
                    static_cast<unsigned long>(mcuDecodeMs), static_cast<unsigned long>(rowProcessMs),
                    static_cast<unsigned long>(tEnd - tRenderStart));
#endif
  if (baselineOk) {
    return true;
  }

  picoJpegGuard.release();
  jpegFile.seek(0);
  const bool fallbackOk = renderProgressiveJpegFull(jpegFile, renderer_, x, y, targetWidth, targetHeight, cropToFill,
                                                    mode, quality, capture, cropAnchorX, cropAnchorY, fastQuality);
  EPUB_PERF_LOG("[%lu] [IMG-TIMING] JPEG fallback render=%lums ok=%d\n", millis(),
                static_cast<unsigned long>(millis() - tRenderStart), fallbackOk ? 1 : 0);
  return fallbackOk;
}

bool JpegRender::fromPath(const std::string& path, int x, int y, int targetWidth, int targetHeight, bool cropToFill,
                          const ImageRenderMode mode, const bool quality, JpegLevelCapture* capture,
                          const float cropAnchorX, const float cropAnchorY, const bool fastQuality) const {
  const uint32_t tOpenStart = millis();
  FsFile file;
  if (!SdMan.openFileForRead("JRG", path, file)) {
    return false;
  }
  const uint32_t tOpenEnd = millis();
  const bool ok = render(file, x, y, targetWidth, targetHeight, cropToFill, mode, quality, capture, cropAnchorX,
                         cropAnchorY, fastQuality);
  file.close();
  EPUB_PERF_LOG("[%lu] [IMG-TIMING] fromPath %s: open=%lums render=%lums\n", millis(), path.c_str(),
                static_cast<unsigned long>(tOpenEnd - tOpenStart), static_cast<unsigned long>(millis() - tOpenEnd));
  return ok;
}

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
bool JpegRender::fromPathNativeGray16(const std::string& path, const int x, const int y, const int targetWidth,
                                      const int targetHeight, const bool cropToFill, const float cropAnchorX,
                                      const float cropAnchorY) const {
  FsFile file;
  if (!SdMan.openFileForRead("JRG", path, file)) return false;
  const bool ok = renderWithJpegDecDirect(file, renderer_, x, y, targetWidth, targetHeight, cropToFill,
                                          ImageRenderMode::OneBit, false, nullptr, cropAnchorX, cropAnchorY, false,
                                          &renderer_);
  file.close();
  return ok;
}
#endif

void JpegRender::replayCapture(const JpegLevelCapture& capture, const ImageRenderMode mode) const {
  if (!capture.captured || !capture.values) {
    return;
  }
  const uint32_t tStart = millis();
  ImageServiceBudget imageService;
  for (int row = 0; row < capture.height; row++) {
    imageService.service();
    const int screenY = capture.drawOffsetY + row;
    for (int ox = 0; ox < capture.width; ox++) {
      const size_t pixelIndex = static_cast<size_t>(row) * capture.width + ox;
      const uint8_t level = (capture.values[pixelIndex / 4] >> ((pixelIndex % 4) * 2)) & 0x3;
      drawPixelForLevel(renderer_, capture.drawOffsetX + ox, screenY, level);
    }
  }
  EPUB_PERF_LOG("[%lu] [IMG-TIMING] JPEG replay %dx%d: %lums\n", millis(), capture.width, capture.height,
                static_cast<unsigned long>(millis() - tStart));
}

bool JpegRender::getDimensions(FsFile& jpegFile, int* outW, int* outH) {
  if (!outW || !outH || !jpegFile) {
    return false;
  }
  *outW = 0;
  *outH = 0;
  const bool ok = scanJpegHeader(jpegFile, outW, outH, nullptr);
  return ok && *outW > 0 && *outH > 0;
}

bool JpegRender::getDimensions(const std::string& path, int* outW, int* outH) {
  FsFile file;
  if (!SdMan.openFileForRead("JRG", path, file)) {
    return false;
  }
  const bool ok = getDimensions(file, outW, outH);
  file.close();
  return ok;
}

bool JpegRender::isProgressive(const std::string& path) {
  FsFile file;
  if (!SdMan.openFileForRead("JRG", path, file)) return false;
  bool progressive = false;
  return scanJpegHeader(file, nullptr, nullptr, &progressive) && progressive;
}

namespace StbImageDecode {

bool render(FsFile& file, GfxRenderer& renderer, int x, int y, int targetWidth, int targetHeight, bool cropToFill,
            ImageRenderMode mode, bool quality, JpegLevelCapture* capture, float cropAnchorX, float cropAnchorY) {
  return renderProgressiveJpegFull(file, renderer, x, y, targetWidth, targetHeight, cropToFill, mode, quality,
                                   capture, cropAnchorX, cropAnchorY);
}

bool getDimensions(FsFile& file, int* outW, int* outH) {
  StbiFileContext context{file};
  stbi_io_callbacks callbacks = {stbiRead, stbiSkip, stbiEof};
  file.seek(0);
  int comp = 0;
  const int ok = stbi_info_from_callbacks(&callbacks, &context, outW, outH, &comp);
  return ok != 0 && *outW > 0 && *outH > 0;
}

}
