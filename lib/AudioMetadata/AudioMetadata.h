#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct AudioChapter {
  uint32_t startMs = 0;
  std::string title;
};
struct AudioMetadata {
  std::string title, artist, composer, album, year, comment, genre, description, publisher;
  std::vector<AudioChapter> chapters;
};
