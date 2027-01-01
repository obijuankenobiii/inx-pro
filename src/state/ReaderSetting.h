#pragma once

/**
 * @file ReaderSetting.h
 * @brief Public interface for ReaderSetting - persisted reader/book-reading preferences.
 *
 * Split out of SystemSetting so reader preferences (font, layout, status bar, per-button reader
 * actions, XTC reader options, refresh cadence, etc.) persist to their own file
 * (/.system/reader_settings.bin) instead of being interleaved with device-level settings
 * (sleep screen, library browser, Wi-Fi/OPDS, UI theme...) in settings.bin. The enum TYPES these
 * fields are validated against (STATUS_BAR_ITEM, ORIENTATION, PARAGRAPH_ALIGNMENT, REFRESH_FREQUENCY,
 * READER_BUTTON_ACTION, FONT_FAMILY, FONT_SIZE, etc.) stay declared on SystemSetting - BookSetting.h
 * references those extensively as SystemSetting::XXX for per-book override values, and there's no
 * benefit to moving type declarations that carry no persisted state of their own.
 */

#include <cstddef>
#include <cstdint>

#include "state/SystemSetting.h"

class GfxRenderer;

/**
 * @brief Reader/book-reading settings management class
 */
class ReaderSetting {
 private:
  ReaderSetting() = default;
  static ReaderSetting instance;

 public:
  ReaderSetting(const ReaderSetting&) = delete;
  ReaderSetting& operator=(const ReaderSetting&) = delete;

  uint8_t statusBar = 2;

  uint8_t statusBarLeft = SystemSetting::STATUS_ITEM_NONE;
  uint8_t statusBarMiddle = SystemSetting::STATUS_ITEM_PAGE_NUMBERS;
  uint8_t statusBarRight = SystemSetting::STATUS_ITEM_NONE;

  /** Full-width bar - a second, independent bar stacked below the main status bar, spanning
   *  edge-to-edge (ignoring the left/right screen margin the main bar respects). Unlike the main bar
   *  this is NOT a 3-section text bar (that would just duplicate it) - it's a single full-width
   *  loading/progress visualization, so it only ever holds one of the "bar" STATUS_BAR_ITEM values:
   *  NONE, STATUS_ITEM_PROGRESS_BAR, STATUS_ITEM_PROGRESS_BAR_WITH_PERCENT, or STATUS_ITEM_PAGE_BARS
   *  - see StatusBar::kFullBarStyles. Off by default (SystemSetting::STATUS_ITEM_NONE). */
  uint8_t statusBarFullStyle = 0;

  uint8_t extraParagraphSpacing = 1;
  uint8_t textAntiAliasing = 0;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  /** Native Metalio text-AA animation direction. */
  static constexpr uint8_t TEXT_AA_ANIMATION_NONE = 0;
  static constexpr uint8_t TEXT_AA_ANIMATION_TOP_TO_BOTTOM = 1;
  static constexpr uint8_t TEXT_AA_ANIMATION_LEFT_TO_RIGHT = 2;
  uint8_t textAaAnimation = 0;
  static constexpr uint8_t TEXT_AA_ANIMATION_SPEED_SLOW = 0;
  static constexpr uint8_t TEXT_AA_ANIMATION_SPEED_NORMAL = 1;
  static constexpr uint8_t TEXT_AA_ANIMATION_SPEED_FAST = 2;
  uint8_t textAaAnimationSpeed = TEXT_AA_ANIMATION_SPEED_NORMAL;
#endif

  /** Selected /dictionaries/<folder> for EPUB dictionary lookup. Empty = none selected. */
  char dictionaryFolder[64] = "";

  /** Power Button (short-press only, no long-press pair). */
  uint8_t btnPowerShortAction = 6;

  uint8_t orientation = 0;

  uint8_t fontFamily = SystemSetting::LIBRON;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  uint8_t fontSize = SystemSetting::EXTRA_LARGE;
#else
  uint8_t fontSize = SystemSetting::LARGE;
#endif
  uint8_t fontWeight = 10;
  uint8_t lineHeight = 100;
  uint8_t textSpace = 100;
  uint8_t paragraphAlignment = 4;
  /** When set, EPUB/CSS `text-indent` is applied (reader "Indent"; passed to Section as respectCssParagraphIndent). */
  uint8_t paragraphCssIndentEnabled = 1;

