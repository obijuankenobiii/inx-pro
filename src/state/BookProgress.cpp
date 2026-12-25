/**
 * @file BookProgress.cpp
 * @brief Definitions for BookProgress.
 */

#include "BookProgress.h"

#include <SDCardManager.h>

#include <cstring>

#include "util/SdIoMutex.h"

BookProgress::BookProgress(const std::string& cachePath) : filePath(cachePath + "/progress.bin") {}

bool BookProgress::load(Data& data) const {
  SdIoMutex::Lock ioLock;
  const std::string backupPath = filePath + ".bak";
  auto loadFile = [&data](const std::string& path) {
    FsFile f;
    if (!SdMan.openFileForRead("BPR", path.c_str(), f)) return false;

    const bool validSize = f.fileSize() == sizeof(Data);
    const bool success = validSize && (f.read(&data, sizeof(Data)) == sizeof(Data));
    f.close();
    return success;
  };

  if (loadFile(filePath)) return true;

  // A power loss can happen after the old file has been moved aside but before
  // the replacement is renamed into place. Keep the last complete record usable.
  return loadFile(backupPath);
}

bool BookProgress::save(const Data& data) const {
  SdIoMutex::Lock ioLock;
  std::string dirPath = filePath.substr(0, filePath.find_last_of('/'));
  SdMan.mkdir(dirPath.c_str());

  const std::string temporaryPath = filePath + ".part";
  const std::string backupPath = filePath + ".bak";
  SdMan.remove(temporaryPath.c_str());

  FsFile f;
  if (!SdMan.openFileForWrite("BPR", temporaryPath.c_str(), f)) {
    return false;
  }

  bool success = (f.write(&data, sizeof(Data)) == sizeof(Data));
  const bool synced = success && f.sync();
  const bool closed = f.close();
  success = success && synced && closed;
  if (!success) {
    SdMan.remove(temporaryPath.c_str());
    return false;
  }

  const bool hadPrevious = SdMan.exists(filePath.c_str());
  if (hadPrevious) {
    SdMan.remove(backupPath.c_str());
    if (!SdMan.rename(filePath.c_str(), backupPath.c_str())) {
      SdMan.remove(temporaryPath.c_str());
      return false;
    }
  }

  if (SdMan.rename(temporaryPath.c_str(), filePath.c_str())) {
    SdMan.remove(backupPath.c_str());
    return true;
  }

  // Leave the previous complete record recoverable if the final rename fails.
  SdMan.remove(temporaryPath.c_str());
  if (hadPrevious) {
    SdMan.rename(backupPath.c_str(), filePath.c_str());
  }
  return false;
}

bool BookProgress::exists() const {
  SdIoMutex::Lock ioLock;
  return SdMan.exists(filePath.c_str()) || SdMan.exists((filePath + ".bak").c_str());
}

bool BookProgress::remove() {
  SdIoMutex::Lock ioLock;
  bool success = true;
  if (SdMan.exists(filePath.c_str())) success = SdMan.remove(filePath.c_str()) && success;
  const std::string temporaryPath = filePath + ".part";
  const std::string backupPath = filePath + ".bak";
  if (SdMan.exists(temporaryPath.c_str())) success = SdMan.remove(temporaryPath.c_str()) && success;
  if (SdMan.exists(backupPath.c_str())) success = SdMan.remove(backupPath.c_str()) && success;
  return success;
}

bool BookProgress::validate(const Data& data, int totalSpines) const {
  if (totalSpines <= 0) return false;
  return (data.spineIndex < static_cast<unsigned int>(totalSpines));
}

void BookProgress::sanitize(Data& data, int totalSpines) const {
  if (totalSpines > 0) {
    if (data.spineIndex >= totalSpines) {
      data.spineIndex = 0;
      data.pageNumber = 0;
      data.chapterPageCount = 0;
    }
  }
}
