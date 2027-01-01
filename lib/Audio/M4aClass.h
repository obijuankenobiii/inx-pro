#pragma once

#include <AudioClass.h>
#include <M4aStream.h>

class M4aClass final : public AudioClass {
 public:
  M4aClass() = default;
  ~M4aClass() override = default;

  bool open(const std::string& path) override;
  void close() override;
  bool seekSeconds(int32_t deltaSeconds) override;
  bool seekToMs(uint32_t positionMs) override { return stream_.seekToMs(positionMs); }
  uint32_t positionMs() const override { return stream_.positionMs(); }
  const AudioMetadata* metadata() const override { return &stream_.metadata(); }
  uint32_t durationSeconds() const override;
  bool isOpen() const override;
  const std::string& path() const override;
  const std::string& coverPath() const override;
  bool decode(Frame& frame) override;
  const char* formatName() const override { return "M4A"; }

 private:
  M4aStream stream_;
};
