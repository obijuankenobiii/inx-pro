#pragma once

/**
 * @file CssParser.h
 * @brief Public interface and types for CssParser.
 */

#include <SdFat.h>

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../PsramAllocator.h"

class CssParser {
 public:
  template <typename T>
  using PsramVector = std::vector<T, EpubPsramAllocator<T>>;

  struct CssProperty {
    uint8_t id = 0;
    std::string value;
  };
  using CssProperties = PsramVector<CssProperty>;

  struct UsageFilter {
    std::vector<std::string> tags;
    std::vector<std::string> classes;
    std::vector<std::string> ids;
    bool empty() const { return tags.empty() && classes.empty() && ids.empty(); }
  };

  struct CssRule {
    /** Lowercase selector; filled at parse time so hot paths do not reallocate/transform on every lookup. */
    std::string selectorLower;
    /** Index into sourcePaths_ (interned) — avoids storing the full CSS file path on every rule. */
    uint16_t sourcePathIndex = 0;
    uint16_t propertyStart = 0;
    uint16_t propertyCount = 0;
    /** Precomputed selector classifications so per-element scans avoid re-running string searches. */
    bool isPseudoElement = false;
    bool isFirstLetterPseudo = false;
  };

  CssParser();
  ~CssParser();

  static void* operator new(std::size_t size) { return epubPsramObjectAllocate(size); }
  static void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    try {
      return epubPsramObjectAllocate(size);
    } catch (...) {
      return nullptr;
    }
  }
  static void operator delete(void* pointer) noexcept { epubPsramObjectFree(pointer); }
  static void operator delete(void* pointer, const std::nothrow_t&) noexcept { epubPsramObjectFree(pointer); }

  void parse(const std::string& cssContent, const std::string& sourcePath = "", uint32_t minFreeHeapBytes = 0,
             const UsageFilter* usageFilter = nullptr);
  void clear();
  bool saveBinary(FsFile& file) const;
  bool loadBinary(FsFile& file);

  int getWidth(const std::string& className, const std::string& id, const std::string& styleAttr, int viewportWidth,
               int viewportHeight, const std::string& elementTagLower = "") const;
  int getHeight(const std::string& className, const std::string& id, const std::string& styleAttr, int viewportWidth,
                int viewportHeight, const std::string& elementTagLower = "") const;
  int getMaxWidth(const std::string& className, const std::string& id, const std::string& styleAttr, int viewportWidth,
                  int viewportHeight, const std::string& elementTagLower = "") const;
  int getMinWidth(const std::string& className, const std::string& id, const std::string& styleAttr, int viewportWidth,
                  int viewportHeight, const std::string& elementTagLower = "") const;
  int getMaxHeight(const std::string& className, const std::string& id, const std::string& styleAttr, int viewportWidth,
                   int viewportHeight, const std::string& elementTagLower = "") const;
  int getMinHeight(const std::string& className, const std::string& id, const std::string& styleAttr, int viewportWidth,
                   int viewportHeight, const std::string& elementTagLower = "") const;

  /**
   * Parse a single CSS length (e.g. HTML width="50%" or style value).
   * @param percentOfWidth When true, % uses viewportWidth; when false, % uses viewportHeight.
   */
  int parseCssLength(const std::string& value, int viewportWidth, int viewportHeight, bool percentOfWidth = true) const;

  /**
   * Resolves paragraph alignment from inline style, class/id/type rules, then body/html defaults in CSS.
   * Return values match TextBlock::Style / SystemSetting (0 justify, 1 left, 2 center, 3 right).
   * @param elementTagLower HTML tag in lower case (e.g. "p", "li") for type selectors like "p { ... }".
   */
  uint8_t computeParagraphAlignment(const std::string& className, const std::string& id, const std::string& styleAttr,
                                    const std::string& elementTagLower = "") const;

  /** True if `text-align` is specified inline or by matching stylesheet rules for this element. */
  bool hasTextAlignSpecified(const std::string& elementTagLower, const std::string& className, const std::string& id,
                             const std::string& styleAttr) const;
  bool isDisplayBlock(const std::string& elementTagLower, const std::string& className, const std::string& id,
                      const std::string& styleAttr) const;
  bool isDisplayInlineBlock(const std::string& elementTagLower, const std::string& className, const std::string& id,
                            const std::string& styleAttr) const;
  bool isDisplayNone(const std::string& elementTagLower, const std::string& className, const std::string& id,
                     const std::string& styleAttr) const;
  bool isFloatLeft(const std::string& elementTagLower, const std::string& className, const std::string& id,
                   const std::string& styleAttr) const;

  /** Resolved inherited CSS font emphasis for the current element. */
  bool resolveFontBold(const std::string& elementTagLower, const std::string& className, const std::string& id,
                       const std::string& styleAttr, bool inheritedBold) const;
  /** True when font-size is explicitly present inline or in a matching stylesheet rule. */
  bool hasFontSizeSpecified(const std::string& elementTagLower, const std::string& className,
                            const std::string& id, const std::string& styleAttr) const;
  /** Resolved unitless line-height multiplier for a normal element. */
  float getLineHeightEm(const std::string& elementTagLower, const std::string& className, const std::string& id,
                        const std::string& styleAttr) const;
  bool resolveFontItalic(const std::string& elementTagLower, const std::string& className, const std::string& id,
                         const std::string& styleAttr, bool inheritedItalic) const;
  bool resolveSmallCaps(const std::string& elementTagLower, const std::string& className, const std::string& id,
                        const std::string& styleAttr, bool inheritedSmallCaps) const;
  bool hasFirstLetterDropCapHint(const std::string& elementTagLower, const std::string& className,
                                 const std::string& id, const std::string& styleAttr) const;
  /** Resolved font-size multiplier for a matching ::first-letter rule, or 0 when none is specified. */
  float getFirstLetterFontSizeEm(const std::string& elementTagLower, const std::string& className,
                                 const std::string& id, const std::string& styleAttr) const;
  /** Resolved unitless line-height multiplier for ::first-letter, or 0 when none is specified. */
  float getFirstLetterLineHeightEm(const std::string& elementTagLower, const std::string& className,
                                   const std::string& id, const std::string& styleAttr) const;
  /** Resolved first-letter CSS color as reader tone: 0 white, 1 black, 2 gray. */
  uint8_t getFirstLetterTextTone(const std::string& elementTagLower, const std::string& className,
                                 const std::string& id, const std::string& styleAttr) const;
  uint8_t getFirstLetterDropCapLineCount(const std::string& elementTagLower, const std::string& className,
                                         const std::string& id, const std::string& styleAttr) const;

  /** Resolved first-line text-indent in pixels from inline then stylesheet, including type selectors. */
  int getTextIndentPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                      const std::string& styleAttr, int viewportWidth, int viewportHeight) const;

  /** True if `text-indent` appears in inline style or matching stylesheet rules (including value 0). */
  bool hasTextIndentSpecified(const std::string& elementTagLower, const std::string& className, const std::string& id,
                              const std::string& styleAttr) const;

  /** Resolved paragraph spacing from CSS block margins/padding in pixels. */
  int getParagraphSpacingTopPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                               const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  int getParagraphSpacingBottomPx(const std::string& elementTagLower, const std::string& className,
                                  const std::string& id, const std::string& styleAttr, int viewportWidth,
                                  int viewportHeight) const;
  int getMarginTopPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                     const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  int getMarginBottomPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                        const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  int getMarginLeftPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                      const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  int getMarginRightPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                       const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  int getPaddingTopPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                      const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  int getPaddingBottomPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                         const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  int getPaddingLeftPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                       const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  int getPaddingRightPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                        const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  bool hasHorizontalSpacingSpecified(const std::string& elementTagLower, const std::string& className,
                                     const std::string& id, const std::string& styleAttr) const;
  int getBorderTopPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                     const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  int getBorderRightPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                       const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  int getBorderBottomPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                        const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  int getBorderLeftPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                      const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  /**
   * Returns the CSS border-style keyword for an edge ("top"/"bottom"): "solid"/"double"/"dotted"/"dashed"
   * (others collapse to "solid"). Defaults to "solid" when a border exists but no style is given.
   */
  std::string getBorderStyleKeyword(const std::string& edge, const std::string& className, const std::string& id,
                                    const std::string& styleAttr, const std::string& elementTagLower = "") const;
  int getBorderRadiusPx(const std::string& elementTagLower, const std::string& className, const std::string& id,
                        const std::string& styleAttr, int viewportWidth, int viewportHeight) const;
  uint8_t getBorderTone(const std::string& elementTagLower, const std::string& className, const std::string& id,
                        const std::string& styleAttr) const;
  uint8_t getBackgroundTone(const std::string& elementTagLower, const std::string& className, const std::string& id,
                            const std::string& styleAttr) const;
  /** CSS font-size as an em multiplier (1.0 = default). Handles em/rem/%/px/pt and size keywords; 1.0 if unset. */
  float getFontSizeEm(const std::string& elementTagLower, const std::string& className, const std::string& id,
                      const std::string& styleAttr) const;
  /** Returns TextBlock::VerticalAlign values for CSS vertical-align: super/sub/baseline. */
  uint8_t getVerticalAlign(const std::string& elementTagLower, const std::string& className, const std::string& id,
                           const std::string& styleAttr) const;
  bool hasParagraphSpacingSpecified(const std::string& elementTagLower, const std::string& className,
                                    const std::string& id, const std::string& styleAttr) const;
  bool hasBorderSpecified(const std::string& elementTagLower, const std::string& className, const std::string& id,
                          const std::string& styleAttr) const;
  /** True if `list-style` or `list-style-type` is specified inline or by a matching stylesheet rule. */
  bool hasListStyleSpecified(const std::string& elementTagLower, const std::string& className, const std::string& id,
                             const std::string& styleAttr) const;
  /** True if the resolved `list-style`/`list-style-type` is `none` (no marker should be drawn). */
  bool isListStyleNone(const std::string& elementTagLower, const std::string& className, const std::string& id,
                       const std::string& styleAttr) const;
  /** True if `page-break-before`/`page-break-after` resolves to `always` (forces a fresh page). */
  bool isPageBreakBeforeAlways(const std::string& elementTagLower, const std::string& className, const std::string& id,
                               const std::string& styleAttr) const;
  bool isPageBreakAfterAlways(const std::string& elementTagLower, const std::string& className, const std::string& id,
                              const std::string& styleAttr) const;
  std::string getBackgroundImagePath(const std::string& elementTagLower, const std::string& className,
                                     const std::string& id, const std::string& styleAttr,
                                     const std::string& currentFilePath) const;

  size_t getRuleCount() const { return rules.size(); }

 private:
  PsramVector<CssRule> rules;
  CssProperties properties_;
  /** Interned CSS file paths; CssRule::sourcePathIndex points here (used to resolve background-image URLs). */
  PsramVector<std::string> sourcePaths_;
  uint16_t internSourcePath(const std::string& path);
  std::string bodyTextAlignRaw;

  /**
   * Per-element matched-rule cache. A single element triggers ~12 getCascadedPropertyValue() calls with the
   * same (tag, class, id); without this each would re-tokenize and re-scan every rule (N+1). The first call
   * builds the match set, the rest reuse it. Invalidated whenever the rule set changes.
   */
  struct MatchedRule {
    const CssRule* rule;
    uint8_t tier;
    bool contextual;
  };
  mutable std::string mcTag_;
  mutable std::string mcClass_;
  mutable std::string mcId_;
  mutable PsramVector<MatchedRule> mcMatched_;
  mutable bool mcValid_ = false;

  /** Cache all winning declarations while the current element's matched rules are active. */
  struct WinningRuleCacheTable {
    static void* operator new[](std::size_t size) { return epubPsramObjectAllocate(size); }
    static void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
      try {
        return epubPsramObjectAllocate(size);
      } catch (...) {
        return nullptr;
      }
    }
    static void operator delete[](void* pointer) noexcept { epubPsramObjectFree(pointer); }
    static void operator delete[](void* pointer, const std::nothrow_t&) noexcept { epubPsramObjectFree(pointer); }

    std::array<const CssRule*, 256> winners{};
    std::array<int8_t, 256> priorities{};
    std::array<bool, 256> present{};
    bool valid = false;
  };

  mutable std::unique_ptr<WinningRuleCacheTable[]> winningRuleCache_;
  struct SelectorIndexEntry {
    std::string key;
    PsramVector<uint16_t> rules;
  };
  mutable PsramVector<SelectorIndexEntry> tagRuleIndex_;
  mutable PsramVector<SelectorIndexEntry> classRuleIndex_;
  mutable PsramVector<SelectorIndexEntry> idRuleIndex_;
  mutable PsramVector<uint16_t> fallbackRuleIndexes_;
  mutable bool selectorIndexValid_ = false;
  void rebuildSelectorIndex() const;
  void collectCandidateRuleIndexes(const std::string& elementTagLower,
                                   const std::vector<std::string>& classTokensLower,
                                   const std::string& idLower, std::vector<uint16_t>& out) const;
  const PsramVector<MatchedRule>& matchedRulesFor(const std::string& elementTagLower, const std::string& className,
                                                  const std::string& id) const;

  const CssRule* winningRuleForProperty(const std::string& propName, const std::string& className,
                                        const std::string& id, const std::string& elementTagLower,
                                        bool ignoreContextual = false) const;
  const std::string* rulePropertyValue(const CssRule& rule, const std::string& propName) const;
  bool ruleHasProperty(const CssRule& rule, const std::string& propName) const;

  void noteBodyHtmlTextAlign(const std::string& selectorRaw, const CssProperties& properties);
  std::string getCascadedPropertyValue(const std::string& propName, const std::string& className, const std::string& id,
                                       const std::string& styleAttr, const std::string& elementTagLower = "") const;
  bool getCascadedPropertyValueAndSource(const std::string& propName, const std::string& className,
                                         const std::string& id, const std::string& styleAttr,
                                         const std::string& elementTagLower, std::string* outValue,
                                         std::string* outSourcePath) const;
  int mapTextAlignToStyleIndex(const std::string& rawValue) const;

  void parsePropertiesForDimensions(const std::string& propertiesStr, CssProperties& properties) const;
  enum class PercentRefersTo { Width, Height };
  int parseDimensionValue(const std::string& value, int viewportWidth, int viewportHeight,
                          PercentRefersTo percentAxis) const;
  void parseInlineStyle(const std::string& styleAttr, std::map<std::string, std::string>& out) const;
  int getInlineOrSheetLength(const std::string& propName, const std::string& className, const std::string& id,
                             const std::string& styleAttr, int viewportWidth, int viewportHeight,
                             const std::string& elementTagLower) const;
  int getSpacingEdgePx(const std::string& propName, const std::string& shorthandName, const std::string& className,
                       const std::string& id, const std::string& styleAttr, int viewportWidth, int viewportHeight,
                       const std::string& elementTagLower = "") const;
  int getBorderEdgePx(const std::string& edgePropName, const std::string& className, const std::string& id,
                      const std::string& styleAttr, int viewportWidth, int viewportHeight,
                      const std::string& elementTagLower = "") const;
  bool hasPropertySpecified(const std::string& propName, const std::string& className, const std::string& id,
                            const std::string& styleAttr, const std::string& elementTagLower = "") const;

  std::string trim(const std::string& str) const;
  std::string toLower(const std::string& str) const;
};
