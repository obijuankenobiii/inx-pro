/**
 * @file ChapterHtmlSlimParser.cpp
 * @brief Definitions for ChapterHtmlSlimParser.
 */




#include "ChapterHtmlSlimParser.h"

#include <Arduino.h>
#include <Bitmap.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HardwareSerial.h>
#include <ImageRender.h>
#include <SDCardManager.h>
#include <Utf8.h>
#include <expat.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <exception>
#include <vector>

#if defined(ARDUINO_ARCH_ESP32)
#include <esp_heap_caps.h>
#include <esp_task_wdt.h>
#endif

#include "../../../../src/util/StringUtils.h"
#include "../../../../src/system/EpubPerf.h"
#include "../../../../src/system/FontManager.h"
#include "../../../KOReaderSync/htmlEntities.h"
#include "../Page.h"
#include "JpegToBmpConverter.h"
#include "../ImagePrefetch.h"

const char* HEADER_TAGS[] = {"h1", "h2", "h3", "h4", "h5", "h6"};
constexpr int NUM_HEADER_TAGS = sizeof(HEADER_TAGS) / sizeof(HEADER_TAGS[0]);

constexpr size_t MIN_SIZE_FOR_POPUP = 30 * 1024;


constexpr size_t STREAMING_TEXTBLOCK_WORD_LIMIT = 256;
constexpr size_t MAX_TABLE_ROWS = 512;
constexpr size_t MAX_TABLE_CELL_BYTES = 16 * 1024;
constexpr size_t MAX_TABLE_TEXT_BYTES = 256 * 1024;

