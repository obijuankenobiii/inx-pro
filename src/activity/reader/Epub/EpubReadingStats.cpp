#include "EpubReadingStats.h"

#include <Arduino.h>
#include <Epub.h>
#include <Epub/Section.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>

#include <cstdio>

#include "system/Fonts.h"
#include "state/ReadingGoal.h"

namespace {
constexpr unsigned long kStatsSaveIntervalMs = 30000;
constexpr uint32_t kReadingSessionCountMinMs = 45000;
}

void EpubReadingStats::init(const Epub& epub, const Section* section, const int currentSpineIndex) {
  activeSessionTimeMs_ = 0;
  readingSessionCountCommitted_ = false;

  if (!loadBookStats(epub.getCachePath().c_str(), stats_)) {
    stats_.path = epub.getCachePath();
    stats_.title = epub.getTitle();
    stats_.author = epub.getAuthor();
    stats_.totalReadingTimeMs = 0;
    stats_.totalPagesRead = 0;
    stats_.totalChaptersRead = 0;
    stats_.lastReadTimeMs = millis();
    stats_.progressPercent = 0;
    stats_.lastSpineIndex = currentSpineIndex;
    stats_.lastPageNumber = section ? section->currentPage : 0;
    stats_.avgPageTimeMs = 0;
    stats_.sessionCount = 0;
  }

  // Older statistics can have counters but no title. Repair metadata without
  // resetting the existing reading history.
  if (stats_.title.empty()) stats_.title = epub.getTitle();
  if (stats_.author.empty()) stats_.author = epub.getAuthor();
  stats_.lastReadTimeMs = millis();
  pageStartTime_ = millis();
  lastSaveTime_ = millis();
}

void EpubReadingStats::maybeCommitSession(const Epub& epub) {
  if (readingSessionCountCommitted_) {
    return;
  }
  const uint32_t now = millis();
  const uint32_t currentActivePageMs = pageStartTime_ > 0 ? now - pageStartTime_ : 0;
  if (activeSessionTimeMs_ + currentActivePageMs >= kReadingSessionCountMinMs) {
    stats_.sessionCount++;
    readingSessionCountCommitted_ = true;
    save(epub);
  }
}

void EpubReadingStats::startPageTimer() { pageStartTime_ = millis(); }

bool EpubReadingStats::hasActivePageTimer() const { return pageStartTime_ > 0; }

void EpubReadingStats::pausePageTimer(const Epub& epub, const Section* section, const int currentSpineIndex) {
  if (pageStartTime_ == 0) {
    return;
  }

  const uint32_t currentTime = millis();
  const uint32_t timeSpent = currentTime - pageStartTime_;
  pageStartTime_ = 0;

  if (timeSpent < kMinPageDwellMs) {
    return;
  }

  activeSessionTimeMs_ += timeSpent;
  ReadingGoal::recordReadingMs(timeSpent, epub.getCachePath());

  if (section) {
    stats_.totalReadingTimeMs += timeSpent;
    stats_.lastReadTimeMs = currentTime;
    stats_.lastSpineIndex = currentSpineIndex;
    stats_.lastPageNumber = section->currentPage;

    if (section->pageCount > 0) {
      const float spineProgress = static_cast<float>(section->currentPage) / section->pageCount;
      stats_.progressPercent = epub.calculateProgress(currentSpineIndex, spineProgress) * 100.0f;
    }

    const uint32_t now = millis();
    if (now - lastSaveTime_ >= kStatsSaveIntervalMs) {
      save(epub);
      lastSaveTime_ = now;
    }
  }

  maybeCommitSession(epub);
}

void EpubReadingStats::endPageTimer(const Epub& epub, const Section* section, const int currentSpineIndex) {
  if (pageStartTime_ == 0) {
    return;
  }

  const uint32_t currentTime = millis();
  const uint32_t timeSpent = currentTime - pageStartTime_;
  pageStartTime_ = 0;

  if (timeSpent < kMinPageDwellMs) {
    return;
  }

  activeSessionTimeMs_ += timeSpent;
  ReadingGoal::recordReadingMs(timeSpent, epub.getCachePath());

  if (section) {
    stats_.totalReadingTimeMs += timeSpent;
    stats_.totalPagesRead++;
    stats_.lastReadTimeMs = currentTime;
    stats_.lastSpineIndex = currentSpineIndex;
    stats_.lastPageNumber = section->currentPage;

    if (section->pageCount > 0) {
      const float spineProgress = static_cast<float>(section->currentPage) / section->pageCount;
      stats_.progressPercent = epub.calculateProgress(currentSpineIndex, spineProgress) * 100.0f;
    }

    if (stats_.totalPagesRead > 0) {
      stats_.avgPageTimeMs = stats_.totalReadingTimeMs / stats_.totalPagesRead;
    }

    const uint32_t now = millis();
    if (now - lastSaveTime_ >= kStatsSaveIntervalMs) {
      save(epub);
      lastSaveTime_ = now;
    }
  }

  maybeCommitSession(epub);
}

void EpubReadingStats::addChapterRead() { stats_.totalChaptersRead++; }

