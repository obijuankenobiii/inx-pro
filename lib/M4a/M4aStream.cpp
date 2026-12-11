#include "M4aStream.h"

#include <Arduino.h>

#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <functional>

#include "system/CrashLog.h"
#include "util/AudioFolderCover.h"
#include "util/SdIoMutex.h"

#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
#include <esp_heap_caps.h>
#endif
#if (FREEINK_DEVICE_METALIO_EINK4_PLUS && defined(ARDUINO_ARCH_ESP32)) || defined(SIMULATOR)
#include <libhelix-aac/aacdec.h>
#include <minimp4.h>
#endif

namespace {

// minimp4 asks the callback for many one-to-four-byte fields while walking
// large stsz/stco tables. Keep a large PSRAM window so those reads do not
// turn into hundreds of slow SD seeks for long M4B files.
constexpr size_t kMp4ReadAheadBytes = 1024 * 1024;
constexpr size_t kMaxEmbeddedCoverBytes = 8 * 1024 * 1024;
constexpr uint64_t kMoovHeadScanBytes = 4 * 1024 * 1024;
constexpr uint64_t kMoovTailScanBytes = 64 * 1024 * 1024;

#if (FREEINK_DEVICE_METALIO_EINK4_PLUS && defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)) || defined(SIMULATOR)
void audioLog(const char* format, ...) {
  char message[256];
  va_list args;
  va_start(args, format);
  std::vsnprintf(message, sizeof(message), format, args);
  va_end(args);
  INX_SERIAL.printf("[%lu] %s\n", static_cast<unsigned long>(millis()), message);
  CrashLog::trace("%s", message);
}
#endif

bool hasM4aContainerExtension(const std::string& path) {
  if (path.size() < 4) return false;
  const size_t start = path.size() - 4;
  if (path[start] != '.') return false;
  const char last = static_cast<char>(tolower(static_cast<unsigned char>(path[start + 3])));
  return
         static_cast<char>(tolower(static_cast<unsigned char>(path[start + 1]))) == 'm' &&
         static_cast<char>(tolower(static_cast<unsigned char>(path[start + 2]))) == '4' &&
         (last == 'a' || last == 'b');
}

}  // namespace

M4aStream::~M4aStream() { close(); }

void* M4aStream::allocatePsram(const size_t bytes) {
#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
  return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  return std::malloc(bytes);
#endif
}