#if defined(ARDUINO_ARCH_ESP32)
void* expatPsramMalloc(const size_t size) {
  const size_t request = std::max<size_t>(1, size);
  return heap_caps_malloc(request, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void* expatPsramRealloc(void* memory, const size_t size) {
  const size_t request = std::max<size_t>(1, size);
  return heap_caps_realloc(memory, request, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void expatPsramFree(void* memory) { heap_caps_free(memory); }

XML_Memory_Handling_Suite kExpatMemorySuite = {
    expatPsramMalloc,
    expatPsramRealloc,
    expatPsramFree,
};
#endif

namespace {

class ExpatStreamSink final : public Print {
 public:
  explicit ExpatStreamSink(ChapterHtmlSlimParser& parser) : parser_(parser) {}

  size_t write(const uint8_t* data, const size_t size) override {
    if (!ok_ || !data || size == 0) return size == 0 ? 0 : 0;
    if (!parser_.feedParse(data, size)) return 0;
    bytes_ += size;
    return size;
  }

  size_t write(const uint8_t value) override { return write(&value, 1); }

  bool finish() { return ok_ && parser_.finishParse(); }
  size_t bytes() const { return bytes_; }

 private:
  ChapterHtmlSlimParser& parser_;
  bool ok_ = true;
  size_t bytes_ = 0;
};

bool hasJpegExt(const std::string& path) {
  return StringUtils::checkFileExtension(path, ".jpg") || StringUtils::checkFileExtension(path, ".jpeg");
}

bool hasPngExt(const std::string& path) { return StringUtils::checkFileExtension(path, ".png"); }

bool hasBmpExt(const std::string& path) { return StringUtils::checkFileExtension(path, ".bmp"); }

uint8_t imageFormat(const std::string& path) {
  if (hasJpegExt(path)) return 1;
  if (hasPngExt(path)) return 2;
  if (hasBmpExt(path)) return 3;
  return 4;
}

template <typename StringVector>
void addSortedUnique(StringVector& values, std::string value) {
  if (value.empty()) {
    return;
  }
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  const auto it = std::lower_bound(values.begin(), values.end(), value);
  if (it == values.end() || *it != value) {
    values.insert(it, std::move(value));
  }
}

void collectCssUsage(CssParser::UsageFilter& filter, const std::string& tagLower, const std::string& classAttr,
                     const std::string& idAttr) {
  addSortedUnique(filter.tags, tagLower);
  addSortedUnique(filter.tags, "body");
  addSortedUnique(filter.tags, "html");
  addSortedUnique(filter.tags, "img");
  addSortedUnique(filter.tags, "figure");
  addSortedUnique(filter.tags, "figcaption");
  addSortedUnique(filter.tags, "table");
  addSortedUnique(filter.tags, "td");
  addSortedUnique(filter.tags, "th");
  addSortedUnique(filter.tags, "hr");
  addSortedUnique(filter.ids, idAttr);

  size_t i = 0;
  while (i < classAttr.size()) {
    while (i < classAttr.size() && std::isspace(static_cast<unsigned char>(classAttr[i])) != 0) {
      ++i;
    }
    const size_t start = i;
    while (i < classAttr.size() && std::isspace(static_cast<unsigned char>(classAttr[i])) == 0) {
      ++i;
    }
    if (start < i) {
      addSortedUnique(filter.classes, classAttr.substr(start, i - start));
    }
  }
}

bool containsAsciiInsensitive(const std::string& haystack, const char* needle) {
  if (needle == nullptr || *needle == '\0') {
    return true;
  }
  const size_t needleLen = std::strlen(needle);
  if (haystack.size() < needleLen) {
    return false;
  }
  for (size_t i = 0; i + needleLen <= haystack.size(); ++i) {
    size_t j = 0;
    while (j < needleLen) {
      const unsigned char hc = static_cast<unsigned char>(haystack[i + j]);
      const unsigned char nc = static_cast<unsigned char>(needle[j]);
      if (std::tolower(hc) != std::tolower(nc)) {
        break;
      }
      ++j;
    }
    if (j == needleLen) {
      return true;
    }
  }
  return false;
}

bool equalsAsciiInsensitive(const char* lhs, const char* rhs) {
  if (lhs == nullptr || rhs == nullptr) {
    return lhs == rhs;
  }
  while (*lhs != '\0' && *rhs != '\0') {
    const unsigned char l = static_cast<unsigned char>(*lhs);
    const unsigned char r = static_cast<unsigned char>(*rhs);
    if (std::tolower(l) != std::tolower(r)) {
      return false;
    }
    ++lhs;
    ++rhs;
  }
  return *lhs == '\0' && *rhs == '\0';
}

bool startsWithAsciiInsensitive(const std::string& value, const char* prefix) {
  if (prefix == nullptr) {
    return true;
  }
  const size_t n = std::strlen(prefix);
  if (value.size() < n) {
    return false;
  }
  for (size_t i = 0; i < n; ++i) {
    const unsigned char v = static_cast<unsigned char>(value[i]);
    const unsigned char p = static_cast<unsigned char>(prefix[i]);
    if (std::tolower(v) != std::tolower(p)) {
      return false;
    }
  }
  return true;
}

bool hasClassToken(const std::string& classAttr, const char* token) {
  size_t i = 0;
  while (i < classAttr.size()) {
    while (i < classAttr.size() && std::isspace(static_cast<unsigned char>(classAttr[i])) != 0) {
      ++i;
    }
    const size_t start = i;
    while (i < classAttr.size() && std::isspace(static_cast<unsigned char>(classAttr[i])) == 0) {
      ++i;
    }
    if (start < i && equalsAsciiInsensitive(classAttr.substr(start, i - start).c_str(), token)) {
      return true;
    }
  }
  return false;
}

bool hasExactClassToken(const std::string& classAttr, const char* token) {
  if (token == nullptr || *token == '\0') {
    return false;
  }
  size_t start = 0;
  while (start < classAttr.size()) {
    while (start < classAttr.size() && std::isspace(static_cast<unsigned char>(classAttr[start])) != 0) {
      ++start;
    }
    size_t end = start;
    while (end < classAttr.size() && std::isspace(static_cast<unsigned char>(classAttr[end])) == 0) {
      ++end;
    }
    if (end > start && classAttr.compare(start, end - start, token) == 0) {
      return true;
    }
    start = end;
  }
  return false;
}

bool hasClassTokenPrefix(const std::string& classAttr, const char* prefix) {
  size_t i = 0;
  while (i < classAttr.size()) {
    while (i < classAttr.size() && std::isspace(static_cast<unsigned char>(classAttr[i])) != 0) {
      ++i;
    }
    const size_t start = i;
    while (i < classAttr.size() && std::isspace(static_cast<unsigned char>(classAttr[i])) == 0) {
      ++i;
    }
    if (start < i && startsWithAsciiInsensitive(classAttr.substr(start, i - start), prefix)) {
      return true;
    }
  }
  return false;
}

bool classAttrsShareToken(const std::string& a, const std::string& b) {
  size_t i = 0;
  while (i < a.size()) {
    while (i < a.size() && std::isspace(static_cast<unsigned char>(a[i])) != 0) {
      ++i;
    }
    const size_t start = i;
    while (i < a.size() && std::isspace(static_cast<unsigned char>(a[i])) == 0) {
      ++i;
    }
    if (start >= i) {
      continue;
    }
    const std::string token = a.substr(start, i - start);
    size_t j = 0;
    while (j < b.size()) {
      while (j < b.size() && std::isspace(static_cast<unsigned char>(b[j])) != 0) {
        ++j;
      }
      const size_t bStart = j;
      while (j < b.size() && std::isspace(static_cast<unsigned char>(b[j])) == 0) {
        ++j;
      }
      if (bStart < j && equalsAsciiInsensitive(b.substr(bStart, j - bStart).c_str(), token.c_str())) {
        return true;
      }
    }
  }
  return false;
}

bool isAsciiLower(const uint32_t cp) { return cp >= 'a' && cp <= 'z'; }

bool isAsciiAlpha(const uint32_t cp) { return (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z'); }

uint32_t toAsciiUpper(const uint32_t cp) { return isAsciiLower(cp) ? (cp - ('a' - 'A')) : cp; }

void appendUtf8Codepoint(std::string& out, const uint32_t cp) {
  if (cp <= 0x7F) {
    out.push_back(static_cast<char>(cp));
  } else if (cp <= 0x7FF) {
    out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp <= 0xFFFF) {
    out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

int utf8CodepointByteLength(const unsigned char lead) {
  if ((lead & 0x80) == 0x00) return 1;
  if ((lead & 0xE0) == 0xC0) return 2;
  if ((lead & 0xF0) == 0xE0) return 3;
  if ((lead & 0xF8) == 0xF0) return 4;
  return 1;
}

bool endsWithCompleteUtf8Codepoint(const char* s, int byteLen) {
  if (s == nullptr || byteLen <= 0) {
    return false;
  }
  int start = byteLen - 1;
  while (start > 0 && (static_cast<unsigned char>(s[start]) & 0xC0) == 0x80) {
    --start;
  }
  const int expected = utf8CodepointByteLength(static_cast<unsigned char>(s[start]));
  return (byteLen - start) >= expected;
}

bool hasDropCapHint(const std::string& classAttr, const std::string& idAttr, const std::string& styleAttr) {




  const bool explicitClass = hasExactClassToken(classAttr, "drop") ||
                             hasClassTokenPrefix(classAttr, "dropcap") ||
                             hasClassTokenPrefix(classAttr, "drop-cap") ||
                             hasClassTokenPrefix(classAttr, "initial-letter");
  const std::string loweredId = [&idAttr]() {
    std::string value = idAttr;
    std::transform(value.begin(), value.end(), value.begin(),
                   [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
  }();
  const bool explicitId = startsWithAsciiInsensitive(loweredId, "dropcap") ||
                          startsWithAsciiInsensitive(loweredId, "drop-cap") ||
                          startsWithAsciiInsensitive(loweredId, "initial-letter");
  return explicitClass || explicitId || containsAsciiInsensitive(styleAttr, "initial-letter");
}

bool hasExplicitSmallCapsHint(const char* tagName, const std::string& classAttr, const std::string& idAttr,
                              const std::string& styleAttr) {
  if (tagName == nullptr || std::strcmp(tagName, "span") != 0) {
    return false;
  }
  return containsAsciiInsensitive(classAttr, "small") || containsAsciiInsensitive(idAttr, "small") ||
         containsAsciiInsensitive(classAttr, "small_caps") || containsAsciiInsensitive(idAttr, "small_caps") ||
         containsAsciiInsensitive(classAttr, "smallcaps") || containsAsciiInsensitive(classAttr, "small-caps") ||
         containsAsciiInsensitive(idAttr, "smallcaps") || containsAsciiInsensitive(idAttr, "small-caps") ||
         containsAsciiInsensitive(styleAttr, "small-caps");
}

uint8_t detectDropCapLineCount(const std::string& classAttr, const std::string& idAttr, const std::string& styleAttr) {
  auto parseSource = [](const std::string& src) -> uint8_t {
    for (size_t i = 0; i < src.size(); ++i) {
      if (std::isdigit(static_cast<unsigned char>(src[i])) == 0) {
        continue;
      }
      size_t j = i;
      while (j < src.size() && std::isdigit(static_cast<unsigned char>(src[j])) != 0) {
        ++j;
      }
      if (j < src.size() && containsAsciiInsensitive(src.substr(j), "line")) {
        const int value = std::atoi(src.substr(i, j - i).c_str());
        if (value >= 1 && value <= 9) {
          return static_cast<uint8_t>(value);
        }
      }
      if (i >= 4 && containsAsciiInsensitive(src.substr(i - 4, 4), "line")) {
        const int value = std::atoi(src.substr(i, j - i).c_str());
        if (value >= 1 && value <= 9) {
          return static_cast<uint8_t>(value);
        }
      }
    }
    return 0;
  };

  uint8_t v = parseSource(classAttr);
  if (v != 0) return v;
  v = parseSource(idAttr);
  if (v != 0) return v;
  v = parseSource(styleAttr);
  if (v != 0) return v;
  return 3;
}

int countUtf8Codepoints(const char* s, int byteLen) {
  const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
  const unsigned char* const end = p + static_cast<size_t>(byteLen);
  int n = 0;
  while (p < end) {
    utf8NextCodepoint(&p);
    ++n;
  }
  return n;
}

bool isLeadingDropCapPunctuation(const uint32_t cp) {
  switch (cp) {
    case '"':
    case '\'':
    case '(':
    case '[':
    case '{':
    case 0x00AB:
    case 0x00BB:
    case 0x2018:
    case 0x2019:
    case 0x201A:
    case 0x201B:
    case 0x201C:
    case 0x201D:
    case 0x201E:
    case 0x201F:
      return true;
    default:
      return false;
  }
}

int desiredDropCapCodepoints(const char* s, int byteLen, const bool consumeWholeContainer) {
  if (consumeWholeContainer) {
    return countUtf8Codepoints(s, byteLen);
  }
  const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
  const unsigned char* const end = p + static_cast<size_t>(byteLen);
  if (p >= end) {
    return 1;
  }
  const uint32_t first = utf8NextCodepoint(&p);
  return isLeadingDropCapPunctuation(first) ? 2 : 1;
}

std::string uppercaseSingleLetterDropCap(const char* s, const int byteLen) {
  std::string out;
  out.reserve(static_cast<size_t>(byteLen));
  const unsigned char* p = reinterpret_cast<const unsigned char*>(s);
  const unsigned char* const end = p + static_cast<size_t>(byteLen);
  int alphaCount = 0;
  while (p < end) {
    const uint32_t cp = utf8NextCodepoint(&p);
    if (isAsciiAlpha(cp)) {
      ++alphaCount;
    }
  }

  p = reinterpret_cast<const unsigned char*>(s);
  while (p < end) {
    const uint32_t cp = utf8NextCodepoint(&p);
    appendUtf8Codepoint(out, alphaCount == 1 ? toAsciiUpper(cp) : cp);
  }
  return out;
}

std::string trimAsciiWhitespace(std::string value) {
  const auto first = std::find_if(value.begin(), value.end(),
                                  [](unsigned char c) { return std::isspace(c) == 0; });
  const auto last = std::find_if(value.rbegin(), value.rend(),
                                 [](unsigned char c) { return std::isspace(c) == 0; })
                        .base();
  if (first >= last) {
    return {};
  }
  return std::string(first, last);
}

bool isSceneBreakMarker(const std::string& text, std::string* markerText) {
  const std::string trimmed = trimAsciiWhitespace(text);
  if (trimmed.empty()) {
    return false;
  }

  int markerCount = 0;
  const unsigned char* p = reinterpret_cast<const unsigned char*>(trimmed.c_str());
  const unsigned char* const end = p + trimmed.size();
  while (p < end) {
    const uint32_t cp = utf8NextCodepoint(&p);
    if (cp == '.' || cp == '*' || cp == 0x2022) {
      ++markerCount;
      continue;
    }
    if (cp == ' ' || cp == '\t') {
      continue;
    }
    return false;
  }

  if (markerCount == 0 || markerCount > 6) {
    return false;
  }
  if (markerText) *markerText = trimmed;
  return true;
}

}

const char* BLOCK_TAGS[] = {"p", "li", "ol", "ul", "div", "section", "nav", "br", "blockquote", "figure",
                            "figcaption", "tr", "table"};
constexpr int NUM_BLOCK_TAGS = sizeof(BLOCK_TAGS) / sizeof(BLOCK_TAGS[0]);

const char* BOLD_TAGS[] = {"b", "strong"};
constexpr int NUM_BOLD_TAGS = sizeof(BOLD_TAGS) / sizeof(BOLD_TAGS[0]);

const char* ITALIC_TAGS[] = {"i", "em"};
constexpr int NUM_ITALIC_TAGS = sizeof(ITALIC_TAGS) / sizeof(ITALIC_TAGS[0]);

const char* IMAGE_TAGS[] = {"img"};
constexpr int NUM_IMAGE_TAGS = sizeof(IMAGE_TAGS) / sizeof(IMAGE_TAGS[0]);

const char* SKIP_TAGS[] = {"head"};
constexpr int NUM_SKIP_TAGS = sizeof(SKIP_TAGS) / sizeof(SKIP_TAGS[0]);

/**
 * Determines if a character is whitespace.
 *
 * @param c The character to check
 * @return true if the character is space, carriage return, newline, or tab
 */
bool isWhitespace(const char c) { return c == ' ' || c == '\r' || c == '\n' || c == '\t'; }
int utf8WhitespaceLength(const XML_Char* text, const int index, const int length) {
  if (index < 0 || index >= length) return 0;
  const unsigned char c0 = static_cast<unsigned char>(text[index]);
  if (isWhitespace(text[index])) return 1;
  if (c0 == 0xC2 && index + 1 < length && static_cast<unsigned char>(text[index + 1]) == 0xA0) return 2;

  if (c0 == 0xE2 && index + 2 < length && static_cast<unsigned char>(text[index + 1]) == 0x80 &&
      (static_cast<unsigned char>(text[index + 2]) == 0xAF ||
       static_cast<unsigned char>(text[index + 2]) == 0x89)) {
    return 3;
  }
  return 0;
}

/**
 * Checks if a tag name matches any tag in a list of possible tags.
 *
 * @param tag_name The tag name to check
 * @param possible_tags Array of possible tag names
 * @param possible_tag_count Number of tags in the array
 * @return true if the tag name matches any tag in the list
 */
bool matches(const char* tag_name, const char* possible_tags[], const int possible_tag_count) {
  for (int i = 0; i < possible_tag_count; i++) {
    if (strcmp(tag_name, possible_tags[i]) == 0) return true;
  }
  return false;
}

std::string trimAsciiWs(const std::string& in) {
  size_t start = 0;
  while (start < in.size() && std::isspace(static_cast<unsigned char>(in[start]))) {
    ++start;
  }
  size_t end = in.size();
  while (end > start && std::isspace(static_cast<unsigned char>(in[end - 1]))) {
    --end;
  }
  return in.substr(start, end - start);
}

void extractSelectorAttributes(const XML_Char* name, const XML_Char** atts, std::string& tagLower,
                               std::string& classAttr, std::string& idAttr, std::string& styleAttr) {
  tagLower.clear();
  classAttr.clear();
  idAttr.clear();
  styleAttr.clear();
  if (name != nullptr) {
    for (const XML_Char* p = name; *p; ++p) {
      tagLower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
    }
  }
  if (atts != nullptr) {
    for (int i = 0; atts[i]; i += 2) {
      if (strcmp(atts[i], "class") == 0) {
        classAttr = atts[i + 1];
      } else if (strcmp(atts[i], "id") == 0) {
        idAttr = atts[i + 1];
      } else if (strcmp(atts[i], "style") == 0) {
        styleAttr = atts[i + 1];
      }
    }
  }
}

bool hasAmazonRemovedFallbackAttr(const XML_Char** atts) {
  if (atts == nullptr) {
    return false;
  }
  for (int i = 0; atts[i]; i += 2) {
    if (equalsAsciiInsensitive(atts[i], "data-AmznRemoved-M8")) {
      return true;
    }
  }
  return false;
}

bool isKnownHiddenFallbackImageClass(const std::string& classAttr) {
  return hasClassToken(classAttr, "imagefix") || hasClassToken(classAttr, "imagefix-arabic") ||
         hasClassTokenPrefix(classAttr, "imagefix-greek") || hasClassTokenPrefix(classAttr, "imagefix-japanese");
}

/**
 * Loads all CSS rules from the EPUB cache using CssParser
 */
void ChapterHtmlSlimParser::resetStructuralStateForParsePass() {
  depth = 0;
  skipUntilDepth = INT_MAX;
  watermarkUntilDepth_ = INT_MAX;
  boldUntilDepth = INT_MAX;
  italicUntilDepth = INT_MAX;
  underlineUntilDepth = INT_MAX;
  superscriptUntilDepth = INT_MAX;
  subscriptUntilDepth = INT_MAX;
  footnoteLinkUntilDepth = INT_MAX;
  currentFootnoteTarget.clear();
  listNoIndentDepths_.clear();
  inHeader = false;
  currentDecorativeDivider_ = false;
  inDropCap = false;
  dropCapDepth = INT_MAX;
  dropCapConsumeWholeContainer = false;
  dropCapLineCount = 3;
  partWordBufferIndex = 0;
  nextWordJoinsPrevious = false;
  whitespaceSinceLastWord = true;
  currentTextBlock.reset();
  currentPage.reset();
  currentPageNextY = 0;
  dropCapPageStartMarginPx_ = 0;
  currentTextBlockContentX = 0;
  currentTextBlockContentWidth = std::max(1, static_cast<int>(viewportWidth));
  cssAlignmentStack.clear();
  cssAlignmentExplicitStack.clear();
  cssAlignmentDepths.clear();
  cssDisplayBlockDepths.clear();
  ulBulletVisibleStack.clear();
  ulBulletVisibleDepths.clear();
  pendingListMarker_ = false;
  cssFontStyleStack.clear();
  smallCapsStack.clear();
  smallCapsDepths.clear();
  inlineXOffsetStack.clear();
  currentInlineXOffsetPx = 0;
  cssHorizontalInsetStack.clear();
  cssBorderBoxStack.clear();
  currentCssInsetLeftPx = 0;
  currentCssInsetRightPx = 0;
  currentBlockBottomSpacingPx = 0;
  currentBlockSpacingFromCss = false;
  currentBlockMarginBottomPx = 0;
  currentBlockPaddingTopPx = 0;
  currentBlockPaddingBottomPx = 0;
  currentBlockBorderTopPx = 0;
  currentBlockBorderBottomPx = 0;
  currentBlockBorderLeftPx = 0;
  currentBlockBorderRightPx = 0;
  currentBlockBorderTopStyle = 0;
  currentBlockBorderBottomStyle = 0;
  currentBlockBorderLeftStyle = 0;
  currentBlockBorderRightStyle = 0;
  currentBlockUsesBorderBox = false;
  currentBlockShrinkBorderBoxToContent = false;
  currentBlockHorizontalChromePx = 0;
  currentBlockBorderBoxX = 0;
  currentBlockBorderBoxY = 0;
  currentBlockBorderBoxW = 0;
  pendingTopBorderElem_ = nullptr;
  pendingBorderBoxElem_ = nullptr;
  inTable_ = false;
  tableShowBorders_ = false;
  tableDepth_ = INT_MAX;
  tableRowDepth_ = INT_MAX;
  tableCellDepth_ = INT_MAX;
  tableLastWasSpace_ = true;
  tableRows_.clear();
  currentTableRow_.clear();
  currentTableCell_.reset();
  tableTextBytes_ = 0;
  tableCaptureTruncated_ = false;
}

bool ChapterHtmlSlimParser::parseHtmlThroughExpat(const bool callProgressPopup) {
  if (!parseActive_) {
    INX_SERIAL.printf("[%lu] [SCT] parseHtmlThroughExpat called without active parser chapter=%s\n", millis(),
                      internalPath.c_str());
    return false;
  }

  size_t fileSize = 0;
  const std::string chapterHref = internalPath.empty() ? std::string(filepath.c_str()) : internalPath;
  if (!epub.getItemSize(chapterHref, &fileSize)) {
    INX_SERIAL.printf("[%lu] [SCT] Failed to get chapter ZIP entry size path=%s internal=%s\n", millis(), filepath.c_str(),
                  internalPath.c_str());
    cancelParse();
    return false;
  }
  if (callProgressPopup && popupFn && fileSize >= MIN_SIZE_FOR_POPUP) {
    popupFn();
  }

  ExpatStreamSink sink(*this);
  const bool streamOk = epub.readItemContentsToStream(chapterHref, sink, 16 * 1024);
  const bool parseOk = streamOk && sink.finish();
  if (!parseOk) {
    INX_SERIAL.printf(
        "[%lu] [SCT] parseHtmlThroughExpat failed pass=layout xml=%d line=%lu col=%lu byte=%ld size=%lu "
        "chapter=%s internal=%s\n",
        millis(), static_cast<int>(parseXmlError_), static_cast<unsigned long>(parseXmlLine_),
        static_cast<unsigned long>(parseXmlColumn_), static_cast<long>(parseXmlByte_),
        static_cast<unsigned long>(fileSize), filepath.c_str(), internalPath.c_str());
    cancelParse();
  }
  return parseOk;
}

void ChapterHtmlSlimParser::loadCssRules() {
  if (cssLoaded) return;

  sharedCssParser = epub.getParsedCssParser();
  CssParser::UsageFilter emptyUsage;
  cssUsageFilter_.tags.swap(emptyUsage.tags);
  cssUsageFilter_.classes.swap(emptyUsage.classes);
  cssUsageFilter_.ids.swap(emptyUsage.ids);
  if (sharedCssParser) {
  } else {
    cssParser_.clear();
  }
  cssLoaded = true;
}

/**
 * Processes an img element with CSS class support
 */
void ChapterHtmlSlimParser::processImageElement(const char** atts) {
  if (hasAmazonRemovedFallbackAttr(atts)) {
    return;
  }

  std::string src = "";
  std::string classAttr = "";
  std::string styleAttr = "";
  std::string idAttr = "";
  int explicitWidth = 0;
  int explicitHeight = 0;

  if (atts != nullptr) {
    for (int i = 0; atts[i]; i += 2) {
      std::string attrName = atts[i];
      std::string attrValue = atts[i + 1];

      if (attrName == "src" || attrName == "href" || attrName == "xlink:href") {
        src = attrValue;
      } else if (attrName == "class") {
        classAttr = attrValue;
      } else if (attrName == "style") {
        styleAttr = attrValue;
      } else if (attrName == "id") {
        idAttr = attrValue;
      } else if (attrName == "width") {
        explicitWidth = css().parseCssLength(attrValue, viewportWidth, viewportHeight, true);
      } else if (attrName == "height") {
        explicitHeight = css().parseCssLength(attrValue, viewportWidth, viewportHeight, false);
      }
    }
  }

  if (src.empty()) {
    return;
  }
  if (isKnownHiddenFallbackImageClass(classAttr)) {
    return;
  }

  loadCssRules();
  if (css().isDisplayNone("img", classAttr, idAttr, styleAttr)) {
    return;
  }

  int imgWidth = explicitWidth;
  int imgHeight = explicitHeight;

  bool widthIsPercentage = false;
  bool heightIsPercentage = false;
  const bool applyCssTextLayout = shouldApplyCssTextLayout("img");

  const int availableImgWidth =
      std::max(1, static_cast<int>(viewportWidth) - std::max(0, currentCssInsetLeftPx) - std::max(0, currentCssInsetRightPx));

  if (imgWidth == 0 || imgHeight == 0) {
    if (!styleAttr.empty()) {
      size_t widthPos = styleAttr.find("width:");
      if (widthPos != std::string::npos) {
        size_t percentPos = styleAttr.find("%", widthPos);
        if (percentPos != std::string::npos) {
          widthIsPercentage = true;
        }
      }

      size_t heightPos = styleAttr.find("height:");
      if (heightPos != std::string::npos) {
        size_t percentPos = styleAttr.find("%", heightPos);
        if (percentPos != std::string::npos) {
          heightIsPercentage = true;
        }
      }
    }

    if (imgWidth == 0) {
      int cssWidth = css().getWidth(classAttr, idAttr, styleAttr, availableImgWidth, viewportHeight, "img");

      if (cssWidth == 0 && !widthIsPercentage) {
        imgWidth = cssWidth;
      } else if (cssWidth > 0) {
        imgWidth = cssWidth;
      }
    }

    if (imgHeight == 0) {
      int cssHeight = css().getHeight(classAttr, idAttr, styleAttr, viewportWidth, viewportHeight, "img");
      if (cssHeight == 0 && !heightIsPercentage) {
        imgHeight = cssHeight;
      } else if (cssHeight > 0) {
        imgHeight = cssHeight;
      }
    }
  }

  std::string base = internalPath.empty() ? std::string(filepath.c_str()) : internalPath;
  std::string fullInternalPath = FsHelpers::resolveRelativePath(base, src);
  std::string cacheImgPath = epub.getCacheImgPath(fullInternalPath);
  EPUB_PERF_LOG("[%lu] [CHAPTER-IMG] source=%s resolved=%s cache=%s explicit=%dx%d\n", millis(), src.c_str(),
                fullInternalPath.c_str(), cacheImgPath.c_str(), explicitWidth, explicitHeight);

  const int cssMaxW = css().getMaxWidth(classAttr, idAttr, styleAttr, availableImgWidth, viewportHeight, "img");
  const int cssMinW = css().getMinWidth(classAttr, idAttr, styleAttr, availableImgWidth, viewportHeight, "img");
  const int cssMaxH = css().getMaxHeight(classAttr, idAttr, styleAttr, viewportWidth, viewportHeight, "img");
  const int cssMinH = css().getMinHeight(classAttr, idAttr, styleAttr, viewportWidth, viewportHeight, "img");

  int actualW = 0, actualH = 0;
  const uint8_t format = imageFormat(cacheImgPath);
  bool imageAvailable = imgWidth > 0 && imgHeight > 0;
  const bool shouldProbeHighQualityGeometry = imgWidth > 100 && imgHeight > 100 &&
                                              !StringUtils::checkFileExtension(cacheImgPath, ".png");
  bool needsHighQualityGeometry = shouldProbeHighQualityGeometry;


  bool hasIntrinsicDimensions = false;
  if (!imageAvailable || needsHighQualityGeometry) {
    hasIntrinsicDimensions =
        epub.getImageMetadata(cacheImgPath, &actualW, &actualH, format) && actualW > 0 && actualH > 0;
    if (!hasIntrinsicDimensions) {
      actualW = 0;
      actualH = 0;
      {
        EpubImagePrefetch::IoLock ioLock;
        if (SdMan.exists(cacheImgPath.c_str())) {
          hasIntrinsicDimensions = getImageDimensions(cacheImgPath, &actualW, &actualH);
        }
      }
      if (!hasIntrinsicDimensions && epub.probeImageDimensions(fullInternalPath, &actualW, &actualH)) {
        epub.setImageMetadata(cacheImgPath, actualW, actualH, format, true);
        hasIntrinsicDimensions = true;
      }
    }
  }

  auto completeImageDimensions = [&]() {
    if (actualW <= 0 || actualH <= 0) return;
    if (imgWidth == 0 && cssMaxW > 0) {
      imgWidth = std::min(actualW, cssMaxW);
    }
    if (imgHeight == 0 && cssMaxH > 0) {
      imgHeight = std::min(actualH, cssMaxH);
    }

    if (imgWidth > 0 && imgHeight == 0) {
      imgHeight = std::max(1, (actualH * imgWidth) / std::max(1, actualW));
    } else if (imgHeight > 0 && imgWidth == 0) {
      imgWidth = std::max(1, (actualW * imgHeight) / std::max(1, actualH));
    } else if (imgWidth == 0 && imgHeight == 0) {
      imgWidth = actualW;
      imgHeight = actualH;
    }
  };

  const bool hasAuthoredWidth = imgWidth > 0;
  const bool hasAuthoredHeight = imgHeight > 0;
  completeImageDimensions();
  imageAvailable = imgWidth > 0 && imgHeight > 0;
  if (!imageAvailable && ensureImageCached(fullInternalPath, cacheImgPath, &actualW, &actualH)) {
    hasIntrinsicDimensions = actualW > 0 && actualH > 0;
    completeImageDimensions();
    imageAvailable = imgWidth > 0 && imgHeight > 0;
  }

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Metalio has a larger page raster than the other targets.  A cache created
  // at a smaller device's image limit can still have valid dimensions, but
  // those dimensions are not the EPUB image's intrinsic geometry.  Recover the
  // source geometry before the final fit so the image is not laid out small or
  // with the wrong aspect ratio on Metalio.  The existing non-Metalio cache
  // behavior is intentionally unchanged.
  if (actualW > 0 && actualH > 0) {
    int sourceW = 0;
    int sourceH = 0;
    if (epub.probeImageDimensions(fullInternalPath, &sourceW, &sourceH) && sourceW > actualW && sourceH > actualH) {
      actualW = sourceW;
      actualH = sourceH;
      hasIntrinsicDimensions = true;
      if (!hasAuthoredWidth && !hasAuthoredHeight) {
        imgWidth = actualW;
        imgHeight = actualH;
      } else if (hasAuthoredWidth && !hasAuthoredHeight) {
        imgHeight = std::max(1, static_cast<int>((static_cast<int64_t>(actualH) * imgWidth) /
                                                  std::max(1, actualW)));
      } else if (!hasAuthoredWidth && hasAuthoredHeight) {
        imgWidth = std::max(1, static_cast<int>((static_cast<int64_t>(actualW) * imgHeight) /
                                                 std::max(1, actualH)));
      }
      EPUB_PERF_LOG("[%lu] [CHAPTER-IMG] Metalio restored source geometry cache=%dx%d source=%dx%d\n", millis(),
                    actualW, actualH, sourceW, sourceH);
    }
  }
#endif

  needsHighQualityGeometry = imgWidth > 100 && imgHeight > 100 &&
                             !StringUtils::checkFileExtension(cacheImgPath, ".png");
  if (imageAvailable && needsHighQualityGeometry && !hasIntrinsicDimensions &&
      ensureImageCached(fullInternalPath, cacheImgPath, &actualW, &actualH)) {
    hasIntrinsicDimensions = actualW > 0 && actualH > 0;
  }

  if (imageAvailable) {
    if (cssMaxW > 0 && imgWidth > cssMaxW) {
      imgHeight = (imgHeight * cssMaxW) / std::max(1, imgWidth);
      imgWidth = cssMaxW;
    }

    if (cssMaxH > 0 && imgHeight > cssMaxH) {
      imgWidth = (imgWidth * cssMaxH) / std::max(1, imgHeight);
      imgHeight = cssMaxH;
    }
    if (cssMinW > 0 && imgWidth < cssMinW) {
      imgHeight = (imgHeight * cssMinW) / std::max(1, imgWidth);
      imgWidth = cssMinW;
    }
    if (cssMinH > 0 && imgHeight < cssMinH) {
      imgWidth = (imgWidth * cssMinH) / std::max(1, imgHeight);
      imgHeight = cssMinH;
    }

    if (imgWidth > availableImgWidth) {
      imgHeight = (imgHeight * availableImgWidth) / imgWidth;
      imgWidth = availableImgWidth;
    }

    if (imgHeight > viewportHeight) {
      imgWidth = (imgWidth * viewportHeight) / imgHeight;
      imgHeight = viewportHeight;
    }




    if (needsHighQualityGeometry && hasIntrinsicDimensions && imgWidth > 0 && imgHeight > 0) {
      const float fitScale = std::min(static_cast<float>(imgWidth) / actualW,
                                      static_cast<float>(imgHeight) / actualH);
      const int fittedWidth = std::max(1, static_cast<int>(std::lround(actualW * fitScale)));
      const int fittedHeight = std::max(1, static_cast<int>(std::lround(actualH * fitScale)));
      imgWidth = fittedWidth;
      imgHeight = fittedHeight;
    }

    if (imgWidth < 1) imgWidth = 1;
    if (imgHeight < 1) imgHeight = 1;

    const int activeFontId = inHeader ? headerFontId : fontId;
    const int lineH = std::max(1, renderer.text.getLineHeight(activeFontId));
    const bool ornamentSized = (imgHeight <= lineH * 2);
    const bool insideCssDisplayBlock = !cssDisplayBlockDepths.empty();
    const bool blockWrapperImageOnly = insideCssDisplayBlock && currentTextBlock && currentTextBlock->isEmpty();
    const bool inlineImage = ornamentSized && !insideCssDisplayBlock && !blockWrapperImageOnly;
    if (inlineImage) {
      int dispW = imgWidth;
      int dispH = imgHeight;
      if (dispH > lineH) {
        dispW = std::max(1, dispW * lineH / std::max(1, dispH));
        dispH = lineH;
      }
      if (dispW > viewportWidth) {
        dispH = std::max(1, dispH * viewportWidth / std::max(1, dispW));
        dispW = viewportWidth;
      }
      flushPartWordBuffer();
      if (!currentTextBlock) {
        startNewTextBlock(inHeader ? TextBlock::CENTER_ALIGN : TextBlock::JUSTIFIED);
      }
      if (ensureImageFileAvailable(fullInternalPath, cacheImgPath)) {
        currentTextBlock->addImage(cacheImgPath, static_cast<uint16_t>(dispW), static_cast<uint16_t>(dispH));
      }
    } else {



      const bool topAlignedHeaderImage = inHeader && (!currentPage || currentPage->elements.empty()) &&
                                         (!currentTextBlock || currentTextBlock->isEmpty());
      if (topAlignedHeaderImage) {
        currentPageNextY = 0;
      }
      if (applyCssTextLayout && css().hasParagraphSpacingSpecified("img", classAttr, idAttr, styleAttr)) {
        if (currentPageNextY > 0) {
          applyVerticalSpacing(
              css().getParagraphSpacingTopPx("img", classAttr, idAttr, styleAttr, viewportWidth, viewportHeight));
        }
      }
      addImageToPage(cacheImgPath, fullInternalPath, imgWidth, imgHeight, -1, topAlignedHeaderImage);
      if (applyCssTextLayout && css().hasParagraphSpacingSpecified("img", classAttr, idAttr, styleAttr)) {
        const int defaultGap = renderer.text.getLineHeight(fontId) / 2;
        const int cssBottom =
            css().getParagraphSpacingBottomPx("img", classAttr, idAttr, styleAttr, viewportWidth, viewportHeight);
        if (cssBottom > defaultGap) {
          applyVerticalSpacing(cssBottom - defaultGap);
        }
      }
    }
  } else {
    EPUB_PERF_LOG("[%lu] [EBP-IMG] <img> not placed src=%s resolved=%s cache=%s skipImages=%d\n",
                  static_cast<unsigned long>(millis()), src.c_str(), fullInternalPath.c_str(), cacheImgPath.c_str(),
                  skipImages ? 1 : 0);
  }
}

void ChapterHtmlSlimParser::processBackgroundImageElement(const std::string& tagLower,
                                                          const std::string& classAttr,
                                                          const std::string& idAttr,
                                                          const std::string& styleAttr) {
  const std::string internalImagePath =
      css().getBackgroundImagePath(tagLower, classAttr, idAttr, styleAttr, internalPath);
  if (internalImagePath.empty()) {
    return;
  }

  const std::string cacheImagePath = epub.getCacheImgPath(internalImagePath);
  int imageWidth = 0;
  int imageHeight = 0;
  if (!ensureImageCached(internalImagePath, cacheImagePath, &imageWidth, &imageHeight) || imageWidth <= 0 ||
      imageHeight <= 0) {
    EPUB_PERF_LOG("[%lu] [CHAPTER-IMG] CSS background unavailable source=%s cache=%s skipImages=%d\n",
                  static_cast<unsigned long>(millis()), internalImagePath.c_str(), cacheImagePath.c_str(),
                  skipImages ? 1 : 0);
    return;
  }

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
  int sourceWidth = 0;
  int sourceHeight = 0;
  if (epub.probeImageDimensions(internalImagePath, &sourceWidth, &sourceHeight) && sourceWidth > imageWidth &&
      sourceHeight > imageHeight) {
    imageWidth = sourceWidth;
    imageHeight = sourceHeight;
  }
#endif

  const int cssWidth = css().getWidth(classAttr, idAttr, styleAttr, viewportWidth, viewportHeight, tagLower);
  const int cssHeight = css().getHeight(classAttr, idAttr, styleAttr, viewportWidth, viewportHeight, tagLower);
  if (cssWidth > 0 && cssHeight > 0) {
    imageWidth = cssWidth;
    imageHeight = cssHeight;
  } else if (cssWidth > 0) {
    imageHeight = std::max(1, static_cast<int>((static_cast<int64_t>(imageHeight) * cssWidth) /
                                               std::max(1, imageWidth)));
    imageWidth = cssWidth;
  } else if (cssHeight > 0) {
    imageWidth = std::max(1, static_cast<int>((static_cast<int64_t>(imageWidth) * cssHeight) /
                                              std::max(1, imageHeight)));
    imageHeight = cssHeight;
  }

  if (imageWidth > viewportWidth) {
    imageHeight = std::max(1, static_cast<int>((static_cast<int64_t>(imageHeight) * viewportWidth) /
                                               std::max(1, imageWidth)));
    imageWidth = viewportWidth;
  }
  if (imageHeight > viewportHeight) {
    imageWidth = std::max(1, static_cast<int>((static_cast<int64_t>(imageWidth) * viewportHeight) /
                                              std::max(1, imageHeight)));
    imageHeight = viewportHeight;
  }




  if (currentTextBlock && !currentTextBlock->isEmpty()) {
    makePages();
  }
  if (!currentPage) {
    currentPage.reset(new Page());
    currentPageNextY = 0;
  }
  if (currentPageNextY + imageHeight > viewportHeight && !currentPage->elements.empty()) {
    completeCurrentPage();
    currentPage.reset(new Page());
    currentPageNextY = 0;
  }
  const int imageX = imageWidth < viewportWidth ? (viewportWidth - imageWidth) / 2 : 0;
  currentPage->elements.emplace_back(new PageImage(cacheImagePath, internalImagePath, imageWidth, imageHeight,
                                                    static_cast<int16_t>(imageX), currentPageNextY, true, inHeader));
  currentPageNextY += imageHeight;
}

/**
 * Flushes the current word buffer to the active text block.
 * Determines the appropriate font style based on current bold/italic state.
 */
void ChapterHtmlSlimParser::flushPartWordBuffer() {
  if (partWordBufferIndex == 0) return;
  partWordBuffer[partWordBufferIndex] = '\0';

  if (inDropCap) {
    if (!currentPage) currentPage.reset(new Page());

    const std::string dropCapText = uppercaseSingleLetterDropCap(partWordBuffer, partWordBufferIndex);
    const bool inlineFirstLine = dropCapLineCount <= 1 ||
                                 (dropCapLineHeightEm > 0.0f && dropCapLineHeightEm < 1.0f);
    if (currentPageNextY == 0 && dropCapPageStartMarginPx_ > 0) {
      const int minimumContent = std::max(
          1, renderer.text.getLineHeight(fontId) * (inlineFirstLine ? 1 : dropCapLineCount));
      const int margin = std::min(dropCapPageStartMarginPx_, std::max(0, viewportHeight - minimumContent));
      currentPageNextY = static_cast<int16_t>(currentPageNextY + margin);
    }
    dropCapPageStartMarginPx_ = 0;
    const bool cssBoldActive = !cssFontStyleStack.empty() && cssFontStyleStack.back().bold;
    const bool cssItalicActive = !cssFontStyleStack.empty() && cssFontStyleStack.back().italic;
    const bool dropCapBold = boldUntilDepth < depth || cssBoldActive;
    const bool dropCapItalic = italicUntilDepth < depth || cssItalicActive;
    const EpdFontFamily::Style dropCapStyle =
        dropCapBold && dropCapItalic
            ? EpdFontFamily::BOLD_ITALIC
            : (dropCapItalic ? EpdFontFamily::ITALIC : EpdFontFamily::BOLD);
    int dropCapFontId = FontManager::getDropCapFontId(fontId, dropCapLineCount);
    const FontManager::FontInfo* bodyInfo = FontManager::getFontInfo(fontId);
    if (dropCapFontSizeEm > 0.0f && bodyInfo && !bodyInfo->isBuiltin) {
      const int targetPt = std::clamp(
          static_cast<int>(bodyInfo->size * dropCapFontSizeEm + 0.5f),
          static_cast<int>(FontManager::OUTLINE_FONT_MIN_POINT_SIZE),
          static_cast<int>(FontManager::OUTLINE_FONT_MAX_POINT_SIZE));
      dropCapFontId = FontManager::getFontIdNearestPointSize(bodyInfo->family, targetPt);
    }
    if (!FontManager::ensureFontReady(dropCapFontId, renderer)) {
      dropCapFontId = maxFontId;
    }
    const FontManager::FontInfo* dropCapInfo = FontManager::getFontInfo(dropCapFontId);





    if (inlineFirstLine) {
      const uint8_t* dropCapBytes = reinterpret_cast<const uint8_t*>(dropCapText.c_str());
      const uint32_t dropCapCodepoint = utf8NextCodepoint(&dropCapBytes);
      const int bodyTopInset = renderer.text.getFontTopInset(fontId, EpdFontFamily::REGULAR);
      const int glyphTop = currentPageNextY - bodyTopInset + renderer.text.getFontAscenderSize(fontId) -
                           renderer.text.getFontAscenderSize(dropCapFontId) +
                           renderer.text.getGlyphTopInset(dropCapFontId, dropCapCodepoint, dropCapStyle);
      if (glyphTop < 0) {
        currentPageNextY = static_cast<int16_t>(std::min<int>(INT16_MAX, currentPageNextY - glyphTop));
      }
    }

    INX_SERIAL.printf("[%lu] [INCR-FONT] dropcap body=%d lines=%u cssEm=%.2f -> font=%d size=%d\n", millis(), fontId,
                      static_cast<unsigned>(dropCapLineCount), static_cast<double>(dropCapFontSizeEm), dropCapFontId,
                      dropCapInfo ? dropCapInfo->size : 0);
    currentPage->elements.emplace_back(
        new PageDropCap(dropCapText, 0, currentPageNextY, dropCapFontId, inlineFirstLine, dropCapStyle,
                        dropCapTextTone, underlineUntilDepth < depth));

    int dropCapWidth = renderer.text.getUntranslatedWidth(dropCapFontId, dropCapText.c_str(), dropCapStyle) + 3;

    if (currentTextBlock) {
      currentTextBlock->setLeftIndent(dropCapWidth, inlineFirstLine ? 1 : dropCapLineCount);
    }

    partWordBufferIndex = 0;
    inDropCap = false;
    dropCapConsumeWholeContainer = false;
    dropCapLineCount = 3;
    dropCapFontSizeEm = 0.0f;
    dropCapLineHeightEm = 0.0f;
    dropCapTextTone = 1;
    return;
  }

  const bool cssBoldActive = !cssFontStyleStack.empty() && cssFontStyleStack.back().bold;
  const bool cssItalicActive = !cssFontStyleStack.empty() && cssFontStyleStack.back().italic;
  EpdFontFamily::Style fontStyle = EpdFontFamily::REGULAR;
  if ((boldUntilDepth < depth || cssBoldActive) && (italicUntilDepth < depth || cssItalicActive)) {
    fontStyle = EpdFontFamily::BOLD_ITALIC;
  } else if (boldUntilDepth < depth || cssBoldActive) {
    fontStyle = EpdFontFamily::BOLD;
  } else if (italicUntilDepth < depth || cssItalicActive) {
    fontStyle = EpdFontFamily::ITALIC;
  }

  if (inHeader) {
    if (fontStyle == EpdFontFamily::REGULAR) {
      fontStyle = EpdFontFamily::BOLD;
    } else if (fontStyle == EpdFontFamily::ITALIC) {
      fontStyle = EpdFontFamily::BOLD_ITALIC;
    }
  }

  const bool smallCapsActive = !smallCapsStack.empty() && smallCapsStack.back();
  const bool underlineActive = underlineUntilDepth < depth;
  const bool footnoteActive = footnoteLinkUntilDepth < depth;
  uint8_t verticalAlign = TextBlock::BASELINE;
  const bool superscriptActive = superscriptUntilDepth < depth;
  const bool subscriptActive = subscriptUntilDepth < depth;
  if (superscriptActive || subscriptActive) {
    verticalAlign = superscriptActive && (!subscriptActive || superscriptUntilDepth >= subscriptUntilDepth)
                        ? TextBlock::SUPERSCRIPT
                        : TextBlock::SUBSCRIPT;
  }
  if (currentTextBlock && paragraphAlignment != EPUB_PARAGRAPH_ALIGNMENT_FOLLOW_CSS) {
    currentTextBlock->setStyle(static_cast<TextBlock::Style>(paragraphAlignment));
  }

  if (currentTextBlock && currentTextBlock->size() >= STREAMING_TEXTBLOCK_WORD_LIMIT) {
    currentTextBlock->layoutAndExtractLines(
        renderer, activeBlockFontId(), static_cast<uint16_t>(std::max(1, currentTextBlockContentWidth)),
        [this](TextBlock&& textBlock) { addLineToPage(std::move(textBlock)); }, false);
  }

  if (!currentTextBlock) {
    TextBlock::Style fallbackStyle = TextBlock::LEFT_ALIGN;
    if (inHeader) {
      fallbackStyle = TextBlock::CENTER_ALIGN;
    } else if (paragraphAlignment <= 3) {
      fallbackStyle = static_cast<TextBlock::Style>(paragraphAlignment);
    } else if (paragraphAlignment == EPUB_PARAGRAPH_ALIGNMENT_FOLLOW_CSS) {
      fallbackStyle = TextBlock::JUSTIFIED;
    }
    startNewTextBlock(fallbackStyle);
  }

  const bool wordJoinsPrevious = nextWordJoinsPrevious && !whitespaceSinceLastWord;
  currentTextBlock->addWord(partWordBuffer, fontStyle, smallCapsActive, underlineActive, wordJoinsPrevious,
                            verticalAlign,
                            static_cast<int16_t>(std::max<int>(
                                std::numeric_limits<int16_t>::min(),
                                std::min<int>(std::numeric_limits<int16_t>::max(), currentInlineXOffsetPx))),
                            footnoteActive ? currentFootnoteTarget : std::string());
  nextWordJoinsPrevious = false;
  whitespaceSinceLastWord = false;
  partWordBufferIndex = 0;
}

void ChapterHtmlSlimParser::applyVerticalSpacing(const int px) {
  if (px <= 0) {
    return;
  }
  if (currentPageNextY + px > viewportHeight) {
    if (currentPage && !currentPage->elements.empty()) {
      completeCurrentPage();
    }
    currentPage.reset(new Page());
    currentPageNextY = 0;
    return;
  }
  currentPageNextY += px;
}

void ChapterHtmlSlimParser::flushCurrentTableCell() {
  if (!currentTableCell_) {
    return;
  }
  currentTableCell_->text = trimAsciiWs(currentTableCell_->text);
  currentTableRow_.push_back(std::move(*currentTableCell_));
  currentTableCell_.reset();
  tableLastWasSpace_ = true;
}

void ChapterHtmlSlimParser::flushCurrentTableRow() {
  flushCurrentTableCell();
  if (!currentTableRow_.empty()) {
    if (tableRows_.size() < MAX_TABLE_ROWS) {
      tableRows_.push_back(std::move(currentTableRow_));
    } else {
      tableCaptureTruncated_ = true;
    }
    currentTableRow_.clear();
  }
}

void ChapterHtmlSlimParser::appendTableText(const XML_Char* s, const int len) {
  if (!currentTableCell_ || s == nullptr || len <= 0) {
    return;
  }
  for (int i = 0; i < len; ++i) {
    const unsigned char ch = static_cast<unsigned char>(s[i]);
    if (std::isspace(ch)) {
      if (!tableLastWasSpace_ && !currentTableCell_->text.empty()) {
        if (currentTableCell_->text.size() < MAX_TABLE_CELL_BYTES && tableTextBytes_ < MAX_TABLE_TEXT_BYTES) {
          currentTableCell_->text.push_back(' ');
          ++tableTextBytes_;
        } else {
          tableCaptureTruncated_ = true;
        }
      }
      tableLastWasSpace_ = true;
      continue;
    }
    if (currentTableCell_->text.size() < MAX_TABLE_CELL_BYTES && tableTextBytes_ < MAX_TABLE_TEXT_BYTES) {
      currentTableCell_->text.push_back(static_cast<char>(ch));
      ++tableTextBytes_;
    } else {
      tableCaptureTruncated_ = true;
    }
    tableLastWasSpace_ = false;
  }
}

void ChapterHtmlSlimParser::addTableToPage() {
  flushCurrentTableRow();
  if (tableRows_.empty()) {
    return;
  }

  if (tableCaptureTruncated_) {
    INX_SERIAL.printf("[%lu] [SCT] Table capture capped at %u rows/%u bytes chapter=%s internal=%s\n", millis(),
                  static_cast<unsigned>(MAX_TABLE_ROWS), static_cast<unsigned>(MAX_TABLE_TEXT_BYTES), filepath.c_str(),
                  internalPath.c_str());
  }

  if (currentTextBlock && !currentTextBlock->isEmpty()) {
    makePages();
  }

  size_t columnCount = 0;
  for (const auto& row : tableRows_) {
    size_t spanSum = 0;
    for (const auto& cell : row) {
      spanSum += std::max(1, cell.colspan);
    }
    columnCount = std::max(columnCount, spanSum);
  }
  if (columnCount == 0) {
    tableRows_.clear();
    return;
  }

  constexpr int kCellPadX = 4;
  constexpr int kCellPadY = 3;
  const int lineHeight = std::max(1, static_cast<int>(renderer.text.getLineHeight(fontId) * lineCompression));
  const int tableWidth = viewportWidth;

  std::vector<uint16_t> columnWidths(columnCount, 0);
  if (columnCount == 2) {
    int col0 = 24;
    for (const auto& row : tableRows_) {
      if (row.empty()) {
        continue;
      }
      const auto& first = row.front();
      if (std::max(1, first.colspan) != 1) {
        continue;
      }
      const auto style = first.header ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
      const int w = renderer.text.getUntranslatedWidth(fontId, first.text.c_str(), style) + 2 * kCellPadX;
      col0 = std::max(col0, w);
    }
    const int maxCol0 = std::max(24, (tableWidth * 2) / 5);
    col0 = std::min(col0, std::min(maxCol0, tableWidth - 24));
    columnWidths[0] = static_cast<uint16_t>(std::max(1, col0));
    columnWidths[1] = static_cast<uint16_t>(std::max(1, tableWidth - col0));
  } else {
    const int each = std::max<int>(24, tableWidth / static_cast<int>(columnCount));
    int assignedWidth = 0;
    for (size_t i = 0; i < columnCount; ++i) {
      columnWidths[i] = (i + 1 == columnCount) ? static_cast<uint16_t>(std::max(1, tableWidth - assignedWidth))
                                               : static_cast<uint16_t>(each);
      assignedWidth += columnWidths[i];
    }
  }

  auto wrapCell = [&](const TableCellCapture& cell, const int colWidth) {
    std::vector<std::string> lines;
    const int maxTextWidth = std::max(8, colWidth - 2 * kCellPadX);
    const auto style = cell.header ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
    const std::string text = cell.text.empty() ? " " : cell.text;
    std::string current;
    size_t pos = 0;
    while (pos < text.size()) {
      while (pos < text.size() && text[pos] == ' ') {
        ++pos;
      }
      if (pos >= text.size()) {
        break;
      }
      const size_t next = text.find(' ', pos);
      const std::string word = text.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
      const std::string candidate = current.empty() ? word : current + " " + word;
      if (!current.empty() && renderer.text.getUntranslatedWidth(fontId, candidate.c_str(), style) > maxTextWidth) {
        lines.push_back(current);
        current = word;
      } else if (current.empty() && renderer.text.getUntranslatedWidth(fontId, word.c_str(), style) > maxTextWidth) {
        std::string chunk;
        for (const char c : word) {
          std::string tryChunk = chunk;
          tryChunk.push_back(c);
          if (!chunk.empty() && renderer.text.getUntranslatedWidth(fontId, tryChunk.c_str(), style) > maxTextWidth) {
            lines.push_back(chunk);
            chunk.assign(1, c);
          } else {
            chunk = tryChunk;
          }
        }
        current = chunk;
      } else {
        current = candidate;
      }
      pos = (next == std::string::npos) ? text.size() : next + 1;
    }
    if (!current.empty()) {
      lines.push_back(current);
    }
    if (lines.empty()) {
      lines.push_back(" ");
    }
    return lines;
  };

  std::vector<std::vector<PageTable::Cell>> pageRows;
  std::vector<uint16_t> pageRowHeights;
  int pageTableHeight = 1;
  const int tableBottomGap = std::max(1, lineHeight / 2);

  auto emitCurrentPageTable = [&]() {
    if (pageRows.empty()) {
      return;
    }
    if (!currentPage) {
      currentPage.reset(new Page());
    }
    if (currentPageNextY + pageTableHeight + tableBottomGap > viewportHeight && currentPage && !currentPage->elements.empty()) {
      completeCurrentPage();
      currentPage.reset(new Page());
      currentPageNextY = 0;
    }
    currentPage->elements.emplace_back(new PageTable(
        std::move(pageRows), columnWidths, pageRowHeights, tableShowBorders_, static_cast<int16_t>(tableWidth),
        static_cast<int16_t>(pageTableHeight), static_cast<int16_t>(lineHeight), 0, currentPageNextY));
    currentPageNextY += pageTableHeight + lineHeight / 2;
    pageRows.clear();
    pageRowHeights.clear();
    pageTableHeight = 1;
  };

  auto completeTablePage = [&]() {
    emitCurrentPageTable();
    if (currentPage && !currentPage->elements.empty()) {
      completeCurrentPage();
      currentPage.reset(new Page());
      currentPageNextY = 0;
    }
  };

  auto addTableRow = [&](std::vector<PageTable::Cell> renderedRow) {
    int rowHeight = lineHeight + 2 * kCellPadY;
    for (const auto& cell : renderedRow) {
      rowHeight = std::max(rowHeight, static_cast<int>(cell.lines.size()) * lineHeight + 2 * kCellPadY);
    }
    const int projectedHeight = pageTableHeight + rowHeight + (pageRows.empty() ? 0 : 1);
    if (currentPageNextY + projectedHeight + tableBottomGap > viewportHeight) {
      completeTablePage();
    }
    pageTableHeight += rowHeight + (pageRows.empty() ? 0 : 1);
    pageRows.push_back(std::move(renderedRow));
    pageRowHeights.push_back(static_cast<uint16_t>(rowHeight));
  };

  for (const auto& row : tableRows_) {
    std::vector<PageTable::Cell> renderedRow;
    renderedRow.reserve(row.size());
    size_t rowLineCount = 1;
    size_t gridCol = 0;
    for (const auto& source : row) {
      if (gridCol >= columnCount) {
        break;
      }
      int span = std::max(1, source.colspan);
      if (gridCol + static_cast<size_t>(span) > columnCount) {
        span = static_cast<int>(columnCount - gridCol);
      }
      int spannedWidth = 0;
      for (int s = 0; s < span; ++s) {
        spannedWidth += columnWidths[gridCol + s];
      }
      PageTable::Cell cell;
      cell.header = source.header;
      cell.colspan = static_cast<uint16_t>(span);
      cell.lines = wrapCell(source, spannedWidth);
      rowLineCount = std::max(rowLineCount, cell.lines.size());
      renderedRow.push_back(std::move(cell));
      gridCol += span;
    }

    const int fullRowHeight = static_cast<int>(rowLineCount) * lineHeight + 2 * kCellPadY;
    const int maxFreshPageHeight = viewportHeight - tableBottomGap - 1;
    if (fullRowHeight <= maxFreshPageHeight) {
      addTableRow(std::move(renderedRow));
      continue;
    }

    completeTablePage();
    const int maxFragmentLines = std::max(1, (maxFreshPageHeight - 2 * kCellPadY) / lineHeight);
    size_t lineOffset = 0;
    while (lineOffset < rowLineCount) {
      const size_t fragmentLineCount =
          std::min(rowLineCount - lineOffset, static_cast<size_t>(maxFragmentLines));
      std::vector<PageTable::Cell> fragment;
      fragment.reserve(renderedRow.size());
      for (const auto& cell : renderedRow) {
        PageTable::Cell fragmentCell;
        fragmentCell.header = cell.header;
        fragmentCell.colspan = cell.colspan;
        if (lineOffset < cell.lines.size()) {
          const size_t availableLines = cell.lines.size() - lineOffset;
          const size_t copiedLines = std::min(fragmentLineCount, availableLines);
          fragmentCell.lines.insert(fragmentCell.lines.end(), cell.lines.begin() + lineOffset,
                                    cell.lines.begin() + lineOffset + copiedLines);
        }
        fragment.push_back(std::move(fragmentCell));
      }

      addTableRow(std::move(fragment));
      lineOffset += fragmentLineCount;
      if (lineOffset < rowLineCount) {
        completeTablePage();
      }
    }
  }

  emitCurrentPageTable();
  tableRows_.clear();
  currentTableRow_.clear();
  currentTableCell_.reset();
  tableShowBorders_ = false;
}

bool ChapterHtmlSlimParser::handleTableStartElement(const XML_Char* name, const XML_Char** atts,
                                                    const std::string& tagLower, const std::string& classAttr,
                                                    const std::string& idAttr, const std::string& styleAttr) {
  const auto attrTurnsOnBorders = [&](const char* key) {
    if (atts == nullptr) return false;
    for (int i = 0; atts[i]; i += 2) {
      if (strcmp(atts[i], key) == 0 && atts[i + 1] != nullptr && atts[i + 1][0] != '\0' &&
          strcmp(atts[i + 1], "0") != 0) {
        return true;
      }
    }
    return false;
  };

  if (strcmp(name, "table") == 0) {
    flushPartWordBuffer();
    if (currentTextBlock && !currentTextBlock->isEmpty()) {
      makePages();
    }
    inTable_ = true;
    tableDepth_ = depth;
    tableRowDepth_ = INT_MAX;
    tableCellDepth_ = INT_MAX;
    tableLastWasSpace_ = true;
    tableShowBorders_ = css().hasBorderSpecified("table", classAttr, idAttr, styleAttr) || attrTurnsOnBorders("border");
    tableRows_.clear();
    currentTableRow_.clear();
    currentTableCell_.reset();
    tableTextBytes_ = 0;
    tableCaptureTruncated_ = false;
    depth += 1;
    return true;
  }

  if (!inTable_) {
    return false;
  }

  if (strcmp(name, "tr") == 0) {
    flushCurrentTableRow();
    tableRowDepth_ = depth;
  } else if (strcmp(name, "td") == 0 || strcmp(name, "th") == 0) {
    flushCurrentTableCell();
    currentTableCell_.reset(new TableCellCapture());
    currentTableCell_->header = (strcmp(name, "th") == 0);
    if (css().hasBorderSpecified(tagLower, classAttr, idAttr, styleAttr) || attrTurnsOnBorders("border")) {
      tableShowBorders_ = true;
    }
    if (atts != nullptr) {
      for (int i = 0; atts[i]; i += 2) {
        if (strcmp(atts[i], "colspan") == 0 && atts[i + 1] != nullptr) {
          const int span = atoi(atts[i + 1]);
          currentTableCell_->colspan = (span > 1) ? std::min(span, 64) : 1;
        }
      }
    }
    tableCellDepth_ = depth;
    tableLastWasSpace_ = true;
  } else if (strcmp(name, "br") == 0 && currentTableCell_) {
    if (!currentTableCell_->text.empty() && currentTableCell_->text.back() != ' ') {
      currentTableCell_->text.push_back(' ');
    }
    tableLastWasSpace_ = true;
  }
  depth += 1;
  return true;
}

void ChapterHtmlSlimParser::applyDropCapHint(const XML_Char* name, const std::string& tagLower,
                                             const std::string& classAttr, const std::string& idAttr,
                                             const std::string& styleAttr) {
  const bool attrHint = hasDropCapHint(classAttr, idAttr, styleAttr);
  const bool pseudoHint = css().hasFirstLetterDropCapHint(tagLower, classAttr, idAttr, styleAttr);
  const bool scaledFirstInlineDropCap =
      strcmp(name, "span") == 0 && currentTextBlock && currentTextBlock->isEmpty() &&
      currentTextBlock->getStyle() != TextBlock::CENTER_ALIGN &&
      !css().isDisplayBlock(tagLower, classAttr, idAttr, styleAttr) &&
      css().getFontSizeEm(tagLower, classAttr, idAttr, styleAttr) >= 1.5f;
  if (!attrHint && !pseudoHint && !scaledFirstInlineDropCap) {
    return;
  }
  flushPartWordBuffer();
  inDropCap = true;
  dropCapDepth = depth;
  dropCapConsumeWholeContainer = (strcmp(name, "span") == 0);
  dropCapFontSizeEm = css().getFirstLetterFontSizeEm(tagLower, classAttr, idAttr, styleAttr);
  dropCapLineHeightEm = css().getFirstLetterLineHeightEm(tagLower, classAttr, idAttr, styleAttr);
  dropCapTextTone = css().getFirstLetterTextTone(tagLower, classAttr, idAttr, styleAttr);
  if (dropCapFontSizeEm <= 0.0f && strcmp(name, "span") == 0) {
    const float spanFontSizeEm = css().getFontSizeEm(tagLower, classAttr, idAttr, styleAttr);
    if (spanFontSizeEm != 1.0f) {
      dropCapFontSizeEm = spanFontSizeEm;
    }
  }
  dropCapLineCount = attrHint
                         ? detectDropCapLineCount(classAttr, idAttr, styleAttr)
                         : (pseudoHint ? css().getFirstLetterDropCapLineCount(tagLower, classAttr, idAttr, styleAttr)



                                       : 1);
}

void ChapterHtmlSlimParser::applyInlineFormattingTags(const XML_Char* name, const XML_Char** atts) {
  if (matches(name, BOLD_TAGS, NUM_BOLD_TAGS)) {
    boldUntilDepth = depth;
  }
  if (equalsAsciiInsensitive(name, "a")) {
    // An anchor can begin immediately after punctuation (for example: “<a>all...)
    // or after another inline element. Finish that preceding token before the
    // link state is enabled so punctuation is not accidentally underlined or
    // merged into the link's first word.
    if (partWordBufferIndex > 0) {
      flushPartWordBuffer();
      nextWordJoinsPrevious = true;
    }
    underlineUntilDepth = depth;
    const std::string footnoteTarget = classifyFootnoteLink(atts);
    if (!footnoteTarget.empty()) {
      footnoteLinkUntilDepth = depth;
      currentFootnoteTarget = footnoteTarget;
    }
  }
  if (matches(name, ITALIC_TAGS, NUM_ITALIC_TAGS)) {
    italicUntilDepth = depth;
  }
}

std::string ChapterHtmlSlimParser::classifyFootnoteLink(const XML_Char** atts) const {
  if (atts == nullptr) {
    return "";
  }
  std::string href;
  std::string epubType;
  std::string classAttr;
  std::string role;
  for (int i = 0; atts[i]; i += 2) {
    if (strcmp(atts[i], "href") == 0) {
      href = atts[i + 1];
    } else if (strcmp(atts[i], "epub:type") == 0) {
      epubType = atts[i + 1];
    } else if (strcmp(atts[i], "class") == 0) {
      classAttr = atts[i + 1];
    } else if (strcmp(atts[i], "role") == 0) {
      role = atts[i + 1];
    }
  }
  if (href.empty()) {
    return "";
  }
  if (startsWithAsciiInsensitive(href, "http:") || startsWithAsciiInsensitive(href, "https:") ||
      startsWithAsciiInsensitive(href, "mailto:")) {
    return "";
  }
  const size_t hashPos = href.find('#');
  const std::string hrefPath = hashPos == std::string::npos ? href : href.substr(0, hashPos);
  const std::string fragmentId = hashPos == std::string::npos ? "" : href.substr(hashPos + 1);
  if (hrefPath.empty() && fragmentId.empty()) {
    return "";
  }

  const bool highConfidence = containsAsciiInsensitive(epubType, "noteref") ||
                              containsAsciiInsensitive(role, "noteref") ||
                              containsAsciiInsensitive(classAttr, "footnote") ||
                              containsAsciiInsensitive(classAttr, "noteref") ||
                              containsAsciiInsensitive(classAttr, "fnref");

  const bool fallbackMatch = !highConfidence && (containsAsciiInsensitive(fragmentId, "footnote") ||
                                                 containsAsciiInsensitive(fragmentId, "endnote") ||
                                                 containsAsciiInsensitive(fragmentId, "note") ||
                                                 startsWithAsciiInsensitive(fragmentId, "fn"));
  std::string resolvedPath;
  if (!hrefPath.empty()) {
    const std::string base = internalPath.empty() ? std::string(filepath.c_str()) : internalPath;
    resolvedPath = FsHelpers::resolveRelativePath(base, hrefPath);
  }

  if (highConfidence || fallbackMatch) {
    if (fragmentId.empty()) {
      return "";
    }
    return (highConfidence ? std::string("S:") : std::string("F:")) + resolvedPath + "#" + fragmentId;
  }

  return "L:" + resolvedPath + (fragmentId.empty() ? std::string() : "#" + fragmentId);
}

/**
 * Creates a new text block with the specified style.
 * If there is an existing non-empty text block, it is first converted to pages.
 *
 * @param style The alignment style for the new text block
 */
TextBlock::Style ChapterHtmlSlimParser::resolveTextAlignFromAttributes(const XML_Char* elementName,
                                                                       const XML_Char** atts,
                                                                       const TextBlock::Style inheritedStyle) const {
  std::string tagLower;
  std::string classAttr;
  std::string idAttr;
  std::string styleAttr;
  extractSelectorAttributes(elementName, atts, tagLower, classAttr, idAttr, styleAttr);
  if (!css().hasTextAlignSpecified(tagLower, classAttr, idAttr, styleAttr)) {
    return inheritedStyle;
  }
  return static_cast<TextBlock::Style>(css().computeParagraphAlignment(classAttr, idAttr, styleAttr, tagLower));
}

TextBlock::Style ChapterHtmlSlimParser::resolveBlockStyle(const XML_Char* elementName, const XML_Char** atts,
                                                          const bool elementHasExplicitTextAlign,
                                                          const TextBlock::Style elementCssStyle,
                                                          const TextBlock::Style inheritedCssStyle) const {
  if (elementHasExplicitTextAlign) {
    return elementCssStyle;
  }
  if (paragraphAlignment == EPUB_PARAGRAPH_ALIGNMENT_FOLLOW_CSS) {
    return inheritedCssStyle;
  }
  return static_cast<TextBlock::Style>(paragraphAlignment);
}

bool ChapterHtmlSlimParser::shouldApplyCssTextLayout(const std::string& tagLower) const {
  return paragraphAlignment == EPUB_PARAGRAPH_ALIGNMENT_FOLLOW_CSS || tagLower != "p";
}

void ChapterHtmlSlimParser::captureCurrentTextBlockBox() {
  currentTextBlockContentX = activeBlockContentX();
  currentTextBlockContentWidth = activeBlockContentWidth();
}

void ChapterHtmlSlimParser::startNewTextBlock(TextBlock::Style style) {
  nextWordJoinsPrevious = false;
  whitespaceSinceLastWord = true;
  if (currentTextBlock) {
    if (currentTextBlock->isEmpty()) {
      currentTextBlock->resetParagraphLayoutHints();
      currentTextBlock->setStyle(style);
      currentTextBlock->setRespectParagraphIndent(respectCssParagraphIndent);
      captureCurrentTextBlockBox();
      return;
    }
    makePages();
  }
  currentTextBlock.reset(new ParsedText(style, extraParagraphSpacing, hyphenationEnabled, respectCssParagraphIndent,
                                        bionicReadingEnabled, wordSpacingFactor));
  captureCurrentTextBlockBox();
}

static uint8_t borderStyleCodeFromKeyword(const std::string& kw) {
  if (kw == "double") return PageCssBorderLine::DOUBLE;
  if (kw == "dotted") return PageCssBorderLine::DOTTED;
  if (kw == "dashed") return PageCssBorderLine::DASHED;
  return PageCssBorderLine::SOLID;
}

static int reservedBorderThickness(const int thicknessPx, const uint8_t style) {
  if (thicknessPx <= 0) return 0;
  return style == PageCssBorderLine::DOUBLE ? std::max(3, thicknessPx) : thicknessPx;
}

int ChapterHtmlSlimParser::cssBorderInnerGapPx() const {
  return std::max(2, renderer.text.getLineHeight(headerFontId) / 4);
}

void ChapterHtmlSlimParser::applyMinHeightPadding() {
  if (currentBlockMinHeightPx <= 0) return;
  if (currentPageNextY < currentBlockContentStartY) return;
  const int contentHeight = currentPageNextY - currentBlockContentStartY;
  if (contentHeight < currentBlockMinHeightPx) {
    applyVerticalSpacing(currentBlockMinHeightPx - contentHeight);
  }
}

void ChapterHtmlSlimParser::tightenAfterTopBorder(const int borderTop, const int paddingTop) {
  if (borderTop <= 0 || paddingTop <= 0) return;
  const int activeFontId = inHeader ? headerFontId : fontId;
  const int inset = renderer.text.getFontTopInset(activeFontId, EpdFontFamily::REGULAR);
  const int reduce = std::min(inset, paddingTop);
  if (reduce > 0) {
    currentPageNextY = static_cast<int16_t>(std::max(0, static_cast<int>(currentPageNextY) - reduce));
  }
}

void ChapterHtmlSlimParser::tightenBeforeBottomBorder(const int borderBottom, const int paddingBottom) {
  if (borderBottom <= 0 || paddingBottom <= 0) return;
  if (currentPageNextY <= currentBlockContentStartY) return;
  const int activeFontId = inHeader ? headerFontId : fontId;
  const int inset = renderer.text.getGlyphBottomInset(activeFontId, '0', EpdFontFamily::REGULAR);
  if (inset > 0) {
    currentPageNextY = static_cast<int16_t>(
        std::max<int>(currentBlockContentStartY, static_cast<int>(currentPageNextY) - inset));
  }
}

int ChapterHtmlSlimParser::activeBlockContentX() const { return std::max(0, currentCssInsetLeftPx); }

int ChapterHtmlSlimParser::activeBlockContentWidth() const {
  return std::max(
      1, static_cast<int>(viewportWidth) - std::max(0, currentCssInsetLeftPx) - std::max(0, currentCssInsetRightPx));
}

int ChapterHtmlSlimParser::blockFontIdForEm(const float em) const {
  if (em <= 0.0f || std::fabs(em - 1.0f) < 0.01f) {
    return -1;
  }

  const int baseFontId = activeBlockFontId();
  const FontManager::FontInfo* baseInfo = FontManager::getFontInfo(baseFontId);
  if (baseInfo) {
    const int targetPt = std::max(1, static_cast<int>(baseInfo->size * em + 0.5f));
    if (em < 1.0f) {
      return FontManager::getFontIdAtOrBelowPointSize(baseInfo->family, targetPt);
    }
    return FontManager::getFontIdNearestPointSize(baseInfo->family, targetPt);
  }


  if (em >= 1.5f) return headingFontIdForSteps(5);
  if (em >= 1.2f) return headerFontId;
  return -1;
}

int ChapterHtmlSlimParser::headingFontIdForSteps(const int steps) const {
  int headingFontId = fontId;
  for (int i = 0; i < steps; ++i) {
    const int nextFontId = FontManager::getNextFont(headingFontId);
    if (nextFontId == headingFontId) break;
    headingFontId = nextFontId;
  }
  return headingFontId;
}

int ChapterHtmlSlimParser::headingFontIdForTag(const std::string& tagLower, const std::string& classAttr,
                                               const std::string& idAttr, const std::string& styleAttr) const {
  if (tagLower.size() != 2 || tagLower[0] != 'h' || tagLower[1] < '1' || tagLower[1] > '6') {
    return headerFontId;
  }

  const int level = tagLower[1] - '1';
  static constexpr int kHeadingSteps[] = {5, 4, 3, 2, 1, 0};
  const int maxHeadingFontId = headingFontIdForSteps(5);
  if (!css().hasFontSizeSpecified(tagLower, classAttr, idAttr, styleAttr)) {
    return headingFontIdForSteps(kHeadingSteps[level]);
  }

  const FontManager::FontInfo* bodyInfo = FontManager::getFontInfo(fontId);
  const FontManager::FontInfo* maxHeadingInfo = FontManager::getFontInfo(maxHeadingFontId);
  if (!bodyInfo || !maxHeadingInfo || bodyInfo->isBuiltin) {
    return css().getFontSizeEm(tagLower, classAttr, idAttr, styleAttr) >= 1.5f ? maxHeadingFontId : headerFontId;
  }

  const int targetPt = std::min(
      maxHeadingInfo->size,
      std::max(1, static_cast<int>(bodyInfo->size * css().getFontSizeEm(tagLower, classAttr, idAttr, styleAttr) + 0.5f)));
  return FontManager::getFontIdNearestPointSize(bodyInfo->family, targetPt);
}

void ChapterHtmlSlimParser::beginCssBlockBox(const std::string& tagLower, const std::string& classAttr,
                                             const std::string& idAttr, const std::string& styleAttr) {
  currentBlockLineHeightPx = 0;
  if (!blockClosingStack.empty() && blockClosingStack.back().depth != depth) {
    blockClosingStack.back().stale = true;
  }
  if (!cssBorderBoxStack.empty() && cssBorderBoxStack.back().depth != depth) {
    cssBorderBoxStack.back().stale = true;
  }
  const bool applyCssTextLayout = shouldApplyCssTextLayout(tagLower);
  const int marginTop = applyCssTextLayout
                            ? css().getMarginTopPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth, viewportHeight)
                            : 0;
  if (currentPageNextY == 0 && marginTop > 0) {
    const bool hasDropCap = hasDropCapHint(classAttr, idAttr, styleAttr) ||
                            css().hasFirstLetterDropCapHint(tagLower, classAttr, idAttr, styleAttr);
    if (tagLower == "p" && hasDropCap) {
      dropCapPageStartMarginPx_ = marginTop;
    } else {
      applyVerticalSpacing(marginTop);
    }
  }
  const int paddingTop = applyCssTextLayout
                             ? css().getPaddingTopPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth, viewportHeight)
                             : 0;
  int marginLeft = applyCssTextLayout
                       ? css().getMarginLeftPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth, viewportHeight)
                       : 0;
  const int marginRight = applyCssTextLayout
                              ? css().getMarginRightPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth, viewportHeight)
                              : 0;
  const int paddingLeft = applyCssTextLayout
                              ? css().getPaddingLeftPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth, viewportHeight)
                              : 0;
  const int paddingRight = applyCssTextLayout
                               ? css().getPaddingRightPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth, viewportHeight)
                               : 0;
  int borderTop = css().getBorderTopPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth, viewportHeight);
  int borderRight = css().getBorderRightPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth, viewportHeight);
  int borderBottom =
      css().getBorderBottomPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth, viewportHeight);
  int borderLeft = css().getBorderLeftPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth, viewportHeight);
  int horizontalLeft = marginLeft + borderLeft + paddingLeft;
  int horizontalRight = marginRight + borderRight + paddingRight;
  if (applyCssTextLayout && marginLeft > 0) {
    const int inheritedWidth = static_cast<int>(viewportWidth) - std::max(0, currentCssInsetLeftPx) -
                               std::max(0, currentCssInsetRightPx) - horizontalRight;
    const int maximumMarginLeft = std::max(0, inheritedWidth / 2);
    if (marginLeft > maximumMarginLeft) {
      marginLeft = maximumMarginLeft;
      horizontalLeft = marginLeft + borderLeft + paddingLeft;
    }
  }
  if (tagLower == "p" && !applyCssTextLayout) {




    horizontalLeft = -currentCssInsetLeftPx;
    horizontalRight = -currentCssInsetRightPx;
  }
  const bool horizontalSpacingSpecified = css().hasHorizontalSpacingSpecified(tagLower, classAttr, idAttr, styleAttr);
  if (applyCssTextLayout && horizontalLeft == 0 && horizontalRight == 0 && !classAttr.empty() &&
      !horizontalSpacingSpecified) {
    const CssHorizontalInsetScope* sameClassAncestor = nullptr;
    for (auto it = cssHorizontalInsetStack.rbegin(); it != cssHorizontalInsetStack.rend(); ++it) {
      if ((it->left > 0 || it->right > 0) && classAttrsShareToken(classAttr, it->classAttr)) {
        sameClassAncestor = &(*it);
        break;
      }
    }
    if (sameClassAncestor != nullptr) {
      if (tagLower != "p") {
        horizontalLeft = sameClassAncestor->left;
        horizontalRight = sameClassAncestor->right;
      }
    } else {
      const char* FALLBACK_CLASS_TAGS[] = {"div", "section", "nav", "ol", "ul", "li"};
      constexpr int NUM_FALLBACK_CLASS_TAGS = sizeof(FALLBACK_CLASS_TAGS) / sizeof(FALLBACK_CLASS_TAGS[0]);
      for (int i = 0; i < NUM_FALLBACK_CLASS_TAGS; ++i) {
        if (tagLower == FALLBACK_CLASS_TAGS[i]) {
          continue;
        }
        const int fallbackLeft =
            css().getMarginLeftPx(FALLBACK_CLASS_TAGS[i], classAttr, idAttr, styleAttr, viewportWidth, viewportHeight) +
            css().getPaddingLeftPx(FALLBACK_CLASS_TAGS[i], classAttr, idAttr, styleAttr, viewportWidth, viewportHeight);
        const int fallbackRight = css().getMarginRightPx(FALLBACK_CLASS_TAGS[i], classAttr, idAttr, styleAttr,
                                                         viewportWidth, viewportHeight) +
                                  css().getPaddingRightPx(FALLBACK_CLASS_TAGS[i], classAttr, idAttr, styleAttr,
                                                          viewportWidth, viewportHeight);
        if (fallbackLeft > 0 || fallbackRight > 0) {
          horizontalLeft = fallbackLeft;
          horizontalRight = fallbackRight;
          break;
        }
      }
    }
  }
  const int minHeight = applyCssTextLayout
                            ? css().getMinHeight(classAttr, idAttr, styleAttr, viewportWidth, viewportHeight, tagLower)
                            : 0;
  CssHorizontalInsetScope insetScope;
  insetScope.depth = depth;
  insetScope.left = horizontalLeft;
  insetScope.right = horizontalRight;
  insetScope.classAttr = classAttr;
  cssHorizontalInsetStack.push_back(insetScope);
  currentCssInsetLeftPx += horizontalLeft;
  currentCssInsetRightPx += horizontalRight;
  if (currentTextBlock && currentTextBlock->isEmpty()) {
    captureCurrentTextBlockBox();
  }
  currentBlockMarginBottomPx = applyCssTextLayout
                                   ? css().getMarginBottomPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth,
                                                             viewportHeight)
                                   : 0;
  currentBlockPaddingTopPx = paddingTop;
  currentBlockPaddingBottomPx = applyCssTextLayout
                                    ? css().getPaddingBottomPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth,
                                                               viewportHeight)
                                    : 0;
  currentBlockBorderTopPx = borderTop;
  currentBlockBorderBottomPx = borderBottom;
  currentBlockBorderLeftPx = borderLeft;
  currentBlockBorderRightPx = borderRight;
  currentBlockBorderTopStyle =
      borderStyleCodeFromKeyword(css().getBorderStyleKeyword("top", classAttr, idAttr, styleAttr, tagLower));
  currentBlockBorderBottomStyle =
      borderStyleCodeFromKeyword(css().getBorderStyleKeyword("bottom", classAttr, idAttr, styleAttr, tagLower));
  currentBlockBorderLeftStyle =
      borderStyleCodeFromKeyword(css().getBorderStyleKeyword("left", classAttr, idAttr, styleAttr, tagLower));
  currentBlockBorderRightStyle =
      borderStyleCodeFromKeyword(css().getBorderStyleKeyword("right", classAttr, idAttr, styleAttr, tagLower));
  currentBlockUsesBorderBox = borderLeft > 0 || borderRight > 0;
  currentBlockShrinkBorderBoxToContent = css().isDisplayInlineBlock(tagLower, classAttr, idAttr, styleAttr);
  currentBlockHorizontalChromePx = borderLeft + paddingLeft + paddingRight + borderRight;
  currentBlockSpacingFromCss = marginTop > 0 || paddingTop > 0 || borderTop > 0 || currentBlockMarginBottomPx > 0 ||
                               currentBlockPaddingBottomPx > 0 || currentBlockBorderBottomPx > 0 ||
                               currentBlockUsesBorderBox || minHeight > 0;
  currentBlockBottomSpacingPx = 0;
  currentBlockMinHeightPx = currentBlockSpacingFromCss ? minHeight : 0;

  if (!currentBlockSpacingFromCss) {
    currentBlockMarginBottomPx = 0;
    currentBlockPaddingBottomPx = 0;
    currentBlockBorderTopPx = 0;
    currentBlockBorderBottomPx = 0;
    currentBlockBorderLeftPx = 0;
    currentBlockBorderRightPx = 0;
    currentBlockBorderTopStyle = 0;
    currentBlockBorderBottomStyle = 0;
    currentBlockBorderLeftStyle = 0;
    currentBlockBorderRightStyle = 0;
    currentBlockUsesBorderBox = false;
    currentBlockShrinkBorderBoxToContent = false;
    currentBlockHorizontalChromePx = 0;
    currentBlockContentStartY = currentPageNextY;
    pendingTopBorderElem_ = nullptr;
    return;
  }

  if (currentPageNextY > 0 && (marginTop > 0 || currentBlockUsesBorderBox)) {
    const int lineHeight = std::max(1, renderer.text.getLineHeight(activeBlockFontId())) * lineCompression;
    const int contentMinHeight =
        currentBlockUsesBorderBox
            ? reservedBorderThickness(borderTop, currentBlockBorderTopStyle) + paddingTop +
                  currentBlockPaddingBottomPx +
                  reservedBorderThickness(currentBlockBorderBottomPx, currentBlockBorderBottomStyle) +
                  lineHeight * (currentBlockShrinkBorderBoxToContent ? 2 : 3)
            : lineHeight;
    const int remaining = viewportHeight - currentPageNextY;
    if (remaining >= marginTop + contentMinHeight) {
      if (marginTop > 0) applyVerticalSpacing(marginTop);
    } else if (remaining >= contentMinHeight) {
      const int clampedMargin = remaining - contentMinHeight;
      if (clampedMargin > 0) applyVerticalSpacing(clampedMargin);
    } else {
      completeCurrentPage();
      currentPage.reset(new Page());
      currentPageNextY = 0;
    }
  }
  if (currentBlockUsesBorderBox) {
    if (!currentPage) {
      currentPage.reset(new Page());
    }
    const int inheritedLeft = std::max(0, currentCssInsetLeftPx - horizontalLeft);
    const int inheritedRight = std::max(0, currentCssInsetRightPx - horizontalRight);
    currentBlockBorderBoxX = static_cast<int16_t>(std::max(0, inheritedLeft + marginLeft));
    currentBlockBorderBoxY = currentPageNextY;
    currentBlockBorderBoxW = static_cast<int16_t>(
        std::max(1, static_cast<int>(viewportWidth) - inheritedLeft - inheritedRight - marginLeft - marginRight));
    auto borderBox = std::unique_ptr<PageCssBorderBox>(new PageCssBorderBox(
        currentBlockBorderBoxX, currentBlockBorderBoxY, currentBlockBorderBoxW, 1,
        static_cast<int16_t>(currentBlockBorderTopPx), static_cast<int16_t>(currentBlockBorderRightPx),
        static_cast<int16_t>(currentBlockBorderBottomPx), static_cast<int16_t>(currentBlockBorderLeftPx),
        currentBlockBorderTopStyle, currentBlockBorderRightStyle, currentBlockBorderBottomStyle,
        currentBlockBorderLeftStyle,
        static_cast<int16_t>(css().getBorderRadiusPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth,
                                                     viewportHeight)),
        css().getBorderTone(tagLower, classAttr, idAttr, styleAttr),
        css().getBackgroundTone(tagLower, classAttr, idAttr, styleAttr)));
    pendingBorderBoxElem_ = borderBox.get();
    currentPage->elements.push_back(std::move(borderBox));
    CssBorderBoxScope boxScope;
    boxScope.depth = depth;
    boxScope.elem = pendingBorderBoxElem_;
    boxScope.x = currentBlockBorderBoxX;
    boxScope.y = currentBlockBorderBoxY;
    boxScope.width = currentBlockBorderBoxW;
    boxScope.borderTop = currentBlockBorderTopPx;
    boxScope.borderRight = currentBlockBorderRightPx;
    boxScope.paddingBottom = currentBlockPaddingBottomPx;
    boxScope.borderBottom = currentBlockBorderBottomPx;
    boxScope.borderLeft = currentBlockBorderLeftPx;
    boxScope.borderTopStyle = currentBlockBorderTopStyle;
    boxScope.borderRightStyle = currentBlockBorderRightStyle;
    boxScope.marginBottom = currentBlockMarginBottomPx;
    boxScope.borderBottomStyle = currentBlockBorderBottomStyle;
    boxScope.borderLeftStyle = currentBlockBorderLeftStyle;
    boxScope.horizontalChrome = currentBlockHorizontalChromePx;
    boxScope.shrinkToContent = currentBlockShrinkBorderBoxToContent;
    cssBorderBoxStack.push_back(boxScope);
    applyVerticalSpacing(reservedBorderThickness(currentBlockBorderTopPx, currentBlockBorderTopStyle));
  } else if (borderTop > 0) {
    pendingTopBorderElem_ = addCssBorderLine(borderTop, currentBlockBorderTopStyle);
  }
  if (paddingTop > 0) {
    applyVerticalSpacing(paddingTop);
  }
  if (!currentBlockShrinkBorderBoxToContent) {
    tightenAfterTopBorder(borderTop, paddingTop);
  }
  currentBlockContentStartY = currentPageNextY;
}

