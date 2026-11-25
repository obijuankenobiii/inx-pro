#pragma once

#include <SimulatorImageDecode.h>

#include <algorithm>
#include <cstdint>
#include <vector>

#define JPEG_SCALE_HALF 2
#define JPEG_SCALE_QUARTER 4
#define JPEG_SCALE_EIGHTH 8
#define EIGHT_BIT_GRAYSCALE 1
#define RGB565_LITTLE_ENDIAN 2
#define JPEG_MODE_BASELINE 0
#define JPEG_MODE_PROGRESSIVE 1

struct JPEGFILE {
  void* fHandle;
  int32_t iPos;
  int32_t iSize;
};

struct JPEGDRAW {
  void* pUser;
  uint8_t* pPixels;
  int x;
  int y;
  int iWidth;
  int iHeight;
  int iWidthUsed;
};

using JPEG_DRAW_CALLBACK = int (*)(JPEGDRAW*);
using JPEG_CLOSE_CALLBACK = void (*)(void*);
using JPEG_READ_CALLBACK = int32_t (*)(JPEGFILE*, uint8_t*, int32_t);
using JPEG_SEEK_CALLBACK = int32_t (*)(JPEGFILE*, int32_t);

class JPEGDEC {
 public:
  int open(void* fileHandle, const int dataSize, JPEG_CLOSE_CALLBACK closeCallback, JPEG_READ_CALLBACK readCallback,
           JPEG_SEEK_CALLBACK, JPEG_DRAW_CALLBACK drawCallback) {
    image_ = simulator_image::DecodedImage{};
    drawCallback_ = drawCallback;
    lastError_ = 0;
    if (!fileHandle || dataSize <= 0 || !readCallback) {
      lastError_ = -1;
      return 0;
    }

    std::vector<uint8_t> encoded(static_cast<size_t>(dataSize));
    JPEGFILE file{fileHandle, 0, dataSize};
    int32_t totalRead = 0;
    while (totalRead < dataSize) {
      const int32_t bytesRead = readCallback(&file, encoded.data() + totalRead, dataSize - totalRead);
      if (bytesRead <= 0) break;
      totalRead += bytesRead;
    }
    if (closeCallback) closeCallback(fileHandle);
    if (totalRead <= 0 ||
        !simulator_image::decodeImageBytes(encoded.data(), static_cast<size_t>(totalRead), 1, image_)) {
      lastError_ = -1;
      return 0;
    }
    return 1;
  }

  int openRAM(uint8_t* data, const int dataSize, JPEG_DRAW_CALLBACK drawCallback) {
    image_ = simulator_image::DecodedImage{};
    drawCallback_ = drawCallback;
    lastError_ = 0;
    if (!data || dataSize <= 0 ||
        !simulator_image::decodeImageBytes(data, static_cast<size_t>(dataSize), 1, image_)) {
      lastError_ = -1;
      return 0;
    }
    return 1;
  }

  void close() { image_ = simulator_image::DecodedImage{}; }
  int getWidth() const { return image_.width; }
  int getHeight() const { return image_.height; }
  int getLastError() const { return lastError_; }
  int getJPEGType() const { return JPEG_MODE_BASELINE; }
  void setPixelType(int) {}
  void setUserPointer(void* user) { user_ = user; }

  int decode(int, int, const int scaleOption) {
    if (!drawCallback_ || image_.pixels.empty() || image_.width <= 0 || image_.height <= 0) {
      lastError_ = -1;
      return 0;
    }

    int scaleDenom = 1;
    if (scaleOption == JPEG_SCALE_EIGHTH) {
      scaleDenom = 8;
    } else if (scaleOption == JPEG_SCALE_QUARTER) {
      scaleDenom = 4;
    } else if (scaleOption == JPEG_SCALE_HALF) {
      scaleDenom = 2;
    }

    const int scaledWidth = (image_.width + scaleDenom - 1) / scaleDenom;
    const int scaledHeight = (image_.height + scaleDenom - 1) / scaleDenom;
    std::vector<uint8_t> row(static_cast<size_t>(scaledWidth));
    for (int y = 0; y < scaledHeight; ++y) {
      const int sourceY = std::min(y * scaleDenom, image_.height - 1);
      const uint8_t* sourceRow = image_.pixels.data() + static_cast<size_t>(sourceY) * image_.width;
      for (int x = 0; x < scaledWidth; ++x) {
        row[static_cast<size_t>(x)] = sourceRow[std::min(x * scaleDenom, image_.width - 1)];
      }

      JPEGDRAW draw{};
      draw.pUser = user_;
      draw.pPixels = row.data();
      draw.y = y;
      draw.iWidth = scaledWidth;
      draw.iHeight = 1;
      draw.iWidthUsed = scaledWidth;
      if (drawCallback_(&draw) == 0) {
        lastError_ = -1;
        return 0;
      }
    }
    return 1;
  }

 private:
  simulator_image::DecodedImage image_;
  JPEG_DRAW_CALLBACK drawCallback_{nullptr};
  void* user_{nullptr};
  int lastError_{0};
};