bool M4aStream::open(const std::string& path) {
  close();
#if !defined(SIMULATOR) && (!FREEINK_DEVICE_METALIO_EINK4_PLUS || !defined(ARDUINO_ARCH_ESP32))
  (void)path;
  return false;
#else
  audioLog("[AUDIO][MP4] open path=%s", path.c_str());
  if (!hasM4aContainerExtension(path) || path.empty()) {
    audioLog("[AUDIO][MP4] rejected extension/empty path");
    return false;
  }
  {
    SdIoMutex::Lock lock;
    if (!SdMan.openFileForRead("M4A", path.c_str(), file_)) {
      audioLog("[AUDIO][MP4] SD open failed");
      return false;
    }
  }
  const int64_t fileSize = static_cast<int64_t>(file_.size());
  audioLog("[AUDIO][MP4] file opened size=%llu", static_cast<unsigned long long>(fileSize));

  demux_ = allocatePsram(sizeof(MP4D_demux_t));
  pcm_ = static_cast<int16_t*>(allocatePsram(2 * 1024 * sizeof(int16_t)));
  readAhead_ = static_cast<uint8_t*>(allocatePsram(kMp4ReadAheadBytes));
  readAheadCapacity_ = readAhead_ ? kMp4ReadAheadBytes : 0;
  if (!demux_ || !pcm_) {
    audioLog("[AUDIO][MP4] PSRAM buffer allocation failed demux=%d pcm=%d", demux_ != nullptr, pcm_ != nullptr);
    close();
    return false;
  }
  std::memset(demux_, 0, sizeof(MP4D_demux_t));
  auto* demux = static_cast<MP4D_demux_t*>(demux_);
  const uint32_t parseStart = millis();
  const bool moovWindow = locateMoovAtom(fileSize);
  parsingMoovWindow_ = moovWindow;
  const int64_t parserSize = moovWindow ? static_cast<int64_t>(parseWindowBytes_) : fileSize;
  audioLog("[AUDIO][MP4] parser start mode=%s size=%llu offset=%llu",
           moovWindow ? "moov-window" : "FULL-FILE",
           static_cast<unsigned long long>(parserSize),
           static_cast<unsigned long long>(moovWindow ? parseBaseOffset_ : 0));
  bool parsed = MP4D_open(demux, &M4aStream::readCallback, this, parserSize) != 0;
  parsingMoovWindow_ = false;
  readAheadBytes_ = 0;
  if (!parsed && moovWindow) {
    // A malformed or unusual file may contain a false-positive `moov` byte
    // sequence in the scan window. Retry through the normal parser rather
    // than rejecting a file that the existing path can still open.
    MP4D_close(demux);
    std::memset(demux_, 0, sizeof(MP4D_demux_t));
    parseBaseOffset_ = 0;
    parseWindowBytes_ = 0;
    readAheadOffset_ = 0;
    readAheadBytes_ = 0;
    audioLog("[AUDIO][MP4] moov-window parser failed after %lu ms; FALLING BACK TO FULL-FILE size=%llu",
             static_cast<unsigned long>(millis() - parseStart), static_cast<unsigned long long>(fileSize));
    parsed = MP4D_open(demux, &M4aStream::readCallback, this, fileSize) != 0;
  }
  if (!parsed) {
    audioLog("[AUDIO][MP4] MP4D_open failed parse_ms=%lu initial_mode=%s",
             static_cast<unsigned long>(millis() - parseStart), moovWindow ? "moov-window" : "FULL-FILE");
    close();
    return false;
  }
  audioLog("[AUDIO][MP4] demux tracks=%u parse_ms=%lu read_ahead_bytes=%u moov_window=%d offset=%llu bytes=%llu",
           demux->track_count, static_cast<unsigned long>(millis() - parseStart),
           static_cast<unsigned>(readAheadCapacity_), moovWindow ? 1 : 0,
           static_cast<unsigned long long>(parseBaseOffset_), static_cast<unsigned long long>(parseWindowBytes_));

  for (unsigned index = 0; index < demux->track_count; ++index) {
    const MP4D_track_t& track = demux->track[index];
    audioLog("[AUDIO][MP4] track=%u handler=%08lX entry=%08lX object=%u samples=%u dsi=%u rate=%u ch=%u",
                    index, static_cast<unsigned long>(track.handler_type), static_cast<unsigned long>(track.sample_entry),
                    track.object_type_indication, track.sample_count, track.dsi_bytes,
                    track.SampleDescription.audio.samplerate_hz, track.SampleDescription.audio.channelcount);
    if (track.handler_type == MP4D_HANDLER_TYPE_SOUN && track.sample_count > 0 && track.dsi_bytes > 0) {
      trackIndex_ = index;
      break;
    }
  }
  if (demux->track_count == 0 || demux->track[trackIndex_].handler_type != MP4D_HANDLER_TYPE_SOUN ||
      demux->track[trackIndex_].sample_count == 0) {
    audioLog("[AUDIO][MP4] no usable sound track selected index=%u", trackIndex_);
    close();
    return false;
  }

  const MP4D_track_t& track = demux->track[trackIndex_];
  sampleRate_ = track.SampleDescription.audio.samplerate_hz;
  channels_ = static_cast<uint8_t>(std::min<unsigned>(track.SampleDescription.audio.channelcount, 2));
  if (sampleRate_ == 0 || channels_ == 0 || !configureDecoder()) {
    audioLog("[AUDIO][MP4] decoder setup failed track=%u rate=%u ch=%u dsi=%u object=%u",
                    trackIndex_, sampleRate_, channels_, track.dsi_bytes, track.object_type_indication);
    close();
    return false;
  }

  path_ = path;
  mp4_metadata::Result embedded;
  // This callback now addresses the physical file again, not the demux window.
  readAheadBytes_ = 0;
  if (mp4_metadata::read(&M4aStream::readCallback, this, fileSize, embedded)) {
    metadata_ = std::move(embedded.metadata);
    timing_ = std::move(embedded.timing);
    audioLog("[AUDIO][MP4] embedded metadata title=%s chapters=%u artwork=%u", metadata_.title.c_str(),
             static_cast<unsigned>(metadata_.chapters.size()), embedded.cover.bytes);
  }
  coverPath_ = extractEmbeddedCover(&embedded.cover);
  if (coverPath_.empty()) coverPath_ = AudioFolderCover::find(path_);
  durationSeconds_ = track.timescale == 0 ? 0 : static_cast<uint32_t>(
      (static_cast<uint64_t>(track.duration_hi) << 32 | track.duration_lo) / track.timescale);
  sampleIndex_ = 0;
  frameSamples_ = 1024;
  open_ = true;
  return true;
#endif
}

