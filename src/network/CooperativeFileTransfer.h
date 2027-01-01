#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>

namespace CooperativeFileTransfer {
struct Result {
  uint64_t bytesSent = 0;
  bool complete = false;
};

// Read the file in blocks, rather than Stream::readBytes' byte-at-a-time loop.
// Service must actually block for a tick so the idle task can run on ESP32.
template <typename File, typename Client, typename Service>
Result send(File& file, Client& client, uint64_t length, Service service) {
  std::array<uint8_t, 1024> buffer;
  Result result;
  while (result.bytesSent < length) {
    if (!client.connected()) break;
    const auto wanted = static_cast<size_t>(std::min<uint64_t>(buffer.size(), length - result.bytesSent));
    const int received = file.read(buffer.data(), wanted);
    if (received <= 0 || static_cast<size_t>(received) > wanted) break;
    size_t offset = 0;
    while (offset < static_cast<size_t>(received)) {
      if (!client.connected()) break;
      const size_t sent = client.write(buffer.data() + offset, received - offset);
      service();
      if (!sent || sent > static_cast<size_t>(received) - offset) break;
      offset += sent;
      result.bytesSent += sent;
    }
    if (offset != static_cast<size_t>(received)) break;
  }
  result.complete = result.bytesSent == length;
  // A truncated Content-Length response must not be reused for another request.
  if (!result.complete) client.stop();
  return result;
}
}