void ChapterHtmlSlimParser::pushBlockClosingScopeIfNeeded() {
  if (!currentBlockSpacingFromCss) return;
  BlockClosingScope scope;
  scope.depth = depth;
  scope.marginBottom = currentBlockMarginBottomPx;
  scope.paddingBottom = currentBlockPaddingBottomPx;
  scope.borderBottom = currentBlockBorderBottomPx;
  scope.borderBottomStyle = currentBlockBorderBottomStyle;
  scope.usesBorderBox = currentBlockUsesBorderBox;
  scope.minHeight = currentBlockMinHeightPx;
  scope.contentStartY = currentBlockContentStartY;
  blockClosingStack.push_back(scope);
}

PageCssBorderLine* ChapterHtmlSlimParser::addCssBorderLine(const int thicknessPx, const uint8_t style) {
  if (thicknessPx <= 0) {
    return nullptr;
  }
  if (!currentPage) {
    currentPage.reset(new Page());
  }
  const int reserved = (style == PageCssBorderLine::DOUBLE) ? std::max(3, thicknessPx) : thicknessPx;
  auto elem = std::unique_ptr<PageCssBorderLine>(new PageCssBorderLine(
      static_cast<int16_t>(0), static_cast<int16_t>(currentPageNextY),
      static_cast<int16_t>(std::max<int>(1, viewportWidth)), static_cast<int16_t>(thicknessPx), style));
  PageCssBorderLine* raw = elem.get();
  currentPage->elements.push_back(std::move(elem));
  currentPageNextY += reserved;
  return raw;
}

