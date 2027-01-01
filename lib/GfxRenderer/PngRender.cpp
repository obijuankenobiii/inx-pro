/**
 * @file PngRender.cpp
 * @brief Definitions for PngRender.
 */

#include "PngRender.h"

#include <Arduino.h>
#include <SDCardManager.h>
#include <miniz.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <new>

#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "BitmapUtil.h"
#include "GfxRenderer.h"

#pragma GCC optimize("O2")

namespace {
constexpr int kPngDitherSolidBlackMax = 32;
constexpr int kPngDitherSolidWhiteMin = 255 - kPngDitherSolidBlackMax;
constexpr int kPngTwoBitSolidBlackMax = 6;
constexpr int kPngTwoBitSolidWhiteMin = 255;
constexpr uint32_t kPngMaxSourceWidth = 4096;
constexpr uint32_t kPngMaxSourceHeight = 4096;
constexpr uint8_t kPngSignature[8] = {137, 80, 78, 71, 13, 10, 26, 10};
constexpr size_t kPngReadBufferSize = 16 * 1024;
constexpr uint32_t kPngServiceTimeBudgetMs = 16;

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

class PngServiceBudget {
 public:
  void service() {
    if (millis() - lastServiceAt_ < kPngServiceTimeBudgetMs) return;
    esp_task_wdt_reset();
    vTaskDelay(pdMS_TO_TICKS(1));
    lastServiceAt_ = millis();
  }

 private:
  uint32_t lastServiceAt_ = millis();
};

uint8_t* allocatePngIoBuffer() {
  if (auto* internal = static_cast<uint8_t*>(heap_caps_malloc(kPngReadBufferSize, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT))) {
    return internal;
  }
  return static_cast<uint8_t*>(heap_caps_malloc(kPngReadBufferSize, MALLOC_CAP_8BIT));
}

enum PngColorType : uint8_t {
  PNG_COLOR_GRAYSCALE = 0,
  PNG_COLOR_RGB = 2,
  PNG_COLOR_PALETTE = 3,
  PNG_COLOR_GRAYSCALE_ALPHA = 4,
  PNG_COLOR_RGBA = 6,
};

struct PngContext {
  mz_stream zstream = {};
  bool zstreamInitialized = false;
  FsFile* file = nullptr;

  uint32_t width = 0;
  uint32_t height = 0;
  uint8_t bitDepth = 0;
  uint8_t colorType = 0;
  bool interlaced = false;
  uint8_t bytesPerPixel = 0;
  uint32_t rawRowBytes = 0;

  uint8_t* currentRow = nullptr;
  uint8_t* previousRow = nullptr;

  uint32_t chunkBytesRemaining = 0;
  bool idatCrcPending = false;
  bool idatFinished = false;
  uint8_t* readBuf = nullptr;

  uint8_t palette[256 * 3] = {};
  uint8_t paletteAlpha[256] = {};
  int paletteSize = 0;

