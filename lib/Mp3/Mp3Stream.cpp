#include "Mp3Stream.h"

#include <Arduino.h>

#include <algorithm>
#include <cstring>
#include <functional>

#include "util/AudioFolderCover.h"
#include "util/SdIoMutex.h"

#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
#include <esp_heap_caps.h>
#include <mp3dec.h>
#else
#include <cstdlib>
#endif

namespace {

void releaseMemory(void* pointer) {
  if (!pointer) return;
#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
  heap_caps_free(pointer);
#else
  std::free(pointer);
#endif
}

}  // namespace

Mp3Stream::~Mp3Stream() { close(); }

void* Mp3Stream::allocatePsram(const size_t bytes) {
#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
  return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  return std::malloc(bytes);
#endif
}

bool Mp3Stream::open(const std::string& path) {
  close();
  if (path.empty()) return false;
  {
    SdIoMutex::Lock lock;
    if (!SdMan.openFileForRead("MP3", path.c_str(), file_)) return false;
  }

  input_ = static_cast<uint8_t*>(allocatePsram(kInputBufferBytes));
  pcm_ = static_cast<int16_t*>(allocatePsram(kPcmBufferSamples * sizeof(int16_t)));
  if (!input_ || !pcm_) {
    close();
    return false;
  }

#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
  decoder_ = MP3InitDecoder();
  if (!decoder_) {
    close();
    return false;
  }
#else
  // The simulator has no audio decoder or USB device. Keep the stream class
  // linkable there so library/index tests can still exercise MP3 discovery.
  decoder_ = this;
#endif

  path_ = path;
  inputBytes_ = 0;
  eof_ = false;
  bitrateKbps_ = 192;
  // A folder cover is shared by all chapter files and takes precedence over
  // per-file artwork so a multi-file audiobook has one consistent identity.
  coverPath_ = AudioFolderCover::find(path_);
  if (coverPath_.empty()) coverPath_ = extractEmbeddedCover();
  file_.seek(0);
  return true;
}

void Mp3Stream::close() {
#if defined(ARDUINO_ARCH_ESP32) && !defined(SIMULATOR)
  if (decoder_) MP3FreeDecoder(static_cast<HMP3Decoder>(decoder_));
#endif
  decoder_ = nullptr;
  if (file_.isOpen()) file_.close();
  releaseMemory(input_);
  releaseMemory(pcm_);
  input_ = nullptr;
  pcm_ = nullptr;
  inputBytes_ = 0;
  eof_ = false;
  bitrateKbps_ = 192;
  coverPath_.clear();
  path_.clear();
}

bool Mp3Stream::seekSeconds(const int32_t deltaSeconds) {
#if !defined(ARDUINO_ARCH_ESP32) || defined(SIMULATOR)
  (void)deltaSeconds;
  return false;
#else
  if (!isOpen() || !decoder_ || deltaSeconds == 0) return isOpen();

  const int64_t bufferedPosition = static_cast<int64_t>(file_.position()) - static_cast<int64_t>(inputBytes_);
  const int64_t bytesPerSecond = std::max<int64_t>(1, static_cast<int64_t>(bitrateKbps_) * 1000 / 8);
  const int64_t fileSize = static_cast<int64_t>(file_.size());
  const int64_t requested = bufferedPosition + static_cast<int64_t>(deltaSeconds) * bytesPerSecond;
  const int64_t target = std::max<int64_t>(0, std::min<int64_t>(fileSize, requested));
  if (!file_.seek(static_cast<uint32_t>(target))) return false;

  HMP3Decoder replacement = MP3InitDecoder();
  if (!replacement) return false;
  MP3FreeDecoder(static_cast<HMP3Decoder>(decoder_));
  decoder_ = replacement;
  inputBytes_ = 0;
  eof_ = false;
  // The byte estimate can land in the middle of an MP3 frame, especially for
  // VBR files. Prime the input window and align it to a real sync word before
  // the playback task calls MP3Decode; this avoids a long resync loop and
  // prevents invalid frame data from reaching the PCM output.
  if (readMore() && inputBytes_ > 0) {
    const int syncOffset = MP3FindSyncWord(input_, static_cast<int>(inputBytes_));
    if (syncOffset > 0) {
      compactInput(static_cast<size_t>(syncOffset));
    } else if (syncOffset < 0 && inputBytes_ > 1) {
      compactInput(inputBytes_ - 1);
    }
  }
  return true;
#endif
}