void ChapterHtmlSlimParser::finalizeBorderWidth(PageCssBorderLine* elem, const int contentWidth,
                                                const bool center) const {
  if (!elem) return;
  if (contentWidth <= 0) return;
  int w = contentWidth + (contentWidth * 2) / 100;
  if (w > static_cast<int>(viewportWidth)) w = viewportWidth;
  if (w < 1) w = 1;
  const int x = center ? (static_cast<int>(viewportWidth) - w) / 2 : 0;
  elem->setGeometry(static_cast<int16_t>(x), static_cast<int16_t>(w));
}

/**
 * XML parser callback for opening element tags.
 * @param userData Pointer to the parser instance
 * @param name Element name
 * @param atts Element attributes
 */
void XMLCALL ChapterHtmlSlimParser::startElement(void* userData, const XML_Char* name, const XML_Char** atts) {
  auto* self = static_cast<ChapterHtmlSlimParser*>(userData);
  if (self->watermarkUntilDepth_ != INT_MAX) {
    ++self->depth;
    return;
  }
  const bool followCssParagraphLayout = (self->paragraphAlignment == EPUB_PARAGRAPH_ALIGNMENT_FOLLOW_CSS);
  const TextBlock::Style inheritedCssStyle =
      self->cssAlignmentStack.empty() ? TextBlock::LEFT_ALIGN : self->cssAlignmentStack.back();
  TextBlock::Style elementCssStyle = inheritedCssStyle;
  bool elementHasExplicitTextAlign = false;
  std::string classAttr;
  std::string idAttr;
  std::string styleAttr;
  std::string tagLower;
  extractSelectorAttributes(name, atts, tagLower, classAttr, idAttr, styleAttr);
  if (self->hideWatermark_ && tagLower == "a") {
    bool isWatermarkLink = false;
    for (int i = 0; atts != nullptr && atts[i] != nullptr; i += 2) {
      const std::string attributeName(atts[i]);
      if (containsAsciiInsensitive(attributeName, "href") || containsAsciiInsensitive(attributeName, "title") ||
          containsAsciiInsensitive(attributeName, "aria-label")) {
        isWatermarkLink = containsAsciiInsensitive(std::string(atts[i + 1]), "oceanofpdf.com");
        if (isWatermarkLink) break;
      }
    }
    if (isWatermarkLink) {
      self->flushPartWordBuffer();
      self->partWordBufferIndex = 0;
      self->nextWordJoinsPrevious = false;
      self->whitespaceSinceLastWord = true;
      self->watermarkUntilDepth_ = self->depth;
      ++self->depth;
      return;
    }
  }
  std::string epubType;
  std::string role;
  std::string title;
  std::string ariaLabel;
  if (atts != nullptr) {
    for (int i = 0; atts[i]; i += 2) {
      if (strcmp(atts[i], "epub:type") == 0) epubType = atts[i + 1];
      else if (strcmp(atts[i], "role") == 0) role = atts[i + 1];
      else if (strcmp(atts[i], "title") == 0) title = atts[i + 1];
      else if (strcmp(atts[i], "aria-label") == 0) ariaLabel = atts[i + 1];
    }
  }
  const bool isBookPageMarker = containsAsciiInsensitive(epubType, "pagebreak") ||
                                containsAsciiInsensitive(role, "doc-pagebreak") ||
                                hasExactClassToken(classAttr, "pagebreak") ||
                                hasExactClassToken(classAttr, "page-break") ||
                                containsAsciiInsensitive(idAttr, "page_") ||
                                containsAsciiInsensitive(idAttr, "page-");
  if (isBookPageMarker) {
    const std::string candidates[] = {title, ariaLabel, idAttr};
    for (const std::string& candidate : candidates) {
      int value = 0;
      size_t end = candidate.size();
      while (end > 0 && !std::isdigit(static_cast<unsigned char>(candidate[end - 1]))) --end;
      if (end == 0) continue;
      size_t start = end;
      while (start > 0 && std::isdigit(static_cast<unsigned char>(candidate[start - 1]))) --start;
      for (size_t i = start; i < end; ++i) value = value * 10 + (candidate[i] - '0');
      if (value > 0) {
        self->currentBookPageNumber_ = value;
        break;
      }
    }
  }
  const bool applyCssTextLayout = self->shouldApplyCssTextLayout(tagLower);



  const bool hasCssFontSize = self->css().hasFontSizeSpecified(tagLower, classAttr, idAttr, styleAttr);
  const bool isHeaderTag = matches(name, HEADER_TAGS, NUM_HEADER_TAGS);
  const bool isBlockTag = matches(name, BLOCK_TAGS, NUM_BLOCK_TAGS);
  const bool hasSelectorAttrs = !classAttr.empty() || !idAttr.empty() || !styleAttr.empty();
  const bool isCustomDisplayBlock =
      applyCssTextLayout && hasSelectorAttrs && !isBlockTag && !isHeaderTag &&
      (self->css().isDisplayBlock(tagLower, classAttr, idAttr, styleAttr) ||
       self->css().getBorderTopPx(tagLower, classAttr, idAttr, styleAttr, self->viewportWidth, self->viewportHeight) >
           0 ||
       self->css().getBorderBottomPx(tagLower, classAttr, idAttr, styleAttr, self->viewportWidth,
                                     self->viewportHeight) > 0 ||
       self->css().getBorderLeftPx(tagLower, classAttr, idAttr, styleAttr, self->viewportWidth, self->viewportHeight) >
           0 ||
       self->css().getBorderRightPx(tagLower, classAttr, idAttr, styleAttr, self->viewportWidth, self->viewportHeight) >
           0);
  const bool isBlockLikeElement = isHeaderTag || isBlockTag || isCustomDisplayBlock;
  // CSS paragraph mode should preserve the user's reading size for actual body text.
  // EPUBs commonly encode body paragraphs as smaller justified blocks, while
  // decorative text such as "China, 1967" is centered and should retain its CSS size.
  const bool isJustifiedReadingBlock =
      applyCssTextLayout && isBlockLikeElement && !isHeaderTag &&
      self->css().computeParagraphAlignment(classAttr, idAttr, styleAttr, tagLower) == TextBlock::JUSTIFIED;
  const bool applyBlockCssFontSize = hasCssFontSize && !isJustifiedReadingBlock;
  const int inlineFloatOffset =
      (applyCssTextLayout && !isBlockLikeElement && self->css().isFloatLeft(tagLower, classAttr, idAttr, styleAttr))
          ? self->css().getMarginLeftPx(tagLower, classAttr, idAttr, styleAttr, self->viewportWidth, self->viewportHeight)
          : 0;
  if (isBlockLikeElement) {
    elementHasExplicitTextAlign =
        self->css().hasTextAlignSpecified(tagLower, classAttr, idAttr, styleAttr);
  }
  if (elementHasExplicitTextAlign) {
    elementCssStyle = self->resolveTextAlignFromAttributes(name, atts, inheritedCssStyle);
  }



  if (applyCssTextLayout && isBlockLikeElement && hasExactClassToken(classAttr, "center-text")) {
    elementHasExplicitTextAlign = true;
    elementCssStyle = TextBlock::CENTER_ALIGN;
  }
  if (self->handleTableStartElement(name, atts, tagLower, classAttr, idAttr, styleAttr)) {
    return;
  }

  if (tagLower == "p") {
    self->currentDecorativeDivider_ = hasExactClassToken(classAttr, "centert") ||
                                      hasExactClassToken(classAttr, "centert1");
  } else if (isBlockTag && tagLower != "br") {
    self->currentDecorativeDivider_ = false;
  }

  const bool inheritedSmallCaps = !self->smallCapsStack.empty() && self->smallCapsStack.back();
  const float inlineFontSizeEm = applyCssTextLayout ? self->css().getFontSizeEm(tagLower, classAttr, idAttr, styleAttr) : 1.0f;
  const bool scaledSmallCapsHint = strcmp(name, "span") == 0 && inlineFontSizeEm >= 0.6f && inlineFontSizeEm < 0.95f;
  const bool resolvedSmallCaps =
      inheritedSmallCaps || hasExplicitSmallCapsHint(name, classAttr, idAttr, styleAttr) || scaledSmallCapsHint;
  if (resolvedSmallCaps != inheritedSmallCaps && self->partWordBufferIndex > 0) {
    self->flushPartWordBuffer();
    self->nextWordJoinsPrevious = true;
  }
  self->smallCapsStack.push_back(resolvedSmallCaps);
  self->smallCapsDepths.push_back(self->depth);

  const bool inheritedCssBold = !self->cssFontStyleStack.empty() && self->cssFontStyleStack.back().bold;
  const bool inheritedCssItalic = !self->cssFontStyleStack.empty() && self->cssFontStyleStack.back().italic;
  const bool resolvedCssBold = self->css().resolveFontBold(tagLower, classAttr, idAttr, styleAttr, inheritedCssBold);
  const bool resolvedCssItalic =
      self->css().resolveFontItalic(tagLower, classAttr, idAttr, styleAttr, inheritedCssItalic);
  if ((resolvedCssBold != inheritedCssBold || resolvedCssItalic != inheritedCssItalic) &&
      self->partWordBufferIndex > 0) {
    self->flushPartWordBuffer();
    self->nextWordJoinsPrevious = true;
  }
  CssFontStyleScope fontScope;
  fontScope.depth = self->depth;
  fontScope.bold = resolvedCssBold;
  fontScope.italic = resolvedCssItalic;
  self->cssFontStyleStack.push_back(fontScope);

  uint8_t elementVerticalAlign = TextBlock::BASELINE;
  if (tagLower == "sup") {
    elementVerticalAlign = TextBlock::SUPERSCRIPT;
  } else if (tagLower == "sub") {
    elementVerticalAlign = TextBlock::SUBSCRIPT;
  } else {
    elementVerticalAlign = self->css().getVerticalAlign(tagLower, classAttr, idAttr, styleAttr);
  }
  if (elementVerticalAlign != TextBlock::BASELINE) {
    if (self->partWordBufferIndex > 0) {
      self->flushPartWordBuffer();
      self->nextWordJoinsPrevious = true;
    }
    if (elementVerticalAlign == TextBlock::SUPERSCRIPT) {
      self->superscriptUntilDepth = self->depth;
    } else {
      self->subscriptUntilDepth = self->depth;
    }
  }

  if (isCustomDisplayBlock) {
    self->cssDisplayBlockDepths.push_back(self->depth);
    self->flushPartWordBuffer();
    if (self->currentTextBlock && !self->currentTextBlock->isEmpty()) {
      self->makePages();
    }
    self->beginCssBlockBox(tagLower, classAttr, idAttr, styleAttr);
    self->pushBlockClosingScopeIfNeeded();
    self->currentBlockFontId = -1;
    self->currentBlockFontId =
        applyBlockCssFontSize
            ? self->blockFontIdForEm(self->css().getFontSizeEm(tagLower, classAttr, idAttr, styleAttr))
            : -1;
    if (self->currentBlockFontId >= 0 &&
        !FontManager::ensureFontReady(self->currentBlockFontId, self->renderer)) {
      self->currentBlockFontId = -1;
    }
    TextBlock::Style blockStyle =
        self->resolveBlockStyle(name, atts, elementHasExplicitTextAlign, elementCssStyle, inheritedCssStyle);
    if (self->inHeader) {
      blockStyle = TextBlock::CENTER_ALIGN;
    }
    self->startNewTextBlock(blockStyle);
    self->processBackgroundImageElement(tagLower, classAttr, idAttr, styleAttr);
  }

  if (inlineFloatOffset < 0) {
    self->flushPartWordBuffer();
    ChapterHtmlSlimParser::InlineXOffsetScope offsetScope;
    offsetScope.depth = self->depth;
    offsetScope.offset = inlineFloatOffset;
    self->inlineXOffsetStack.push_back(offsetScope);
    self->currentInlineXOffsetPx += inlineFloatOffset;
  }

  self->applyDropCapHint(name, tagLower, classAttr, idAttr, styleAttr);

  if (matches(name, IMAGE_TAGS, NUM_IMAGE_TAGS)) {
    self->processImageElement(atts);
    self->depth += 1;
    return;
  }

  if (strcmp(name, "hr") == 0) {
    self->flushPartWordBuffer();
    self->addHorizontalRule(tagLower, classAttr, idAttr, styleAttr);
    self->depth += 1;
    return;
  }

  if (self->skipUntilDepth < self->depth) {
    self->depth += 1;
    return;
  }

  self->applyInlineFormattingTags(name, atts);

  if (isHeaderTag) {
    self->flushPartWordBuffer();
    if (self->currentTextBlock && !self->currentTextBlock->isEmpty()) {
      self->makePages();
    }
    self->inHeader = true;
    self->currentBlockFontId = self->headingFontIdForTag(tagLower, classAttr, idAttr, styleAttr);
    if (!FontManager::ensureFontReady(self->currentBlockFontId, self->renderer)) {
      self->currentBlockFontId = self->headerFontId;
    }
    self->beginCssBlockBox(tagLower, classAttr, idAttr, styleAttr);
    self->pushBlockClosingScopeIfNeeded();
    TextBlock::Style headerStyle = TextBlock::CENTER_ALIGN;
    if (elementHasExplicitTextAlign) {
      headerStyle = elementCssStyle;
    } else if (self->paragraphAlignment == EPUB_PARAGRAPH_ALIGNMENT_FOLLOW_CSS &&
               !self->cssAlignmentExplicitStack.empty() && self->cssAlignmentExplicitStack.back()) {
      headerStyle = inheritedCssStyle;
    }
    self->startNewTextBlock(headerStyle);
  } else if (isBlockTag) {
    if (strcmp(name, "br") == 0) {
      self->flushPartWordBuffer();
      if (self->currentTextBlock && !self->currentTextBlock->isEmpty()) {
        const TextBlock::Style style = self->currentTextBlock->getStyle();
        self->currentTextBlock->layoutAndExtractLines(
            self->renderer, self->activeBlockFontId(),
            static_cast<uint16_t>(std::max(1, self->currentTextBlockContentWidth)),
            [self](TextBlock&& textBlock) { self->addLineToPage(std::move(textBlock)); });
        self->currentTextBlock.reset(new ParsedText(style, self->extraParagraphSpacing, self->hyphenationEnabled,
                                                     self->respectCssParagraphIndent, self->bionicReadingEnabled,
                                                     self->wordSpacingFactor));
        self->captureCurrentTextBlockBox();
      }
    } else {
      if (self->css().isPageBreakBeforeAlways(tagLower, classAttr, idAttr, styleAttr)) {
        if (self->currentTextBlock && !self->currentTextBlock->isEmpty()) {
          self->makePages();
        }
        if (self->currentPage && !self->currentPage->elements.empty()) {
          self->completeCurrentPage();
          self->currentPageNextY = 0;
        }
      }
      const TextBlock::Style blockStyle =
          self->resolveBlockStyle(name, atts, elementHasExplicitTextAlign, elementCssStyle, inheritedCssStyle);
      self->startNewTextBlock(blockStyle);
      self->beginCssBlockBox(tagLower, classAttr, idAttr, styleAttr);
      self->pushBlockClosingScopeIfNeeded();
      self->currentBlockFontId = -1;
      self->currentBlockFontId = applyBlockCssFontSize
                                     ? self->blockFontIdForEm(
                                           self->css().getFontSizeEm(tagLower, classAttr, idAttr, styleAttr))
                                     : -1;
      if (self->currentBlockFontId >= 0 &&
          !FontManager::ensureFontReady(self->currentBlockFontId, self->renderer)) {
        self->currentBlockFontId = -1;
      }
      if (self->currentTextBlock && !self->listNoIndentDepths_.empty()) {
        self->currentTextBlock->setCssTextIndentFromCascade(0);
      } else if (self->currentTextBlock && applyCssTextLayout &&
                 self->css().hasTextIndentSpecified(tagLower, classAttr, idAttr, styleAttr)) {
        const int px = self->css().getTextIndentPx(tagLower, classAttr, idAttr, styleAttr, self->viewportWidth,
                                                   self->viewportHeight);
        self->currentTextBlock->setCssTextIndentFromCascade(px);
      }
      if (self->currentBlockShrinkBorderBoxToContent && self->currentTextBlock) {
        self->currentTextBlock->setCssTextIndentFromCascade(0);
      }
      if (tagLower == "ul" || tagLower == "ol") {
        self->listNoIndentDepths_.push_back(self->depth);
      }
      if (tagLower == "ul") {
        self->ulBulletVisibleStack.push_back(!self->css().isListStyleNone(tagLower, classAttr, idAttr, styleAttr));
        self->ulBulletVisibleDepths.push_back(self->depth);
      } else if (tagLower == "li") {
        bool showBullet = !self->ulBulletVisibleStack.empty() && self->ulBulletVisibleStack.back();
        if (self->css().hasListStyleSpecified(tagLower, classAttr, idAttr, styleAttr)) {
          showBullet = !self->css().isListStyleNone(tagLower, classAttr, idAttr, styleAttr);
        }
        self->pendingListMarker_ = showBullet;
        self->listMarkerIndentPx_ = 0;
        if (showBullet) {
          self->pendingListMarkerX_ = static_cast<int16_t>(self->activeBlockContentX());
          self->listMarkerIndentPx_ = std::max(1, self->renderer.text.getLineHeight(self->activeBlockFontId()));
          self->currentCssInsetLeftPx += self->listMarkerIndentPx_;
          self->captureCurrentTextBlockBox();
        }
      }
    }
  }

  if (matches(name, SKIP_TAGS, NUM_SKIP_TAGS)) {
    self->skipUntilDepth = self->depth;
  }







  if (isBlockLikeElement && self->currentTextBlock) {
    if (tagLower == "p") {

      self->currentBlockLineHeightPx = 0;
    }
    const float cssLineHeightEm = self->css().getLineHeightEm(tagLower, classAttr, idAttr, styleAttr);
    if (tagLower != "p" && cssLineHeightEm > 0.0f) {
      self->currentBlockLineHeightPx = std::max(
          1, static_cast<int>(std::lround(self->renderer.text.getLineHeight(self->activeBlockFontId()) *
                                           cssLineHeightEm)));
    }
  }

  if (followCssParagraphLayout || tagLower != "p") {
    const TextBlock::Style pushedCssStyle = elementHasExplicitTextAlign ? elementCssStyle : inheritedCssStyle;
    self->cssAlignmentStack.push_back(pushedCssStyle);
    self->cssAlignmentExplicitStack.push_back(
        elementHasExplicitTextAlign ||
        (!self->cssAlignmentExplicitStack.empty() && self->cssAlignmentExplicitStack.back()));
    self->cssAlignmentDepths.push_back(self->depth);
  }
  self->depth += 1;
}