  bool hasTransparentGray = false;
  bool hasTransparentRgb = false;
  uint16_t transparentGray = 0;
  uint16_t transparentRed = 0;
  uint16_t transparentGreen = 0;
  uint16_t transparentBlue = 0;
};

struct RenderContext {
  const GfxRenderer* renderer;
  int x;
  int y;
  int width;
  ImageRenderMode mode;
  bool quality;
  FourToneImageDitherer* twoBitDitherer;
  Atkinson1BitDitherer* oneBitDitherer;
  JpegLevelCapture* capture;
  bool preserveTransparency;
  uint8_t* packedOneBitRow;
};

bool readBE32(FsFile& file, uint32_t& value) {
  uint8_t buf[4];
  if (file.read(buf, 4) != 4) return false;
  value = (static_cast<uint32_t>(buf[0]) << 24) | (static_cast<uint32_t>(buf[1]) << 16) |
          (static_cast<uint32_t>(buf[2]) << 8) | buf[3];
  return true;
}

uint8_t paethPredictor(uint8_t a, uint8_t b, uint8_t c) {
  const int p = static_cast<int>(a) + b - c;
  const int pa = std::abs(p - static_cast<int>(a));
  const int pb = std::abs(p - static_cast<int>(b));
  const int pc = std::abs(p - static_cast<int>(c));
  if (pa <= pb && pa <= pc) return a;
  if (pb <= pc) return b;
  return c;
}

uint8_t rgbToGray(uint8_t r, uint8_t g, uint8_t b) {
  const int luma =
      (static_cast<uint32_t>(r) * 77u + static_cast<uint32_t>(g) * 150u + static_cast<uint32_t>(b) * 29u) >> 8;
  const int maxChannel = std::max(static_cast<int>(r), std::max(static_cast<int>(g), static_cast<int>(b)));
  const int minChannel = std::min(static_cast<int>(r), std::min(static_cast<int>(g), static_cast<int>(b)));
  const int chroma = maxChannel - minChannel;
  if (chroma < 28) {
    return static_cast<uint8_t>(luma);
  }

  const int chromaWeight = std::min(180, (chroma * 2) / 3 + 48);
  const int lifted = luma + ((maxChannel - luma) * chromaWeight) / 255;
  return static_cast<uint8_t>(std::max(luma, std::min(255, lifted)));
}

uint8_t compositeOverWhite(uint8_t lum, uint8_t alpha) {
  return static_cast<uint8_t>((static_cast<uint16_t>(lum) * alpha + 255u * (255u - alpha)) / 255u);
}

bool findNextIdatChunk(PngContext& ctx) {
  while (true) {
    uint32_t chunkLen;
    if (!readBE32(*ctx.file, chunkLen)) return false;

    uint8_t chunkType[4];
    if (ctx.file->read(chunkType, 4) != 4) return false;

    if (memcmp(chunkType, "IDAT", 4) == 0) {
      ctx.chunkBytesRemaining = chunkLen;
      return true;
    }

    if (!ctx.file->seekCur(chunkLen + 4)) return false;
    if (memcmp(chunkType, "IEND", 4) == 0) return false;
  }
}

bool loadIdatInput(PngContext& ctx) {
  if (ctx.idatFinished) return false;

  while (ctx.chunkBytesRemaining == 0) {
    if (ctx.idatCrcPending) {
      if (!ctx.file->seekCur(4)) {
        ctx.idatFinished = true;
        return false;
      }
      ctx.idatCrcPending = false;
    }

    if (!findNextIdatChunk(ctx)) {
      ctx.idatFinished = true;
      return false;
    }
    ctx.idatCrcPending = true;
  }

  if (!ctx.readBuf) return false;
  size_t toRead = kPngReadBufferSize;
  if (toRead > ctx.chunkBytesRemaining) toRead = ctx.chunkBytesRemaining;
  const int bytesRead = ctx.file->read(ctx.readBuf, toRead);
  if (bytesRead <= 0) {
    ctx.idatFinished = true;
    return false;
  }

  ctx.chunkBytesRemaining -= static_cast<uint32_t>(bytesRead);
  ctx.zstream.next_in = ctx.readBuf;
  ctx.zstream.avail_in = static_cast<unsigned int>(bytesRead);
  return true;
}

bool inflateRead(PngContext& ctx, uint8_t* dest, size_t len) {
  ctx.zstream.next_out = dest;
  ctx.zstream.avail_out = static_cast<unsigned int>(len);

  while (ctx.zstream.avail_out > 0) {
    if (ctx.zstream.avail_in == 0 && !loadIdatInput(ctx)) return false;

    const unsigned int inBefore = ctx.zstream.avail_in;
    const unsigned int outBefore = ctx.zstream.avail_out;
    const int res = mz_inflate(&ctx.zstream, MZ_NO_FLUSH);
    if (res == MZ_STREAM_END) return ctx.zstream.avail_out == 0;
    if (res != MZ_OK) return false;
    if (ctx.zstream.avail_in == inBefore && ctx.zstream.avail_out == outBefore) return false;
  }

  return true;
}

void releasePng(PngContext& ctx) {
  if (ctx.zstreamInitialized) {
    mz_inflateEnd(&ctx.zstream);
    ctx.zstreamInitialized = false;
  }
  free(ctx.currentRow);
  free(ctx.previousRow);
  heap_caps_free(ctx.readBuf);
  ctx.currentRow = nullptr;
  ctx.previousRow = nullptr;
  ctx.readBuf = nullptr;
}

bool beginPng(FsFile& pngFile, PngContext& ctx) {
  uint8_t sig[8];
  if (pngFile.read(sig, 8) != 8 || memcmp(sig, kPngSignature, 8) != 0) return false;

  uint32_t ihdrLen;
  if (!readBE32(pngFile, ihdrLen)) return false;
  uint8_t ihdrType[4];
  if (pngFile.read(ihdrType, 4) != 4 || memcmp(ihdrType, "IHDR", 4) != 0 || ihdrLen < 13) return false;

  uint32_t width;
  uint32_t height;
  if (!readBE32(pngFile, width) || !readBE32(pngFile, height)) return false;

  uint8_t ihdrRest[5];
  if (pngFile.read(ihdrRest, 5) != 5) return false;
  const uint8_t bitDepth = ihdrRest[0];
  const uint8_t colorType = ihdrRest[1];
  const uint8_t compression = ihdrRest[2];
  const uint8_t filter = ihdrRest[3];
  const uint8_t interlace = ihdrRest[4];
  pngFile.seekCur(4);

  if (compression != 0 || filter != 0 || interlace > 1 || width == 0 || height == 0 ||
      width > kPngMaxSourceWidth || height > kPngMaxSourceHeight) {
    return false;
  }

  uint8_t bytesPerPixel = 0;
  uint32_t rawRowBytes = 0;
  switch (colorType) {
    case PNG_COLOR_GRAYSCALE:
      bytesPerPixel = bitDepth == 16 ? 2 : 1;
      rawRowBytes = bitDepth >= 8 ? width * bytesPerPixel : (width * bitDepth + 7) / 8;
      break;
    case PNG_COLOR_RGB:
      bytesPerPixel = bitDepth == 16 ? 6 : 3;
      rawRowBytes = width * bytesPerPixel;
      break;
    case PNG_COLOR_PALETTE:
      bytesPerPixel = 1;
      rawRowBytes = (width * bitDepth + 7) / 8;
      break;
    case PNG_COLOR_GRAYSCALE_ALPHA:
      bytesPerPixel = bitDepth == 16 ? 4 : 2;
      rawRowBytes = width * bytesPerPixel;
      break;
    case PNG_COLOR_RGBA:
      bytesPerPixel = bitDepth == 16 ? 8 : 4;
      rawRowBytes = width * bytesPerPixel;
      break;
    default:
      return false;
  }
  if (rawRowBytes == 0 || rawRowBytes > 16384) return false;

  memset(&ctx, 0, sizeof(ctx));
  ctx.file = &pngFile;
  ctx.width = width;
  ctx.height = height;
  ctx.bitDepth = bitDepth;
  ctx.colorType = colorType;
  ctx.interlaced = interlace == 1;
  ctx.bytesPerPixel = bytesPerPixel;
  ctx.rawRowBytes = rawRowBytes;
  memset(ctx.paletteAlpha, 255, sizeof(ctx.paletteAlpha));

  ctx.readBuf = allocatePngIoBuffer();
  ctx.currentRow = static_cast<uint8_t*>(malloc(rawRowBytes));
  ctx.previousRow = static_cast<uint8_t*>(calloc(rawRowBytes, 1));
  if (!ctx.readBuf || !ctx.currentRow || !ctx.previousRow) {
    releasePng(ctx);
    return false;
  }

  bool foundIdat = false;
  while (!foundIdat) {
    uint32_t chunkLen;
    if (!readBE32(pngFile, chunkLen)) break;
    uint8_t chunkType[4];
    if (pngFile.read(chunkType, 4) != 4) break;

    if (memcmp(chunkType, "PLTE", 4) == 0) {
      int entries = chunkLen / 3;
      if (entries > 256) entries = 256;
      ctx.paletteSize = entries;
      const size_t palBytes = static_cast<size_t>(entries) * 3;
      pngFile.read(ctx.palette, palBytes);
      if (chunkLen > palBytes) pngFile.seekCur(chunkLen - palBytes);
      pngFile.seekCur(4);
    } else if (memcmp(chunkType, "tRNS", 4) == 0) {
      if (colorType == PNG_COLOR_PALETTE) {
        const uint32_t alphaCount = std::min<uint32_t>(chunkLen, sizeof(ctx.paletteAlpha));
        pngFile.read(ctx.paletteAlpha, alphaCount);
        if (chunkLen > alphaCount) pngFile.seekCur(chunkLen - alphaCount);
      } else if (colorType == PNG_COLOR_GRAYSCALE && chunkLen >= 2) {
        uint8_t trns[2];
        pngFile.read(trns, 2);
        ctx.transparentGray = static_cast<uint16_t>(trns[0]) << 8 | trns[1];
        ctx.hasTransparentGray = true;
        if (chunkLen > 2) pngFile.seekCur(chunkLen - 2);
      } else if (colorType == PNG_COLOR_RGB && chunkLen >= 6) {
        uint8_t trns[6];
        pngFile.read(trns, 6);
        ctx.transparentRed = static_cast<uint16_t>(trns[0]) << 8 | trns[1];
        ctx.transparentGreen = static_cast<uint16_t>(trns[2]) << 8 | trns[3];
        ctx.transparentBlue = static_cast<uint16_t>(trns[4]) << 8 | trns[5];
        ctx.hasTransparentRgb = true;
        if (chunkLen > 6) pngFile.seekCur(chunkLen - 6);
      } else {
        pngFile.seekCur(chunkLen);
      }
      pngFile.seekCur(4);
    } else if (memcmp(chunkType, "IDAT", 4) == 0) {
      ctx.chunkBytesRemaining = chunkLen;
      ctx.idatCrcPending = true;
      foundIdat = true;
    } else if (memcmp(chunkType, "IEND", 4) == 0) {
      break;
    } else {
      pngFile.seekCur(chunkLen + 4);
    }
  }

  if (!foundIdat || mz_inflateInit(&ctx.zstream) != MZ_OK) {
    releasePng(ctx);
    return false;
  }
  ctx.zstreamInitialized = true;
  return true;
}

bool decodeScanline(PngContext& ctx) {
  uint8_t filterType;
  if (!inflateRead(ctx, &filterType, 1) || !inflateRead(ctx, ctx.currentRow, ctx.rawRowBytes)) return false;

  const int bpp = ctx.bytesPerPixel;
  switch (filterType) {
    case 0:
      break;
    case 1:
      for (uint32_t i = bpp; i < ctx.rawRowBytes; i++) ctx.currentRow[i] += ctx.currentRow[i - bpp];
      break;
    case 2:
      for (uint32_t i = 0; i < ctx.rawRowBytes; i++) ctx.currentRow[i] += ctx.previousRow[i];
      break;
    case 3:
      for (uint32_t i = 0; i < ctx.rawRowBytes; i++) {
        const uint8_t a = i >= static_cast<uint32_t>(bpp) ? ctx.currentRow[i - bpp] : 0;
        const uint8_t b = ctx.previousRow[i];
        ctx.currentRow[i] += (a + b) / 2;
      }
      break;
    case 4:
      for (uint32_t i = 0; i < ctx.rawRowBytes; i++) {
        const uint8_t a = i >= static_cast<uint32_t>(bpp) ? ctx.currentRow[i - bpp] : 0;
        const uint8_t b = ctx.previousRow[i];
        const uint8_t c = i >= static_cast<uint32_t>(bpp) ? ctx.previousRow[i - bpp] : 0;
        ctx.currentRow[i] += paethPredictor(a, b, c);
      }
      break;
    default:
      return false;
  }
  return true;
}

void convertScanlineToGray(const PngContext& ctx, uint8_t* grayRow, uint8_t* alphaRow) {
  const uint8_t* src = ctx.currentRow;
  const uint32_t w = ctx.width;
  if (alphaRow) memset(alphaRow, 255, w);
  switch (ctx.colorType) {
    case PNG_COLOR_GRAYSCALE:
      if (ctx.bitDepth == 8) {
        for (uint32_t x = 0; x < w; x++) {
          const bool transparent = ctx.hasTransparentGray && src[x] == ctx.transparentGray;
          grayRow[x] = transparent ? 255 : src[x];
          if (alphaRow && transparent) alphaRow[x] = 0;
        }
      } else if (ctx.bitDepth == 16) {
        for (uint32_t x = 0; x < w; x++) {
          const uint8_t* p = src + x * 2;
          const uint16_t gray16 = static_cast<uint16_t>(p[0]) << 8 | p[1];
          const bool transparent = ctx.hasTransparentGray && gray16 == ctx.transparentGray;
          grayRow[x] = transparent ? 255 : p[0];
          if (alphaRow && transparent) alphaRow[x] = 0;
        }
      } else {
        const int ppb = 8 / ctx.bitDepth;
        const uint8_t mask = (1 << ctx.bitDepth) - 1;
        for (uint32_t x = 0; x < w; x++) {
          const int shift = (ppb - 1 - (x % ppb)) * ctx.bitDepth;
          const uint8_t sample = (src[x / ppb] >> shift) & mask;
          const bool transparent = ctx.hasTransparentGray && sample == ctx.transparentGray;
          grayRow[x] = transparent ? 255 : sample * 255 / mask;
          if (alphaRow && transparent) alphaRow[x] = 0;
        }
      }
      break;
    case PNG_COLOR_RGB:
      for (uint32_t x = 0; x < w; x++) {
        const uint8_t* p = src + x * (ctx.bitDepth == 16 ? 6 : 3);
        uint8_t gray = rgbToGray(p[0], p[ctx.bitDepth == 16 ? 2 : 1], p[ctx.bitDepth == 16 ? 4 : 2]);
        if (ctx.hasTransparentRgb) {
          const uint16_t r = ctx.bitDepth == 16 ? (static_cast<uint16_t>(p[0]) << 8 | p[1]) : p[0];
          const uint16_t g = ctx.bitDepth == 16 ? (static_cast<uint16_t>(p[2]) << 8 | p[3]) : p[1];
          const uint16_t b = ctx.bitDepth == 16 ? (static_cast<uint16_t>(p[4]) << 8 | p[5]) : p[2];
          if (r == ctx.transparentRed && g == ctx.transparentGreen && b == ctx.transparentBlue) {
            gray = 255;
            if (alphaRow) alphaRow[x] = 0;
          }
        }
        grayRow[x] = gray;
      }
      break;
    case PNG_COLOR_PALETTE: {
      const int ppb = 8 / ctx.bitDepth;
      const uint8_t mask = (1 << ctx.bitDepth) - 1;
      for (uint32_t x = 0; x < w; x++) {
        const int shift = (ppb - 1 - (x % ppb)) * ctx.bitDepth;
        uint8_t idx = (src[x / ppb] >> shift) & mask;
        if (idx >= ctx.paletteSize) idx = 0;
        const uint8_t alpha = ctx.paletteAlpha[idx];
        grayRow[x] = compositeOverWhite(
            rgbToGray(ctx.palette[idx * 3], ctx.palette[idx * 3 + 1], ctx.palette[idx * 3 + 2]), alpha);
        if (alphaRow) alphaRow[x] = alpha;
      }
      break;
    }
    case PNG_COLOR_GRAYSCALE_ALPHA:
      for (uint32_t x = 0; x < w; x++) {
        const uint8_t alpha = ctx.bitDepth == 16 ? src[x * 4 + 2] : src[x * 2 + 1];
        grayRow[x] = compositeOverWhite(ctx.bitDepth == 16 ? src[x * 4] : src[x * 2], alpha);
        if (alphaRow) alphaRow[x] = alpha;
      }
      break;
    case PNG_COLOR_RGBA:
      for (uint32_t x = 0; x < w; x++) {
        const uint8_t* p = src + x * (ctx.bitDepth == 16 ? 8 : 4);
        const uint8_t alpha = ctx.bitDepth == 16 ? p[6] : p[3];
        grayRow[x] = compositeOverWhite(ctx.bitDepth == 16 ? rgbToGray(p[0], p[2], p[4])
                                                            : rgbToGray(p[0], p[1], p[2]),
                                        alpha);
        if (alphaRow) alphaRow[x] = alpha;
      }
      break;
  }
}

void advanceScanline(PngContext& ctx) {
  uint8_t* temp = ctx.previousRow;
  ctx.previousRow = ctx.currentRow;
  ctx.currentRow = temp;
}

int quantizeGray(const int corrected, const ImageRenderMode mode) {
  if (mode == ImageRenderMode::TwoBit) {
    return quantizeTwoBitImage(corrected).value;
  }
  return corrected < 128 ? 0 : 255;
}

void drawQuantizedPixel(const RenderContext& ctx, const int x, const int y, const int q) {
  if (ctx.mode == ImageRenderMode::OneBit) {
    if (q == 0) {
      ctx.renderer->drawPixel(x, y, true);
    }
    return;
  }

  const uint8_t level = adjustTwoBitImageLevelForDisplay(FourToneImageDitherer::levelFromValue(q));



  const uint8_t grayscaleCode = grayscaleCodeTable()[level & 3u];
  GfxRenderer::RenderMode renderMode = ctx.renderer->getRenderMode();
  if (renderMode == GfxRenderer::BW) {
    if ((ctx.mode == ImageRenderMode::TwoBit && level > 0) || (ctx.mode == ImageRenderMode::OneBit && level < 3)) {
      ctx.renderer->drawPixel(x, y, true);
    }
  } else if (renderMode == GfxRenderer::GRAYSCALE_MSB && (grayscaleCode & 0b10u) != 0u) {
    ctx.renderer->drawPixel(x, y, false);
  } else if (renderMode == GfxRenderer::GRAYSCALE_LSB && (grayscaleCode & 0b01u) != 0u) {
    ctx.renderer->drawPixel(x, y, false);
  } else if (renderMode == GfxRenderer::GRAY2_LSB || renderMode == GfxRenderer::GRAY2_MSB) {
    const uint8_t bit = renderMode == GfxRenderer::GRAY2_LSB ? 0b01u : 0b10u;
    if ((mapQualityGray2Level(level) & bit) == 0u) {
      ctx.renderer->drawPixel(x, y, true);
    }
  }
}

bool drawGrayRow(RenderContext& ctx, const uint8_t* grayRow, const uint8_t* alphaRow, int width, int rowIndex) {
  if (!grayRow || width <= 0 || width != ctx.width) return false;
  const int screenY = ctx.y + rowIndex;
  if (ctx.capture && ctx.capture->gray16Captured) {
    for (int step = 0; step < width; ++step) {
      const int gray = ctx.preserveTransparency && alphaRow && alphaRow[step] == 0 ? 255 : grayRow[step];
      const size_t pixelIndex = static_cast<size_t>(rowIndex) * width + step;
      const size_t byteIndex = pixelIndex / 2u;
      if (byteIndex >= ctx.capture->gray16Capacity) return false;
      const uint8_t level = static_cast<uint8_t>(((255 - gray16Tone(gray)) * 15 + 127) / 255);
      if ((pixelIndex & 1u) == 0u) {
        ctx.capture->gray16Values[byteIndex] = static_cast<uint8_t>(
            (level << 4) | (ctx.capture->gray16Values[byteIndex] & 0x0F));
      } else {
        ctx.capture->gray16Values[byteIndex] = static_cast<uint8_t>(
            (ctx.capture->gray16Values[byteIndex] & 0xF0) | level);
      }
    }
    return true;
  }
  const bool packOneBit = ctx.mode == ImageRenderMode::OneBit && !ctx.preserveTransparency &&
                          ctx.packedOneBitRow != nullptr;
  if (packOneBit) memset(ctx.packedOneBitRow, 0, (static_cast<size_t>(width) + 7u) / 8u);
  for (int step = 0; step < width; step++) {
    const int ox = step;
    const bool transparent = ctx.preserveTransparency && alphaRow && alphaRow[ox] == 0;
    const int gray = transparent ? 255 : grayRow[ox];

    int q;
    const int solidBlackMax = ctx.mode == ImageRenderMode::TwoBit ? kPngTwoBitSolidBlackMax : kPngDitherSolidBlackMax;
    const int solidWhiteMin = ctx.mode == ImageRenderMode::TwoBit ? kPngTwoBitSolidWhiteMin : kPngDitherSolidWhiteMin;
    if (gray <= solidBlackMax) {
      q = 0;
    } else if (gray >= solidWhiteMin) {
      q = 255;
    } else {
      if (ctx.mode == ImageRenderMode::TwoBit) {
        q = (ctx.quality ? ctx.twoBitDitherer->processQuality(gray, step)
                         : ctx.twoBitDitherer->process(gray, step))
                .value;
      } else if (ctx.oneBitDitherer) {
        q = ctx.oneBitDitherer->processPixel(gray, step) ? 255 : 0;
      } else {
        q = quantizeGray(gray, ctx.mode);
      }
    }

    if (!transparent && ctx.mode == ImageRenderMode::TwoBit && ctx.capture && ctx.capture->captured) {
      const uint8_t level = adjustTwoBitImageLevelForDisplay(FourToneImageDitherer::levelFromValue(q));
      const size_t pixelIndex = static_cast<size_t>(rowIndex) * width + step;
      ctx.capture->values[pixelIndex / 4] |= static_cast<uint8_t>((level & 0x3) << ((pixelIndex % 4) * 2));
    }

    if (!transparent) {



      const bool opaqueWhite = ctx.preserveTransparency && alphaRow && alphaRow[ox] == 255 && q == 255;
      if (opaqueWhite && ctx.renderer->getRenderMode() == GfxRenderer::BW) {
        ctx.renderer->drawPixel(ctx.x + ox, screenY, false);
      } else if (packOneBit) {
        if (q == 0) ctx.packedOneBitRow[ox / 8] |= static_cast<uint8_t>(0x80u >> (ox & 7));
      } else {
        drawQuantizedPixel(ctx, ctx.x + ox, screenY, q);
      }
    }
  }

  if (packOneBit) ctx.renderer->drawPackedRow1bpp(ctx.x, screenY, width, ctx.packedOneBitRow);

  if (ctx.mode == ImageRenderMode::TwoBit) {
    ctx.twoBitDitherer->nextRow();
  } else if (ctx.oneBitDitherer) {
    ctx.oneBitDitherer->nextRow();
  }
  return true;
}

void* allocatePngDecodedBuffer(const size_t bytes) {
  if (bytes == 0) return nullptr;
  if (auto* psram = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)) {
    return psram;
  }
  return malloc(bytes);
}

