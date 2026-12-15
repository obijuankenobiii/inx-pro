/**
 * @file BitmapRender.cpp
 */
#include "BitmapRender.h"

#include <Arduino.h>
#include <esp_task_wdt.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "BitmapUtil.h"
#include "GfxRenderer.h"

namespace {
/** Corner radius shared with RectangleRender so bitmap masks and card borders
 * have identical geometry at every corner. */
int roundedRectCornerRadius(const int width, const int height) {
  const int m = std::min(width, height);
  if (m < 5) {
    return 1;
  }
  int r = m / 14;
  if (r < 2) {
    r = 2;
  }
  if (2 * r > m) {
    r = m / 2;
  }
  return std::max(1, r);
}

int cornerSpanFromRy(const int r, const int ry) {
  const int inner = r * r - ry * ry;
  if (inner <= 0) {
    return 0;
  }
  return static_cast<int>(std::sqrt(static_cast<double>(inner)));
}

int roundedOutsideRadius(const int width, const int height, const bool subtle) {
  if (!subtle) return roundedRectCornerRadius(width, height);

  // Keep image masks identical to RectangleRender's subtle geometry. Using a
  // fraction of the normal radius made the bitmap mask smaller than the
  // rounded thumbnail frame, exposing sharp paper corners over a dithered
  // carousel background.
  const int m = std::min(width, height);
  if (m < 5) return 1;
  int r = m / 25;
  if (r < 2) r = 2;
  if (2 * r > m) r = m / 2;
  return std::max(1, r);
}

/** Same interior as `fillRect(..., rounded=true)` — O(1) per pixel (must match fillRect scanlines). */
bool pixelInRoundedRectFillShape(const int px, const int py, const int x, const int y, const int w, const int h,
                                 const int radius) {
  if (px < x || px >= x + w || py < y || py >= y + h) {
    return false;
  }
  if (w < 3 || h < 3) {
    return true;
  }
  if (py >= y + radius && py < y + h - radius) {
    return true;
  }
  const int fromTop = py - y;
  if (fromTop < radius) {
    const int span = cornerSpanFromRy(radius, radius - fromTop);
    return px >= x + radius - span && px < x + w - radius + span;
  }
  const int fromBottom = (y + h - 1) - py;
  if (fromBottom < radius) {
    const int span = cornerSpanFromRy(radius, radius - fromBottom);
    return px >= x + radius - span && px < x + w - radius + span;
  }
  return true;
}

/** Pixels outside the rounded rect (same geometry as `fillRect` with `rounded`). */
void maskBitmapCornersOutsideRounded(const GfxRenderer& gfx, const int x, const int y, const int drawnW,
                                     const int drawnH, const BitmapRender::RoundedOutside style) {
  if (style == BitmapRender::RoundedOutside::None) {
    return;
  }
  if (drawnW < 3 || drawnH < 3) {
    return;
  }
  const bool subtle = style == BitmapRender::RoundedOutside::SubtlePaperOutside ||
                      style == BitmapRender::RoundedOutside::SubtleSparseInkAlignedOutside;
  const int r = roundedOutsideRadius(drawnW, drawnH, subtle);
  if (r < 1) {
    return;
  }
  const int sw = gfx.getScreenWidth();
  const int sh = gfx.getFullScreenHeight();

  auto applyCorner = [&](const int px, const int py) {
    if (px < 0 || px >= sw || py < 0 || py >= sh) {
      return;
    }
    if (style == BitmapRender::RoundedOutside::PaperOutside ||
        style == BitmapRender::RoundedOutside::SubtlePaperOutside) {
      gfx.drawPixel(px, py, false);
    } else {
      const bool ink = ((px & 1) == 0) && ((py & 1) == 0);
      gfx.drawPixel(px, py, ink);
    }
  };

  for (int cy = 0; cy < r; ++cy) {
    const int py = y + cy;
    const int span = cornerSpanFromRy(r, r - cy);
    for (int px = x; px < x + r - span; ++px) {
      applyCorner(px, py);
    }
  }

  for (int cy = 0; cy < r; ++cy) {
    const int py = y + cy;
    const int span = cornerSpanFromRy(r, r - cy);
    for (int px = x + drawnW - r + span; px < x + drawnW; ++px) {
      applyCorner(px, py);
    }
  }

  for (int cy = 0; cy < r; ++cy) {
    const int py = y + drawnH - 1 - cy;
    const int span = cornerSpanFromRy(r, r - cy);
    for (int px = x; px < x + r - span; ++px) {
      applyCorner(px, py);
    }
  }

  for (int cy = 0; cy < r; ++cy) {
    const int py = y + drawnH - 1 - cy;
    const int span = cornerSpanFromRy(r, r - cy);
    for (int px = x + drawnW - r + span; px < x + drawnW; ++px) {
      applyCorner(px, py);
    }
  }
}

inline bool bwShouldInk2bpp(const uint8_t stage03, const ImageRenderMode mode) {
  const uint8_t st = stage03 & 3u;
  if (mode != ImageRenderMode::TwoBit) {
    return st == 1u || st == 3u;
  }
  return st > 0u;
}

inline bool grayMsbShouldInk2bpp(const uint8_t stage03) {
  const uint8_t st = stage03 & 3u;
  return st == 1u || st == 2u;
}

inline bool grayLsbShouldInk2bpp(const uint8_t stage03) {
  const uint8_t st = stage03 & 3u;
  return st == 1u;
}

inline bool gray2LsbShouldClear2bpp(const uint8_t stage03) {
  const uint8_t st = mapQualityGray2Level(stage03);
  return (st & 0b01u) == 0u;
}

inline bool gray2MsbShouldClear2bpp(const uint8_t stage03) {
  const uint8_t st = mapQualityGray2Level(stage03);
  return (st & 0b10u) == 0u;
}

inline void serviceBitmapRender(uint32_t& lastService) {
  if (millis() - lastService < 8u) {
    return;
  }
  esp_task_wdt_reset();
  yield();
  lastService = millis();
}

void drawBwFrom2bppStage(const GfxRenderer& gfx, const int px, const int py, const uint8_t stage03) {
  const uint8_t v = static_cast<uint8_t>(stage03 & 3u);
  if (FourToneImageDitherer::bwPreviewInkForLevel(v, px, py)) {
    gfx.drawPixel(px, py, true);
  }
}

uint8_t displayLevel2bpp(const uint8_t stage03, const ImageRenderMode mode) {
  const uint8_t level = stage03 & 3u;
  return mode == ImageRenderMode::TwoBit ? adjustTwoBitImageLevelForDisplay(level) : level;
}

/** 1-bpp packed row-major, MSB = left; dimensions are the source bitmap's (width x height). */
bool readIconBitMsbFirst(const uint8_t* bitmap, const int width, const int height, const int sx, const int sy) {
  if (sx < 0 || sy < 0 || sx >= width || sy >= height) {
    return false;
  }
  const int stride = (width + 7) / 8;
  const uint8_t byte = bitmap[sy * stride + sx / 8];
  return (byte & (0x80 >> (sx % 8))) != 0;
}
}

