#include "AudioFactory.h"

#include <algorithm>
#include <cctype>

#include "AudioClass.h"
#include "M4aClass.h"
#include "M4bClass.h"
#include "Mp3Class.h"

namespace {

bool hasExtension(const std::string& path, const char* extension) {
  const size_t length = std::char_traits<char>::length(extension);
  if (path.size() < length) return false;
  const size_t start = path.size() - length;
  for (size_t index = 0; index < length; ++index) {
    const auto left = static_cast<unsigned char>(path[start + index]);
    const auto right = static_cast<unsigned char>(extension[index]);
    if (std::tolower(left) != std::tolower(right)) return false;
  }
  return true;
}

}  // namespace

std::unique_ptr<AudioClass> createAudioClass(const std::string& path) {
  if (hasExtension(path, ".mp3")) return std::unique_ptr<AudioClass>(new Mp3Class());
  if (hasExtension(path, ".m4a")) return std::unique_ptr<AudioClass>(new M4aClass());
  if (hasExtension(path, ".m4b")) return std::unique_ptr<AudioClass>(new M4bClass());
  return nullptr;
}
