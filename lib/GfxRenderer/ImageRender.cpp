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

#include "../../src/util/StringUtils.h"
#include "Bitmap.h"
#include "BitmapUtil.h"
#include "GfxRenderer.h"
#include "ImageDisplayCache.h"
#include "../../src/util/SdIoMutex.h"
#include "JpegRender.h"
#include "GifRender.h"
#include "PngRender.h"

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
  return name == "thumb.jpg" || name == "thumb.png" || name == "thumb.bmp" || name == "cover.jpg" ||
         name == "cover.png" || name == "cover.bmp";
}

bool renderBookThumbnailCache(GfxRenderer& renderer, const std::string& path, const int x, const int y,
                              const int width, const int height, const ImageDisplayCacheOptions& targetOptions) {
  // Library and home widgets both display the same generated book thumbnails.
  // Reuse the high-quality Book cache before falling back to a JPEG/PNG decode;
  // this is especially important for carousel positions that have not yet had
  // their exact widget-sized cache generated.
  if ((targetOptions.cacheNamespace != ImageDisplayCacheNamespace::Library &&
       targetOptions.cacheNamespace != ImageDisplayCacheNamespace::Widgets) ||
      !isBookThumbnailPath(path)) {
    return false;
  }

  // A source/book cache is not a ready-to-draw widget cache: converting it to
  // the requested widget rectangle walks the entire source and target image.
  // Home intentionally renders its first frame with image decoding deferred.
  // Do not turn that deferred pass back into a synchronous resize here. An
  // exact widget cache still renders above in ImageDisplayCache::renderIfAvailable;
  // only cache misses wait for the existing follow-up pass.
  if (renderer.shouldDeferImageDecode()) {
    return false;
  }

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
  return ImageRender(renderer, path, detectFormat(path));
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
  if (format_ == Format::Png) {



    effectiveOptions.quality = effectiveOptions.mode == ImageRenderMode::TwoBit;
    effectiveOptions.fastQuality = false;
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
  if (!canUseDisplayCache) {
    return false;
  }
  if (ImageDisplayCache::renderIfAvailable(renderer_, path_, x, y, width, height, cacheOptions)) return true;
  return renderBookThumbnailCache(renderer_, path_, x, y, width, height, cacheOptions);
}

bool ImageRender::preloadDisplayCache(int x, int y, int width, int height, const Options& options) const {
  ImageRenderScope imageScope(renderer_);
  Options effectiveOptions = options;
  if (format_ == Format::Png) {
    effectiveOptions.quality = effectiveOptions.mode == ImageRenderMode::TwoBit;
    effectiveOptions.fastQuality = false;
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
  return canUseDisplayCache &&
         ImageDisplayCache::preloadIfAvailable(renderer_, path_, x, y, width, height, cacheOptions);
}

bool ImageRender::render(int x, int y, int width, int height, const Options& options,
                         JpegLevelCapture* jpegCapture) const {
  ImageRenderScope imageScope(renderer_);
  Options effectiveOptions = options;
  if (format_ == Format::Png) {



    effectiveOptions.quality = effectiveOptions.mode == ImageRenderMode::TwoBit;
    effectiveOptions.fastQuality = false;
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




  if (renderer_.shouldDeferImageDecode()) return false;

  bool ok = false;
  {
    SdIoMutex::Lock ioLock;
    if (jpegCapture && jpegCapture->captured) {
      JpegRender(renderer_).replayCapture(*jpegCapture, effectiveOptions.mode);
      ok = true;
    } else if (format_ == Format::Jpeg) {
      JpegRender jpeg(renderer_);
      ok = jpeg.fromPath(path_, x, y, width, height, effectiveOptions.cropToFill, effectiveOptions.mode,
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
  const bool effectiveQuality = quality;
  ImageDisplayCacheOptions cacheOptions;
  cacheOptions.cropToFill = options.cropToFill;
  cacheOptions.cropAnchor = cacheCropAnchor(options.cropAnchorX);
  cacheOptions.cropAnchorY = cacheCropAnchor(options.cropAnchorY);
  cacheOptions.roundedOutside = options.roundedOutside;
  cacheOptions.cacheVariant = options.cacheVariant;
  cacheOptions.quality = effectiveQuality;
  cacheOptions.cacheNamespace = options.cacheNamespace;
  return ImageDisplayCache::hasCombinedTwoBit(renderer_, path_, x, y, width, height, cacheOptions);
}

bool ImageRender::displayGrayscale(int x, int y, int width, int height, const Options& options,
                                   const bool quality, const std::function<void()>& overlay) const {
  ImageRenderScope imageScope(renderer_);

  if (format_ == Format::Png) {
    Options lowOptions = options;
    lowOptions.mode = ImageRenderMode::OneBit;
    lowOptions.quality = false;
    lowOptions.fastQuality = false;
    renderer_.setRenderMode(GfxRenderer::BW);
    renderer_.clearScreen(0xFF);
    const bool rendered = render(x, y, width, height, lowOptions);
    if (!rendered) return false;
    if (overlay) overlay();
    renderer_.displayBuffer();
    return true;
  }

  const bool effectiveQuality = quality && format_ != Format::Png;


  const bool useWindowedQuality = effectiveQuality && renderer_.supportsWindowedQuality() &&
                                  (!overlay || options.allowWindowedQualityWithOverlay);
  const GfxRenderer::DisplayRegion imageRegion{x, y, width, height};
  Options opt = options;
  opt.mode = ImageRenderMode::TwoBit;
  opt.quality = effectiveQuality;
  opt.useDisplayCache = true;

  ImageDisplayCacheOptions combinedCacheOptions;
  combinedCacheOptions.cropToFill = opt.cropToFill;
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