void M4aStream::close() {
#if (FREEINK_DEVICE_METALIO_EINK4_PLUS && defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)) || defined(SIMULATOR)
  if (decoder_) AACFreeDecoder(static_cast<HAACDecoder>(decoder_));
  decoder_ = nullptr;
  if (demux_) MP4D_close(static_cast<MP4D_demux_t*>(demux_));
  demux_ = nullptr;
#endif
  if (file_.isOpen()) file_.close();
#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
  if (sample_) heap_caps_free(sample_);
  if (pcm_) heap_caps_free(pcm_);
  if (readAhead_) heap_caps_free(readAhead_);
#else
  std::free(sample_);
  std::free(pcm_);
  std::free(readAhead_);
#endif
  sample_ = nullptr;
  pcm_ = nullptr;
  readAhead_ = nullptr;
  readAheadCapacity_ = 0;
  readAheadOffset_ = 0;
  readAheadBytes_ = 0;
  parseBaseOffset_ = 0;
  parseWindowBytes_ = 0;
  parsingMoovWindow_ = false;
  sampleCapacity_ = 0;
  trackIndex_ = 0;
  sampleIndex_ = 0;
  sampleRate_ = 0;
  channels_ = 0;
  frameSamples_ = 1024;
  durationSeconds_ = 0;
  open_ = false;
  path_.clear();
  coverPath_.clear();
  metadata_ = {};
  timing_ = {};
}

bool M4aStream::configureDecoder() {
#if !defined(SIMULATOR) && (!FREEINK_DEVICE_METALIO_EINK4_PLUS || !defined(ARDUINO_ARCH_ESP32))
  return false;
#else
  auto* demux = static_cast<MP4D_demux_t*>(demux_);
  const MP4D_track_t& track = demux->track[trackIndex_];
  if (!track.dsi || track.dsi_bytes < 2) {
    audioLog("[AUDIO][MP4] missing AudioSpecificConfig dsi=%u", track.dsi_bytes);
    return false;
  }

  // MPEG-4 AudioSpecificConfig: this player deliberately accepts AAC-LC
  // (object type 2), which is the interoperable M4A audiobook format.
  unsigned objectType = track.dsi[0] >> 3;
  if (objectType == 31) {
    if (track.dsi_bytes < 3) {
      audioLog("[AUDIO][MP4] truncated extended object type");
      return false;
    }
    objectType = 32 + ((track.dsi[0] & 0x07) << 3) + (track.dsi[1] >> 5);
  }
  if (objectType != 2) {
    audioLog("[AUDIO][MP4] unsupported AAC object type=%u", objectType);
    return false;
  }

  const uint8_t channelConfig = static_cast<uint8_t>((track.dsi[1] >> 3) & 0x0f);
  if (channelConfig == 0 || channelConfig > 2) {
    audioLog("[AUDIO][MP4] unsupported channel config=%u", channelConfig);
    return false;
  }
  channels_ = std::min<uint8_t>(channels_, channelConfig);
  if (channels_ == 0) {
    audioLog("[AUDIO][MP4] zero decoded channels");
    return false;
  }

  decoder_ = AACInitDecoder();
  if (!decoder_) {
    audioLog("[AUDIO][MP4] AACInitDecoder failed");
    return false;
  }
  AACFrameInfo config{};
  config.nChans = channels_;
  config.sampRateCore = static_cast<int>(sampleRate_);
  config.profile = AAC_PROFILE_LC;
  if (AACSetRawBlockParams(static_cast<HAACDecoder>(decoder_), 0, &config) != ERR_AAC_NONE) {
    audioLog("[AUDIO][MP4] AACSetRawBlockParams failed rate=%u ch=%u", sampleRate_, channels_);
    AACFreeDecoder(static_cast<HAACDecoder>(decoder_));
    decoder_ = nullptr;
    return false;
  }
  return true;
#endif
}

