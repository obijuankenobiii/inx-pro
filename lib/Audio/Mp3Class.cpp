#include "Mp3Class.h"

bool Mp3Class::open(const std::string& path) { return stream_.open(path); }

void Mp3Class::close() { stream_.close(); }

bool Mp3Class::seekSeconds(const int32_t deltaSeconds) { return stream_.seekSeconds(deltaSeconds); }

uint32_t Mp3Class::durationSeconds() const { return stream_.durationSeconds(); }

bool Mp3Class::isOpen() const { return stream_.isOpen(); }

const std::string& Mp3Class::path() const { return stream_.path(); }

const std::string& Mp3Class::coverPath() const { return stream_.coverPath(); }

bool Mp3Class::decode(Frame& frame) {
  Mp3Stream::Frame decoded{};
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