void BitmapRender::render(const Bitmap& bitmap, const int x, const int y, const int maxWidth, const int maxHeight,
                          const float cropX, const float cropY, const RoundedOutside roundedOutside,
                          const ImageRenderMode mode, const float cropAnchorX, const float cropAnchorY) const {
  if (bitmap.is1Bit() && cropX == 0.0f && cropY == 0.0f) {
    oneBit(bitmap, x, y, maxWidth, maxHeight, roundedOutside);
    return;
  }

  float scale = 1.0f;
  bool isScaled = false;
  const float clampedCropAnchorX = std::max(0.0f, std::min(1.0f, cropAnchorX));
  const float clampedCropAnchorY = std::max(0.0f, std::min(1.0f, cropAnchorY));
  const int cropPixX = static_cast<int>(std::floor(bitmap.getWidth() * cropX * clampedCropAnchorX));
  const int cropPixY = static_cast<int>(std::floor(bitmap.getHeight() * cropY * clampedCropAnchorY));

  const float croppedWidth = (1.0f - cropX) * static_cast<float>(bitmap.getWidth());
  const float croppedHeight = (1.0f - cropY) * static_cast<float>(bitmap.getHeight());
  bool hasTargetBounds = false;
  float fitScale = 1.0f;

  if (maxWidth > 0 && croppedWidth > 0.0f) {
    fitScale = static_cast<float>(maxWidth) / croppedWidth;
    hasTargetBounds = true;
  }
  if (maxHeight > 0 && croppedHeight > 0.0f) {
    const float heightScale = static_cast<float>(maxHeight) / croppedHeight;
    fitScale = hasTargetBounds ? std::min(fitScale, heightScale) : heightScale;
    hasTargetBounds = true;
  }

  constexpr float kScaleEps = 1e-5f;
  if (hasTargetBounds && std::abs(fitScale - 1.0f) > kScaleEps) {
    scale = fitScale;
    isScaled = true;
  }
  const bool replicateUpscale = isScaled && scale > 1.0f + kScaleEps;
  const int tFirstY = -cropPixY + (bitmap.isTopDown() ? cropPixY : bitmap.getHeight() - 1 - cropPixY);

  const int contentW =
      std::max(0, std::min(static_cast<int>(std::floor(croppedWidth)), bitmap.getWidth() - cropPixX));
  const int contentH = bitmap.getHeight() - 2 * cropPixY;

  const int drawnW = contentW > 0 ? static_cast<int>(std::floor(static_cast<float>(contentW) * scale)) : 0;
  const int drawnH = contentH > 0 ? static_cast<int>(std::floor(static_cast<float>(contentH) * scale)) : 0;
  const int maskW = maxWidth > 0 ? maxWidth : drawnW;
  const int maskH = maxHeight > 0 ? maxHeight : drawnH;

  const int outRowSize = (bitmap.getWidth() + 3) / 4;
  auto* outRow = static_cast<uint8_t*>(malloc(outRowSize));
  auto* rowBufBytes = static_cast<uint8_t*>(malloc(bitmap.getRowBytes()));
  if (!outRow || !rowBufBytes) {
    free(outRow);
    free(rowBufBytes);
    return;
  }

  auto pixel2bpp = [](const uint8_t* row, const int px) -> uint8_t {
    return static_cast<uint8_t>((row[px / 4] >> (6 - ((px * 2) % 8))) & 0x3);
  };

  auto emitPixel = [&](const int screenX, const int screenY, const uint8_t val) {
    if ((roundedOutside == BitmapRender::RoundedOutside::PaperOutside ||
         roundedOutside == BitmapRender::RoundedOutside::SubtlePaperOutside) &&
        maskW > 0 && maskH > 0) {
      const bool subtleMask = roundedOutside == BitmapRender::RoundedOutside::SubtlePaperOutside;
      const int radius = roundedOutsideRadius(maskW, maskH, subtleMask);
      if (!pixelInRoundedRectFillShape(screenX, screenY, x, y, maskW, maskH, radius)) {
        return;
      }
    }
    const uint8_t displayVal = displayLevel2bpp(val, mode);
    if (gfx.renderMode == GfxRenderer::BW) {
      if (bwShouldInk2bpp(displayVal, mode)) {
        if (mode == ImageRenderMode::TwoBit) {
          gfx.drawPixel(screenX, screenY, true);
        } else {
          drawBwFrom2bppStage(gfx, screenX, screenY, displayVal);
        }
      }
    } else if (gfx.renderMode == GfxRenderer::GRAYSCALE_MSB && grayMsbShouldInk2bpp(displayVal)) {
      gfx.drawPixel(screenX, screenY, false);
    } else if (gfx.renderMode == GfxRenderer::GRAYSCALE_LSB && grayLsbShouldInk2bpp(displayVal)) {
      gfx.drawPixel(screenX, screenY, false);
    } else if (gfx.renderMode == GfxRenderer::GRAY2_LSB && gray2LsbShouldClear2bpp(displayVal)) {
      gfx.drawPixel(screenX, screenY, true);
    } else if (gfx.renderMode == GfxRenderer::GRAY2_MSB && gray2MsbShouldClear2bpp(displayVal)) {
      gfx.drawPixel(screenX, screenY, true);
    }
  };

  uint32_t lastService = millis();
  for (int bmpY = 0; bmpY < (bitmap.getHeight() - cropPixY); bmpY++) {
    serviceBitmapRender(lastService);
    if (bitmap.readNextRow(outRow, rowBufBytes) != BmpReaderError::Ok) {
      free(outRow);
      free(rowBufBytes);
      return;
    }

    if (bmpY < cropPixY) {
      continue;
    }

    const int t = -cropPixY + (bitmap.isTopDown() ? bmpY : bitmap.getHeight() - 1 - bmpY);
    const int uY = bitmap.isTopDown() ? (t - tFirstY) : (tFirstY - t);

    if (replicateUpscale) {
      const int y0 = y + static_cast<int>(std::floor(static_cast<float>(uY) * scale));
      const int y1 = y + static_cast<int>(std::floor(static_cast<float>(uY + 1) * scale));
      if (y0 >= gfx.getFullScreenHeight()) {
        break;
      }
      for (int sy = y0; sy < y1 && sy < gfx.getFullScreenHeight(); ++sy) {
        if (sy < 0) {
          continue;
        }
        for (int bmpX = cropPixX; bmpX < cropPixX + contentW; bmpX++) {
          serviceBitmapRender(lastService);
          const int srcCol = bmpX - cropPixX;
          const int x0 = x + static_cast<int>(std::floor(static_cast<float>(srcCol) * scale));
          const int x1 = x + static_cast<int>(std::floor(static_cast<float>(srcCol + 1) * scale));
          const uint8_t val = pixel2bpp(outRow, bmpX);
          for (int sx = x0; sx < x1 && sx < gfx.getScreenWidth(); ++sx) {
            serviceBitmapRender(lastService);
            if (sx < 0) {
              continue;
            }
            emitPixel(sx, sy, val);
          }
        }
      }
    } else {
      int screenY = t;
      if (isScaled) {
        screenY = static_cast<int>(std::floor(static_cast<float>(t) * scale));
      }
      screenY += y;
      if (screenY >= gfx.getFullScreenHeight()) {
        break;
      }
      if (screenY < 0) {
        continue;
      }

      for (int bmpX = cropPixX; bmpX < cropPixX + contentW; bmpX++) {
        serviceBitmapRender(lastService);
        int screenX = bmpX - cropPixX;
        if (isScaled) {
          screenX = static_cast<int>(std::floor(static_cast<float>(screenX) * scale));
        }
        screenX += x;
        if (screenX >= gfx.getScreenWidth()) {
          break;
        }
        if (screenX < 0) {
          continue;
        }

        const uint8_t val = pixel2bpp(outRow, bmpX);
        emitPixel(screenX, screenY, val);
      }
    }
  }

  if (roundedOutside != BitmapRender::RoundedOutside::None && contentW > 0 && contentH > 0 && maskW > 0 && maskH > 0) {
    maskBitmapCornersOutsideRounded(gfx, x, y, maskW, maskH, roundedOutside);
  }

  free(outRow);
  free(rowBufBytes);
}

