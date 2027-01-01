#pragma once

#include <Mp3Stream.h>
#include <Mp4Metadata.h>

#include <cstddef>
#include <cstdint>
#include <string>

/**
 * Streaming M4A reader for Metalio.
 *
 * The MP4 container index, AAC decoder state, compressed sample buffer, and
 * decoded PCM buffer live outside the internal heap where possible. The file
 * itself stays on the SD card and is read one AAC sample at a time.
 *
 * This path intentionally supports the common AAC-LC-in-M4A form. ALAC and
 * HE-AAC require different decoder paths and are rejected cleanly.
 */
class M4aStream final {
 public:
  using Frame = Mp3Stream::Frame;

  M4aStream() = default;
  ~M4aStream();

  M4aStream(const M4aStream&) = delete;
  M4aStream& operator=(const M4aStream&) = delete;

  bool open(const std::string& path);
  void close();
  bool seekSeconds(int32_t deltaSeconds);
  bool seekToMs(uint32_t positionMs);
  uint32_t positionMs() const;
  const AudioMetadata& metadata() const { return metadata_; }
  uint32_t durationSeconds() const;
  bool isOpen() const { return open_; }
  const std::string& path() const { return path_; }
  const std::string& coverPath() const { return coverPath_; }
  bool decode(Frame& frame);

 private:
  bool configureDecoder();
  bool ensureFrameBuffer(size_t bytes);
  bool locateMoovAtom(int64_t fileSize);
  std::string extractEmbeddedCover(const mp4_metadata::Cover* cover = nullptr);
  void* allocatePsram(size_t bytes);
  static int readCallback(int64_t offset, void* buffer, size_t size, void* token);

  void* demux_ = nullptr;
  void* decoder_ = nullptr;
  FsFile file_;
  uint8_t* sample_ = nullptr;
  size_t sampleCapacity_ = 0;
  int16_t* pcm_ = nullptr;
  uint8_t* readAhead_ = nullptr;
  size_t readAheadCapacity_ = 0;
  uint64_t readAheadOffset_ = 0;
  size_t readAheadBytes_ = 0;
  uint64_t parseBaseOffset_ = 0;
  uint64_t parseWindowBytes_ = 0;
  bool parsingMoovWindow_ = false;
  uint32_t trackIndex_ = 0;
  uint32_t sampleIndex_ = 0;
  uint32_t sampleRate_ = 0;
  uint8_t channels_ = 0;
  uint32_t frameSamples_ = 1024;
  uint32_t durationSeconds_ = 0;
  bool open_ = false;
  std::string path_;
  std::string coverPath_;
  AudioMetadata metadata_;
  mp4_metadata::Timing timing_;
};
