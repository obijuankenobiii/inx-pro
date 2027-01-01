#include "AudioMetadataFile.h"
#include "Mp4Metadata.h"
#include <SDCardManager.h>
#include <algorithm>
#include <functional>
#include "util/SdIoMutex.h"

namespace AudioMetadataFile {
namespace {
int readAt(int64_t offset, void* buffer, size_t bytes, void* context) {
  auto& file = *static_cast<FsFile*>(context);
  return offset < 0 || !file.seek(static_cast<uint64_t>(offset)) || file.read(buffer, bytes) != bytes;
}
}
std::string cover(const std::string& path) {
  SdIoMutex::Lock lock;
  const auto directory = "/.metadata/audio/" + std::to_string(std::hash<std::string>{}(path));
  for (const auto* name : {"/embedded-cover.jpg", "/embedded-cover.png"}) {
    const auto cached = directory + name;
    if (SdMan.exists(cached.c_str())) return cached;
  }
  FsFile input;
  if (!SdMan.openFileForRead("M4BART", path.c_str(), input)) return {};
  mp4_metadata::Result result;
  if (!mp4_metadata::read(readAt, &input, input.size(), result) || !result.cover.bytes) return {};
  const auto outputPath = directory + (result.cover.png ? "/embedded-cover.png" : "/embedded-cover.jpg");
  const auto temporaryPath = outputPath + ".part";
  SdMan.mkdir("/.metadata"); SdMan.mkdir("/.metadata/audio"); SdMan.mkdir(directory.c_str());
  SdMan.remove(temporaryPath.c_str());
  FsFile output;
  if (!SdMan.openFileForWrite("M4BART", temporaryPath.c_str(), output)) return {};
  uint8_t buffer[2048];
  uint32_t remaining = result.cover.bytes;
  bool ok = input.seek(result.cover.offset);
  while (ok && remaining) {
    const auto count = std::min<size_t>(remaining, sizeof(buffer));
    ok = input.read(buffer, count) == count && output.write(buffer, count) == count;
    remaining -= count;
  }
  input.close(); output.close();
  if (!ok || !SdMan.rename(temporaryPath.c_str(), outputPath.c_str())) { SdMan.remove(temporaryPath.c_str()); return {}; }
  return outputPath;
}
}