void BitmapRender::oneBit(const Bitmap& bitmap, const int x, const int y, const int maxWidth, const int maxHeight,
                          const RoundedOutside roundedOutside) const {
  constexpr float kScaleEps = 1e-5f;
  constexpr float kHuge = 1e9f;
  float scale = 1.0f;
  bool isScaled = false;
  const int bw = bitmap.getWidth();
  const bool hasW = maxWidth > 0;
  const bool hasH = maxHeight > 0;
  if (hasW || hasH) {
    const float fitW = hasW ? static_cast<float>(maxWidth) / static_cast<float>(bw) : kHuge;
    const float fitH = hasH ? static_cast<float>(maxHeight) / static_cast<float>(bitmap.getHeight()) : kHuge;
    const float fitScale = (hasW && hasH) ? std::min(fitW, fitH) : (hasW ? fitW : fitH);
    if (std::abs(fitScale - 1.0f) > kScaleEps) {
      scale = fitScale;
      isScaled = true;
    }
  }
  const bool replicateUpscale = isScaled && scale > 1.0f + kScaleEps;

  const int drawnW = static_cast<int>(std::floor(static_cast<float>(bw) * scale));
  const int drawnH = static_cast<int>(std::floor(static_cast<float>(bitmap.getHeight()) * scale));
  const int maskW = maxWidth > 0 ? maxWidth : drawnW;
  const int maskH = maxHeight > 0 ? maxHeight : drawnH;

  const int outRowSize = (bitmap.getWidth() + 3) / 4;
  auto* outRow = static_cast<uint8_t*>(malloc(outRowSize));
  auto* rowBufBytes = static_cast<uint8_t*>(malloc(bitmap.getRowBytes()));
  if (!outRow || !rowBufBytes) {
    free(outRow);
    free(rowBufBytes);
    return;
  }

  auto pixel2bpp = [](const uint8_t* row, const int px) -> uint8_t {
    return static_cast<uint8_t>((row[px / 4] >> (6 - ((px * 2) % 8))) & 0x3);
  };

  auto emitPixel1 = [&](const int screenX, const int screenY, const uint8_t val) {
    if ((roundedOutside == BitmapRender::RoundedOutside::PaperOutside ||
         roundedOutside == BitmapRender::RoundedOutside::SubtlePaperOutside) &&
        maskW > 0 && maskH > 0) {
      const bool subtleMask = roundedOutside == BitmapRender::RoundedOutside::SubtlePaperOutside;
      const int radius = roundedOutsideRadius(maskW, maskH, subtleMask);
      if (!pixelInRoundedRectFillShape(screenX, screenY, x, y, maskW, maskH, radius)) {
        return;
      }
    }
    if (gfx.renderMode == GfxRenderer::BW) {
      if (bwShouldInk2bpp(val, ImageRenderMode::OneBit)) {
        drawBwFrom2bppStage(gfx, screenX, screenY, val);
      }
    } else if (gfx.renderMode == GfxRenderer::GRAYSCALE_MSB && grayMsbShouldInk2bpp(val)) {
      gfx.drawPixel(screenX, screenY, false);
    } else if (gfx.renderMode == GfxRenderer::GRAYSCALE_LSB && grayLsbShouldInk2bpp(val)) {
      gfx.drawPixel(screenX, screenY, false);
    } else if (gfx.renderMode == GfxRenderer::GRAY2_LSB && gray2LsbShouldClear2bpp(val)) {
      gfx.drawPixel(screenX, screenY, true);
    } else if (gfx.renderMode == GfxRenderer::GRAY2_MSB && gray2MsbShouldClear2bpp(val)) {
      gfx.drawPixel(screenX, screenY, true);
    }
  };

  for (int bmpY = 0; bmpY < bitmap.getHeight(); bmpY++) {
    if (bitmap.readNextRowOneBit(outRow, rowBufBytes) != BmpReaderError::Ok) {
      free(outRow);
      free(rowBufBytes);
      return;
    }

    const int vr = bitmap.isTopDown() ? bmpY : bitmap.getHeight() - 1 - bmpY;

    if (replicateUpscale) {
      const int y0 = y + static_cast<int>(std::floor(static_cast<float>(vr) * scale));
      const int y1 = y + static_cast<int>(std::floor(static_cast<float>(vr + 1) * scale));
      if (y0 >= gfx.getFullScreenHeight()) {
        continue;
      }
      for (int sy = y0; sy < y1 && sy < gfx.getFullScreenHeight(); ++sy) {
        if (sy < 0) {
          continue;
        }
        for (int bmpX = 0; bmpX < bw; bmpX++) {
          const int x0 = x + static_cast<int>(std::floor(static_cast<float>(bmpX) * scale));
          const int x1 = x + static_cast<int>(std::floor(static_cast<float>(bmpX + 1) * scale));
          const uint8_t val = pixel2bpp(outRow, bmpX);
          for (int sx = x0; sx < x1 && sx < gfx.getScreenWidth(); ++sx) {
            if (sx < 0) {
              continue;
            }
            emitPixel1(sx, sy, val);
          }
        }
      }
    } else {
      const int screenY = y + (isScaled ? static_cast<int>(std::floor(static_cast<float>(vr) * scale)) : vr);
      if (screenY >= gfx.getFullScreenHeight()) {
        continue;
      }
      if (screenY < 0) {
        continue;
      }

      for (int bmpX = 0; bmpX < bw; bmpX++) {
        const int screenX = x + (isScaled ? static_cast<int>(std::floor(static_cast<float>(bmpX) * scale)) : bmpX);
        if (screenX >= gfx.getScreenWidth()) {
          break;
        }
        if (screenX < 0) {
          continue;
        }

        const uint8_t val = pixel2bpp(outRow, bmpX);
        emitPixel1(screenX, screenY, val);
      }
    }
  }

  if (roundedOutside != BitmapRender::RoundedOutside::None && maskW > 0 && maskH > 0) {
    maskBitmapCornersOutsideRounded(gfx, x, y, maskW, maskH, roundedOutside);
  }

  free(outRow);
  free(rowBufBytes);
}