bool M4aStream::ensureFrameBuffer(const size_t bytes) {
  if (bytes <= sampleCapacity_) return true;
  uint8_t* replacement = static_cast<uint8_t*>(allocatePsram(bytes));
  if (!replacement) return false;
#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
  if (sample_) heap_caps_free(sample_);
#else
  std::free(sample_);
#endif
  sample_ = replacement;
  sampleCapacity_ = bytes;
  return true;
}

bool M4aStream::locateMoovAtom(const int64_t fileSize) {
#if !defined(SIMULATOR) && (!FREEINK_DEVICE_METALIO_EINK4_PLUS || !defined(ARDUINO_ARCH_ESP32))
  (void)fileSize;
  return false;
#else
  if (!readAhead_ || readAheadCapacity_ < 16 || fileSize < 8) return false;

  const auto readBigEndian32 = [](const uint8_t* bytes) -> uint64_t {
    return (static_cast<uint64_t>(bytes[0]) << 24) | (static_cast<uint64_t>(bytes[1]) << 16) |
           (static_cast<uint64_t>(bytes[2]) << 8) | static_cast<uint64_t>(bytes[3]);
  };
  const auto readBigEndian64 = [](const uint8_t* bytes) -> uint64_t {
    uint64_t value = 0;
    for (int index = 0; index < 8; ++index) value = (value << 8) | bytes[index];
    return value;
  };

  const auto scan = [&](const char* label, const uint64_t rangeStart, const uint64_t rangeEnd,
                        const bool keepLast) -> bool {
    if (rangeStart >= rangeEnd) return false;
    const uint32_t scanStart = millis();
    audioLog("[AUDIO][MP4] moov scan start region=%s offset=%llu bytes=%llu keep_last=%d",
             label, static_cast<unsigned long long>(rangeStart),
             static_cast<unsigned long long>(rangeEnd - rangeStart), keepLast ? 1 : 0);
    uint64_t position = rangeStart;
    uint64_t foundOffset = 0;
    uint64_t foundSize = 0;
    uint32_t chunks = 0;
    while (position < rangeEnd) {
      const size_t requested = static_cast<size_t>(std::min<uint64_t>(readAheadCapacity_, rangeEnd - position));
      ++chunks;
      {
        SdIoMutex::Lock lock;
        if (!file_.seek(position) || file_.read(readAhead_, requested) != requested) {
          audioLog("[AUDIO][MP4] moov scan read failed region=%s offset=%llu request=%u chunk=%u elapsed=%lu ms",
                   label, static_cast<unsigned long long>(position), static_cast<unsigned>(requested), chunks,
                   static_cast<unsigned long>(millis() - scanStart));
          return false;
        }
      }
      for (size_t nameOffset = 4; nameOffset + 4 <= requested; ++nameOffset) {
        if (std::memcmp(readAhead_ + nameOffset, "moov", 4) != 0) continue;
        const size_t headerOffset = nameOffset - 4;
        uint64_t atomSize = readBigEndian32(readAhead_ + headerOffset);
        uint64_t headerBytes = 8;
        if (atomSize == 1) {
          if (nameOffset + 12 > requested) continue;
          atomSize = readBigEndian64(readAhead_ + nameOffset + 4);
          headerBytes = 16;
        } else if (atomSize == 0) {
          atomSize = static_cast<uint64_t>(fileSize) - (position + headerOffset);
        }
        const uint64_t atomOffset = position + headerOffset;
        if (atomSize < headerBytes || atomOffset > static_cast<uint64_t>(fileSize) ||
            atomSize > static_cast<uint64_t>(fileSize) - atomOffset) {
          continue;
        }
        foundOffset = atomOffset;
        foundSize = atomSize;
        if (!keepLast) break;
      }
      if (foundSize > 0 && !keepLast) break;
      if (requested <= 16) break;
      position += requested - 16;
    }
    if (foundSize == 0) {
      audioLog("[AUDIO][MP4] moov scan miss region=%s chunks=%u elapsed=%lu ms",
               label, chunks, static_cast<unsigned long>(millis() - scanStart));
      return false;
    }
    parseBaseOffset_ = foundOffset;
    parseWindowBytes_ = foundSize;
    audioLog("[AUDIO][MP4] moov found region=%s offset=%llu bytes=%llu chunks=%u elapsed=%lu ms",
             label, static_cast<unsigned long long>(foundOffset), static_cast<unsigned long long>(foundSize), chunks,
             static_cast<unsigned long>(millis() - scanStart));
    return true;
  };

  // Fast-start files place moov near the beginning. Tail-moov files are
  // common for long M4B audiobooks; scanning only the tail avoids walking the
  // complete media payload before the first AAC frame can be decoded.
  const uint64_t headEnd = std::min<uint64_t>(static_cast<uint64_t>(fileSize), kMoovHeadScanBytes);
  if (scan("head", 0, headEnd, false)) return true;
  const uint64_t tailStart = static_cast<uint64_t>(fileSize) > kMoovTailScanBytes
                                 ? static_cast<uint64_t>(fileSize) - kMoovTailScanBytes
                                 : 0;
  if (scan("tail", tailStart, static_cast<uint64_t>(fileSize), true)) return true;
  audioLog("[AUDIO][MP4] moov not found in bounded scans head=%llu tail=%llu; FULL-FILE parser will run",
           static_cast<unsigned long long>(headEnd),
           static_cast<unsigned long long>(static_cast<uint64_t>(fileSize) - tailStart));
  return false;
#endif
}

