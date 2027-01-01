/**
 * @file ImageRender.cpp
 * @brief Definitions for ImageRender.
 */

#include "ImageRender.h"

#include <Arduino.h>
#include <HardwareSerial.h>
#include <SDCardManager.h>

#include <algorithm>
#include <cmath>
#include <memory>

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <esp_heap_caps.h>
#endif

#include "../../src/util/StringUtils.h"
#include "Bitmap.h"
#include "BitmapUtil.h"
#include "GfxRenderer.h"
#include "ImageDisplayCache.h"
#include "../../src/util/SdIoMutex.h"
#include "JpegRender.h"
#include "GifRender.h"
#include "PngRender.h"
#include "ProgressiveCoverCache.h"

namespace {

uint8_t cacheCropAnchor(const float value) {
  return static_cast<uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
}

bool isBookThumbnailPath(const std::string& path) {
  if (path.find("/.metadata/epub/") == std::string::npos && path.find("/.metadata/xtc/") == std::string::npos &&
      path.find("/.metadata/pdf/") == std::string::npos) {
    return false;
  }
  const size_t slash = path.find_last_of('/');
  if (slash == std::string::npos) return false;
  const std::string name = path.substr(slash + 1);
  return name == "thumb.jpg" || name == "thumb-detail-v1.jpg" || name == "thumb.png" || name == "thumb.bmp" || name == "cover.jpg" ||
         name == "cover.png" || name == "cover.bmp";
}

bool isGeneratedBookThumbnailPath(const std::string& path) {
  const size_t slash = path.find_last_of('/');
  if (slash == std::string::npos) return false;
  const std::string name = path.substr(slash + 1);
  return name == "thumb.jpg" || name == "thumb-detail-v1.jpg" || name == "thumb.png" || name == "thumb.bmp";
}

bool renderBookThumbnailCache(GfxRenderer& renderer, const std::string& path, const int x, const int y,
                              const int width, const int height, const ImageDisplayCacheOptions& targetOptions) {




  if ((targetOptions.cacheNamespace != ImageDisplayCacheNamespace::Library &&
       targetOptions.cacheNamespace != ImageDisplayCacheNamespace::Widgets) ||
      !isBookThumbnailPath(path)) {
    return false;
  }







#if defined(FREEINK_DEVICE_EEGO_A4) && FREEINK_DEVICE_EEGO_A4



  if (isGeneratedBookThumbnailPath(path)) return false;
#endif

  ImageDisplayCacheOptions sourceOptions = targetOptions;
  sourceOptions.cropToFill = true;
  sourceOptions.cropAnchor = 128;
  sourceOptions.cropAnchorY = 128;
  sourceOptions.roundedOutside = BitmapRender::RoundedOutside::None;
  sourceOptions.cacheNamespace = ImageDisplayCacheNamespace::Book;
  return ImageDisplayCache::renderResizedFromCache(renderer, path, path, x, y, width, height, sourceOptions,
                                                   targetOptions,
                                                   targetOptions.cacheNamespace == ImageDisplayCacheNamespace::Widgets);
}

class ImageRenderScope {
 public:
  explicit ImageRenderScope(GfxRenderer& renderer) : renderer_(renderer), previous_(renderer.isImageRendering()) {
    renderer_.setImageRendering(true);
  }

  ~ImageRenderScope() { renderer_.setImageRendering(previous_); }

 private:
  GfxRenderer& renderer_;
  bool previous_;
};

}

ImageRender ImageRender::create(GfxRenderer& renderer, const std::string& path) {
  const std::string source = ProgressiveCoverCache::sourceForThumbnail(path);
  return ImageRender(renderer, source, detectFormat(source));
}

ImageRender::Format ImageRender::detectFormat(const std::string& path) {
  if (StringUtils::checkFileExtension(path, ".jpg") || StringUtils::checkFileExtension(path, ".jpeg")) {
    return Format::Jpeg;
  }
  if (StringUtils::checkFileExtension(path, ".png")) {
    return Format::Png;
  }
  if (StringUtils::checkFileExtension(path, ".gif")) {
    return Format::Gif;
  }
  return Format::Bitmap;
}

bool ImageRender::getDimensions(const std::string& path, int* outW, int* outH) {
  return getDimensionsForFormat(path, detectFormat(path), outW, outH);
}

bool ImageRender::getDimensions(int* outW, int* outH) const {
  return getDimensionsForFormat(path_, format_, outW, outH);
}

