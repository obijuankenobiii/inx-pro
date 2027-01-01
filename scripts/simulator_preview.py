"""Keep the native simulator's preview consistent with absolute GRAY2 planes."""
def patch_quality_preview(source):
    old='void composeGrayscalePreview() {'
    new='''void composeGrayscalePreview(bool quality = false, int windowX = 0, int windowY = 0,
                             int windowW = HalDisplay::DISPLAY_WIDTH,
                             int windowH = HalDisplay::DISPLAY_HEIGHT) {'''
    source=source.replace(old,new)
    old='''      uint8_t level = kGrayWhite;
      if (!baseWhite) {'''
    new='''      // Quality planes are absolute two-bit tones, not overlays gated by
      // a black B/W base. Only replace pixels inside a requested image window.
      if (quality && (x < windowX || y < windowY || x >= windowX + windowW || y >= windowY + windowH))
        continue;
      uint8_t level = kGrayWhite;
      if (quality && grayscalePreviewState.lsbValid && grayscalePreviewState.msbValid) {
        constexpr uint8_t palette[] = {kGrayWhite, kGrayDark, kGrayLight, kGrayBlack};
        level = palette[(msbActive ? 2 : 0) | (lsbActive ? 1 : 0)];
      } else if (!baseWhite) {'''
    source=source.replace(old,new)
    source=source.replace('''void HalDisplay::displayGrayBuffer(bool, const unsigned char *, bool) {
  composeGrayscalePreview();''','''void HalDisplay::displayGrayBuffer(bool quality, const unsigned char *, bool) {
  composeGrayscalePreview(quality);''')
    source=source.replace('''void HalDisplay::displayGrayBufferWindow(int, int, int, int, bool, bool) {
  composeGrayscalePreview();''','''void HalDisplay::displayGrayBufferWindow(int x, int y, int w, int h, bool quality, bool) {
  composeGrayscalePreview(quality, x, y, w, h);''')
    return source