std::string M4aStream::extractEmbeddedCover(const mp4_metadata::Cover* cover) {
#if !defined(SIMULATOR) && (!FREEINK_DEVICE_METALIO_EINK4_PLUS || !defined(ARDUINO_ARCH_ESP32))
  (void)cover;
  return {};
#else
  auto* demux = static_cast<MP4D_demux_t*>(demux_);
  if (!demux || !file_.isOpen()) return {};

  const std::string directory = "/.metadata/audio/" + std::to_string(std::hash<std::string>{}(path_));
  if (cover && cover->bytes) {
    const std::string imagePath = directory + (cover->png ? "/embedded-cover.png" : "/embedded-cover.jpg");
    const std::string temporaryPath = imagePath + ".part";
    SdIoMutex::Lock lock;
    FsFile cached = SdMan.open(imagePath.c_str());
    const bool cacheValid = cached && cached.size() == cover->bytes;
    if (cached) cached.close();
    if (cacheValid) return imagePath;
    SdMan.mkdir("/.metadata");
    SdMan.mkdir("/.metadata/audio");
    SdMan.mkdir(directory.c_str());
    SdMan.remove(temporaryPath.c_str());
    FsFile output;
    if (!SdMan.openFileForWrite("M4BCOVER", temporaryPath.c_str(), output)) return {};
    // Stream covr payload instead of allocating the entire image in RAM.
    uint8_t buffer[2048];
    bool ok = file_.seek(cover->offset);
    uint32_t remaining = cover->bytes;
    while (ok && remaining) {
      const size_t count = std::min<size_t>(remaining, sizeof(buffer));
      ok = file_.read(buffer, count) == count && output.write(buffer, count) == count;
      remaining -= count;
      delay(1);
    }
    output.close();
    if (ok) { SdMan.remove(imagePath.c_str()); ok = SdMan.rename(temporaryPath.c_str(), imagePath.c_str()); }
    if (!ok) { SdMan.remove(temporaryPath.c_str()); return {}; }
    audioLog("[AUDIO][MP4] covr extracted bytes=%u path=%s", cover->bytes, imagePath.c_str());
    return imagePath;
  }
  const std::string jpegPath = directory + "/cover.jpg";
  const std::string pngPath = directory + "/cover.png";
  if (SdMan.exists(jpegPath.c_str())) return jpegPath;
  if (SdMan.exists(pngPath.c_str())) return pngPath;

  for (unsigned trackIndex = 0; trackIndex < demux->track_count; ++trackIndex) {
    const MP4D_track_t& video = demux->track[trackIndex];
    if (video.handler_type != MP4D_HANDLER_TYPE_VIDE || video.sample_count == 0) continue;

    const unsigned samplesToInspect = std::min<unsigned>(video.sample_count, 8);
    for (unsigned sampleIndex = 0; sampleIndex < samplesToInspect; ++sampleIndex) {
      unsigned frameBytes = 0;
      unsigned dts = 0;
      unsigned duration = 0;
      int isSync = 0;
      const MP4D_file_offset_t offset = MP4D_frame_offset(
          demux, trackIndex, sampleIndex, &frameBytes, &dts, nullptr, &duration, &isSync);
      if (frameBytes < 2 || frameBytes > kMaxEmbeddedCoverBytes ||
          !ensureFrameBuffer(frameBytes)) {
        continue;
      }

      bool readOk = false;
      {
        SdIoMutex::Lock lock;
        readOk = file_.seek(static_cast<uint64_t>(offset)) && file_.read(sample_, frameBytes) == frameBytes;
      }
      if (!readOk) continue;

      const bool jpeg = frameBytes >= 2 && sample_[0] == 0xff && sample_[1] == 0xd8;
      const bool png = frameBytes >= 8 && std::memcmp(sample_, "\x89PNG\r\n\x1a\n", 8) == 0;
      if (!jpeg && !png) continue;

      const std::string coverPath = directory + (jpeg ? "/cover.jpg" : "/cover.png");
      const std::string temporaryPath = coverPath + ".part";
      if (!SdMan.exists("/.metadata/audio")) SdMan.mkdir("/.metadata/audio");
      if (!SdMan.exists(directory.c_str())) SdMan.mkdir(directory.c_str());
      SdMan.remove(temporaryPath.c_str());

      FsFile coverFile;
      if (!SdMan.openFileForWrite("AUDIOCOVER", temporaryPath.c_str(), coverFile)) {
        audioLog("[AUDIO][MP4] cover cache open failed path=%s", temporaryPath.c_str());
        return {};
      }
      bool writeOk = coverFile.write(sample_, frameBytes) == frameBytes;
      coverFile.close();
      if (!writeOk || !SdMan.rename(temporaryPath.c_str(), coverPath.c_str())) {
        SdMan.remove(temporaryPath.c_str());
        audioLog("[AUDIO][MP4] cover cache write failed bytes=%u", frameBytes);
        return {};
      }
      audioLog("[AUDIO][MP4] embedded cover extracted track=%u sample=%u bytes=%u path=%s",
               trackIndex, sampleIndex, frameBytes, coverPath.c_str());
      return coverPath;
    }
  }

  audioLog("[AUDIO][MP4] no embedded JPEG/PNG cover");
  return {};
#endif
}