void freePngDecodedBuffer(void* buffer) {
  if (buffer) heap_caps_free(buffer);
}

bool decodeInterlacedAndRender(PngContext& ctx, RenderContext& renderCtx, const int outW, const int outH,
                               const int srcX, const int srcY, const int srcW, const int srcH) {



  const size_t sourceWidth = ctx.width;
  const size_t sourceHeight = ctx.height;
  int32_t* rowSlots = static_cast<int32_t*>(allocatePngDecodedBuffer(sourceHeight * sizeof(int32_t)));
  if (!rowSlots) return false;
  std::fill_n(rowSlots, sourceHeight, -1);

  int rowCount = 0;
  for (int oy = 0; oy < outH; ++oy) {
    const int sy = srcY + (outH <= 1 ? 0 : std::min(srcH - 1, (oy * srcH) / outH));
    if (sy < 0 || static_cast<size_t>(sy) >= sourceHeight) {
      freePngDecodedBuffer(rowSlots);
      return false;
    }
    if (rowSlots[sy] < 0) rowSlots[sy] = rowCount++;
  }

  if (sourceWidth > SIZE_MAX / static_cast<size_t>(rowCount)) {
    freePngDecodedBuffer(rowSlots);
    return false;
  }
  const size_t sampledRowBytes = sourceWidth * static_cast<size_t>(rowCount);
  uint8_t* grayRows = static_cast<uint8_t*>(allocatePngDecodedBuffer(sampledRowBytes));
  uint8_t* alphaRows = renderCtx.preserveTransparency
                           ? static_cast<uint8_t*>(allocatePngDecodedBuffer(sampledRowBytes))
                           : nullptr;
  uint8_t* passGray = static_cast<uint8_t*>(allocatePngDecodedBuffer(sourceWidth));
  uint8_t* passAlpha = renderCtx.preserveTransparency
                           ? static_cast<uint8_t*>(allocatePngDecodedBuffer(sourceWidth))
                           : nullptr;
  uint8_t* grayDst = static_cast<uint8_t*>(allocatePngDecodedBuffer(static_cast<size_t>(outW)));
  uint8_t* alphaDst = renderCtx.preserveTransparency
                          ? static_cast<uint8_t*>(allocatePngDecodedBuffer(static_cast<size_t>(outW)))
                          : nullptr;
  if (!grayRows || (renderCtx.preserveTransparency && !alphaRows) || !passGray ||
      (renderCtx.preserveTransparency && !passAlpha) || !grayDst ||
      (renderCtx.preserveTransparency && !alphaDst)) {
    freePngDecodedBuffer(rowSlots);
    freePngDecodedBuffer(grayRows);
    freePngDecodedBuffer(alphaRows);
    freePngDecodedBuffer(passGray);
    freePngDecodedBuffer(passAlpha);
    freePngDecodedBuffer(grayDst);
    freePngDecodedBuffer(alphaDst);
    return false;
  }

  static constexpr uint8_t kPassStartX[] = {0, 4, 0, 2, 0, 1, 0};
  static constexpr uint8_t kPassStartY[] = {0, 0, 4, 0, 2, 0, 1};
  static constexpr uint8_t kPassStepX[] = {8, 8, 4, 4, 2, 2, 1};
  static constexpr uint8_t kPassStepY[] = {8, 8, 8, 4, 4, 2, 2};
  PngServiceBudget service;
  bool decoded = true;
  for (int pass = 0; pass < 7 && decoded; ++pass) {
    const int passWidth = sourceWidth <= kPassStartX[pass]
                              ? 0
                              : (static_cast<int>(sourceWidth) - kPassStartX[pass] + kPassStepX[pass] - 1) /
                                    kPassStepX[pass];
    const int passHeight = sourceHeight <= kPassStartY[pass]
                               ? 0
                               : (static_cast<int>(sourceHeight) - kPassStartY[pass] + kPassStepY[pass] - 1) /
                                     kPassStepY[pass];
    if (passWidth == 0 || passHeight == 0) continue;

    ctx.width = static_cast<uint32_t>(passWidth);
    ctx.rawRowBytes = (ctx.colorType == PNG_COLOR_RGB
                           ? static_cast<uint32_t>(passWidth) * ctx.bytesPerPixel
                           : ctx.colorType == PNG_COLOR_RGBA || ctx.colorType == PNG_COLOR_GRAYSCALE_ALPHA
                                 ? static_cast<uint32_t>(passWidth) * ctx.bytesPerPixel
                                 : ctx.colorType == PNG_COLOR_GRAYSCALE || ctx.colorType == PNG_COLOR_PALETTE
                                       ? (static_cast<uint32_t>(passWidth) * ctx.bitDepth + 7) / 8
                                       : 0);
    if (ctx.rawRowBytes == 0 || ctx.rawRowBytes > 16384) {
      decoded = false;
      break;
    }
    memset(ctx.previousRow, 0, ctx.rawRowBytes);

    for (int py = 0; py < passHeight; ++py) {
      service.service();
      if (!decodeScanline(ctx)) {
        decoded = false;
        break;
      }
      const int sourceY = kPassStartY[pass] + py * kPassStepY[pass];
      if (sourceY < 0 || static_cast<size_t>(sourceY) >= sourceHeight || rowSlots[sourceY] < 0) {
        advanceScanline(ctx);
        continue;
      }
      convertScanlineToGray(ctx, passGray, passAlpha);
      const size_t slotOffset = static_cast<size_t>(rowSlots[sourceY]) * sourceWidth;
      for (int px = 0; px < passWidth; ++px) {
        const int sourceX = kPassStartX[pass] + px * kPassStepX[pass];
        if (sourceX >= 0 && static_cast<size_t>(sourceX) < sourceWidth) {
          grayRows[slotOffset + sourceX] = passGray[px];
          if (alphaRows) alphaRows[slotOffset + sourceX] = passAlpha[px];
        }
      }
      advanceScanline(ctx);
    }
  }

  if (decoded) {
    for (int oy = 0; oy < outH; ++oy) {
      const int sy = srcY + (outH <= 1 ? 0 : std::min(srcH - 1, (oy * srcH) / outH));
      const int32_t slot = sy >= 0 && static_cast<size_t>(sy) < sourceHeight ? rowSlots[sy] : -1;
      if (slot < 0) {
        decoded = false;
        break;
      }
      const size_t rowOffset = static_cast<size_t>(slot) * sourceWidth;
      for (int ox = 0; ox < outW; ++ox) {
        const int sx = srcX + (outW <= 1 ? 0 : std::min(srcW - 1, (ox * srcW) / outW));
        if (sx < 0 || static_cast<size_t>(sx) >= sourceWidth) {
          decoded = false;
          break;
        }
        grayDst[ox] = grayRows[rowOffset + sx];
        if (alphaDst) alphaDst[ox] = alphaRows[rowOffset + sx];
      }
      if (!decoded || !drawGrayRow(renderCtx, grayDst, alphaDst, outW, oy)) {
        decoded = false;
        break;
      }
    }
  }

  freePngDecodedBuffer(rowSlots);
  freePngDecodedBuffer(grayRows);
  freePngDecodedBuffer(alphaRows);
  freePngDecodedBuffer(passGray);
  freePngDecodedBuffer(passAlpha);
  freePngDecodedBuffer(grayDst);
  freePngDecodedBuffer(alphaDst);
  return decoded;
}

