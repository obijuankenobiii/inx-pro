#pragma once

#include <AudioClass.h>
#include <Mp3Stream.h>

class Mp3Class final : public AudioClass {
 public:
  Mp3Class() = default;
  ~Mp3Class() override = default;

  bool open(const std::string& path) override;
  void close() override;
  bool seekSeconds(int32_t deltaSeconds) override;
  uint32_t durationSeconds() const override;
  bool isOpen() const override;
  const std::string& path() const override;
  const std::string& coverPath() const override;
  bool decode(Frame& frame) override;
  const char* formatName() const override { return "MP3"; }

 private:
  Mp3Stream stream_;
};
