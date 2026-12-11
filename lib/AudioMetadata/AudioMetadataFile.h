#pragma once
#include <string>
namespace AudioMetadataFile {
// Embedded MP4 artwork is available to library thumbnails as well as playback.
std::string cover(const std::string& path);
}
