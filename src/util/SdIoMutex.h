#pragma once

namespace SdIoMutex {

/** Serializes filesystem/SPI transactions across activity and cache tasks. */
void lock();
/** Attempts to acquire the filesystem/SPI lock without waiting. */
bool tryLock();
void unlock();

/** Publishes a fully closed temporary file without truncating the live file. */
bool publishFile(const char* temporaryPath, const char* destinationPath);
/** Flushes filesystem metadata after a batch of durable writes. */
bool syncFilesystem();

class Lock final {
 public:
  Lock() { lock(); }
  ~Lock() { unlock(); }
  Lock(const Lock&) = delete;
  Lock& operator=(const Lock&) = delete;
};

}
