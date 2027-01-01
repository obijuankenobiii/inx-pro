#pragma once

#include <AudioMetadata.h>
#include <cstdint>
#include <string>

/** Common streaming interface used by the audiobook activity. */
class AudioClass {
 public:
  struct Frame {
    const int16_t* samples = nullptr;
    uint32_t sampleCount = 0;
    uint8_t channels = 0;
    uint32_t sampleRate = 0;
  };

  virtual ~AudioClass() = default;

  AudioClass(const AudioClass&) = delete;
  AudioClass& operator=(const AudioClass&) = delete;

  virtual bool open(const std::string& path) = 0;
  virtual void close() = 0;
  virtual bool seekSeconds(int32_t deltaSeconds) = 0;
  virtual bool seekToMs(uint32_t positionMs) { (void)positionMs; return false; }
  virtual uint32_t positionMs() const { return UINT32_MAX; }
  virtual const AudioMetadata* metadata() const { return nullptr; }
  virtual uint32_t durationSeconds() const = 0;
  virtual bool isOpen() const = 0;
  virtual const std::string& path() const = 0;
  virtual const std::string& coverPath() const = 0;
  virtual bool decode(Frame& frame) = 0;
  virtual const char* formatName() const = 0;

 protected:
  AudioClass() = default;
};