bool decodeAndRender(FsFile& pngFile, RenderContext& renderCtx, int outW, int outH, int srcX, int srcY, int srcW,
                     int srcH) {
  PngContext* ctxPtr = new (std::nothrow) PngContext();
  if (!ctxPtr) return false;
  PngContext& ctx = *ctxPtr;
  pngFile.seek(0);
  if (!beginPng(pngFile, ctx)) {
    delete ctxPtr;
    return false;
  }

  if (ctx.interlaced) {
    const bool ok = decodeInterlacedAndRender(ctx, renderCtx, outW, outH, srcX, srcY, srcW, srcH);
    releasePng(ctx);
    delete ctxPtr;
    return ok;
  }

  uint8_t* graySrc = static_cast<uint8_t*>(malloc(static_cast<size_t>(ctx.width)));
  uint8_t* grayDst = static_cast<uint8_t*>(malloc(static_cast<size_t>(outW)));
  uint8_t* alphaSrc = renderCtx.preserveTransparency ? static_cast<uint8_t*>(malloc(static_cast<size_t>(ctx.width))) : nullptr;
  uint8_t* alphaDst = renderCtx.preserveTransparency ? static_cast<uint8_t*>(malloc(static_cast<size_t>(outW))) : nullptr;
  if (!graySrc || !grayDst || (renderCtx.preserveTransparency && (!alphaSrc || !alphaDst))) {
    free(graySrc);
    free(grayDst);
    free(alphaSrc);
    free(alphaDst);
    releasePng(ctx);
    delete ctxPtr;
    return false;
  }

  int currentSrcY = -1;
  bool truncatedAtEof = false;
  PngServiceBudget service;
  for (int oy = 0; oy < outH; oy++) {
    service.service();
    const int sy = srcY + (outH <= 1 ? 0 : std::min(srcH - 1, (oy * srcH) / outH));
    while (currentSrcY < sy) {
      if (truncatedAtEof) {
        currentSrcY = sy;
        break;
      }
      service.service();
      if (!decodeScanline(ctx)) {
        if (ctx.idatFinished && currentSrcY >= 0) {



          truncatedAtEof = true;
          currentSrcY = sy;
          break;
        }
        free(graySrc);
        free(grayDst);
        free(alphaSrc);
        free(alphaDst);
        releasePng(ctx);
        delete ctxPtr;
        return false;
      }
      if (currentSrcY + 1 == sy) {
        convertScanlineToGray(ctx, graySrc, alphaSrc);
      }
      advanceScanline(ctx);
      currentSrcY++;
    }

    for (int ox = 0; ox < outW; ox++) {
      const int sx = srcX + (outW <= 1 ? 0 : std::min(srcW - 1, (ox * srcW) / outW));
      grayDst[ox] = graySrc[sx];
      if (alphaDst) alphaDst[ox] = alphaSrc[sx];
    }
    if (!drawGrayRow(renderCtx, grayDst, alphaDst, outW, oy)) {
      free(graySrc);
      free(grayDst);
      free(alphaSrc);
      free(alphaDst);
      releasePng(ctx);
      delete ctxPtr;
      return false;
    }
  }

  free(graySrc);
  free(grayDst);
  free(alphaSrc);
  free(alphaDst);
  releasePng(ctx);
  delete ctxPtr;
  return true;
}
}