  uint8_t refreshFrequency = SystemSetting::REFRESH_OFF;
  uint8_t hyphenationEnabled = 1;
  uint8_t bionicReadingEnabled = 0;
  /** When set, suppress the OceanofPDF.com watermark link/text while laying out EPUB chapters. */
  uint8_t hideWatermark = 0;
  /** Reading-guide overlay style: 0 = off, 1 = Grid (vertical lines at 1/3 and 2/3 of content width, a
   *  speed-reading aid), 2 = Notebook (horizontal ruled lines like notebook paper). */
  uint8_t readingGuideLinesEnabled = 0;

  uint8_t marginTop = 30;
  uint8_t marginLeft = 30;
  uint8_t marginRight = 30;
  uint8_t marginBottom = 30;

  /**
   * @brief Page auto-turn interval in seconds
   * @details Values: 0 = off, increments of 10 up to 180 seconds
   */
  uint8_t pageAutoTurnSeconds = 0;

  /** Global Reader image quality: 0=Low(1-bit), 1=Medium(fast 2-bit grayscale),
   *  2=High(quality 2-bit grayscale with text preserved). */
  uint8_t readerImageGrayscale = SystemSetting::READER_IMAGE_LOW;
  /** When set, image-heavy EPUB pages use a gentler (half) refresh before/after transitions. */
  uint8_t readerSmartRefreshOnImages = 0;

  /** Long-press on prev/next: 0=off, 1=chapter skip (EPUB), 2=skip 5 pages (EPUB). */
  uint8_t longPressChapterSkip = 1;

  /** Bitmask of SystemSetting::READER_BUTTON_ACTION values (bit N = 1u << N) included in the
   *  "Quick Actions" popup opened by a button mapped to BTN_ACTION_QUICK_ACTIONS - see
   *  QuickActionsSettingsActivity (the checklist that edits this) and QuickActionsMenuUi (the popup
   *  that reads it). BTN_ACTION_NONE and BTN_ACTION_QUICK_ACTIONS itself are never set/offered. */
  uint32_t quickActionsMask = 0;

  /** Daily reading goal in minutes; zero disables the goal. */
  uint8_t dailyReadingGoalMinutes = 5;

  /** Short/long actions for the reader's left/right (or Sticky Up/Down) buttons. */
  uint8_t btnLeftAction = SystemSetting::BTN_ACTION_PAGE_PREVIOUS;
  uint8_t btnRightAction = SystemSetting::BTN_ACTION_PAGE_NEXT;
  uint8_t btnLeftLongAction = SystemSetting::BTN_ACTION_CHAPTER_SKIP_PREVIOUS;
  uint8_t btnRightLongAction = SystemSetting::BTN_ACTION_CHAPTER_SKIP_NEXT;
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  /** Metalio bezel AI button action while an EPUB reader is active. */
  uint8_t btnAiAction = SystemSetting::BTN_ACTION_NONE;
  /** Metalio physical BOOT/Confirm side button action while an EPUB reader is active. */
  uint8_t btnSideAction = SystemSetting::BTN_ACTION_NONE;
  /** Independent actions for the physical side Up/Down keys in the EPUB reader. */
  uint8_t btnSideUpAction = SystemSetting::BTN_ACTION_PAGE_PREVIOUS;
  uint8_t btnSideDownAction = SystemSetting::BTN_ACTION_PAGE_NEXT;
  uint8_t hapticPageTurns = 0;
  uint8_t hapticNewChapters = 0;
  uint8_t hapticLookupMode = 0;
#endif

  /** Reader touch page-turn mode: 0 = swipe, 1 = tap. Tap preserves the existing default behavior. */
  static constexpr uint8_t PAGE_TURN_SWIPE = 0;
  static constexpr uint8_t PAGE_TURN_TAP = 1;
  uint8_t pageTurnMode = PAGE_TURN_TAP;

  /** When set, edge swipes in the reader do not adjust the frontlight. */
  uint8_t disableLightControl = 0;

  /** When set, word-selection and annotation/highlight gestures are unavailable in EPUB reader. */
  uint8_t disableHighlight = 0;

