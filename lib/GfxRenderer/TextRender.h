#pragma once

#include <EpdFontFamily.h>

#include <cstdint>
#include <string>

class GfxRenderer;

class TextRender {
 public:
  explicit TextRender(GfxRenderer& g) : gfx(g) {}

  void setTranslationEnabled(bool enabled) { translationEnabled_ = enabled; }
  bool isTranslationEnabled() const { return translationEnabled_; }

  int getWidth(int fontId, const char* text, EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  /** Measures the source text without applying the active UI translation. */
  int getUntranslatedWidth(int fontId, const char* text,
                           EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  int getSmallCapsWidth(int fontId, const char* text,
                        EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  /** Measures small-caps source text without applying the active UI translation. */
  int getUntranslatedSmallCapsWidth(int fontId, const char* text,
                                    EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  int getScaledWidth(int fontId, const char* text, uint8_t scalePct,
                     EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  /** Measures scaled source text without applying the active UI translation. */
  int getUntranslatedScaledWidth(int fontId, const char* text, uint8_t scalePct,
                                 EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  int getHeight(int fontId) const;
  int getFontAscenderSize(int fontId) const;
  int getLineHeight(int fontId) const;
  int getSpaceWidth(int fontId) const;
  bool supportsAntiAliasing(int fontId) const;
  /** Pixels between a glyph's top edge and the font's ascender line (ascender - glyph.top). Used to align
   *  a drop cap's cap-top with the surrounding body text, whose font has a different inset. */
  int getGlyphTopInset(int fontId, uint32_t codepoint, EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  /**
   * Top inset for the highest common ascender glyphs in a font. Text blocks use
   * this instead of assuming that the capital H is always the highest glyph;
   * some fonts place b/h above H and clip them when the top margin is zero.
   */
  int getFontTopInset(int fontId, EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  /** Pixels from a glyph's bottom edge to the font line box bottom. */
  int getGlyphBottomInset(int fontId, uint32_t codepoint, EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  std::string truncate(int fontId, const char* text, int maxWidth,
                       EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  /** Truncates source text without applying the active UI translation. */
  std::string truncateUntranslated(int fontId, const char* text, int maxWidth,
                                   EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  void rotated90CW(int fontId, int x, int y, const char* text, bool black = true,
                   EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  void render(int fontId, int x, int y, const char* text, bool black = true,
              EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  /** Renders source text without applying the active UI translation. */
  void renderUntranslated(int fontId, int x, int y, const char* text, bool black = true,
                          EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  /** Renders text as a light checkerboard gray in the 1-bit framebuffer. */
  void renderGray(int fontId, int x, int y, const char* text, bool black = true,
                  EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  void renderGrayUntranslated(int fontId, int x, int y, const char* text, bool black = true,
                              EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  int renderScaled(int fontId, int x, int y, const char* text, uint8_t scalePct, bool black = true,
                   EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  int renderScaledUntranslated(int fontId, int x, int y, const char* text, uint8_t scalePct, bool black = true,
                               EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  int renderScaledGray(int fontId, int x, int y, const char* text, uint8_t scalePct, bool black = true,
                       EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  /** Renders small caps and returns the x position after the text (its advance), so callers don't re-measure. */
  int renderSmallCaps(int fontId, int x, int y, const char* text, bool black = true,
                      EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  int renderSmallCapsUntranslated(int fontId, int x, int y, const char* text, bool black = true,
                                  EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;
  void centered(int fontId, int y, const char* text, bool black = true,
                EpdFontFamily::Style style = EpdFontFamily::REGULAR) const;

 private:
  void renderChar(const EpdFontFamily& fontFamily, uint32_t cp, int* x, const int* y, bool pixelState,
                  EpdFontFamily::Style style, bool gray = false) const;
  void renderScaledChar(const EpdFontFamily& fontFamily, uint32_t cp, int* x, const int* y, bool pixelState,
                        EpdFontFamily::Style style, uint8_t scalePct, bool gray = false) const;
  int renderScaledInternal(int fontId, int x, int y, const char* text, uint8_t scalePct, bool black,
                           EpdFontFamily::Style style, bool gray, bool translate) const;
  int getStreamingTextWidth(const EpdFontFamily& family, const char* text, EpdFontFamily::Style style) const;
  GfxRenderer& gfx;
  bool translationEnabled_ = true;
};
