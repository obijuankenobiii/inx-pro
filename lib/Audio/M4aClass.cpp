#include "M4aClass.h"

bool M4aClass::open(const std::string& path) { return stream_.open(path); }

void M4aClass::close() { stream_.close(); }

bool M4aClass::seekSeconds(const int32_t deltaSeconds) { return stream_.seekSeconds(deltaSeconds); }

uint32_t M4aClass::durationSeconds() const { return stream_.durationSeconds(); }

bool M4aClass::isOpen() const { return stream_.isOpen(); }

const std::string& M4aClass::path() const { return stream_.path(); }

const std::string& M4aClass::coverPath() const { return stream_.coverPath(); }

bool M4aClass::decode(Frame& frame) {
  M4aStream::Frame decoded{};
  if (!stream_.decode(decoded)) {
    frame = {};
    return false;
  }
  frame.samples = decoded.samples;
  frame.sampleCount = decoded.sampleCount;
  frame.channels = decoded.channels;
  frame.sampleRate = decoded.sampleRate;
  return true;
}