bool PngRender::render(FsFile& pngFile, int x, int y, int targetWidth, int targetHeight, bool cropToFill,
                       const ImageRenderMode mode, const float cropAnchorX, JpegLevelCapture* capture,
                       const bool preserveTransparency, const float cropAnchorY, const bool quality) const {
  if (!pngFile || targetWidth <= 0 || targetHeight <= 0) return false;

  int sourceW = 0;
  int sourceH = 0;
  if (!getDimensions(pngFile, &sourceW, &sourceH)) return false;

  int srcX = 0;
  int srcY = 0;
  int srcW = sourceW;
  int srcH = sourceH;
  int outW = targetWidth;
  int outH = targetHeight;
  if (cropToFill) {
    const float sx = static_cast<float>(targetWidth) / static_cast<float>(sourceW);
    const float sy = static_cast<float>(targetHeight) / static_cast<float>(sourceH);
    const float scale = std::max(sx, sy);
    srcW = std::max(1, static_cast<int>(targetWidth / scale));
    srcH = std::max(1, static_cast<int>(targetHeight / scale));
    const float anchorX = std::max(0.0f, std::min(1.0f, cropAnchorX));
    const float anchorY = std::max(0.0f, std::min(1.0f, cropAnchorY));
    srcX = std::max(0, static_cast<int>((sourceW - srcW) * anchorX));
    srcY = std::max(0, static_cast<int>((sourceH - srcH) * anchorY));
  } else {
    const float sx = static_cast<float>(targetWidth) / static_cast<float>(sourceW);
    const float sy = static_cast<float>(targetHeight) / static_cast<float>(sourceH);
    const float scale = std::min(sx, sy);
    outW = std::max(1, static_cast<int>(sourceW * scale));
    outH = std::max(1, static_cast<int>(sourceH * scale));
  }

  const int drawX = x + (targetWidth - outW) / 2;
  const int drawY = y + (targetHeight - outH) / 2;
  FourToneImageDitherer* twoBitDitherer = nullptr;
  Atkinson1BitDitherer* oneBitDitherer = nullptr;
  std::unique_ptr<uint8_t[]> packedOneBitRow;
  if (mode == ImageRenderMode::TwoBit) {
    twoBitDitherer = new (std::nothrow) FourToneImageDitherer(outW);
  } else {
    oneBitDitherer = new (std::nothrow) Atkinson1BitDitherer(outW);
    if (!preserveTransparency) {
      packedOneBitRow.reset(new (std::nothrow) uint8_t[(static_cast<size_t>(outW) + 7u) / 8u]);
    }
  }
  if ((mode == ImageRenderMode::TwoBit && (!twoBitDitherer || !twoBitDitherer->ok())) ||
      (mode == ImageRenderMode::OneBit && (!oneBitDitherer || (!preserveTransparency && !packedOneBitRow)))) {
    delete twoBitDitherer;
    delete oneBitDitherer;
    return false;
  }

  if (capture && mode == ImageRenderMode::TwoBit) {
    const size_t pixelCount = static_cast<size_t>(outW) * static_cast<size_t>(outH);
    const size_t needed = (pixelCount + 3) / 4;
    capture->captured = false;
    if (needed > 0 && needed <= capture->capacity && capture->values) {
      capture->width = outW;
      capture->height = outH;
      capture->drawOffsetX = drawX;
      capture->drawOffsetY = drawY;
      memset(capture->values, 0, needed);
      capture->captured = true;
    } else {
      capture = nullptr;
    }
  } else if (capture && capture->gray16Values) {
    const size_t pixelCount = static_cast<size_t>(outW) * static_cast<size_t>(outH);
    const size_t needed = (pixelCount + 1u) / 2u;
    if (needed > 0 && needed <= capture->gray16Capacity) {
      capture->width = outW;
      capture->height = outH;
      capture->drawOffsetX = drawX;
      capture->drawOffsetY = drawY;
      capture->gray16Captured = true;
      memset(capture->gray16Values, 0, needed);
    } else {
      capture = nullptr;
    }
  } else {
    capture = nullptr;
  }

  RenderContext ctx = {.renderer = &renderer_,
                       .x = drawX,
                       .y = drawY,
                       .width = outW,
                       .mode = mode,
                       .quality = quality,
                       .twoBitDitherer = twoBitDitherer,
                       .oneBitDitherer = oneBitDitherer,
                       .capture = capture,
                       .preserveTransparency = preserveTransparency,
                       .packedOneBitRow = packedOneBitRow.get()};
  const bool ok = decodeAndRender(pngFile, ctx, outW, outH, srcX, srcY, srcW, srcH);
  delete twoBitDitherer;
  delete oneBitDitherer;
  return ok;
}