bool ImageRender::getDimensionsForFormat(const std::string& path, Format format, int* outW, int* outH) {
  SdIoMutex::Lock ioLock;
  if (format == Format::Jpeg) {
    return JpegRender::getDimensions(path, outW, outH);
  }
  if (format == Format::Png) {
    return PngRender::getDimensions(path, outW, outH);
  }
  if (format == Format::Gif) {
    FsFile gif;
    if (!SdMan.openFileForRead("EHP", path, gif)) return false;
    const bool ok = GifRender::getDimensions(gif, outW, outH);
    gif.close();
    return ok;
  }

  FsFile file;
  if (!SdMan.openFileForRead("EHP", path, file)) {
    return false;
  }

  Bitmap bitmap(file);
  const bool ok = bitmap.parseHeaders() == BmpReaderError::Ok;
  if (ok) {
    *outW = bitmap.getWidth();
    *outH = bitmap.getHeight();
  }
  file.close();
  return ok;
}

bool ImageRender::render(int x, int y, int width, int height, const Options& options) const {
  return render(x, y, width, height, options, nullptr);
}

bool ImageRender::renderDisplayCacheOnly(int x, int y, int width, int height, const Options& options) const {
  ImageRenderScope imageScope(renderer_);
  Options effectiveOptions = options;
  ImageDisplayCacheOptions cacheOptions;
  cacheOptions.cropToFill = effectiveOptions.cropToFill;
  cacheOptions.cropAnchor = cacheCropAnchor(effectiveOptions.cropAnchorX);
  cacheOptions.cropAnchorY = cacheCropAnchor(effectiveOptions.cropAnchorY);
  cacheOptions.mode = effectiveOptions.mode;
  cacheOptions.renderPlane = static_cast<uint8_t>(renderer_.getRenderMode());
  cacheOptions.roundedOutside = effectiveOptions.roundedOutside;
  cacheOptions.cacheVariant = effectiveOptions.cacheVariant;
  cacheOptions.quality = effectiveOptions.quality;
  cacheOptions.cacheNamespace = effectiveOptions.cacheNamespace;
  const bool canUseDisplayCache =
      effectiveOptions.useDisplayCache &&
      ((effectiveOptions.mode == ImageRenderMode::OneBit && renderer_.getRenderMode() == GfxRenderer::BW) ||
       effectiveOptions.mode == ImageRenderMode::TwoBit);
  if (!canUseDisplayCache) {
    return false;
  }
  if (ImageDisplayCache::renderIfAvailable(renderer_, path_, x, y, width, height, cacheOptions)) return true;
  return renderBookThumbnailCache(renderer_, path_, x, y, width, height, cacheOptions);
}

bool ImageRender::preloadDisplayCache(int x, int y, int width, int height, const Options& options) const {
  ImageRenderScope imageScope(renderer_);
  Options effectiveOptions = options;
  ImageDisplayCacheOptions cacheOptions;
  cacheOptions.cropToFill = effectiveOptions.cropToFill;
  cacheOptions.cropAnchor = cacheCropAnchor(effectiveOptions.cropAnchorX);
  cacheOptions.cropAnchorY = cacheCropAnchor(effectiveOptions.cropAnchorY);
  cacheOptions.mode = effectiveOptions.mode;
  cacheOptions.renderPlane = static_cast<uint8_t>(renderer_.getRenderMode());
  cacheOptions.roundedOutside = effectiveOptions.roundedOutside;
  cacheOptions.cacheVariant = effectiveOptions.cacheVariant;
  cacheOptions.quality = effectiveOptions.quality;
  cacheOptions.cacheNamespace = effectiveOptions.cacheNamespace;
  const bool canUseDisplayCache =
      effectiveOptions.useDisplayCache &&
      ((effectiveOptions.mode == ImageRenderMode::OneBit && renderer_.getRenderMode() == GfxRenderer::BW) ||
       effectiveOptions.mode == ImageRenderMode::TwoBit);
  return canUseDisplayCache &&
         ImageDisplayCache::preloadIfAvailable(renderer_, path_, x, y, width, height, cacheOptions);
}

