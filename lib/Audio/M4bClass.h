#pragma once

#include <AudioClass.h>
#include <M4aStream.h>

/** M4B audiobook container. AAC-LC M4B uses the same MP4 audio sample path as M4A. */
class M4bClass final : public AudioClass {
 public:
  M4bClass() = default;
  ~M4bClass() override = default;

  bool open(const std::string& path) override;
  void close() override;
  bool seekSeconds(int32_t deltaSeconds) override;
  uint32_t durationSeconds() const override;
  bool isOpen() const override;
  const std::string& path() const override;
  const std::string& coverPath() const override;
  bool decode(Frame& frame) override;
  const char* formatName() const override { return "M4B"; }

 private:
  M4aStream stream_;
};