uint32_t Mp3Stream::durationSeconds() const {
#if !defined(ARDUINO_ARCH_ESP32) || defined(SIMULATOR)
  return 0;
#else
  if (!isOpen()) return 0;
  const uint64_t bits = static_cast<uint64_t>(file_.size()) * 8ULL;
  const uint32_t bitrate = bitrateKbps_ == 0 ? 192 : bitrateKbps_;
  return static_cast<uint32_t>(bits / (static_cast<uint64_t>(bitrate) * 1000ULL));
#endif
}

std::string Mp3Stream::extractEmbeddedCover() {
#if !defined(ARDUINO_ARCH_ESP32) || defined(SIMULATOR)
  return {};
#else
  if (!file_.isOpen() || file_.size() < 10) return {};

  uint8_t header[10] = {};
  if (!file_.seek(0) || file_.read(header, sizeof(header)) != sizeof(header) ||
      std::memcmp(header, "ID3", 3) != 0) {
    return {};
  }

  const uint8_t majorVersion = header[3];
  if (majorVersion < 2 || majorVersion > 4) return {};
  const uint32_t tagSize = (static_cast<uint32_t>(header[6] & 0x7f) << 21) |
                           (static_cast<uint32_t>(header[7] & 0x7f) << 14) |
                           (static_cast<uint32_t>(header[8] & 0x7f) << 7) |
                           static_cast<uint32_t>(header[9] & 0x7f);
  const uint64_t fileSize = file_.size();
  const uint64_t tagEnd = std::min<uint64_t>(10ULL + tagSize, fileSize);
  const bool unsynchronised = (header[5] & 0x80) != 0;
  if (unsynchronised || tagEnd <= 10) return {};

  SdIoMutex::Lock lock;
  const auto readAt = [&](const uint64_t offset, void* destination, const size_t length) {
    return file_.seek(offset) && file_.read(destination, length) == length;
  };
  const auto bigEndian24 = [](const uint8_t* bytes) {
    return (static_cast<uint32_t>(bytes[0]) << 16) | (static_cast<uint32_t>(bytes[1]) << 8) |
           static_cast<uint32_t>(bytes[2]);
  };
  const auto bigEndian32 = [](const uint8_t* bytes) {
    return (static_cast<uint32_t>(bytes[0]) << 24) | (static_cast<uint32_t>(bytes[1]) << 16) |
           (static_cast<uint32_t>(bytes[2]) << 8) | static_cast<uint32_t>(bytes[3]);
  };
  const auto syncSafe32 = [](const uint8_t* bytes) {
    return (static_cast<uint32_t>(bytes[0] & 0x7f) << 21) |
           (static_cast<uint32_t>(bytes[1] & 0x7f) << 14) |
           (static_cast<uint32_t>(bytes[2] & 0x7f) << 7) | static_cast<uint32_t>(bytes[3] & 0x7f);
  };

  uint64_t frameOffset = 10;
  while (frameOffset < tagEnd) {
    uint8_t frameHeader[10] = {};
    const size_t frameHeaderBytes = majorVersion == 2 ? 6 : sizeof(frameHeader);
    if (frameOffset + frameHeaderBytes > tagEnd || !readAt(frameOffset, frameHeader, frameHeaderBytes)) break;
    if (frameHeader[0] == 0) break;

    char frameId[5] = {};
    std::memcpy(frameId, frameHeader, majorVersion == 2 ? 3 : 4);
    const bool isPicture = std::strcmp(frameId, majorVersion == 2 ? "PIC" : "APIC") == 0;
    const uint32_t frameSize = majorVersion == 2
                                   ? bigEndian24(frameHeader + 3)
                                   : (majorVersion == 4 ? syncSafe32(frameHeader + 4) : bigEndian32(frameHeader + 4));
    const uint64_t dataOffset = frameOffset + frameHeaderBytes;
    const uint64_t nextFrame = dataOffset + frameSize;
    if (frameSize == 0 || nextFrame > tagEnd) break;
    if (!isPicture || frameSize < 8) {
      frameOffset = nextFrame;
      continue;
    }

    const size_t inspectBytes = static_cast<size_t>(std::min<uint32_t>(frameSize, 1024));
    uint8_t inspect[1024] = {};
    if (!readAt(dataOffset, inspect, inspectBytes)) break;
    const uint8_t encoding = inspect[0];
    size_t cursor = majorVersion == 2 ? 1 : 1;
    while (cursor < inspectBytes && inspect[cursor] != 0) ++cursor;
    if (cursor + 2 >= inspectBytes) {
      frameOffset = nextFrame;
      continue;
    }
    ++cursor;  // MIME terminator
    ++cursor;  // picture type
    if (encoding == 1 || encoding == 2) {
      while (cursor + 1 < inspectBytes && (inspect[cursor] != 0 || inspect[cursor + 1] != 0)) cursor += 2;
      cursor += 2;
    } else {
      while (cursor < inspectBytes && inspect[cursor] != 0) ++cursor;
      ++cursor;
    }
    if (cursor >= frameSize || cursor >= inspectBytes || cursor + 2 > frameSize) {
      frameOffset = nextFrame;
      continue;
    }

    const size_t mimeStart = 1;
    const size_t mimeEnd = std::min(cursor, inspectBytes);
    std::string mime(reinterpret_cast<const char*>(inspect + mimeStart),
                     mimeEnd > mimeStart ? std::min<size_t>(mimeEnd - mimeStart, 31) : 0);
    const bool jpeg = mime.find("jpeg") != std::string::npos || mime.find("jpg") != std::string::npos;
    const bool png = mime.find("png") != std::string::npos;
    if (!jpeg && !png) {
      frameOffset = nextFrame;
      continue;
    }

    const uint64_t imageOffset = dataOffset + cursor;
    uint8_t signature[8] = {};
    const size_t signatureBytes = png ? sizeof(signature) : 2;
    if (!readAt(imageOffset, signature, signatureBytes) ||
        (jpeg ? !(signature[0] == 0xff && signature[1] == 0xd8)
              : std::memcmp(signature, "\x89PNG\r\n\x1a\n", 8) != 0)) {
      frameOffset = nextFrame;
      continue;
    }

    const std::string directory = "/.metadata/mp3/" + std::to_string(std::hash<std::string>{}(path_));
    const std::string coverPath = directory + (jpeg ? "/cover.jpg" : "/cover.png");
    if (SdMan.exists(coverPath.c_str())) return coverPath;
    if (!SdMan.exists("/.metadata/mp3")) SdMan.mkdir("/.metadata/mp3");
    if (!SdMan.exists(directory.c_str())) SdMan.mkdir(directory.c_str());

    FsFile coverFile;
    if (!SdMan.openFileForWrite("MP3COVER", coverPath, coverFile)) return {};
    uint8_t copyBuffer[4096];
    uint64_t remaining = frameSize - cursor;
    uint64_t sourceOffset = imageOffset;
    bool success = true;
    while (remaining > 0) {
      const size_t chunk = static_cast<size_t>(std::min<uint64_t>(remaining, sizeof(copyBuffer)));
      if (!readAt(sourceOffset, copyBuffer, chunk) || coverFile.write(copyBuffer, chunk) != chunk) {
        success = false;
        break;
      }
      sourceOffset += chunk;
      remaining -= chunk;
    }
    coverFile.close();
    if (success) return coverPath;
    SdMan.remove(coverPath.c_str());
    return {};
  }
  return {};
#endif
}

