#include "ProgressiveCoverCache.h"

#include <Arduino.h>
#include <SDCardManager.h>
#include <array>
#include <memory>
#include <new>
#include "JpegRender.h"
#include "../../src/util/SdIoMutex.h"

namespace {
constexpr const char* kSharpThumbnail = "thumb-detail-v1.jpg";
struct SourceEntry {
  std::string thumbnail;
  std::string source;
};
// Protected by the recursive SD lock, including metadata invalidation. Cache
// negative/baseline classifications too: most library covers need no upgrade.
std::array<SourceEntry, 64> sources;
size_t nextSource = 0;
class BufferedOutput final : public Print {
 public:
  explicit BufferedOutput(FsFile& file) : file_(file), buffer_(new (std::nothrow) uint8_t[4096]) {}
  size_t write(uint8_t byte) override {
    if (failed_) return 0;
    if (!buffer_) {
      if (file_.write(byte) == 1) return 1;
      failed_ = true;
      return 0;
    }
    buffer_[length_++] = byte;
    if (length_ == 4096 && !finish()) return 0;
    return 1;
  }
  bool finish() {
    if (failed_) return false;
    if (length_ && file_.write(buffer_.get(), length_) != length_) {
      failed_ = true;
      return false;
    }
    length_ = 0;
    return true;
  }
 private:
  FsFile& file_;
  std::unique_ptr<uint8_t[]> buffer_;
  size_t length_ = 0;
  bool failed_ = false;
};
bool epubAsset(const std::string& path, const char* suffix) {
  constexpr const char* root = "/.metadata/epub/";
  const size_t rootAt = path.find(root);
  if (rootAt == std::string::npos) return false;
  const size_t bookAt = rootAt + std::char_traits<char>::length(root);
  const size_t bookEnd = path.find('/', bookAt);
  if (bookEnd == std::string::npos || bookEnd == bookAt || path.find('/', bookEnd + 1) != std::string::npos)
    return false; // Embedded page images belong to images/, not the cover cache.
  const size_t length = std::char_traits<char>::length(suffix);
  return path.size() >= length && path.compare(path.size() - length, length, suffix) == 0;
}
std::string sharpPath(const std::string& source) {
  return source.substr(0, source.find_last_of('/') + 1) + kSharpThumbnail;
}
}

namespace ProgressiveCoverCache {
std::string sourceForThumbnail(const std::string& path) {
  if (!epubAsset(path, "/thumb.jpg")) return path;
  SdIoMutex::Lock lock;
  for (const auto& entry : sources) {
    if (entry.thumbnail == path) return entry.source;
  }
  const std::string sharp = sharpPath(path);
  const std::string original = path.substr(0, path.size() - 9) + "cover.jpg";
  // Use the same display-cache identity before and after preparing the JPEG.
  // prepare() selects the sharp file for decoding; changing identity to that
  // path here would strand the display cache already stored under cover.jpg.
  const bool upgraded = SdMan.exists(sharp.c_str());
  const std::string source = upgraded || (SdMan.exists(original.c_str()) && JpegRender::isProgressive(original))
                                 ? original : path;
  sources[nextSource] = {path, source};
  nextSource = (nextSource + 1) % sources.size();
  return source;
}

void invalidate(const std::string& metadataDirectory) {
  SdIoMutex::Lock lock;
  const std::string thumbnail = metadataDirectory + "/thumb.jpg";
  for (auto& entry : sources) {
    if (entry.thumbnail == thumbnail) entry = {};
  }
}

std::string prepare(const std::string& source, int width, int height) {
  if (width <= 0 || height <= 0 || width > 480 || height > 720 || !epubAsset(source, "/cover.jpg"))
    return source;
  SdIoMutex::Lock lock;
  const std::string sharp = sharpPath(source);
  if (SdMan.exists(sharp.c_str())) return sharp;
  if (!JpegRender::isProgressive(source)) return source;

  const uint32_t started = millis();
  const std::string temporary = sharp + ".tmp";
  FsFile input, output;
  if (!SdMan.openFileForRead("COVER-DETAIL", source, input)) return source;
  SdMan.remove(temporary.c_str());
  if (!SdMan.openFileForWrite("COVER-DETAIL", temporary, output)) return source;
  // Keep every refinement scan, then encode once at thumbnail resolution.
  // The decoder runs on the same private 48 KiB worker used by page images.
  BufferedOutput buffered(output);
  const bool encoded = JpegRender::writeProgressiveThumbnailJpeg(input, buffered, 480, 720, 95);
  const bool flushed = buffered.finish();
  const bool synced = output.sync();
  const size_t bytes = output.size();
  output.close();
  input.close();
  if (!encoded || !flushed || !synced || bytes == 0 || !SdIoMutex::publishFile(temporary.c_str(), sharp.c_str())) {
    SdMan.remove(temporary.c_str());
    return source;
  }
  INX_SERIAL.printf("[%lu] [COVER-DETAIL] prepared=%s bytes=%lu elapsed=%lums\n", millis(), sharp.c_str(),
                    static_cast<unsigned long>(bytes), static_cast<unsigned long>(millis() - started));
  return sharp;
}
}