/**
 * Expat default-handler runs for entity references and other non–CDATA segments.
 * Only known `&...;` entities are expanded into layout text; everything else is ignored so markup/DOCTYPE noise
 * and unknown entity spellings do not appear on the page.
 */
void XMLCALL ChapterHtmlSlimParser::defaultHandlerExpand(void* userData, const XML_Char* s, int len) {
  if (s == nullptr || len <= 0) {
    return;
  }
  if (len >= 3 && s[0] == static_cast<XML_Char>('&') && s[len - 1] == static_cast<XML_Char>(';')) {
    const char* const entity = reinterpret_cast<const char*>(s);
    const char* const utf8 = lookupHtmlEntity(entity, static_cast<size_t>(len));
    if (utf8 != nullptr) {
      characterData(userData, reinterpret_cast<const XML_Char*>(utf8), static_cast<int>(strlen(utf8)));
    }
    return;
  }
}

/**
 * XML parser callback for character data.
 * @param userData Pointer to the parser instance
 * @param s Character data
 * @param len Length of character data
 */
void XMLCALL ChapterHtmlSlimParser::characterData(void* userData, const XML_Char* s, int len) {
  auto* self = static_cast<ChapterHtmlSlimParser*>(userData);
  if (self->watermarkUntilDepth_ != INT_MAX) return;
  if (self->inTable_) {
    self->appendTableText(s, len);
    return;
  }
  if (self->skipUntilDepth < self->depth) return;

  std::string filteredWatermarkText;
  if (self->hideWatermark_ && s != nullptr && len > 0) {
    filteredWatermarkText.assign(reinterpret_cast<const char*>(s), static_cast<size_t>(len));
    std::string lower = filteredWatermarkText;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    constexpr const char* kWatermark = "oceanofpdf.com";
    constexpr size_t kWatermarkLength = 14;
    size_t match = lower.find(kWatermark);
    while (match != std::string::npos) {
      filteredWatermarkText.erase(match, kWatermarkLength);
      lower.erase(match, kWatermarkLength);
      match = lower.find(kWatermark, match);
    }
    if (filteredWatermarkText.empty()) return;
    s = reinterpret_cast<const XML_Char*>(filteredWatermarkText.c_str());
    len = static_cast<int>(filteredWatermarkText.size());
  }



  if (self->currentDecorativeDivider_ && self->partWordBufferIndex == 0 && len == 6 &&
      std::memcmp(s, "\xE2\x80\x94\xE2\x80\x94", 6) == 0) {
    std::memcpy(self->partWordBuffer, "\xE2\x80\x94", 3);
    self->partWordBufferIndex = 3;
    self->flushPartWordBuffer();
    self->nextWordJoinsPrevious = false;
    std::memcpy(self->partWordBuffer, "\xE2\x80\x94", 3);
    self->partWordBufferIndex = 3;
    self->flushPartWordBuffer();
    return;
  }

  std::string sceneBreakText;
  if ((!self->currentTextBlock || self->currentTextBlock->isEmpty()) &&
      isSceneBreakMarker(std::string(reinterpret_cast<const char*>(s), static_cast<size_t>(len)), &sceneBreakText)) {
    self->addCenteredDivider(sceneBreakText.c_str());
    return;
  }

  for (int i = 0; i < len; i++) {
    const int whitespaceLength = utf8WhitespaceLength(s, i, len);
    if (whitespaceLength > 0) {
      if (!self->inDropCap) {
        self->flushPartWordBuffer();
        self->nextWordJoinsPrevious = false;
      }
      self->whitespaceSinceLastWord = true;
      i += whitespaceLength - 1;
      continue;
    }

    if (s[i] == (XML_Char)0xEF && i + 2 < len && s[i + 1] == (XML_Char)0xBB && s[i + 2] == (XML_Char)0xBF) {
      i += 2;
      continue;
    }

    if (self->pendingListMarker_ && self->partWordBufferIndex == 0) {
      self->pendingListMarker_ = false;
      if (!self->currentPage) self->currentPage.reset(new Page());
      self->currentPage->elements.emplace_back(
          new PageListMarker("\xC2\xB7", self->pendingListMarkerX_, self->currentPageNextY, self->activeBlockFontId()));
    }

    if (!self->inDropCap && self->partWordBufferIndex >= MAX_WORD_SIZE) {
      self->flushPartWordBuffer();
    }
    if (self->partWordBufferIndex >= MAX_WORD_SIZE) {
      continue;
    }
    self->partWordBuffer[self->partWordBufferIndex++] = s[i];

    if (self->inDropCap && endsWithCompleteUtf8Codepoint(self->partWordBuffer, self->partWordBufferIndex) &&
        countUtf8Codepoints(self->partWordBuffer, self->partWordBufferIndex) >=
            desiredDropCapCodepoints(self->partWordBuffer, self->partWordBufferIndex,
                                     self->dropCapConsumeWholeContainer)) {
      self->flushPartWordBuffer();
    }
  }

  if (self->currentTextBlock && self->currentTextBlock->size() > STREAMING_TEXTBLOCK_WORD_LIMIT) {
    self->currentTextBlock->layoutAndExtractLines(
        self->renderer, self->activeBlockFontId(),
        static_cast<uint16_t>(std::max(1, self->currentTextBlockContentWidth)),
        [self](TextBlock&& textBlock) { self->addLineToPage(std::move(textBlock)); }, false);
  }
}

