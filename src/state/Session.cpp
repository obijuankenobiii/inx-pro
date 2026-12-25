/**
 * @file Session.cpp
 * @brief Definitions for Session.
 */

#include "state/Session.h"

#include <HardwareSerial.h>
#include <SDCardManager.h>
#include <Serialization.h>

#include "util/SdIoMutex.h"

namespace {
constexpr uint8_t STATE_FILE_VERSION = 3;
constexpr char STATE_FILE[] = "/.system/state.bin";
}

Session Session::instance;

bool Session::saveToFile() const {
  SdIoMutex::Lock ioLock;
  std::string dirPath = STATE_FILE;
  size_t lastSlash = dirPath.find_last_of('/');
  if (lastSlash != std::string::npos) {
    dirPath.resize(lastSlash);
  }
  SdMan.mkdir(dirPath.c_str());

  const std::string temporaryPath = std::string(STATE_FILE) + ".tmp";
  SdMan.remove(temporaryPath.c_str());
  FsFile outputFile;
  if (!SdMan.openFileForWrite("CPS", temporaryPath.c_str(), outputFile)) {
    return false;
  }

  const bool written = serialization::writePod(outputFile, STATE_FILE_VERSION) &&
                       serialization::writeString(outputFile, lastRead) &&
                       serialization::writePod(outputFile, lastSleepImage) &&
                       serialization::writePod(outputFile, sleepImageShuffleSeed);

  const bool synced = written && outputFile.sync();
  const bool closed = outputFile.close();
  if (!written || !synced || !closed) {
    SdMan.remove(temporaryPath.c_str());
    return false;
  }

  if (!SdIoMutex::publishFile(temporaryPath.c_str(), STATE_FILE)) {
    SdMan.remove(temporaryPath.c_str());
    return false;
  }
  return true;
}

bool Session::loadFromFile() {
  if (!SdMan.exists(STATE_FILE)) {
    lastRead = "";
    lastSleepImage = 0;
    sleepImageShuffleSeed = 0;
    return true;
  }

  FsFile inputFile;
  if (!SdMan.openFileForRead("CPS", STATE_FILE, inputFile)) {
    lastRead = "";
    lastSleepImage = 0;
    sleepImageShuffleSeed = 0;
    return false;
  }

  uint8_t version;
  serialization::readPod(inputFile, version);

  if (version > STATE_FILE_VERSION) {
    inputFile.close();
    lastRead = "";
    lastSleepImage = 0;
    sleepImageShuffleSeed = 0;
    return false;
  }

  serialization::readString(inputFile, lastRead);

  if (version >= 3) {
    serialization::readPod(inputFile, lastSleepImage);
    serialization::readPod(inputFile, sleepImageShuffleSeed);
  } else if (version >= 2) {
    uint8_t legacyLastSleepImage = 0;
    serialization::readPod(inputFile, legacyLastSleepImage);
    lastSleepImage = legacyLastSleepImage;
    sleepImageShuffleSeed = 0;
  } else {
    lastSleepImage = 0;
    sleepImageShuffleSeed = 0;
  }

  inputFile.close();

  if (lastRead.length() > 512) {
    lastRead = "";
    lastSleepImage = 0;
    sleepImageShuffleSeed = 0;
    return false;
  }

  return true;
}