int M4aStream::readCallback(const int64_t offset, void* buffer, const size_t size, void* token) {
  auto* stream = static_cast<M4aStream*>(token);
  if (!stream || !stream->file_.isOpen() || offset < 0) return 1;
  const uint64_t requestedOffset = static_cast<uint64_t>(offset);
  const uint64_t logicalFileSize = stream->parsingMoovWindow_ ? stream->parseWindowBytes_ : stream->file_.size();
  if (requestedOffset > logicalFileSize || size > logicalFileSize - requestedOffset) return 1;
  const uint64_t physicalOffset = stream->parsingMoovWindow_ ? stream->parseBaseOffset_ + requestedOffset
                                                               : requestedOffset;
  const uint64_t cachedEnd = stream->readAheadOffset_ + stream->readAheadBytes_;
  if (stream->readAhead_ && requestedOffset >= stream->readAheadOffset_ && requestedOffset <= cachedEnd &&
      size <= cachedEnd - requestedOffset) {
    std::memcpy(buffer, stream->readAhead_ + (requestedOffset - stream->readAheadOffset_), size);
    return 0;
  }

  if (stream->readAhead_ && stream->readAheadCapacity_ > 0) {
    if (requestedOffset < logicalFileSize) {
      size_t fetched = 0;
      {
        // Cached parser reads are intentionally lock-free: minimp4 performs
        // millions of one-byte reads while walking large sample tables, and
        // taking the SD mutex for every cache hit dominates open time.
        SdIoMutex::Lock lock;
        if (stream->file_.seek(physicalOffset)) {
          const size_t available = static_cast<size_t>(std::min<uint64_t>(
              stream->readAheadCapacity_, logicalFileSize - requestedOffset));
          fetched = stream->file_.read(stream->readAhead_, available);
        }
      }
      if (fetched > 0) {
        stream->readAheadOffset_ = requestedOffset;
        stream->readAheadBytes_ = fetched;
        if (fetched >= size) {
          std::memcpy(buffer, stream->readAhead_, size);
          return 0;
        }
      }
    }
  }

  SdIoMutex::Lock lock;
  if (!stream->file_.seek(physicalOffset)) return 1;
  return stream->file_.read(buffer, size) == size ? 0 : 1;
}

