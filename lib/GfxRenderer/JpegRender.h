#pragma once

/**
 * @file JpegRender.h
 * @brief Direct JPEG rendering helpers for page images.
 */

#include <cstddef>
#include <string>

#include "BitmapUtil.h"
#include "ImageRenderMode.h"

#ifdef SIMULATOR
#include <SDCardManager.h>
#else
#ifdef SIMULATOR
#include <HalStorage.h>
#else
class FsFile;
#endif
#endif
class GfxRenderer;
class Print;

struct JpegLevelCapture {
  uint8_t* values = nullptr;
  size_t capacity = 0;
  int width = 0;
  int height = 0;
  int drawOffsetX = 0;
  int drawOffsetY = 0;
  bool captured = false;

  uint8_t* gray16Values = nullptr;
  size_t gray16Capacity = 0;
  bool gray16Captured = false;
};

class JpegRender {
 public:
  explicit JpegRender(GfxRenderer& renderer) : renderer_(renderer) {}
  static bool isProgressive(const std::string& path);

  bool render(FsFile& jpegFile, int x, int y, int targetWidth, int targetHeight, bool cropToFill = false,
              ImageRenderMode mode = ImageRenderMode::OneBit, bool quality = false,
              JpegLevelCapture* capture = nullptr, float cropAnchorX = 0.5f, float cropAnchorY = 0.5f,
              bool fastQuality = false) const;
  bool fromPath(const std::string& path, int x, int y, int targetWidth, int targetHeight, bool cropToFill = false,
                ImageRenderMode mode = ImageRenderMode::OneBit, bool quality = false,
                JpegLevelCapture* capture = nullptr, float cropAnchorX = 0.5f, float cropAnchorY = 0.5f,
                bool fastQuality = false) const;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  bool fromPathNativeGray16(const std::string& path, int x, int y, int targetWidth, int targetHeight,
                            bool cropToFill = false, float cropAnchorX = 0.5f, float cropAnchorY = 0.5f) const;
#endif

  void replayCapture(const JpegLevelCapture& capture, ImageRenderMode mode) const;

  static bool getDimensions(FsFile& jpegFile, int* outW, int* outH);
  static bool getDimensions(const std::string& path, int* outW, int* outH);

  static bool writeProgressiveThumbnailJpeg(FsFile& jpegFile, Print& jpegOut, int targetMaxWidth,
                                             int targetMaxHeight, uint8_t quality);
  static bool writeJpegDecThumbnailJpeg(FsFile& jpegFile, Print& jpegOut, int targetMaxWidth,
                                        int targetMaxHeight, uint8_t quality);
  static bool writeJpegDecThumbnailJpeg(const uint8_t* jpegBytes, size_t jpegSize, Print& jpegOut,
                                        int targetMaxWidth, int targetMaxHeight, uint8_t quality);

 private:
  GfxRenderer& renderer_;
};