void BitmapRender::icon(const uint8_t bitmap[], int x, int y, int width, int height, Orientation orientation,
                        bool invert) const {
  int outW = width;
  int outH = height;
  switch (orientation) {
    case BitmapRender::Orientation::None:
    case BitmapRender::Orientation::Rotate180:
      outW = width;
      outH = height;
      break;
    case BitmapRender::Orientation::Rotate90CW:
    case BitmapRender::Orientation::Rotate270CW:
      outW = height;
      outH = width;
      break;
  }

  for (int dy = 0; dy < outH; ++dy) {
    if ((dy & 7) == 0) {
      esp_task_wdt_reset();
      yield();
    }
    for (int dx = 0; dx < outW; ++dx) {
      int sx = 0;
      int sy = 0;
      switch (orientation) {
        case BitmapRender::Orientation::None:
          sx = dx;
          sy = dy;
          break;
        case BitmapRender::Orientation::Rotate180:
          sx = width - 1 - dx;
          sy = height - 1 - dy;
          break;
        case BitmapRender::Orientation::Rotate90CW:
          sx = height - 1 - dx;
          sy = dy;
          break;
        case BitmapRender::Orientation::Rotate270CW:
          sx = dx;
          sy = width - 1 - dy;
          break;
      }

      const bool ink = !readIconBitMsbFirst(bitmap, width, height, sx, sy);
      if (!ink) {
        continue;
      }
      gfx.drawPixel(x + dx, y + dy, !invert);
    }
  }
}