std::string EpubReadingStats::chapterTimeLeftString(const Section* section) const {
  if (!section || section->pageCount == 0) {
    return "-";
  }
  if (stats_.avgPageTimeMs < kMinPageDwellMs) {
    return "-";
  }

  const int remainingPages = static_cast<int>(section->pageCount) - section->currentPage - 1;
  if (remainingPages <= 0) {
    return "-";
  }

  const uint32_t seconds = static_cast<uint32_t>(remainingPages) * (stats_.avgPageTimeMs / 1000);
  const uint32_t minutes = seconds / 60;
  const uint32_t hours = minutes / 60;

  char buffer[32];
  if (hours > 0) {
    snprintf(buffer, sizeof(buffer), "%uh %um", hours, minutes % 60);
  } else if (minutes > 0) {
    snprintf(buffer, sizeof(buffer), "%um", minutes);
  } else {
    snprintf(buffer, sizeof(buffer), "%us", seconds);
  }
  return std::string(buffer);
}

std::string EpubReadingStats::bookTimeLeftString() const {
  if (stats_.avgPageTimeMs < kMinPageDwellMs) {
    return "-";
  }
  if (stats_.progressPercent <= 0.0f || stats_.progressPercent >= 100.0f) {
    return "-";
  }

  const float progressFraction = stats_.progressPercent / 100.0f;
  if (progressFraction <= 0.0f) {
    return "-";
  }

  const float estimatedTotalPages = static_cast<float>(stats_.totalPagesRead) / progressFraction;
  const float remainingPages = estimatedTotalPages * (1.0f - progressFraction);

  if (remainingPages <= 0.0f) {
    return "-";
  }

  const uint32_t seconds = static_cast<uint32_t>(remainingPages) * (stats_.avgPageTimeMs / 1000);
  const uint32_t minutes = seconds / 60;
  const uint32_t hours = minutes / 60;

  char buffer[32];
  if (hours > 0) {
    snprintf(buffer, sizeof(buffer), "%uh %um", hours, minutes % 60);
  } else if (minutes > 0) {
    snprintf(buffer, sizeof(buffer), "%um", minutes);
  } else {
    snprintf(buffer, sizeof(buffer), "%us", seconds);
  }
  return std::string(buffer);
}

void EpubReadingStats::save(const Epub& epub) {
  stats_.lastReadTimeMs = millis();
  ::saveBookStats(epub.getCachePath().c_str(), stats_);
  ReadingGoal::save();
}

void EpubReadingStats::display(GfxRenderer& renderer, const Epub& epub) const {
  renderer.clearScreen(0xff);
  BookReadingStats stats;
  if (!loadBookStats(epub.getCachePath().c_str(), stats)) {
    return;
  }

  const int screenW = renderer.getScreenWidth();
  const int screenH = renderer.getScreenHeight();
  const int valueFont = systemFontIdForPointSize(18);
  const int labelFont = systemFontIdForPointSize(10);

  const int statsX = (screenW - 250) / 2;
  const int statsY = (screenH - 300) / 2;
  int currentY = statsY;
  char buffer[32];

  renderer.text.render(systemFontIdForPointSize(18), statsX, statsY - 90, "End of book", true, EpdFontFamily::BOLD);

  const std::string timeStr = formatTime(stats.totalReadingTimeMs);
  renderer.text.render(valueFont, statsX, currentY, timeStr.c_str(), true, EpdFontFamily::BOLD);
  renderer.text.render(labelFont, statsX, currentY + 45, "Reading Time", true);
  currentY += 87;

  snprintf(buffer, sizeof(buffer), "%u", stats.totalPagesRead);
  renderer.text.render(valueFont, statsX, currentY, buffer, true, EpdFontFamily::BOLD);
  renderer.text.render(labelFont, statsX, currentY + 45, "Pages", true);
  currentY += 87;

  snprintf(buffer, sizeof(buffer), "%u", stats.totalChaptersRead);
  renderer.text.render(valueFont, statsX, currentY, buffer, true, EpdFontFamily::BOLD);
  renderer.text.render(labelFont, statsX, currentY + 45, "Chapters", true);
  currentY += 87;

  if (stats.avgPageTimeMs > 0) {
    snprintf(buffer, sizeof(buffer), "%us", stats.avgPageTimeMs / 1000);
  } else {
    snprintf(buffer, sizeof(buffer), "-");
  }
  renderer.text.render(valueFont, statsX, currentY, buffer, true, EpdFontFamily::BOLD);
  renderer.text.render(labelFont, statsX, currentY + 45, "Average / Page", true);

  currentY += 87;
  snprintf(buffer, sizeof(buffer), "%u", stats.sessionCount);
  renderer.text.render(valueFont, statsX, currentY, buffer, true, EpdFontFamily::BOLD);
  renderer.text.render(labelFont, statsX, currentY + 45, "Reading Sessions", true);

  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

std::string EpubReadingStats::formatTime(const uint32_t timeMs) {
  const uint32_t seconds = timeMs / 1000;
  const uint32_t minutes = seconds / 60;
  const uint32_t hours = minutes / 60;

  char buffer[32];
  if (hours > 0) {
    snprintf(buffer, sizeof(buffer), "%uh %um", hours, minutes % 60);
  } else if (minutes > 0) {
    snprintf(buffer, sizeof(buffer), "%um", minutes);
  } else {
    snprintf(buffer, sizeof(buffer), "%us", seconds);
  }
  return std::string(buffer);
}