/**
 * XML parser callback for closing element tags.
 * @param userData Pointer to the parser instance
 * @param name Element name
 */
void XMLCALL ChapterHtmlSlimParser::endElement(void* userData, const XML_Char* name) {
  auto* self = static_cast<ChapterHtmlSlimParser*>(userData);

  if (self->watermarkUntilDepth_ != INT_MAX) {
    if (self->depth > self->watermarkUntilDepth_ + 1) {
      --self->depth;
      return;
    }
    // startElement normalizes the tag before recognizing a watermark link.
    // Match the closing tag the same way so XHTML using <A> cannot leave the
    // parser in watermark-skip mode for the remainder of the chapter.
    if (self->depth == self->watermarkUntilDepth_ + 1 && equalsAsciiInsensitive(name, "a")) {
      --self->depth;
      self->watermarkUntilDepth_ = INT_MAX;
      return;
    }
    --self->depth;
    return;
  }

  if (strcmp(name, "li") == 0) {
    self->pendingListMarker_ = false;
    self->currentCssInsetLeftPx -= self->listMarkerIndentPx_;
    self->listMarkerIndentPx_ = 0;
  }

  if (self->inTable_) {
    if (strcmp(name, "td") == 0 || strcmp(name, "th") == 0) {
      self->flushCurrentTableCell();
      self->tableCellDepth_ = INT_MAX;
    } else if (strcmp(name, "tr") == 0) {
      self->flushCurrentTableRow();
      self->tableRowDepth_ = INT_MAX;
    }
    self->depth -= 1;
    if (strcmp(name, "table") == 0 && self->tableDepth_ == self->depth) {
      self->inTable_ = false;
      self->tableDepth_ = INT_MAX;
      self->tableRowDepth_ = INT_MAX;
      self->tableCellDepth_ = INT_MAX;
      self->addTableToPage();
    }
    return;
  }

  if (self->partWordBufferIndex > 0) {
    if (equalsAsciiInsensitive(name, "a") || matches(name, BLOCK_TAGS, NUM_BLOCK_TAGS) ||
        matches(name, HEADER_TAGS, NUM_HEADER_TAGS) ||
        matches(name, BOLD_TAGS, NUM_BOLD_TAGS) || matches(name, ITALIC_TAGS, NUM_ITALIC_TAGS) || self->depth == 1) {
      self->flushPartWordBuffer();
    }
  }
  const int closingDepth = self->depth - 1;
  if (self->partWordBufferIndex > 0 && !self->cssFontStyleStack.empty() &&
      self->cssFontStyleStack.back().depth == closingDepth) {
    const bool closingBold = self->cssFontStyleStack.back().bold;
    const bool closingItalic = self->cssFontStyleStack.back().italic;
    const bool parentBold =
        self->cssFontStyleStack.size() >= 2 ? self->cssFontStyleStack[self->cssFontStyleStack.size() - 2].bold : false;
    const bool parentItalic = self->cssFontStyleStack.size() >= 2
                                  ? self->cssFontStyleStack[self->cssFontStyleStack.size() - 2].italic
                                  : false;
    if (closingBold != parentBold || closingItalic != parentItalic) {
      self->flushPartWordBuffer();
      self->nextWordJoinsPrevious = true;
    }
  }
  if (self->partWordBufferIndex > 0 &&
      (self->superscriptUntilDepth == closingDepth || self->subscriptUntilDepth == closingDepth)) {
    self->flushPartWordBuffer();
    self->nextWordJoinsPrevious = true;
  }

  if (matches(name, HEADER_TAGS, NUM_HEADER_TAGS)) {
    if (self->currentTextBlock && !self->currentTextBlock->isEmpty()) {
      self->makePages();
    } else if (self->currentBlockSpacingFromCss) {
      self->applyMinHeightPadding();
      if (!self->currentBlockUsesBorderBox) {
        if (self->currentBlockPaddingBottomPx > 0) {
          self->applyVerticalSpacing(self->currentBlockPaddingBottomPx);
        }
        if (self->currentBlockBorderBottomPx > 0) {
          self->addCssBorderLine(self->currentBlockBorderBottomPx, self->currentBlockBorderBottomStyle);
        }
        if (self->currentBlockMarginBottomPx > 0) {
          self->applyVerticalSpacing(self->currentBlockMarginBottomPx);
        }
      }
      self->currentBlockMarginBottomPx = 0;
      self->currentBlockPaddingTopPx = 0;
      self->currentBlockPaddingBottomPx = 0;
      self->currentBlockBorderTopPx = 0;
      self->currentBlockBorderBottomPx = 0;
      self->currentBlockBorderLeftPx = 0;
      self->currentBlockBorderRightPx = 0;
      self->currentBlockBorderTopStyle = 0;
      self->currentBlockBorderBottomStyle = 0;
      self->currentBlockBorderLeftStyle = 0;
      self->currentBlockBorderRightStyle = 0;
      self->currentBlockUsesBorderBox = false;
      self->currentBlockShrinkBorderBoxToContent = false;
      self->currentBlockHorizontalChromePx = 0;
      self->currentBlockMinHeightPx = 0;
      self->currentBlockLineHeightPx = 0;
      self->currentBlockFontId = -1;
      self->currentBlockBottomSpacingPx = 0;
      self->currentBlockSpacingFromCss = false;
      self->pendingTopBorderElem_ = nullptr;
    }
    self->inHeader = false;
  }

  self->depth -= 1;

  if (!self->blockClosingStack.empty() && self->blockClosingStack.back().depth == self->depth) {
    const auto blockScope = self->blockClosingStack.back();
    self->blockClosingStack.pop_back();
    if (blockScope.stale && !blockScope.usesBorderBox) {
      if (self->currentTextBlock && !self->currentTextBlock->isEmpty()) {
        self->makePages(true);
      }
      if (blockScope.minHeight > 0 && self->currentPageNextY >= blockScope.contentStartY) {
        const int contentHeight = static_cast<int>(self->currentPageNextY) - static_cast<int>(blockScope.contentStartY);
        if (contentHeight < blockScope.minHeight) {
          self->applyVerticalSpacing(blockScope.minHeight - contentHeight);
        }
      }
      if (blockScope.paddingBottom > 0) {
        self->applyVerticalSpacing(blockScope.paddingBottom);
      }
      if (blockScope.borderBottom > 0) {
        self->addCssBorderLine(blockScope.borderBottom, blockScope.borderBottomStyle);
      }
      if (blockScope.marginBottom > 0) {
        self->applyVerticalSpacing(blockScope.marginBottom);
      }
    }
  }

  if (!self->cssBorderBoxStack.empty() && self->cssBorderBoxStack.back().depth == self->depth) {
    if (!self->cssBorderBoxStack.back().finalized && self->currentTextBlock && !self->currentTextBlock->isEmpty()) {
      if (self->cssBorderBoxStack.back().stale) {
        self->makePages(true);
      } else {
        self->makePages();
      }
    }
    auto scope = self->cssBorderBoxStack.back();
    if (!scope.finalized) {
      if (!scope.shrinkToContent) {
        self->tightenBeforeBottomBorder(scope.borderBottom, scope.paddingBottom);
      }
      if (scope.paddingBottom > 0) {
        self->applyVerticalSpacing(scope.paddingBottom);
      } else if (scope.borderBottom > 0) {
        self->applyVerticalSpacing(self->cssBorderInnerGapPx());
      }
      self->applyVerticalSpacing(reservedBorderThickness(scope.borderBottom, scope.borderBottomStyle));



      if (scope.elem && !scope.shrinkToContent && self->currentPageNextY >= scope.y) {
        scope.elem->setGeometry(scope.x, scope.y, scope.width,
                                static_cast<int16_t>(std::max<int>(
                                    1, static_cast<int>(self->currentPageNextY) - static_cast<int>(scope.y))));
      }
      if (scope.marginBottom > 0) {
        self->applyVerticalSpacing(scope.marginBottom);
      }





      if (scope.elem && scope.shrinkToContent && self->currentPageNextY >= scope.y) {
        int16_t finalWidth = scope.width;
        if (self->currentTextBlock && !self->currentTextBlock->isEmpty()) {
          const int contentWidth = static_cast<int>(self->currentTextBlock->maxLineContentWidth());
          if (contentWidth > 0) {
            finalWidth = static_cast<int16_t>(std::max<int>(1, std::min<int>(scope.width,
                                                                               contentWidth + scope.horizontalChrome)));
          }
        }
        scope.elem->setGeometry(scope.x, scope.y, finalWidth,
                                static_cast<int16_t>(std::max<int>(1, static_cast<int>(self->currentPageNextY) -
                                                                          static_cast<int>(scope.y))));
        scope.finalized = true;
      }
    }
    const bool completedBorderBox = scope.finalized;
    self->cssBorderBoxStack.pop_back();



    if (completedBorderBox) {
      self->currentTextBlock.reset();
    }
  }

  if (!self->cssHorizontalInsetStack.empty() && self->cssHorizontalInsetStack.back().depth == self->depth) {
    const auto scope = self->cssHorizontalInsetStack.back();
    self->currentCssInsetLeftPx = std::max(0, self->currentCssInsetLeftPx - scope.left);
    self->currentCssInsetRightPx = std::max(0, self->currentCssInsetRightPx - scope.right);
    self->cssHorizontalInsetStack.pop_back();
  }

  if (!self->cssDisplayBlockDepths.empty() && self->cssDisplayBlockDepths.back() == self->depth) {
    self->cssDisplayBlockDepths.pop_back();
  }
  if (!self->ulBulletVisibleDepths.empty() && self->ulBulletVisibleDepths.back() == self->depth) {
    self->ulBulletVisibleStack.pop_back();
    self->ulBulletVisibleDepths.pop_back();
  }
  if (!self->listNoIndentDepths_.empty() && self->listNoIndentDepths_.back() == self->depth) {
    self->listNoIndentDepths_.pop_back();
  }
  if (!self->inlineXOffsetStack.empty() && self->inlineXOffsetStack.back().depth == self->depth) {
    self->currentInlineXOffsetPx -= self->inlineXOffsetStack.back().offset;
    self->inlineXOffsetStack.pop_back();
  }

  if ((self->paragraphAlignment == EPUB_PARAGRAPH_ALIGNMENT_FOLLOW_CSS || strcmp(name, "p") != 0) &&
      !self->cssAlignmentDepths.empty() &&
      self->cssAlignmentDepths.back() == self->depth) {
    self->cssAlignmentStack.pop_back();
    self->cssAlignmentExplicitStack.pop_back();
    self->cssAlignmentDepths.pop_back();
  }
  if (!self->cssFontStyleStack.empty() && self->cssFontStyleStack.back().depth == self->depth) {
    self->cssFontStyleStack.pop_back();
  }
  if (!self->smallCapsDepths.empty() && self->smallCapsDepths.back() == self->depth) {
    const bool wasSmallCaps = self->smallCapsStack.back();
    const size_t depthCount = self->smallCapsStack.size();
    const bool nowSmallCaps = depthCount >= 2 && self->smallCapsStack[depthCount - 2];
    if (wasSmallCaps != nowSmallCaps && self->partWordBufferIndex > 0) {
      self->flushPartWordBuffer();
      self->nextWordJoinsPrevious = true;
    }
    self->smallCapsDepths.pop_back();
    self->smallCapsStack.pop_back();
  }

  if (self->skipUntilDepth == self->depth) self->skipUntilDepth = INT_MAX;
  if (self->boldUntilDepth == self->depth) self->boldUntilDepth = INT_MAX;
  if (self->italicUntilDepth == self->depth) self->italicUntilDepth = INT_MAX;
  if (self->underlineUntilDepth == self->depth) self->underlineUntilDepth = INT_MAX;
  if (self->superscriptUntilDepth == self->depth) self->superscriptUntilDepth = INT_MAX;
  if (self->subscriptUntilDepth == self->depth) self->subscriptUntilDepth = INT_MAX;
  if (self->footnoteLinkUntilDepth == self->depth) {
    self->footnoteLinkUntilDepth = INT_MAX;
    self->currentFootnoteTarget.clear();
  }

  if (self->dropCapDepth == self->depth) {
    if (self->inDropCap && self->partWordBufferIndex > 0) {
      self->flushPartWordBuffer();
    }
    self->inDropCap = false;
    self->dropCapDepth = INT_MAX;
    self->dropCapConsumeWholeContainer = false;
    self->dropCapLineCount = 3;
    self->dropCapFontSizeEm = 0.0f;
    self->dropCapLineHeightEm = 0.0f;
    self->dropCapTextTone = 1;
  }
  if (strcmp(name, "p") == 0) {
    self->dropCapPageStartMarginPx_ = 0;
    self->currentDecorativeDivider_ = false;
  }
}

