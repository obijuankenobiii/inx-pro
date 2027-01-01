#include "M4bClass.h"

bool M4bClass::open(const std::string& path) { return stream_.open(path); }

void M4bClass::close() { stream_.close(); }

bool M4bClass::seekSeconds(const int32_t deltaSeconds) { return stream_.seekSeconds(deltaSeconds); }

uint32_t M4bClass::durationSeconds() const { return stream_.durationSeconds(); }

bool M4bClass::isOpen() const { return stream_.isOpen(); }

const std::string& M4bClass::path() const { return stream_.path(); }

const std::string& M4bClass::coverPath() const { return stream_.coverPath(); }

bool M4bClass::decode(Frame& frame) {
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