  /** When set, touch swiping cannot enter or extend EPUB text highlighting. */
  uint8_t disableSwipeHighlight = 0;

  /** Reader double-tap action. BTN_ACTION_NONE disables the gesture. */
  uint8_t doubleTapAction = SystemSetting::BTN_ACTION_NONE;

  /** Action assigned to each reader tap zone, stored as three full-height vertical zones. */
  static constexpr uint8_t TAP_ZONE_COLUMNS = 3;
  static constexpr uint8_t TAP_ZONE_ROWS = 1;
  static constexpr uint8_t TAP_ZONE_COUNT = TAP_ZONE_COLUMNS * TAP_ZONE_ROWS;
  /** Storage remains 12 entries so settings files written by the previous 3x4 editor stay readable. */
  static constexpr uint8_t TAP_ZONE_STORAGE_COUNT = 12;
  uint8_t tapZoneActions[TAP_ZONE_STORAGE_COUNT] = {
      SystemSetting::BTN_ACTION_PAGE_PREVIOUS, SystemSetting::BTN_ACTION_TABLE_OF_CONTENTS,
      SystemSetting::BTN_ACTION_PAGE_NEXT,     SystemSetting::BTN_ACTION_PAGE_PREVIOUS,
      SystemSetting::BTN_ACTION_PAGE_NEXT,     SystemSetting::BTN_ACTION_PAGE_NEXT,
      SystemSetting::BTN_ACTION_PAGE_PREVIOUS, SystemSetting::BTN_ACTION_PAGE_NEXT,
      SystemSetting::BTN_ACTION_PAGE_NEXT,     SystemSetting::BTN_ACTION_PAGE_PREVIOUS,
      SystemSetting::BTN_ACTION_PAGE_NEXT,     SystemSetting::BTN_ACTION_PAGE_NEXT};
  uint8_t doubleTapZoneActions[TAP_ZONE_STORAGE_COUNT] = {};

  /** Actions assigned to exactly three full-height reader swipe zones. */
  static constexpr uint8_t SWIPE_ZONE_COLUMNS = 3;
  static constexpr uint8_t SWIPE_ZONE_ROWS = 1;
  static constexpr uint8_t SWIPE_ZONE_COUNT = SWIPE_ZONE_COLUMNS * SWIPE_ZONE_ROWS;
  uint8_t swipeUpZoneActions[SWIPE_ZONE_COUNT] = {};
  uint8_t swipeDownZoneActions[SWIPE_ZONE_COUNT] = {};
  uint8_t swipeLeftZoneActions[SWIPE_ZONE_COUNT] = {};
  uint8_t swipeRightZoneActions[SWIPE_ZONE_COUNT] = {};

  /** Default language package for books. Empty means follow the system UI language. */
  char defaultLanguageCode[33] = "";

  ~ReaderSetting() = default;

  /**
   * @brief Gets the singleton instance
   * @return Reference to the ReaderSetting instance
   */
  static ReaderSetting& getInstance() { return instance; }

  /**
   * @brief Saves all reader settings to file
   * @return true if save successful, false otherwise
   */
  bool saveToFile() const;

  /**
   * @brief Loads all reader settings from file
   * @return true if load successful, false otherwise
   */
  bool loadFromFile();

  /**
   * @brief Gets reader font ID based on font family and size
   * @return Font identifier for rendering
   */
  int getReaderFontId() const;

  /**
   * @brief Reader font ID for a given family and size (e.g. settings previews).
   */
  int getReaderFontIdForFamilyAndSize(uint8_t family, uint8_t size) const;

  /**
   * @brief Font ID for reader **settings UI** previews only (built-in; avoids loading SD streaming fonts in menus).
   */
  int getReaderFontIdForSettingsUi(uint8_t familySlot, uint8_t sizeIndex) const;

  /**
   * @brief Gets reader line compression factor based on font and spacing
   * @return Line compression multiplier
   */
  float getReaderLineCompression() const;

  /** Word-spacing multiplier (textSpace/100, 100 = natural inter-word space). */
  float getReaderWordSpacingFactor() const;

  /**
   * @brief Gets screen refresh frequency in pages
   * @return Number of pages between refreshes
   */
  int getRefreshFrequency() const;
};

#define READER_SETTINGS ReaderSetting::getInstance()