/**
 * Reads dimensions from a cached image file.
 * @param path Path to the image file
 * @param w Output parameter for width
 * @param h Output parameter for height
 * @return true if dimensions were successfully read
 */
bool ChapterHtmlSlimParser::getImageDimensions(const std::string& path, int* w, int* h) {
  const uint8_t format = imageFormat(path);
  if (epub.getImageMetadata(path, w, h, format)) {
    return *w > 0 && *h > 0;
  }

  EpubImagePrefetch::IoLock ioLock;
  *w = 0;
  *h = 0;
  const bool valid = ImageRender::getDimensions(path, w, h) && (*w > 0) && (*h > 0);
  epub.setImageMetadata(path, *w, *h, format, valid);
  return valid;
}

/**
 * Adds a single text line to the current page.
 * Handles page breaking when the line exceeds available space.
 * @param line The text block line to add
 */
void ChapterHtmlSlimParser::addLineToPage(TextBlock&& line) {
  const int activeFontId = activeBlockFontId();
  const int lineHeight = currentBlockLineHeightPx > 0
                             ? currentBlockLineHeightPx
                             : renderer.text.getLineHeight(activeFontId) * lineCompression;

  if (line.isEmpty()) return;

  if (currentPageNextY + lineHeight > viewportHeight) {
    finalizeOpenBorderBoxesForPageBreak();
    completeCurrentPage();
    currentPage.reset(new Page());
    currentPageNextY = 0;
    restartOpenBorderBoxesAfterPageBreak();
  }

  if (!currentPage) currentPage.reset(new Page());

  if (!currentPage->elements.empty() && currentPage->elements.back()->getTag() == TAG_PageDropCap &&
      line.getWordCount() > 0) {
    auto* dropCap = static_cast<PageDropCap*>(currentPage->elements.back().get());
    size_t firstTextWord = 0;
    while (firstTextWord < line.getWordCount() && line.getWordAt(firstTextWord).empty()) {
      ++firstTextWord;
    }
    if (firstTextWord < line.getWordCount()) {
      const int dropCapWidth = renderer.text.getUntranslatedWidth(dropCap->getDropCapFontId(), dropCap->getDropCapText().c_str(),
                                                      dropCap->getStyle()) + 3;
      const int firstWordX = currentTextBlockContentX + line.getWordXAt(firstTextWord);
      dropCap->xPos = static_cast<int16_t>(std::max(0, firstWordX - dropCapWidth));
    }
  }

  if (inHeader || currentBlockFontId >= 0) {
    const int feId = currentBlockFontId >= 0 ? currentBlockFontId : headerFontId;
    currentPage->elements.emplace_back(new PageHeader(std::move(line), currentTextBlockContentX, currentPageNextY, feId));
  } else if (line.hasSmallCaps()) {
    currentPage->elements.emplace_back(
        new PageSmallCaps(std::move(line), currentTextBlockContentX, currentPageNextY, fontId));
  } else {
    currentPage->elements.emplace_back(new PageLine(std::move(line), currentTextBlockContentX, currentPageNextY));
  }

  currentPageNextY += lineHeight;
}

void ChapterHtmlSlimParser::finalizeOpenBorderBoxesForPageBreak() {
  if (!currentPage || cssBorderBoxStack.empty()) {
    return;
  }
  for (auto& scope : cssBorderBoxStack) {
    if (!scope.elem) {
      continue;
    }
    const int bottomLimit = std::max<int>(scope.y + 1, std::min<int>(viewportHeight, currentPageNextY));
    scope.elem->setGeometry(scope.x, scope.y, scope.width,
                            static_cast<int16_t>(std::max<int>(1, bottomLimit - static_cast<int>(scope.y))));
  }
}

void ChapterHtmlSlimParser::restartOpenBorderBoxesAfterPageBreak() {
  if (cssBorderBoxStack.empty()) {
    return;
  }
  if (!currentPage) {
    currentPage.reset(new Page());
  }
  for (auto& scope : cssBorderBoxStack) {
    auto borderBox = std::unique_ptr<PageCssBorderBox>(new PageCssBorderBox(
        scope.x, 0, scope.width, 1, scope.borderTop, scope.borderRight, scope.borderBottom, scope.borderLeft,
        scope.borderTopStyle, scope.borderRightStyle, scope.borderBottomStyle, scope.borderLeftStyle));
    scope.elem = borderBox.get();
    scope.y = 0;
    scope.finalized = false;
    currentPage->elements.push_back(std::move(borderBox));
  }
}

void ChapterHtmlSlimParser::completeCurrentPage() {
  if (!currentPage || currentPage->elements.empty()) {
    return;
  }
  finalizeOpenBorderBoxesForPageBreak();

  if (currentPage->elements.size() == 1 && currentPage->elements[0]->getTag() == TAG_PageImage) {
    auto& img = static_cast<PageImage&>(*currentPage->elements[0]);



    if (!img.isTopAligned()) {
      const int extraSpace = viewportHeight - img.getHeight();
      if (extraSpace > 0) {
        img.yPos = static_cast<int16_t>(extraSpace / 2);
      }
    }
  }

  currentPage->trimElementStorage();
  completePageFn(std::move(currentPage));
  for (auto& scope : cssBorderBoxStack) {
    scope.elem = nullptr;
  }
  pendingTopBorderElem_ = nullptr;
  pendingBorderBoxElem_ = nullptr;
}

void ChapterHtmlSlimParser::addCenteredDivider(const char* text) {
  if (currentTextBlock && !currentTextBlock->isEmpty()) {
    makePages();
  }

  const int activeFontId = inHeader ? headerFontId : fontId;
  const int lineHeight = renderer.text.getLineHeight(activeFontId) * lineCompression;
  const int spacer = std::max(6, lineHeight / 2);
  applyVerticalSpacing(spacer);

  auto divider = std::make_shared<ParsedText>(TextBlock::CENTER_ALIGN, false, false, false, false);
  divider->addWord(text, EpdFontFamily::BOLD, false);
  divider->layoutAndExtractLines(renderer, activeFontId, viewportWidth,
                                 [this](TextBlock&& textBlock) { addLineToPage(std::move(textBlock)); });

  applyVerticalSpacing(spacer);
}

void ChapterHtmlSlimParser::addHorizontalRule(const std::string& tagLower, const std::string& classAttr,
                                              const std::string& idAttr, const std::string& styleAttr) {
  if (css().isDisplayNone(tagLower, classAttr, idAttr, styleAttr)) {
    return;
  }

  if (currentTextBlock && !currentTextBlock->isEmpty()) {
    makePages();
  }

  const bool applyCssTextLayout = shouldApplyCssTextLayout(tagLower);
  const int spacingTop = applyCssTextLayout
                             ? css().getParagraphSpacingTopPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth,
                                                              viewportHeight)
                             : 0;
  const int spacingBottom = applyCssTextLayout
                                ? css().getParagraphSpacingBottomPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth,
                                                                    viewportHeight)
                                : 0;
  const int defaultHrGap = (renderer.text.getLineHeight(fontId) / 2) + 5;
  auto applyHrTopSpacing = [&]() {
    if (spacingTop > 0 && currentPageNextY > 0) {
      applyVerticalSpacing(spacingTop);
    }
  };

  bool renderedRule = false;
  const std::string bgInternalPath = css().getBackgroundImagePath(tagLower, classAttr, idAttr, styleAttr, internalPath);
  if (!bgInternalPath.empty()) {
    const std::string cacheImgPath = epub.getCacheImgPath(bgInternalPath);
    int imgW = 0;
    int imgH = 0;
    if (ensureImageCached(bgInternalPath, cacheImgPath, &imgW, &imgH) && imgW > 0 && imgH > 0) {
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
      int sourceW = 0;
      int sourceH = 0;
      if (epub.probeImageDimensions(bgInternalPath, &sourceW, &sourceH) && sourceW > imgW && sourceH > imgH) {
        imgW = sourceW;
        imgH = sourceH;
      }
#endif
      const int cssWidth = css().getWidth(classAttr, idAttr, styleAttr, viewportWidth, viewportHeight, tagLower);
      const int cssHeight = css().getHeight(classAttr, idAttr, styleAttr, viewportWidth, viewportHeight, tagLower);
      if (cssWidth > 0 && cssHeight > 0) {
        imgW = cssWidth;
        imgH = cssHeight;
      } else if (cssWidth > 0) {
        imgH = std::max(1, static_cast<int>((static_cast<int64_t>(imgH) * cssWidth) / std::max(1, imgW)));
        imgW = cssWidth;
      }
      if (imgW > viewportWidth) {
        imgH = std::max(1, static_cast<int>((static_cast<int64_t>(imgH) * viewportWidth) / std::max(1, imgW)));
        imgW = viewportWidth;
      }
      if (imgH > viewportHeight) {
        imgW = std::max(1, static_cast<int>((static_cast<int64_t>(imgW) * viewportHeight) / std::max(1, imgH)));
        imgH = viewportHeight;
      }
      applyHrTopSpacing();
      if (spacingTop <= 0 && currentPageNextY > 0) {
        applyVerticalSpacing(defaultHrGap);
      }
      addImageToPage(cacheImgPath, bgInternalPath, imgW, imgH, cssHeight > 0 ? cssHeight : -1);
      renderedRule = true;
    }
  }

  if (!renderedRule) {
    const int borderTop = css().getBorderTopPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth, viewportHeight);
    const int borderBottom =
        css().getBorderBottomPx(tagLower, classAttr, idAttr, styleAttr, viewportWidth, viewportHeight);
    if (borderTop > 0 || borderBottom > 0) {
      const int cssHeight = css().getHeight(classAttr, idAttr, styleAttr, viewportWidth, viewportHeight, tagLower);
      applyHrTopSpacing();
      if (borderTop > 0) {
        addCssBorderLine(borderTop, borderStyleCodeFromKeyword(
                                        css().getBorderStyleKeyword("top", classAttr, idAttr, styleAttr, tagLower)));
      }
      if (cssHeight > borderTop + borderBottom) {
        applyVerticalSpacing(cssHeight - borderTop - borderBottom);
      }
      if (borderBottom > 0) {
        addCssBorderLine(borderBottom, borderStyleCodeFromKeyword(css().getBorderStyleKeyword(
                                           "bottom", classAttr, idAttr, styleAttr, tagLower)));
      }
      renderedRule = true;
    }
  }

  if (!renderedRule) {
    return;
  }

  if (spacingBottom > 0) {
    applyVerticalSpacing(spacingBottom);
  }
}

/**
 * Converts the current text block into page lines.
 * Extracts lines based on viewport width and adds them to the current page.
 */
