#pragma once

#include <string>

namespace ProgressiveCoverCache {
// Resolve old DC-only EPUB thumbnails without decoding in cache-only probes.
std::string sourceForThumbnail(const std::string& path);
// A durable, full-detail baseline JPEG for small cover draws. Original page
// images and large/full-screen cover draws continue to use their source.
std::string prepare(const std::string& source, int width, int height);
}