bool Mp3Stream::readMore() {
  if (eof_ || !file_.isOpen() || inputBytes_ >= kInputBufferBytes) return inputBytes_ > 0;
  const size_t room = kInputBufferBytes - inputBytes_;
  int read = 0;
  {
    SdIoMutex::Lock lock;
    read = file_.read(input_ + inputBytes_, room);
  }
  if (read <= 0) {
    eof_ = true;
    return inputBytes_ > 0;
  }
  inputBytes_ += static_cast<size_t>(read);
  return true;
}

bool Mp3Stream::compactInput(const size_t consumed) {
  if (consumed == 0) return true;
  if (consumed >= inputBytes_) {
    inputBytes_ = 0;
    return true;
  }
  std::memmove(input_, input_ + consumed, inputBytes_ - consumed);
  inputBytes_ -= consumed;
  return true;
}

bool Mp3Stream::decode(Frame& frame) {
  frame = {};
#if !defined(ARDUINO_ARCH_ESP32) || defined(SIMULATOR)
  return false;
#else
  if (!isOpen() || !decoder_ || !input_ || !pcm_) return false;

  for (int attempt = 0; attempt < 8; ++attempt) {
    if (inputBytes_ < 2048 && !eof_) readMore();
    if (inputBytes_ == 0) return false;

    unsigned char* readPtr = input_;
    int bytesLeft = static_cast<int>(inputBytes_);
    const int result = MP3Decode(static_cast<HMP3Decoder>(decoder_), &readPtr, &bytesLeft, pcm_, 0);
    const size_t consumed = (readPtr >= input_ && readPtr <= input_ + inputBytes_)
                                ? static_cast<size_t>(readPtr - input_)
                                : inputBytes_ - std::min(inputBytes_, static_cast<size_t>(std::max(0, bytesLeft)));
    compactInput(consumed);

    if (result == 0) {
      MP3FrameInfo info{};
      MP3GetLastFrameInfo(static_cast<HMP3Decoder>(decoder_), &info);
      if (info.bitrate > 0) {
        // Helix builds report bitrate in bits/sec; older builds report kbit/sec.
        // Normalize both forms before estimating the duration.
        const uint32_t reportedBitrate = static_cast<uint32_t>(info.bitrate);
        bitrateKbps_ = reportedBitrate > 10000 ? std::max<uint32_t>(1, reportedBitrate / 1000)
                                               : reportedBitrate;
      }
      frame.samples = pcm_;
      frame.sampleCount = static_cast<uint32_t>(std::max(0, info.outputSamps));
      frame.channels = static_cast<uint8_t>(std::max(0, info.nChans));
      frame.sampleRate = static_cast<uint32_t>(std::max(0, info.samprate));
      return frame.sampleCount > 0 && frame.channels > 0 && frame.sampleRate > 0;
    }

    if (result == ERR_MP3_INDATA_UNDERFLOW || result == ERR_MP3_MAINDATA_UNDERFLOW) {
      if (eof_) return false;
      if (inputBytes_ >= kInputBufferBytes) {
        compactInput(1);
      }
      readMore();
      continue;
    }

    // Invalid data (including ID3/tag bytes) can leave the decoder at the
    // same offset. Skip directly to the next sync word so tags and corrupt
    // bytes do not make the decoder spend one call per byte resynchronizing.
    const int syncOffset = MP3FindSyncWord(input_, static_cast<int>(inputBytes_));
    if (syncOffset > 0) {
      compactInput(static_cast<size_t>(syncOffset));
    } else if (syncOffset < 0 && inputBytes_ > 1) {
      // Keep one trailing byte: a sync word can straddle the next read.
      compactInput(inputBytes_ - 1);
    } else if (inputBytes_ > 0) {
      compactInput(1);
    }
  }
  return false;
#endif
}