void ChapterHtmlSlimParser::makePages(bool deferClosingSpacingToCaller) {
  if (!currentTextBlock) return;

  if (!currentPage) {
    currentPage.reset(new Page());
    currentPageNextY = 0;
  }

  const int lineHeight = renderer.text.getLineHeight(fontId) * lineCompression;
  const bool centerBorder = (currentTextBlock->getStyle() == TextBlock::CENTER_ALIGN);
  const int readerParagraphGap = (extraParagraphSpacing && !deferClosingSpacingToCaller) ? lineHeight / 2 : 0;
  int shrinkToContentEndY = -1;

  std::vector<TextBlock> shrinkToContentLines;
  if (currentBlockShrinkBorderBoxToContent) {
    currentTextBlock->layoutAndExtractLines(
        renderer, activeBlockFontId(), static_cast<uint16_t>(std::max(1, currentTextBlockContentWidth)),
        [&shrinkToContentLines](TextBlock&& textBlock) {
          shrinkToContentLines.emplace_back(std::move(textBlock));
        });




    const int blockLineHeight = renderer.text.getLineHeight(activeBlockFontId()) * lineCompression;
    shrinkToContentEndY = static_cast<int>(currentBlockContentStartY) +
                          static_cast<int>(shrinkToContentLines.size()) * blockLineHeight;
    const int bottomChrome = currentBlockPaddingBottomPx > 0
                                 ? currentBlockPaddingBottomPx
                                 : (currentBlockBorderBottomPx > 0 ? cssBorderInnerGapPx() : 0) +
                                       reservedBorderThickness(currentBlockBorderBottomPx, currentBlockBorderBottomStyle);
    const int requiredEndY = static_cast<int>(currentPageNextY) +
                             static_cast<int>(shrinkToContentLines.size()) * blockLineHeight + bottomChrome;
    if (!shrinkToContentLines.empty() && requiredEndY > viewportHeight && pendingBorderBoxElem_ && currentPage &&
        !currentPage->elements.empty() && currentPage->elements.back().get() == pendingBorderBoxElem_) {
      std::unique_ptr<PageElement> openBorder = std::move(currentPage->elements.back());
      currentPage->elements.pop_back();
      completeCurrentPage();
      currentPage.reset(new Page());
      currentPageNextY = 0;

      auto* borderBox = static_cast<PageCssBorderBox*>(openBorder.get());
      currentBlockBorderBoxY = 0;
      borderBox->setGeometry(currentBlockBorderBoxX, 0, currentBlockBorderBoxW, 1);
      pendingBorderBoxElem_ = borderBox;
      currentPage->elements.push_back(std::move(openBorder));
      if (!cssBorderBoxStack.empty() && cssBorderBoxStack.back().elem == nullptr) {
        cssBorderBoxStack.back().elem = pendingBorderBoxElem_;
        cssBorderBoxStack.back().x = currentBlockBorderBoxX;
        cssBorderBoxStack.back().y = 0;
        cssBorderBoxStack.back().finalized = false;
      }
      applyVerticalSpacing(reservedBorderThickness(currentBlockBorderTopPx, currentBlockBorderTopStyle));
      applyVerticalSpacing(currentBlockPaddingTopPx);
      currentBlockContentStartY = currentPageNextY;
    }

    for (auto& line : shrinkToContentLines) {
      addLineToPage(std::move(line));
    }
  } else {
    currentTextBlock->layoutAndExtractLines(
        renderer, activeBlockFontId(), static_cast<uint16_t>(std::max(1, currentTextBlockContentWidth)),
        [this](TextBlock&& textBlock) { addLineToPage(std::move(textBlock)); });
  }

  const int contentBorderWidth = static_cast<int>(currentTextBlock->maxLineContentWidth());
  if (pendingTopBorderElem_) {
    finalizeBorderWidth(pendingTopBorderElem_, contentBorderWidth, centerBorder);
    pendingTopBorderElem_ = nullptr;
  }

  if (currentBlockSpacingFromCss && !deferClosingSpacingToCaller) {
    if (currentBlockShrinkBorderBoxToContent && currentPageNextY > currentBlockContentStartY) {
      const int activeFontId = activeBlockFontId();
      const int blockLineHeight = renderer.text.getLineHeight(activeFontId) * lineCompression;
      const int lowerLineGap =
          std::max(0, blockLineHeight - renderer.text.getLineHeight(activeFontId)) +
          renderer.text.getGlyphBottomInset(activeFontId, '0', EpdFontFamily::REGULAR);
      currentPageNextY = static_cast<int16_t>(
          std::max<int>(currentBlockContentStartY + 1, static_cast<int>(currentPageNextY) - lowerLineGap));
    } else if (!currentBlockShrinkBorderBoxToContent) {
      tightenBeforeBottomBorder(currentBlockBorderBottomPx, currentBlockPaddingBottomPx);
    }
    applyMinHeightPadding();
    if (currentBlockPaddingBottomPx > 0) {
      applyVerticalSpacing(currentBlockPaddingBottomPx);
    } else if (currentBlockBorderBottomPx > 0) {
      applyVerticalSpacing(cssBorderInnerGapPx());
    }
    if (currentBlockUsesBorderBox) {
      applyVerticalSpacing(reservedBorderThickness(currentBlockBorderBottomPx, currentBlockBorderBottomStyle));
      if (pendingBorderBoxElem_ && currentPageNextY >= currentBlockBorderBoxY) {
        int16_t finalBoxX = currentBlockBorderBoxX;
        int16_t finalBoxW = currentBlockBorderBoxW;
        if (currentBlockShrinkBorderBoxToContent && contentBorderWidth > 0) {
          finalBoxW = static_cast<int16_t>(
              std::max<int>(1, std::min<int>(currentBlockBorderBoxW, contentBorderWidth + currentBlockHorizontalChromePx)));
        }
        int finalBoxEndY = static_cast<int>(currentPageNextY);
        if (currentBlockShrinkBorderBoxToContent && shrinkToContentEndY > currentBlockBorderBoxY) {
          const int bubbleBottomChrome = currentBlockPaddingBottomPx > 0
                                             ? currentBlockPaddingBottomPx
                                             : (currentBlockBorderBottomPx > 0 ? cssBorderInnerGapPx() : 0) +
                                                   reservedBorderThickness(currentBlockBorderBottomPx,
                                                                            currentBlockBorderBottomStyle);
          finalBoxEndY = std::min(finalBoxEndY, shrinkToContentEndY + bubbleBottomChrome);
        }
        pendingBorderBoxElem_->setGeometry(
            finalBoxX, currentBlockBorderBoxY, finalBoxW,
            static_cast<int16_t>(std::max<int>(1, finalBoxEndY - currentBlockBorderBoxY)));
        for (auto it = cssBorderBoxStack.rbegin(); it != cssBorderBoxStack.rend(); ++it) {
          if (it->elem == pendingBorderBoxElem_) {
            it->finalized = true;
            it->x = finalBoxX;
            it->width = finalBoxW;
            break;
          }
        }
      }
      pendingBorderBoxElem_ = nullptr;
    } else if (currentBlockBorderBottomPx > 0) {
      auto bottomElem = addCssBorderLine(currentBlockBorderBottomPx, currentBlockBorderBottomStyle);
      finalizeBorderWidth(bottomElem, contentBorderWidth, centerBorder);
    }
    int outsideBottomGap = 0;
    if (currentBlockMarginBottomPx > 0) {
      applyVerticalSpacing(currentBlockMarginBottomPx);
      outsideBottomGap += currentBlockMarginBottomPx;
    }
    if (currentBlockBottomSpacingPx > 0) {
      applyVerticalSpacing(currentBlockBottomSpacingPx);
      outsideBottomGap += currentBlockBottomSpacingPx;
    }
    if (readerParagraphGap > outsideBottomGap) {
      applyVerticalSpacing(readerParagraphGap - outsideBottomGap);
    }
  } else if (readerParagraphGap > 0) {
    applyVerticalSpacing(readerParagraphGap);
  }
  currentBlockMarginBottomPx = 0;
  currentBlockPaddingTopPx = 0;
  currentBlockPaddingBottomPx = 0;
  currentBlockBorderTopPx = 0;
  currentBlockBorderBottomPx = 0;
  currentBlockBorderLeftPx = 0;
  currentBlockBorderRightPx = 0;
  currentBlockBorderTopStyle = 0;
  currentBlockBorderBottomStyle = 0;
  currentBlockBorderLeftStyle = 0;
  currentBlockBorderRightStyle = 0;
  currentBlockUsesBorderBox = false;
  currentBlockShrinkBorderBoxToContent = false;
  currentBlockHorizontalChromePx = 0;
  currentBlockBorderBoxX = 0;
  currentBlockBorderBoxY = 0;
  currentBlockBorderBoxW = 0;
  pendingBorderBoxElem_ = nullptr;
  currentBlockMinHeightPx = 0;
  currentBlockLineHeightPx = 0;
  currentBlockFontId = -1;
}

/**
 * Ensures an image is cached in a renderable format.
 * If skipImages is true, only returns true for already-cached images.
 * @param internalPath Original image path within EPUB
 * @param cacheImgPath Target path for cached image
 * @param w Output parameter for image width
 * @param h Output parameter for image height
 * @return true if image is available in cache
 */
bool ChapterHtmlSlimParser::ensureImageCached(const std::string& internalPath, const std::string& cacheImgPath, int* w,
                                              int* h) {
  const bool cacheIsJpeg = hasJpegExt(cacheImgPath);
  const bool cacheIsPng = hasPngExt(cacheImgPath);
  const uint8_t format = imageFormat(cacheImgPath);

  if (epub.getImageMetadata(cacheImgPath, w, h, format) && *w > 0 && *h > 0) {
    return true;
  }

  bool cacheExists = false;
  {
    EpubImagePrefetch::IoLock ioLock;
    cacheExists = SdMan.exists(cacheImgPath.c_str());
  }
  if (cacheExists) {
    if (getImageDimensions(cacheImgPath, w, h)) {
      return true;
    }
    epub.invalidateImageMetadata(cacheImgPath);
    {
      EpubImagePrefetch::IoLock ioLock;
      SdMan.remove(cacheImgPath.c_str());
    }
  }

  if (skipImages) {
    return false;
  }

  epub.invalidateImageMetadata(cacheImgPath);
  const bool result = (cacheIsJpeg || cacheIsPng || hasBmpExt(internalPath))
                          ? epub.extractItemToPath(internalPath, cacheImgPath, 16 * 1024)
                          : epub.extractAndConvertImage(internalPath, cacheImgPath, viewportWidth, 0);

  if (result) {
    if (++imageExtractCountForYield_ % 2u == 0u) {
      yield();
    }
    if (getImageDimensions(cacheImgPath, w, h)) {
      return true;
    }
    return false;
  }
  return false;
}

bool ChapterHtmlSlimParser::ensureImageFileAvailable(const std::string& internalPath, const std::string& cacheImgPath) {
  {
    EpubImagePrefetch::IoLock ioLock;
    if (SdMan.exists(cacheImgPath.c_str())) {
      return true;
    }
  }

  if (skipImages) {
    return false;
  }

  const bool rawRenderable = hasJpegExt(internalPath) || hasPngExt(internalPath) || hasBmpExt(internalPath);
  const bool result = rawRenderable ? epub.extractItemToPath(internalPath, cacheImgPath, 16 * 1024)
                                    : epub.extractAndConvertImage(internalPath, cacheImgPath, viewportWidth, 0);
  if (result && ++imageExtractCountForYield_ % 2u == 0u) {
    yield();
  }
  return result;
}

/**
 * Adds an image to the current page layout.
 * Handles scaling, centering, and special handling for extra-large images.
 * @param bmpPath Path to the cached BMP image
 * @param imgW Original image width
 * @param imgH Original image height
 */
namespace {
bool shouldUseGrayscaleForImageDimensions(const int imgW, const int imgH) {
  if (imgW <= 0 || imgH <= 0) {
    return false;
  }
  constexpr int kMinGrayscaleImageDim = 100;
  return imgW >= kMinGrayscaleImageDim && imgH >= kMinGrayscaleImageDim;
}
}

void ChapterHtmlSlimParser::addImageToPage(const std::string& cachePath, const std::string& sourcePath, int imgW,
                                           int imgH, int reservedHeight, const bool topAligned) {
  const int layoutHeight = std::max(imgH, reservedHeight);
  bool isExtraLarge = (imgW >= viewportWidth * 0.95 && imgH >= viewportHeight * 0.65);
  const bool grayscale = shouldUseGrayscaleForImageDimensions(imgW, imgH);

  const auto addPlacedImage = [this, &cachePath, &sourcePath, imgW, imgH, grayscale, topAligned](const int16_t x,
                                                                                                  const int16_t y) {
    auto image = std::unique_ptr<PageImage>(new PageImage(cachePath, sourcePath, imgW, imgH, x, y, grayscale, topAligned));
    PageImage* rawImage = image.get();
    currentPage->elements.push_back(std::move(image));
    if (warmImageDisplayCache) {
      ImageRenderMode mode = warmImageRenderMode;
      bool quality = warmImageQuality;
      if (mode != ImageRenderMode::TwoBit) quality = false;
      rawImage->warmDisplayCache(renderer, 0, warmImageYOffset, mode, quality);
    }
  };

  if (currentTextBlock && !currentTextBlock->isEmpty()) {
    makePages();
  }

  if (isExtraLarge) {
    if (currentPage && !currentPage->elements.empty()) {
      completeCurrentPage();
      currentPageNextY = 0;
    }

    currentPage.reset(new Page());
    currentPageNextY = 0;
    addPlacedImage(0, 0);

    currentPageNextY = imgH + (renderer.text.getLineHeight(fontId) / 2);
    int remainingSpace = viewportHeight - currentPageNextY;
    int minTextHeight = renderer.text.getLineHeight(fontId) * lineCompression * 2;

    if (remainingSpace < minTextHeight) {
      completeCurrentPage();
      currentPage.reset(new Page());
      currentPageNextY = 0;
    }

    return;
  }

  if (currentPageNextY + layoutHeight > viewportHeight) {
    if (currentPage && !currentPage->elements.empty()) {
      completeCurrentPage();
    }
    currentPage.reset(new Page());
    currentPageNextY = 0;
  }

  if (!currentPage) {
    currentPage.reset(new Page());
  }

  int xPos = (imgW < viewportWidth) ? (viewportWidth - imgW) / 2 : 0;
  const int yPos = currentPageNextY + std::max(0, (layoutHeight - imgH) / 2);
  addPlacedImage(xPos, yPos);

  currentPageNextY += layoutHeight + (renderer.text.getLineHeight(fontId) / 2);
}

/**
 * Parses the HTML file and builds pages.
 * When skipImageProcessing is true, only processes text and uses existing cached images
 * without converting new ones. Images that aren't already cached will be skipped.
 * @param skipImageProcessing If true, skip converting new images and only process text
 * @return true if parsing was successful, false otherwise
 */
bool ChapterHtmlSlimParser::prepareParse(const bool skipImageProcessing) {
  skipImages = skipImageProcessing;
  imageExtractCountForYield_ = 0;
  cssUsageFilter_ = CssParser::UsageFilter();
  inDropCap = false;
  dropCapDepth = INT_MAX;
  dropCapConsumeWholeContainer = false;
  dropCapLineCount = 3;
  dropCapFontSizeEm = 0.0f;
  dropCapLineHeightEm = 0.0f;
  dropCapTextTone = 1;
  nextWordJoinsPrevious = false;
  cssLoaded = false;
  currentBlockBottomSpacingPx = 0;
  currentBlockSpacingFromCss = false;
  currentBlockMarginBottomPx = 0;
  currentBlockPaddingTopPx = 0;
  currentBlockPaddingBottomPx = 0;
  currentBlockBorderBottomPx = 0;
  currentBlockBorderBottomStyle = 0;
  currentBlockBorderTopPx = 0;
  currentBlockBorderLeftPx = 0;
  currentBlockBorderRightPx = 0;
  currentBlockBorderTopStyle = 0;
  currentBlockBorderLeftStyle = 0;
  currentBlockBorderRightStyle = 0;
  currentBlockUsesBorderBox = false;
  currentBlockShrinkBorderBoxToContent = false;
  currentBlockHorizontalChromePx = 0;
  currentBlockBorderBoxX = 0;
  currentBlockBorderBoxY = 0;
  currentBlockBorderBoxW = 0;
  currentBlockMinHeightPx = 0;
  currentBlockLineHeightPx = 0;
  currentBlockContentStartY = 0;
  currentBlockFontId = -1;
  cssDisplayBlockDepths.clear();
  ulBulletVisibleStack.clear();
  ulBulletVisibleDepths.clear();
  listNoIndentDepths_.clear();
  inlineXOffsetStack.clear();
  currentInlineXOffsetPx = 0;
  cssHorizontalInsetStack.clear();
  currentCssInsetLeftPx = 0;
  currentCssInsetRightPx = 0;
  currentTextBlockContentX = 0;
  currentTextBlockContentWidth = std::max(1, static_cast<int>(viewportWidth));
  pendingTopBorderElem_ = nullptr;

  loadCssRules();
  if (!FontManager::ensureReaderLayoutFonts(fontId, renderer)) {
    INX_SERIAL.printf("[%lu] [SCT] parseAndBuildPages missing layout fonts font=%d internal=%s tmp=%s\n", millis(),
                      fontId, internalPath.c_str(), filepath.c_str());
    return false;
  }

  TextBlock::Style initialBlockStyle = TextBlock::LEFT_ALIGN;
  if (paragraphAlignment <= 3) {
    initialBlockStyle = static_cast<TextBlock::Style>(paragraphAlignment);
  } else if (paragraphAlignment == EPUB_PARAGRAPH_ALIGNMENT_FOLLOW_CSS) {
    initialBlockStyle = TextBlock::JUSTIFIED;
  }
  if (paragraphAlignment == EPUB_PARAGRAPH_ALIGNMENT_FOLLOW_CSS) {
    cssAlignmentStack.push_back(initialBlockStyle);
    cssAlignmentExplicitStack.push_back(false);
    cssAlignmentDepths.push_back(-1);
  }
  smallCapsStack.push_back(false);
  smallCapsDepths.push_back(-1);
  startNewTextBlock(initialBlockStyle);

  return true;
}

ChapterHtmlSlimParser::~ChapterHtmlSlimParser() { cancelParse(); }

void ChapterHtmlSlimParser::recordParseXmlError() {
  parseFailed_ = true;
  if (!xmlParser_) {
    return;
  }
  parseXmlError_ = XML_GetErrorCode(xmlParser_);
  parseXmlLine_ = XML_GetCurrentLineNumber(xmlParser_);
  parseXmlColumn_ = XML_GetCurrentColumnNumber(xmlParser_);
  parseXmlByte_ = XML_GetCurrentByteIndex(xmlParser_);
}

bool ChapterHtmlSlimParser::beginParse(const bool skipImageProcessing) {
  cancelParse();
  if (!prepareParse(skipImageProcessing)) {
    return false;
  }

#if defined(ARDUINO_ARCH_ESP32)
  xmlParser_ = XML_ParserCreate_MM(nullptr, &kExpatMemorySuite, nullptr);
#else
  xmlParser_ = XML_ParserCreate(nullptr);
#endif
  if (!xmlParser_) {
    INX_SERIAL.printf("[%lu] [SCT] Expat parser allocation failed chapter=%s internal=%s\n", millis(), filepath.c_str(),
                      internalPath.c_str());
    return false;
  }

  XML_SetUserData(xmlParser_, this);
  XML_SetElementHandler(xmlParser_, startElement, endElement);
  XML_SetCharacterDataHandler(xmlParser_, characterData);
  XML_SetDefaultHandlerExpand(xmlParser_, defaultHandlerExpand);
  parseActive_ = true;
  parseFailed_ = false;
  parseXmlError_ = XML_ERROR_NONE;
  parseXmlLine_ = 0;
  parseXmlColumn_ = 0;
  parseXmlByte_ = 0;
  return true;
}

bool ChapterHtmlSlimParser::feedParse(const uint8_t* data, const size_t size) {
  if (!parseActive_ || parseFailed_ || !xmlParser_ || !data || size == 0 ||
      size > static_cast<size_t>(INT_MAX)) {
    return false;
  }



  constexpr size_t kFeedSlice = 256;
  size_t offset = 0;
  while (offset < size) {
    const size_t slice = std::min(kFeedSlice, size - offset);
    const XML_Status status =
        XML_Parse(xmlParser_, reinterpret_cast<const char*>(data + offset), static_cast<int>(slice), XML_FALSE);
    if (status != XML_STATUS_OK) {
      recordParseXmlError();
      INX_SERIAL.printf("[%lu] [SCT][EXPAT] feed error=%d line=%lu col=%lu byte=%ld size=%lu chapter=%s internal=%s\n",
                        millis(), static_cast<int>(parseXmlError_), static_cast<unsigned long>(parseXmlLine_),
                        static_cast<unsigned long>(parseXmlColumn_), static_cast<long>(parseXmlByte_),
                        static_cast<unsigned long>(slice), filepath.c_str(), internalPath.c_str());
      return false;
    }
    offset += slice;
#if defined(ARDUINO_ARCH_ESP32)
    esp_task_wdt_reset();
    vTaskDelay(pdMS_TO_TICKS(1));
#endif
  }
  return true;
}

bool ChapterHtmlSlimParser::finishParse() {
  if (!parseActive_ || parseFailed_ || !xmlParser_) {
    INX_SERIAL.printf("[%lu] [SCT] finishParse unavailable active=%d failed=%d parser=%d chapter=%s\n", millis(),
                      parseActive_ ? 1 : 0, parseFailed_ ? 1 : 0, xmlParser_ ? 1 : 0, internalPath.c_str());
    return false;
  }
  const XML_Status finalStatus = XML_Parse(xmlParser_, nullptr, 0, XML_TRUE);
  if (finalStatus != XML_STATUS_OK) {
    recordParseXmlError();
    INX_SERIAL.printf("[%lu] [SCT] finishParse XML error=%d line=%lu col=%lu byte=%ld chapter=%s\n", millis(),
                      static_cast<int>(parseXmlError_), static_cast<unsigned long>(parseXmlLine_),
                      static_cast<unsigned long>(parseXmlColumn_), static_cast<long>(parseXmlByte_), internalPath.c_str());
    cancelParse();
    return false;
  }

  XML_ParserFree(xmlParser_);
  xmlParser_ = nullptr;
  parseActive_ = false;

  flushPartWordBuffer();
  if (currentTextBlock && !currentTextBlock->isEmpty()) {
    makePages();
  }
  if (currentPage && !currentPage->elements.empty()) {
    completeCurrentPage();
  }
  return true;
}

void ChapterHtmlSlimParser::cancelParse() {
  if (xmlParser_) {
    XML_ParserFree(xmlParser_);
    xmlParser_ = nullptr;
  }
  parseActive_ = false;
}

bool ChapterHtmlSlimParser::parseAndBuildPages(const bool skipImageProcessing) {
  if (!beginParse(skipImageProcessing)) {
    return false;
  }
  if (!parseHtmlThroughExpat(true)) {
    INX_SERIAL.printf("[%lu] [SCT] parseAndBuildPages failed during layout internal=%s tmp=%s y=%d\n", millis(),
                      internalPath.c_str(), filepath.c_str(), currentPageNextY);
    return false;
  }
  return true;
}
