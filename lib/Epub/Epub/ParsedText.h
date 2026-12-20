#pragma once

/**
 * @file ParsedText.h
 * @brief Public interface and types for ParsedText.
 */

#include <EpdFontFamily.h>

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "PsramAllocator.h"
#include "blocks/TextBlock.h"

class GfxRenderer;

class ParsedText {
 public:
  static void* operator new(std::size_t size) { return epubPsramObjectAllocate(size); }
  static void operator delete(void* pointer) noexcept { epubPsramObjectFree(pointer); }

 private:
  std::deque<std::string, EpubPsramAllocator<std::string>> words;
  std::deque<EpdFontFamily::Style, EpubPsramAllocator<EpdFontFamily::Style>> wordStyles;
  std::deque<uint8_t, EpubPsramAllocator<uint8_t>> bionicPrefixBytes;
  std::deque<uint8_t, EpubPsramAllocator<uint8_t>> wordSmallCaps;
  std::deque<uint8_t, EpubPsramAllocator<uint8_t>> wordUnderline;
  std::deque<uint8_t, EpubPsramAllocator<uint8_t>> wordVerticalAlign;
  std::deque<int16_t, EpubPsramAllocator<int16_t>> wordXOffset;
  bool hasWordXOffsets_ = false;
  /** True when this token was split only by an inline style boundary and should not get an inter-word gap. */
  std::deque<uint8_t, EpubPsramAllocator<uint8_t>> wordJoinPrevious;
  bool hasJoinedWords_ = false;
  std::deque<std::string, EpubPsramAllocator<std::string>> wordImagePaths;
  std::deque<uint16_t, EpubPsramAllocator<uint16_t>> wordImageW;
  std::deque<uint16_t, EpubPsramAllocator<uint16_t>> wordImageH;
  bool hasInlineImages_ = false;
  std::deque<std::string, EpubPsramAllocator<std::string>> wordFootnoteTargets;
  bool hasFootnoteLinks_ = false;
  /** Widest natural (pre-alignment) line content width seen during layout; used to size CSS border rules. */
  uint16_t maxLineContentWidth_ = 0;
  TextBlock::Style style;
  bool extraParagraphSpacing;
  bool hyphenationEnabled;
  bool bionicReadingEnabled;
  /** True when the first strong character in this paragraph is RTL. */
  bool rtlParagraph_ = false;
  /** Reader "Indent" / book setting: legacy first-line em and em-based CSS indent simulation. */
  bool respectParagraphIndent_ = true;
  /** Word-spacing multiplier (textSpace/100); scales the inter-word space used for layout. */
  float wordSpacingFactor_ = 1.0f;

  int cssTextIndentPx = -1;

  uint16_t leftIndentWidth = 0;
  uint16_t leftIndentLineCount = 0;
  void applyParagraphIndent(const GfxRenderer& renderer, int fontId);
  std::vector<size_t> computeLineBreaks(const GfxRenderer& renderer, int fontId, int pageWidth, int spaceWidth,
                                        std::vector<uint16_t>& wordWidths, std::vector<uint8_t>& joinPrevious,
                                        int dropIndentW, int dropIndentLines);
  std::vector<size_t> computeHyphenatedLineBreaks(const GfxRenderer& renderer, int fontId, int pageWidth,
                                                  int spaceWidth, std::vector<uint16_t>& wordWidths,
                                                  std::vector<uint8_t>& joinPrevious, int dropIndentW,
                                                  int dropIndentLines);
  bool hyphenateWordAtIndex(size_t wordIndex, int availableWidth, const GfxRenderer& renderer, int fontId,
                            std::vector<uint16_t>& wordWidths, std::vector<uint8_t>& joinPrevious,
                            bool allowFallbackBreaks);
  void extractLine(size_t breakIndex, int pageWidth, int spaceWidth, const std::vector<uint16_t>& wordWidths,
                   const std::vector<size_t>& lineBreakIndices, const std::vector<uint8_t>& joinPreviousSnapshot,
                   const std::function<void(TextBlock&&)>& processLine);
  std::vector<uint16_t> calculateWordWidths(const GfxRenderer& renderer, int fontId);

 public:
  explicit ParsedText(const TextBlock::Style style, const bool extraParagraphSpacing, const bool hyphenationEnabled,
                      const bool respectParagraphIndent = true, const bool bionicReadingEnabled = false,
                      const float wordSpacingFactor = 1.0f)
      : style(style),
        extraParagraphSpacing(extraParagraphSpacing),
        hyphenationEnabled(hyphenationEnabled),
        bionicReadingEnabled(bionicReadingEnabled),
        respectParagraphIndent_(respectParagraphIndent),
        wordSpacingFactor_(wordSpacingFactor) {}
  ~ParsedText() = default;

  void addWord(std::string word, EpdFontFamily::Style fontStyle, bool smallCaps = false, bool underline = false,
               bool joinPrevious = false, uint8_t verticalAlign = TextBlock::BASELINE, int16_t xOffset = 0,
               std::string footnoteTarget = "");
  /** Appends an inline image that flows on the line as an atomic word of the given on-screen size. */
  void addImage(std::string cachePath, uint16_t displayW, uint16_t displayH);
  void setStyle(const TextBlock::Style style) { this->style = style; }
  void setRespectParagraphIndent(bool v) { respectParagraphIndent_ = v; }
  void resetParagraphLayoutHints() {
    cssTextIndentPx = -1;
    leftIndentWidth = 0;
    leftIndentLineCount = 0;
  }

  void setLeftIndent(uint16_t width, uint16_t lineCount) {
    leftIndentWidth = width;
    leftIndentLineCount = lineCount;
  }

  /** Called when CSS declares text-indent (including 0); disables legacy first-line em otherwise used for left/justify.
   */
  void setCssTextIndentFromCascade(int resolvedPx) { cssTextIndentPx = (resolvedPx > 0) ? resolvedPx : 0; }

  TextBlock::Style getStyle() const { return style; }
  /** Widest natural line content width observed across all extracted lines of this block. */
  uint16_t maxLineContentWidth() const { return maxLineContentWidth_; }
  size_t size() const { return words.size(); }
  bool isEmpty() const { return words.empty(); }
  void layoutAndExtractLines(const GfxRenderer& renderer, int fontId, uint16_t viewportWidth,
                             const std::function<void(TextBlock&&)>& processLine,
                             bool includeLastLine = true);
};