void BitmapRender::iconScaled(const uint8_t bitmap[], const int x, const int y, const int sourceWidth,
                              const int sourceHeight, const int targetWidth, const int targetHeight,
                              const Orientation orientation, const bool invert) const {
  if (sourceWidth <= 0 || sourceHeight <= 0 || targetWidth <= 0 || targetHeight <= 0) {
    return;
  }

  int orientedSourceW = sourceWidth;
  int orientedSourceH = sourceHeight;
  switch (orientation) {
    case BitmapRender::Orientation::None:
    case BitmapRender::Orientation::Rotate180:
      orientedSourceW = sourceWidth;
      orientedSourceH = sourceHeight;
      break;
    case BitmapRender::Orientation::Rotate90CW:
    case BitmapRender::Orientation::Rotate270CW:
      orientedSourceW = sourceHeight;
      orientedSourceH = sourceWidth;
      break;
  }

  const bool downscaling = targetWidth < orientedSourceW || targetHeight < orientedSourceH;

  auto sourceCoordinates = [&](const int ox, const int oy, int& sx, int& sy) {
    switch (orientation) {
      case BitmapRender::Orientation::None:
        sx = ox;
        sy = oy;
        break;
      case BitmapRender::Orientation::Rotate180:
        sx = sourceWidth - 1 - ox;
        sy = sourceHeight - 1 - oy;
        break;
      case BitmapRender::Orientation::Rotate90CW:
        sx = oy;
        sy = sourceHeight - 1 - ox;
        break;
      case BitmapRender::Orientation::Rotate270CW:
        sx = sourceWidth - 1 - oy;
        sy = ox;
        break;
    }
  };

  for (int dy = 0; dy < targetHeight; ++dy) {
    if ((dy & 7) == 0) {
      esp_task_wdt_reset();
      yield();
    }
    for (int dx = 0; dx < targetWidth; ++dx) {
      if (downscaling) {



        const float sourceX0 = static_cast<float>(dx * orientedSourceW) / targetWidth;
        const float sourceX1 = static_cast<float>((dx + 1) * orientedSourceW) / targetWidth;
        const float sourceY0 = static_cast<float>(dy * orientedSourceH) / targetHeight;
        const float sourceY1 = static_cast<float>((dy + 1) * orientedSourceH) / targetHeight;
        const int firstSourceX = std::max(0, static_cast<int>(std::floor(sourceX0)));
        const int lastSourceX = std::min(orientedSourceW - 1, static_cast<int>(std::ceil(sourceX1)) - 1);
        const int firstSourceY = std::max(0, static_cast<int>(std::floor(sourceY0)));
        const int lastSourceY = std::min(orientedSourceH - 1, static_cast<int>(std::ceil(sourceY1)) - 1);
        float coveredArea = 0.0f;
        float inkArea = 0.0f;
        for (int sourceY = firstSourceY; sourceY <= lastSourceY; ++sourceY) {
          const float yCoverage = std::max(0.0f, std::min(sourceY1, static_cast<float>(sourceY + 1)) -
                                                       std::max(sourceY0, static_cast<float>(sourceY)));
          for (int sourceX = firstSourceX; sourceX <= lastSourceX; ++sourceX) {
            const float area = yCoverage *
                               std::max(0.0f, std::min(sourceX1, static_cast<float>(sourceX + 1)) -
                                                   std::max(sourceX0, static_cast<float>(sourceX)));
            int mappedX = 0;
            int mappedY = 0;
            sourceCoordinates(sourceX, sourceY, mappedX, mappedY);
            coveredArea += area;
            if (!readIconBitMsbFirst(bitmap, sourceWidth, sourceHeight, mappedX, mappedY)) {
              inkArea += area;
            }
          }
        }
        if (coveredArea > 0.0f && inkArea >= coveredArea * 0.40f) {
          gfx.drawPixel(x + dx, y + dy, !invert);
        }
        continue;
      }

      const int ox = std::min(orientedSourceW - 1, (dx * orientedSourceW + targetWidth / 2) / targetWidth);
      const int oy = std::min(orientedSourceH - 1, (dy * orientedSourceH + targetHeight / 2) / targetHeight);
      int sx = 0;
      int sy = 0;
      sourceCoordinates(ox, oy, sx, sy);

      const bool ink = !readIconBitMsbFirst(bitmap, sourceWidth, sourceHeight, sx, sy);
      if (ink) {
        gfx.drawPixel(x + dx, y + dy, !invert);
      }
    }
  }
}