bool ImageRender::render(int x, int y, int width, int height, const Options& options,
                         JpegLevelCapture* jpegCapture) const {
  ImageRenderScope imageScope(renderer_);
  Options effectiveOptions = options;
  if (format_ == Format::Png) {
    if (!effectiveOptions.preserveTransparency && renderer_.getRenderMode() != GfxRenderer::BW) {
      renderer_.rectangle.fill(x, y, width, height, false);
    }
  }





  if (renderer_.isDarkMode() && renderer_.getRenderMode() == GfxRenderer::BW &&
      !effectiveOptions.preserveTransparency) {
    renderer_.rectangle.fill(x, y, width, height, false);
  }
  ImageDisplayCacheOptions cacheOptions;
  cacheOptions.cropToFill = effectiveOptions.cropToFill;
  cacheOptions.cropAnchor = cacheCropAnchor(effectiveOptions.cropAnchorX);
  cacheOptions.cropAnchorY = cacheCropAnchor(effectiveOptions.cropAnchorY);
  cacheOptions.mode = effectiveOptions.mode;
  cacheOptions.renderPlane = static_cast<uint8_t>(renderer_.getRenderMode());
  cacheOptions.roundedOutside = effectiveOptions.roundedOutside;
  cacheOptions.cacheVariant = effectiveOptions.cacheVariant;
  cacheOptions.quality = effectiveOptions.quality;
  cacheOptions.cacheNamespace = effectiveOptions.cacheNamespace;
  const bool canUseDisplayCache =
      effectiveOptions.useDisplayCache &&
      ((effectiveOptions.mode == ImageRenderMode::OneBit && renderer_.getRenderMode() == GfxRenderer::BW) ||
       effectiveOptions.mode == ImageRenderMode::TwoBit);
  if (canUseDisplayCache && !(jpegCapture && jpegCapture->captured)) {
    const bool cacheHit = ImageDisplayCache::renderIfAvailable(renderer_, path_, x, y, width, height, cacheOptions);
    if (cacheHit) {
      return true;
    }
    if (renderBookThumbnailCache(renderer_, path_, x, y, width, height, cacheOptions)) {
      return true;
    }
  }




  if (renderer_.shouldDeferImageDecode()) {
    renderer_.noteDeferredImageDecode();
    return false;
  }

  bool ok = false;
  {
    SdIoMutex::Lock ioLock;
    if (jpegCapture && jpegCapture->captured) {
      JpegRender(renderer_).replayCapture(*jpegCapture, effectiveOptions.mode);
      ok = true;
    } else if (format_ == Format::Jpeg) {
      JpegRender jpeg(renderer_);
      const std::string decodeSource = ProgressiveCoverCache::prepare(path_, width, height);
      ok = jpeg.fromPath(decodeSource, x, y, width, height, effectiveOptions.cropToFill, effectiveOptions.mode,
                         effectiveOptions.quality, jpegCapture, effectiveOptions.cropAnchorX,
                         effectiveOptions.cropAnchorY, effectiveOptions.fastQuality);
    } else if (format_ == Format::Gif) {
      FsFile gif;
      if (SdMan.openFileForRead("EHP", path_, gif)) {
        GifRender gif_(renderer_);
        ok = gif_.render(gif, x, y, width, height, effectiveOptions.cropToFill, effectiveOptions.mode,
                         effectiveOptions.quality, jpegCapture, effectiveOptions.cropAnchorX,
                         effectiveOptions.cropAnchorY);
        gif.close();
      }
    } else if (format_ == Format::Png) {
      PngRender png(renderer_);
      ok = png.fromPath(path_, x, y, width, height, effectiveOptions.cropToFill, effectiveOptions.mode,
                        effectiveOptions.cropAnchorX, jpegCapture, effectiveOptions.preserveTransparency,
                        effectiveOptions.cropAnchorY, effectiveOptions.quality);
    } else {
      FsFile file;
      if (!SdMan.openFileForRead("EHP", path_, file)) {
        INX_SERIAL.printf("[PAGEIMG] Failed to open image file: %s\n", path_.c_str());
        return false;
      }

      Bitmap bitmap(file);
      ok = bitmap.parseHeaders() == BmpReaderError::Ok;
      if (ok) {
        float cropX = 0.f;
        float cropY = 0.f;
        if (effectiveOptions.cropToFill && bitmap.getWidth() > 0 && bitmap.getHeight() > 0 && width > 0 && height > 0) {
          const float imageRatio = static_cast<float>(bitmap.getWidth()) / static_cast<float>(bitmap.getHeight());
          const float targetRatio = static_cast<float>(width) / static_cast<float>(height);
          if (imageRatio > targetRatio) {
            cropX = 1.0f - (targetRatio / imageRatio);
          } else {
            cropY = 1.0f - (imageRatio / targetRatio);
          }
        }
        renderer_.bitmap.render(bitmap, x, y, width, height, cropX, cropY, effectiveOptions.roundedOutside,
                                effectiveOptions.mode, effectiveOptions.cropAnchorX, effectiveOptions.cropAnchorY);
      }
      file.close();
    }
  }

  if (ok && effectiveOptions.roundedOutside != BitmapRender::RoundedOutside::None) {
    renderer_.bitmap.maskRoundedOutside(x, y, width, height, effectiveOptions.roundedOutside);
  }

  if (ok && canUseDisplayCache) {
    if (effectiveOptions.asyncDisplayCache) {
      ImageDisplayCache::storeAsync(renderer_, path_, x, y, width, height, cacheOptions);
    } else {
      ImageDisplayCache::store(renderer_, path_, x, y, width, height, cacheOptions);
    }
  }
  return ok;
}

