#include "network/CooperativeFileTransfer.h"
#include <cassert>
#include <cstdio>
#include <limits>

struct File {
  uint64_t size, position = 0;
  size_t reads = 0, shortRead = 1024;
  uint64_t failAt = std::numeric_limits<uint64_t>::max();
  int read(uint8_t* buffer, size_t wanted) {
    ++reads;
    assert(wanted <= 1024);
    if (position >= failAt) return -1;
    const size_t count = std::min<uint64_t>(std::min(wanted, shortRead), size - position);
    for (size_t i = 0; i < count; ++i) buffer[i] = (position + i) % 251;
    position += count;
    return static_cast<int>(count);
  }
};
struct Client {
  uint64_t position = 0;
  size_t writes = 0, serviced = 0, maxWrite = 1024;
  size_t failAfter = std::numeric_limits<size_t>::max();
  bool online = true, stopped = false, disconnectAfterWrite = false;
  bool connected() const { return online; }
  size_t write(const uint8_t* buffer, size_t wanted) {
    assert(writes == serviced); // No next write before the idle task gets a turn.
    ++writes;
    if (writes > failAfter) return 0;
    const size_t count = std::min(wanted, maxWrite);
    for (size_t i = 0; i < count; ++i) assert(buffer[i] == (position + i) % 251);
    position += count;
    if (disconnectAfterWrite) online = false;
    return count;
  }
  void stop() { stopped = true; online = false; }
};
CooperativeFileTransfer::Result transfer(File& file, Client& client) {
  return CooperativeFileTransfer::send(file, client, file.size, [&] { ++client.serviced; });
}
int main() {
  for (uint64_t size : {uint64_t(0), uint64_t(1), uint64_t(1024), uint64_t(1373728), uint64_t(2672073), uint64_t(8*1024*1024)}) {
    File file{size}; Client client;
    const auto result = transfer(file, client);
    assert(result.complete && result.bytesSent == size && client.position == size && !client.stopped);
    assert(client.serviced == client.writes && client.writes == (size + 1023) / 1024);
  }
  { // Partial socket writes and short disk reads preserve every byte.
    File file{200003}; file.shortRead = 113; Client client; client.maxWrite = 23;
    const auto result = transfer(file, client);
    assert(result.complete && result.bytesSent == file.size && client.position == file.size);
  }
  { // The reset-by-peer case: stop rather than draining a multi-megabyte file.
    File file{2672073}; Client client; client.failAfter = 1;
    const auto result = transfer(file, client);
    assert(!result.complete && result.bytesSent == 1024 && file.reads == 2 && client.stopped);
  }
  { // A zero-byte write while still connected must not spin or retry forever.
    File file{2672073}; Client client; client.failAfter = 0;
    const auto result = transfer(file, client);
    assert(!result.complete && result.bytesSent == 0 && file.reads == 1 && client.writes == 1 && client.stopped);
  }
  {
    File file{2672073}; Client client; client.online = false;
    assert(!transfer(file, client).complete && file.reads == 0 && client.stopped);
  }
  { // Disconnect during a partially accepted block.
    File file{2672073}; Client client; client.maxWrite = 23; client.disconnectAfterWrite = true;
    const auto result = transfer(file, client);
    assert(!result.complete && result.bytesSent == 23 && file.reads == 1 && client.writes == 1 && client.stopped);
  }
  {
    File file{2672073}; file.failAt = 1024; Client client;
    const auto result = transfer(file, client);
    assert(!result.complete && result.bytesSent == 1024 && client.stopped);
  }
  { // EOF before advertised Content-Length must close the incomplete response.
    File file{1373728}; Client client;
    const auto result = CooperativeFileTransfer::send(file, client, file.size + 1, [&] { ++client.serviced; });
    assert(!result.complete && result.bytesSent == file.size && client.stopped);
  }
  std::puts("File downloads: large covers, idle scheduling, exact bytes, partial writes, short reads, peer resets, zero writes and truncated files passed");
}
