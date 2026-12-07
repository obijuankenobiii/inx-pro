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
  uint32_t durationSeconds() const override;
  bool isOpen() const override;
  const std::string& path() const override;
  const std::string& coverPath() const override;
  bool decode(Frame& frame) override;
  const char* formatName() const override { return "M4A"; }

 private:
  M4aStream stream_;
};