bool ImageRender::displayCachedTwoBit(int x, int y, int width, int height, const Options& options,
                                      const bool quality) const {
  ImageRenderScope imageScope(renderer_);
  if (!options.useDisplayCache) {
    return false;
  }
  const bool effectiveQuality = quality;
  ImageDisplayCacheOptions cacheOptions;
  cacheOptions.cropToFill = options.cropToFill;
  cacheOptions.cropAnchor = cacheCropAnchor(options.cropAnchorX);
  cacheOptions.cropAnchorY = cacheCropAnchor(options.cropAnchorY);
  cacheOptions.mode = ImageRenderMode::TwoBit;
  cacheOptions.roundedOutside = options.roundedOutside;
  cacheOptions.cacheVariant = options.cacheVariant;
  cacheOptions.quality = effectiveQuality;
  cacheOptions.cacheNamespace = options.cacheNamespace;
  const bool hit = ImageDisplayCache::displayTwoBitIfAvailable(renderer_, path_, x, y, width, height, cacheOptions,
                                                               effectiveQuality, options.fastQuality);
  return hit;
}

bool ImageRender::hasCachedTwoBit(int x, int y, int width, int height, const Options& options,
                                  const bool quality) const {
  if (!options.useDisplayCache) {
    return false;
  }
  const bool effectiveQuality = quality;
  ImageDisplayCacheOptions cacheOptions;
  cacheOptions.cropToFill = options.cropToFill;
  cacheOptions.cropAnchor = cacheCropAnchor(options.cropAnchorX);
  cacheOptions.cropAnchorY = cacheCropAnchor(options.cropAnchorY);
  cacheOptions.mode = ImageRenderMode::TwoBit;
  cacheOptions.roundedOutside = options.roundedOutside;
  cacheOptions.cacheVariant = options.cacheVariant;
  cacheOptions.quality = effectiveQuality;
  cacheOptions.cacheNamespace = options.cacheNamespace;
  return ImageDisplayCache::hasCachedTwoBit(renderer_, path_, x, y, width, height, cacheOptions, effectiveQuality);
}