bool PngRender::fromPath(const std::string& path, int x, int y, int targetWidth, int targetHeight, bool cropToFill,
                         const ImageRenderMode mode, const float cropAnchorX, JpegLevelCapture* capture,
                         const bool preserveTransparency, const float cropAnchorY, const bool quality) const {
  FsFile file;
  if (!SdMan.openFileForRead("PNG", path, file)) return false;
  const bool ok = render(file, x, y, targetWidth, targetHeight, cropToFill, mode, cropAnchorX, capture,
                         preserveTransparency, cropAnchorY, quality);
  file.close();
  return ok;
}

bool PngRender::getDimensions(FsFile& pngFile, int* outW, int* outH) {
  if (!outW || !outH || !pngFile) return false;
  *outW = 0;
  *outH = 0;
  const uint32_t pos = pngFile.position();
  pngFile.seek(0);

  uint8_t sig[8];
  uint32_t ihdrLen;
  uint32_t width;
  uint32_t height;
  uint8_t ihdrType[4];
  const bool ok = pngFile.read(sig, 8) == 8 && memcmp(sig, kPngSignature, 8) == 0 && readBE32(pngFile, ihdrLen) &&
                  pngFile.read(ihdrType, 4) == 4 && memcmp(ihdrType, "IHDR", 4) == 0 && ihdrLen >= 13 &&
                  readBE32(pngFile, width) && readBE32(pngFile, height) && width > 0 && height > 0 &&
                  width <= kPngMaxSourceWidth && height <= kPngMaxSourceHeight;
  if (ok) {
    *outW = static_cast<int>(width);
    *outH = static_cast<int>(height);
  }
  pngFile.seek(pos);
  return ok;
}

bool PngRender::getDimensions(const std::string& path, int* outW, int* outH) {
  FsFile file;
  if (!SdMan.openFileForRead("PNG", path, file)) return false;
  const bool ok = getDimensions(file, outW, outH);
  file.close();
  return ok;
}