void BitmapRender::maskRoundedOutside(const int x, const int y, const int width, const int height,
                                      const RoundedOutside roundedOutside) const {
  maskBitmapCornersOutsideRounded(gfx, x, y, width, height, roundedOutside);
}

void BitmapRender::transparent(const Bitmap& bitmap, int x, int y, int maxWidth, int maxHeight,
                               uint8_t transparentStage, Orientation orientation) const {
  float scaleX = 1.0f;
  float scaleY = 1.0f;

  int tgtW = bitmap.getWidth();
  int tgtH = bitmap.getHeight();

  if (maxWidth > 0 && tgtW > maxWidth) {
    scaleX = static_cast<float>(maxWidth) / static_cast<float>(tgtW);
  }
  if (maxHeight > 0 && tgtH > maxHeight) {
    scaleY = static_cast<float>(maxHeight) / static_cast<float>(tgtH);
  }

  float scale = std::min(scaleX, scaleY);

  const int outRowSize = (tgtW + 3) / 4;
  const int rowBufBytes = bitmap.getRowBytes();

  auto* outRow = static_cast<uint8_t*>(malloc(outRowSize));
  auto* rowBuf = static_cast<uint8_t*>(malloc(rowBufBytes));

  if (!outRow || !rowBuf) {
    INX_SERIAL.printf("[%lu] [GFX] !! Failed to allocate bitmap row buffers\n", millis());
    free(outRow);
    free(rowBuf);
    return;
  }

  Bitmap* bmp = const_cast<Bitmap*>(&bitmap);
  if (bmp->rewindToData() != BmpReaderError::Ok) {
    INX_SERIAL.printf("[%lu] [GFX] Failed to rewind bitmap\n", millis());
    free(outRow);
    free(rowBuf);
    return;
  }

  for (int bmpY = 0; bmpY < tgtH; bmpY++) {
    if (bmp->readNextRow(outRow, rowBuf) != BmpReaderError::Ok) {
      INX_SERIAL.printf("[%lu] [GFX] Failed to read row %d\n", millis(), bmpY);
      break;
    }

    int srcY = bitmap.isTopDown() ? bmpY : tgtH - 1 - bmpY;
    int destY = y + static_cast<int>(srcY * scale);

    if (destY < 0 || destY >= gfx.getFullScreenHeight()) continue;

    for (int bmpX = 0; bmpX < tgtW; bmpX++) {
      uint8_t val = (outRow[bmpX / 4] >> (6 - ((bmpX * 2) % 8))) & 0x03;

      int destX = x + static_cast<int>(bmpX * scale);
      if (destX < 0 || destX >= gfx.getScreenWidth()) continue;

      bool shouldDraw;
      if (transparentStage == 1) {
        shouldDraw = (val < 3);
      } else {
        shouldDraw = (val == 3);
      }

      if (shouldDraw) {
        if (gfx.renderMode == GfxRenderer::BW) {
          if (bwShouldInk2bpp(val, ImageRenderMode::OneBit)) {
            drawBwFrom2bppStage(gfx, destX, destY, val);
          }
        } else {
          gfx.drawPixel(destX, destY, true);
        }
      }
    }
  }

  free(outRow);
  free(rowBuf);
}

