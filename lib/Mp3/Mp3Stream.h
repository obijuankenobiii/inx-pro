#pragma once

#include <SDCardManager.h>

#include <cstddef>
#include <cstdint>
#include <string>

/**
 * Streaming MP3 reader.
 *
 * Compressed audio remains on the SD card. The decoder keeps only a small
 * input window and one decoded frame in PSRAM, so audiobook files are not
 * copied in full into memory or placed in the internal heap.
 */
class Mp3Stream final {
 public:
  struct Frame {
    const int16_t* samples = nullptr;
    uint32_t sampleCount = 0;
    uint8_t channels = 0;
    uint32_t sampleRate = 0;
  };

  Mp3Stream() = default;
  ~Mp3Stream();

  Mp3Stream(const Mp3Stream&) = delete;
  Mp3Stream& operator=(const Mp3Stream&) = delete;

  bool open(const std::string& path);
  void close();
  /** Moves approximately by the requested number of seconds and resets the decoder. */
  bool seekSeconds(int32_t deltaSeconds);
  uint32_t durationSeconds() const;
  bool isOpen() const { return file_.isOpen(); }
  const std::string& path() const { return path_; }
  /** Path to the cached embedded JPEG/PNG cover, if the MP3 contains one. */
  const std::string& coverPath() const { return coverPath_; }

  /** Decodes the next MP3 frame into the reusable PSRAM-backed PCM buffer. */
  bool decode(Frame& frame);

 private:
  static constexpr size_t kInputBufferBytes = 16 * 1024;
  static constexpr size_t kPcmBufferSamples = 2 * 1152;

  bool readMore();
  bool compactInput(size_t consumed);
  std::string extractEmbeddedCover();
  void* allocatePsram(size_t bytes);

  mutable FsFile file_;
  std::string path_;
  uint8_t* input_ = nullptr;
  size_t inputBytes_ = 0;
  bool eof_ = false;
  uint32_t bitrateKbps_ = 192;
  std::string coverPath_;
  int16_t* pcm_ = nullptr;
  void* decoder_ = nullptr;
};