bool ImageRender::hasCachedGrayscale(int x, int y, int width, int height, const Options& options,
                                     const bool quality) const {
  if (!options.useDisplayCache) {
    return false;
  }
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  if (quality && !options.fastQuality && renderer_.supportsGray16Image() &&
      (format_ == Format::Jpeg || format_ == Format::Png || format_ == Format::Gif)) {
    // Match the native presentation key; a valid .irdc4 does not require a
    // second .irdc2 entry or a fresh progressive JPEG decode.
    ImageDisplayCacheOptions nativeOptions;
    nativeOptions.cropToFill = options.cropToFill;
    nativeOptions.roundedOutside = options.roundedOutside;
    nativeOptions.cacheVariant = options.cacheVariant;
    nativeOptions.quality = true;
    nativeOptions.cacheNamespace = options.cacheNamespace;
    if (ImageDisplayCache::hasGray16(renderer_, path_, x, y, width, height, nativeOptions)) return true;
  }
#endif
  const bool effectiveQuality = quality;
  ImageDisplayCacheOptions cacheOptions;
  cacheOptions.cropToFill = options.cropToFill;
  cacheOptions.mode = ImageRenderMode::TwoBit;
  cacheOptions.cropAnchor = cacheCropAnchor(options.cropAnchorX);
  cacheOptions.cropAnchorY = cacheCropAnchor(options.cropAnchorY);
  cacheOptions.roundedOutside = options.roundedOutside;
  cacheOptions.cacheVariant = options.cacheVariant;
  cacheOptions.quality = effectiveQuality;
  cacheOptions.cacheNamespace = options.cacheNamespace;
  return ImageDisplayCache::hasCombinedTwoBit(renderer_, path_, x, y, width, height, cacheOptions);
}

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
bool ImageRender::composeNativeGrayscale(const int x, const int y, const int width, const int height,
                                         const Options& options) const {
  if (renderer_.getRenderMode() != GfxRenderer::NATIVE_GRAY16 || width <= 0 || height <= 0 ||
      (format_ != Format::Jpeg && format_ != Format::Png && format_ != Format::Gif)) return false;
  ImageDisplayCacheOptions cacheOptions;
  cacheOptions.cropToFill = options.cropToFill;
  cacheOptions.cropAnchor = cacheCropAnchor(options.cropAnchorX);
  cacheOptions.cropAnchorY = cacheCropAnchor(options.cropAnchorY);
  cacheOptions.roundedOutside = options.roundedOutside;
  cacheOptions.cacheVariant = options.cacheVariant;
  cacheOptions.quality = options.quality;
  cacheOptions.cacheNamespace = options.cacheNamespace;
  if (options.useDisplayCache &&
      ImageDisplayCache::renderGray16IfAvailable(renderer_, path_, x, y, width, height, cacheOptions,
                                                false, /*compose=*/true)) {
    if (!options.quality) renderer_.quantizeGrayscale16Image({x, y, width, height});
    return true;
  }

  renderer_.rectangle.fill(x, y, width, height, false);
  bool decoded = format_ == Format::Jpeg &&
      JpegRender(renderer_).fromPathNativeGray16(path_, x, y, width, height, options.cropToFill,
                                                options.cropAnchorX, options.cropAnchorY);
  if (!decoded) {
    const size_t bytes = (static_cast<size_t>(width) * height + 1u) / 2u;
    auto* levels = static_cast<uint8_t*>(heap_caps_calloc(bytes, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!levels) return false;
    JpegLevelCapture capture;
    capture.gray16Values = levels;
    capture.gray16Capacity = bytes;
    Options decodeOptions = options;
    decodeOptions.mode = ImageRenderMode::OneBit;
    decodeOptions.quality = decodeOptions.fastQuality = decodeOptions.useDisplayCache = false;
    decoded = render(x, y, width, height, decodeOptions, &capture);
    const int offsetX = capture.drawOffsetX - x, offsetY = capture.drawOffsetY - y;
    decoded = decoded && capture.gray16Captured && capture.width > 0 && capture.height > 0 &&
              offsetX >= 0 && offsetY >= 0 && offsetX + capture.width <= width && offsetY + capture.height <= height;
    if (decoded) {
      for (int row = 0; row < capture.height; ++row) {
        for (int col = 0; col < capture.width; ++col) {
          const size_t pixel = static_cast<size_t>(row) * capture.width + col;
          const uint8_t value = (levels[pixel / 2u] >> ((pixel & 1u) ? 0 : 4)) & 15;
          renderer_.drawGrayscale16Pixel(capture.drawOffsetX + col, capture.drawOffsetY + row, value);
        }
      }
    }
    heap_caps_free(levels);
  }
  if (decoded && !options.quality) renderer_.quantizeGrayscale16Image({x, y, width, height});
  if (decoded && options.useDisplayCache)
    ImageDisplayCache::storeGray16(renderer_, path_, x, y, width, height, cacheOptions,
                                   renderer_.getGrayscale16Buffer());
  return decoded;
}
#endif

bool ImageRender::displayGrayscale(int x, int y, int width, int height, const Options& options,
                                   const bool quality, const std::function<void()>& overlay) const {
  ImageRenderScope imageScope(renderer_);

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // During page composition this decodes/copies pixels only. The page owns
  // the single full-screen commit after all AA text and images are ready.
  if (renderer_.getRenderMode() == GfxRenderer::NATIVE_GRAY16)
    return composeNativeGrayscale(x, y, width, height, options);
  const bool nativeGray16Eligible = quality && !options.fastQuality && !overlay && renderer_.supportsGray16Image() &&
                                    (format_ == Format::Jpeg || format_ == Format::Png || format_ == Format::Gif);
  if (quality) {
    INX_SERIAL.printf("[%lu] [IMAGE][GRAY16] attempt path=%s format=%d eligible=%d fast=%d window=%d\n", millis(),
                      path_.c_str(), static_cast<int>(format_), nativeGray16Eligible ? 1 : 0,
                      options.fastQuality ? 1 : 0,
                      (x == 0 && y == 0 && width == renderer_.getScreenWidth() &&
                       height == renderer_.getFullScreenHeight()) ? 0 : 1);
  }
  if (nativeGray16Eligible) {
    ImageDisplayCacheOptions gray16CacheOptions;
    gray16CacheOptions.cropToFill = options.cropToFill;
    gray16CacheOptions.roundedOutside = options.roundedOutside;
    gray16CacheOptions.cacheVariant = options.cacheVariant;
    gray16CacheOptions.quality = true;
    gray16CacheOptions.cacheNamespace = options.cacheNamespace;
    const bool fullScreenNativeImage = x == 0 && y == 0 && width == renderer_.getScreenWidth() &&
                                       height == renderer_.getFullScreenHeight();
    if (options.useDisplayCache &&
        ImageDisplayCache::renderGray16IfAvailable(renderer_, path_, x, y, width, height, gray16CacheOptions,
                                                   options.fastQuality)) {
      return true;
    }

    // JPEGDEC already has a streaming grayscale decoder.  Write those rows
    // directly into the native framebuffer instead of capturing an image-sized
    // buffer and rotating a second full-screen buffer afterward.
    if (format_ == Format::Jpeg && renderer_.beginGrayscale16()) {
      JpegRender jpeg(renderer_);
      const bool decoded = jpeg.fromPathNativeGray16(path_, x, y, width, height, options.cropToFill,
                                                     options.cropAnchorX, options.cropAnchorY);
      bool shown = false;
      if (decoded) {
        const uint8_t* nativeGray16 = renderer_.getGrayscale16Buffer();
        if (nativeGray16) {
          const bool fullScreenNativeImage = x == 0 && y == 0 && width == renderer_.getScreenWidth() &&
                                             height == renderer_.getFullScreenHeight();
          shown = fullScreenNativeImage
                      ? renderer_.displayGray16Image(nativeGray16, true, options.fastQuality)
                      : renderer_.displayGray16ImageWindow(nativeGray16, {x, y, width, height}, true,
                                                           options.fastQuality);
          INX_SERIAL.printf("[%lu] [IMAGE][GRAY16] direct-native result=%d decoded=%d rect=%d,%d %dx%d\n",
                            millis(), shown ? 1 : 0, decoded ? 1 : 0, x, y, width, height);
          if (shown && options.useDisplayCache) {
            ImageDisplayCache::storeGray16(renderer_, path_, x, y, width, height, gray16CacheOptions,
                                           nativeGray16);
          }
        }
      }
      renderer_.cancelGrayscale16();
      if (shown) return true;
    }

    const size_t logicalPixels = static_cast<size_t>(width) * height;
    const size_t logicalBytes = (logicalPixels + 1u) / 2u;
    auto* logicalGray16 =
        static_cast<uint8_t*>(heap_caps_calloc(logicalBytes, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (logicalGray16) {
      JpegLevelCapture capture;
      capture.gray16Values = logicalGray16;
      capture.gray16Capacity = logicalBytes;
      Options nativeOptions = options;
      nativeOptions.mode = ImageRenderMode::OneBit;
      nativeOptions.quality = false;
      nativeOptions.fastQuality = false;
      nativeOptions.useDisplayCache = false;
      const bool decoded = render(x, y, width, height, nativeOptions, &capture);
      bool shown = false;


      const int localOffsetX = capture.drawOffsetX - x;
      const int localOffsetY = capture.drawOffsetY - y;
      const bool capturedImage = decoded && capture.gray16Captured && capture.width > 0 && capture.height > 0 &&
                                 localOffsetX >= 0 && localOffsetY >= 0 &&
                                 localOffsetX + capture.width <= width && localOffsetY + capture.height <= height;
      if (capturedImage) {
        const uint16_t nativeWidth = renderer_.getPanelWidth();
        const uint16_t nativeHeight = renderer_.getPanelHeight();
        const size_t nativeBytes = (static_cast<size_t>(nativeWidth) * nativeHeight + 1u) / 2u;
        auto* nativeGray16 =
            static_cast<uint8_t*>(heap_caps_calloc(nativeBytes, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        auto* fullLogicalGray16 =
            static_cast<uint8_t*>(heap_caps_calloc(logicalBytes, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (nativeGray16 && fullLogicalGray16) {


          for (int ly = 0; ly < capture.height; ++ly) {
            for (int lx = 0; lx < capture.width; ++lx) {
              const size_t sourceIndex = static_cast<size_t>(ly) * capture.width + lx;
              const uint8_t sourcePacked = logicalGray16[sourceIndex / 2u];
              const uint8_t level = (sourceIndex & 1u) == 0u ? static_cast<uint8_t>(sourcePacked >> 4)
                                                            : static_cast<uint8_t>(sourcePacked & 0x0F);
              const size_t targetIndex = static_cast<size_t>(localOffsetY + ly) * width + localOffsetX + lx;
              uint8_t& targetPacked = fullLogicalGray16[targetIndex / 2u];
              if ((targetIndex & 1u) == 0u) {
                targetPacked = static_cast<uint8_t>((level << 4) | (targetPacked & 0x0F));
              } else {
                targetPacked = static_cast<uint8_t>((targetPacked & 0xF0) | level);
              }
            }
          }

          auto readLogical = [&](const int lx, const int ly) -> uint8_t {
            const size_t index = static_cast<size_t>(ly) * width + lx;
            const uint8_t packed = fullLogicalGray16[index / 2u];
            return (index & 1u) == 0u ? static_cast<uint8_t>(packed >> 4) : static_cast<uint8_t>(packed & 0x0F);
          };
          auto writeNative = [&](const int nx, const int ny, const uint8_t level) {
            const size_t index = static_cast<size_t>(ny) * nativeWidth + nx;
            uint8_t& packed = nativeGray16[index / 2u];
            if ((index & 1u) == 0u) packed = static_cast<uint8_t>((level << 4) | (packed & 0x0F));
            else packed = static_cast<uint8_t>((packed & 0xF0) | level);
          };
          for (int ly = 0; ly < height; ++ly) {
            for (int lx = 0; lx < width; ++lx) {



              const int logicalX = x + lx;
              const int logicalY = y + ly;
              int nx = logicalX;
              int ny = logicalY;
              switch (renderer_.getOrientation()) {
                case GfxRenderer::Portrait:
                  nx = logicalY;
                  ny = nativeHeight - 1 - logicalX;
                  break;
                case GfxRenderer::LandscapeClockwise:
                  nx = nativeWidth - 1 - logicalX;
                  ny = nativeHeight - 1 - logicalY;
                  break;
                case GfxRenderer::PortraitInverted:
                  nx = nativeWidth - 1 - logicalY;
                  ny = logicalX;
                  break;
                case GfxRenderer::LandscapeCounterClockwise:
                  break;
              }
              if (nx >= 0 && nx < nativeWidth && ny >= 0 && ny < nativeHeight) {
                writeNative(nx, ny, readLogical(lx, ly));
              }
            }
          }
          if (fullScreenNativeImage) {
            shown = renderer_.displayGray16Image(nativeGray16, true, options.fastQuality);
          } else {
            const GfxRenderer::DisplayRegion nativeRegion{x, y, width, height};
            shown = renderer_.displayGray16ImageWindow(nativeGray16, nativeRegion, true, options.fastQuality);
          }
          INX_SERIAL.printf("[%lu] [IMAGE][GRAY16] native result=%d captured=%d decoded=%d rect=%d,%d %dx%d fast=%d\n",
                            millis(), shown ? 1 : 0, capturedImage ? 1 : 0, decoded ? 1 : 0, x, y, width, height,
                            options.fastQuality ? 1 : 0);
          if (shown && options.useDisplayCache) {
            ImageDisplayCache::storeGray16(renderer_, path_, x, y, width, height, gray16CacheOptions, nativeGray16);
          }
        }
        if (fullLogicalGray16) heap_caps_free(fullLogicalGray16);
        if (nativeGray16) heap_caps_free(nativeGray16);
      } else {
        INX_SERIAL.printf("[IMAGE][GRAY16] capture rejected decoded=%d captured=%d size=%dx%d offset=%d,%d\n",
                          decoded ? 1 : 0, capture.gray16Captured ? 1 : 0, capture.width, capture.height,
                          capture.drawOffsetX, capture.drawOffsetY);
      }
      heap_caps_free(logicalGray16);
      if (shown) return true;
    }
  }
#endif

  const bool effectiveQuality = quality;


  const bool useWindowedQuality = effectiveQuality && renderer_.supportsWindowedQuality() &&
                                  (!overlay || options.allowWindowedQualityWithOverlay);
  const GfxRenderer::DisplayRegion imageRegion{x, y, width, height};
  Options opt = options;
  opt.mode = ImageRenderMode::TwoBit;
  opt.quality = effectiveQuality;
  opt.useDisplayCache = true;

  ImageDisplayCacheOptions combinedCacheOptions;
  combinedCacheOptions.cropToFill = opt.cropToFill;
  combinedCacheOptions.mode = opt.mode;
  combinedCacheOptions.cropAnchor = cacheCropAnchor(opt.cropAnchorX);
  combinedCacheOptions.cropAnchorY = cacheCropAnchor(opt.cropAnchorY);
  combinedCacheOptions.roundedOutside = opt.roundedOutside;
  combinedCacheOptions.cacheVariant = opt.cacheVariant;
  combinedCacheOptions.quality = effectiveQuality;
  combinedCacheOptions.cacheNamespace = opt.cacheNamespace;

  if (options.useDisplayCache &&
      ImageDisplayCache::renderCombinedTwoBit(renderer_, path_, x, y, width, height, combinedCacheOptions,
                                              effectiveQuality, opt.fastQuality, overlay,
                                              options.allowWindowedQualityWithOverlay)) {
    return true;
  }

  const bool captureForCombinedCache = options.useDisplayCache;
  Options renderOpt = opt;
  renderOpt.useDisplayCache = false;

  auto captureCurrentPlane = [&] {
    if (!captureForCombinedCache) {
      return;
    }
    const bool isMsbPlane =
        renderer_.getRenderMode() == GfxRenderer::GRAY2_MSB || renderer_.getRenderMode() == GfxRenderer::GRAYSCALE_MSB;
    ImageDisplayCache::captureTwoBitPlane(renderer_, x, y, width, height, isMsbPlane);
  };

  constexpr size_t kMaxCapturePixels = 400000;
  const size_t capturePixelCount = static_cast<size_t>(width) * static_cast<size_t>(height);
  bool rendered = false;
  if (format_ != Format::Bitmap && capturePixelCount > 0 && capturePixelCount <= kMaxCapturePixels) {
    const size_t neededBytes = (capturePixelCount + 3) / 4;
    std::unique_ptr<uint8_t[]> captureBuffer(new (std::nothrow) uint8_t[neededBytes]);
    if (captureBuffer) {
      JpegLevelCapture capture;
      capture.values = captureBuffer.get();
      capture.capacity = neededBytes;

      renderer_.renderGrayscalePasses(
          effectiveQuality, /*preserveText=*/false,
          [&] {
            if (useWindowedQuality) renderer_.clearRect(imageRegion, 0xFF);
            else renderer_.clearScreen(effectiveQuality ? 0xFF : 0x00);
            render(x, y, width, height, renderOpt, &capture);
            captureCurrentPlane();
            if (overlay) {
              overlay();
            }
          },
          opt.fastQuality, useWindowedQuality ? &imageRegion : nullptr);
      rendered = true;
    }
  }

  if (!rendered) {
    renderer_.renderGrayscalePasses(
        effectiveQuality, /*preserveText=*/false,
        [&] {
          if (useWindowedQuality) renderer_.clearRect(imageRegion, 0xFF);
          else renderer_.clearScreen(effectiveQuality ? 0xFF : 0x00);
          render(x, y, width, height, renderOpt);
          captureCurrentPlane();
          if (overlay) {
            overlay();
          }
        },
        opt.fastQuality, useWindowedQuality ? &imageRegion : nullptr);
  }

  if (captureForCombinedCache) {
    ImageDisplayCache::commitTwoBitCombined(renderer_, path_, x, y, width, height, combinedCacheOptions);
  }

  return true;
}

void ImageRender::displayGrayscale(GfxRenderer& renderer, const bool quality, const bool preserveText,
                                   const std::function<void()>& drawPlane, const bool fastQuality,
                                   const GfxRenderer::DisplayRegion* window) {
  renderer.renderGrayscalePasses(quality, preserveText, drawPlane, fastQuality, window);
}

bool ImageRender::render(int x, int y, int width, int height) const { return render(x, y, width, height, Options()); }

bool ImageRender::render(int x, int y, int width, int height, ImageRenderMode mode) const {
  Options options;
  options.mode = mode;
  return render(x, y, width, height, options);
}