namespace SleepScreenBitmap {

static void renderBitmap1Bit(const GfxRenderer& gfx, const Bitmap& bitmap, const int x, const int y, const int maxWidth,
                             const int maxHeight) {
  float scale = 1.0f;
  bool isScaled = false;
  if (maxWidth > 0 && bitmap.getWidth() > maxWidth) {
    scale = static_cast<float>(maxWidth) / static_cast<float>(bitmap.getWidth());
    isScaled = true;
  }
  if (maxHeight > 0 && bitmap.getHeight() > maxHeight) {
    scale = std::min(scale, static_cast<float>(maxHeight) / static_cast<float>(bitmap.getHeight()));
    isScaled = true;
  }

  const int outRowSize = (bitmap.getWidth() + 3) / 4;
  auto* outRow = static_cast<uint8_t*>(malloc(static_cast<size_t>(outRowSize)));
  auto* rowBufBytes = static_cast<uint8_t*>(malloc(static_cast<size_t>(bitmap.getRowBytes())));
  if (!outRow || !rowBufBytes) {
    free(outRow);
    free(rowBufBytes);
    return;
  }

  for (int bmpY = 0; bmpY < bitmap.getHeight(); bmpY++) {
    if (bitmap.readNextRow(outRow, rowBufBytes) != BmpReaderError::Ok) {
      free(outRow);
      free(rowBufBytes);
      return;
    }

    const int bmpYOffset = bitmap.isTopDown() ? bmpY : bitmap.getHeight() - 1 - bmpY;
    int screenY = y + (isScaled ? static_cast<int>(std::floor(static_cast<float>(bmpYOffset) * scale)) : bmpYOffset);
    if (screenY >= gfx.getFullScreenHeight()) {
      continue;
    }
    if (screenY < 0) {
      continue;
    }

    for (int bmpX = 0; bmpX < bitmap.getWidth(); bmpX++) {
      int screenX = x + (isScaled ? static_cast<int>(std::floor(static_cast<float>(bmpX) * scale)) : bmpX);
      if (screenX >= gfx.getScreenWidth()) {
        break;
      }
      if (screenX < 0) {
        continue;
      }

      const uint8_t val = outRow[bmpX / 4] >> (6 - ((bmpX * 2) % 8)) & 0x3;

      if (val == 1 || val == 3) {
        gfx.drawPixel(screenX, screenY, true);
      }
    }
  }

  free(outRow);
  free(rowBufBytes);
}

}

