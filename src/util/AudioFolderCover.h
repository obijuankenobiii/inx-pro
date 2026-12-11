#pragma once

#include <SDCardManager.h>
#include <AudioMetadataFile.h>

#include <string>

namespace AudioFolderCover {

inline bool isAudioPath(const std::string& path) {
  if (path.size() < 4) return false;
  const size_t dot = path.find_last_of('.');
  if (dot == std::string::npos || dot + 1 >= path.size()) return false;
  std::string extension = path.substr(dot);
  for (char& character : extension) {
    if (character >= 'A' && character <= 'Z') character = static_cast<char>(character - 'A' + 'a');
  }
  return extension == ".mp3" || extension == ".m4a" || extension == ".m4b";
}

/** Returns the folder-level artwork for an audio chapter, if present. */
inline std::string find(const std::string& audioPath) {
  if (!isAudioPath(audioPath)) return {};
  std::string extension = audioPath.substr(audioPath.find_last_of('.'));
  for (char& c : extension) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  if (extension == ".m4b" || extension == ".m4a") {
    const auto embedded = AudioMetadataFile::cover(audioPath);
    if (!embedded.empty()) return embedded;
  }
  const size_t slash = audioPath.find_last_of('/');
  const std::string directory = slash == std::string::npos ? std::string() : audioPath.substr(0, slash);
  constexpr const char* names[] = {"cover.jpg", "cover.png", "cover.bmp"};
  for (const char* name : names) {
    const std::string candidate = directory + "/" + name;
    if (SdMan.exists(candidate.c_str())) return candidate;
  }
  return {};
}

}  // namespace AudioFolderCover