bool M4aStream::seekSeconds(const int32_t deltaSeconds) {
#if !defined(SIMULATOR) && (!FREEINK_DEVICE_METALIO_EINK4_PLUS || !defined(ARDUINO_ARCH_ESP32))
  (void)deltaSeconds;
  return false;
#else
  if (!open_ || !demux_ || !decoder_ || deltaSeconds == 0) return open_;
  const auto* demux = static_cast<const MP4D_demux_t*>(demux_);
  const MP4D_track_t& track = demux->track[trackIndex_];
  const int64_t deltaSamples = static_cast<int64_t>(deltaSeconds) * sampleRate_ /
                               static_cast<int64_t>(std::max<uint32_t>(1, frameSamples_));
  const int64_t requested = static_cast<int64_t>(sampleIndex_) + deltaSamples;
  const uint32_t target = static_cast<uint32_t>(std::max<int64_t>(0, std::min<int64_t>(track.sample_count, requested)));
  sampleIndex_ = target;
  AACFlushCodec(static_cast<HAACDecoder>(decoder_));
  return true;
#endif
}

bool M4aStream::seekToMs(const uint32_t positionMs) {
#if !defined(SIMULATOR) && (!FREEINK_DEVICE_METALIO_EINK4_PLUS || !defined(ARDUINO_ARCH_ESP32))
  (void)positionMs;
  return false;
#else
  if (!open_ || !demux_ || !decoder_) return false;
  const auto& track = static_cast<const MP4D_demux_t*>(demux_)->track[trackIndex_];
  if (!timing_.valid() || !track.sample_count) return false;
  sampleIndex_ = std::min<uint32_t>(track.sample_count - 1, timing_.sampleAt(positionMs));
  AACFlushCodec(static_cast<HAACDecoder>(decoder_));
  return true;
#endif
}

uint32_t M4aStream::positionMs() const {
  return open_ && timing_.valid() ? timing_.millisecondsAt(sampleIndex_) : UINT32_MAX;
}

uint32_t M4aStream::durationSeconds() const { return durationSeconds_; }

bool M4aStream::decode(M4aStream::Frame& frame) {
  frame = {};
#if !defined(SIMULATOR) && (!FREEINK_DEVICE_METALIO_EINK4_PLUS || !defined(ARDUINO_ARCH_ESP32))
  return false;
#else
  if (!open_ || !demux_ || !decoder_) return false;
  auto* demux = static_cast<MP4D_demux_t*>(demux_);
  const MP4D_track_t& track = demux->track[trackIndex_];
  if (sampleIndex_ >= track.sample_count) return false;

  unsigned frameBytes = 0;
  unsigned dts = 0;
  unsigned duration = 0;
  int isSync = 0;
  const MP4D_file_offset_t offset = MP4D_frame_offset(demux, trackIndex_, sampleIndex_, &frameBytes, &dts, nullptr,
                                                       &duration, &isSync);
  if (frameBytes == 0 || !ensureFrameBuffer(frameBytes)) return false;
  // Reuse the PSRAM compressed-data window during playback too. Reading one
  // tiny AAC packet from SD for every frame stalls behind book/image I/O.
  if (readCallback(static_cast<int64_t>(offset), sample_, frameBytes, this) != 0) return false;

  unsigned char* data = sample_;
  int bytesLeft = static_cast<int>(frameBytes);
  const int result = AACDecode(static_cast<HAACDecoder>(decoder_), &data, &bytesLeft,
                               pcm_);
  if (result != ERR_AAC_NONE) return false;
  AACFrameInfo info{};
  AACGetLastFrameInfo(static_cast<HAACDecoder>(decoder_), &info);
  if (info.outputSamps <= 0 || info.nChans <= 0 || info.sampRateOut <= 0) return false;

  frame.samples = pcm_;
  frame.sampleCount = static_cast<uint32_t>(info.outputSamps);
  frame.channels = static_cast<uint8_t>(std::min(info.nChans, 2));
  frame.sampleRate = static_cast<uint32_t>(info.sampRateOut);
  frameSamples_ = static_cast<uint32_t>(info.outputSamps / std::max(1, info.nChans));
  ++sampleIndex_;
  return frame.channels > 0 && frame.sampleRate > 0;
#endif
}