void BitmapRender::sleepScreen(const Bitmap& bitmap, const int x, const int y, const int maxWidth, const int maxHeight,
                               const float cropX, const float cropY, const bool coverFill,
                               const ImageRenderMode mode) const {
  if (mode == ImageRenderMode::OneBit && bitmap.is1Bit() && cropX == 0.0f && cropY == 0.0f) {
    SleepScreenBitmap::renderBitmap1Bit(gfx, bitmap, x, y, maxWidth, maxHeight);
    return;
  }

  float scale = 1.0f;
  bool isScaled = false;
  const int cropPixX = static_cast<int>(std::floor(static_cast<float>(bitmap.getWidth()) * cropX / 2.0f));
  const int cropPixY = static_cast<int>(std::floor(static_cast<float>(bitmap.getHeight()) * cropY / 2.0f));

  const float croppedWidth = (1.0f - cropX) * static_cast<float>(bitmap.getWidth());
  const float croppedHeight = (1.0f - cropY) * static_cast<float>(bitmap.getHeight());

  const float widthScale = (maxWidth > 0 && croppedWidth > 0.0f) ? static_cast<float>(maxWidth) / croppedWidth : 0.0f;
  const float heightScale =
      (maxHeight > 0 && croppedHeight > 0.0f) ? static_cast<float>(maxHeight) / croppedHeight : 0.0f;

  const bool hasW = maxWidth > 0 && croppedWidth > 0.0f;
  const bool hasH = maxHeight > 0 && croppedHeight > 0.0f;
  float fitScale = 1.0f;
  if (hasW && hasH) {
    fitScale = coverFill ? std::max(widthScale, heightScale) : std::min(widthScale, heightScale);
  } else if (hasW) {
    fitScale = widthScale;
  } else if (hasH) {
    fitScale = heightScale;
  }

  constexpr float kEps = 1e-5f;
  const bool hasTargetBounds = hasW || hasH;
  if (hasTargetBounds) {
    if (coverFill) {
      if (std::fabs(fitScale - 1.0f) > kEps) {
        scale = fitScale;
        isScaled = true;
      }
    } else if (fitScale < 1.0f - kEps) {
      scale = fitScale;
      isScaled = true;
    }
  }

  const bool upscale = isScaled && scale > 1.0f + kEps;

  const int outRowSize = (bitmap.getWidth() + 3) / 4;
  auto* outRow = static_cast<uint8_t*>(malloc(static_cast<size_t>(outRowSize)));
  auto* rowBufBytes = static_cast<uint8_t*>(malloc(static_cast<size_t>(bitmap.getRowBytes())));
  if (!outRow || !rowBufBytes) {
    free(outRow);
    free(rowBufBytes);
    return;
  }

  const int screenW = gfx.getScreenWidth();
  const int screenH = gfx.getFullScreenHeight();

  auto plotSleepPixel = [this, mode](const int sx, const int sy, const uint8_t val) {
    const uint8_t displayVal = displayLevel2bpp(val, mode);
    if (gfx.renderMode == GfxRenderer::BW && bwShouldInk2bpp(displayVal, mode)) {
      gfx.drawPixel(sx, sy);
    } else if (gfx.renderMode == GfxRenderer::GRAYSCALE_MSB && grayMsbShouldInk2bpp(displayVal)) {
      gfx.drawPixel(sx, sy, false);
    } else if (gfx.renderMode == GfxRenderer::GRAYSCALE_LSB && grayLsbShouldInk2bpp(displayVal)) {
      gfx.drawPixel(sx, sy, false);
    } else if (gfx.renderMode == GfxRenderer::GRAY2_LSB && gray2LsbShouldClear2bpp(displayVal)) {
      gfx.drawPixel(sx, sy, true);
    } else if (gfx.renderMode == GfxRenderer::GRAY2_MSB && gray2MsbShouldClear2bpp(displayVal)) {
      gfx.drawPixel(sx, sy, true);
    }
  };

  for (int bmpY = 0; bmpY < (bitmap.getHeight() - cropPixY); bmpY++) {
    if (bitmap.readNextRow(outRow, rowBufBytes) != BmpReaderError::Ok) {
      free(outRow);
      free(rowBufBytes);
      return;
    }

    if (bmpY < cropPixY) {
      continue;
    }

    const float ly = static_cast<float>(-cropPixY + (bitmap.isTopDown() ? bmpY : bitmap.getHeight() - 1 - bmpY));
    float lyEnd = ly;
    if ((bmpY + 1) < (bitmap.getHeight() - cropPixY)) {
      lyEnd = static_cast<float>(-cropPixY + (bitmap.isTopDown() ? (bmpY + 1) : bitmap.getHeight() - 1 - (bmpY + 1)));
    } else {
      lyEnd = ly + (bitmap.isTopDown() ? 1.f : -1.f);
    }

    int syLo = static_cast<int>(std::floor(ly * scale));
    int syHi = static_cast<int>(std::floor(lyEnd * scale));
    if (syLo > syHi) {
      std::swap(syLo, syHi);
    }
    syLo += y;
    syHi += y;
    const int yEnd = std::min(screenH, std::max(syLo + 1, syHi));

    if (syLo >= screenH) {
      break;
    }
    if (yEnd <= 0) {
      continue;
    }

    for (int bmpX = cropPixX; bmpX < bitmap.getWidth() - cropPixX; bmpX++) {
      const int relX = bmpX - cropPixX;
      const uint8_t val = outRow[bmpX / 4] >> (6 - ((bmpX * 2) % 8)) & 0x3;

      if (!isScaled) {
        const int sx = relX + x;
        if (sx >= screenW) {
          break;
        }
        if (sx < 0) {
          continue;
        }
        for (int sy = std::max(0, syLo); sy < yEnd; sy++) {
          plotSleepPixel(sx, sy, val);
        }
      } else if (!upscale) {
        const int screenX = static_cast<int>(std::floor(static_cast<float>(relX) * scale)) + x;
        if (screenX >= screenW) {
          break;
        }
        if (screenX < 0) {
          continue;
        }
        for (int sy = std::max(0, syLo); sy < yEnd; sy++) {
          plotSleepPixel(screenX, sy, val);
        }
      } else {
        const int sx0 = static_cast<int>(std::floor(static_cast<float>(relX) * scale)) + x;
        const int sx1 = static_cast<int>(std::floor(static_cast<float>(relX + 1) * scale)) + x;
        const int xa = std::max(0, std::min(sx0, sx1));
        const int xb = std::min(screenW, std::max(sx0, sx1));
        for (int sx = xa; sx < xb; sx++) {
          for (int sy = std::max(0, syLo); sy < yEnd; sy++) {
            plotSleepPixel(sx, sy, val);
          }
        }
      }
    }
  }

  free(outRow);
  free(rowBufBytes);
}
