






#include <JPEGDEC.h>
#include <FastEPD.h>
#include "../../test_images/tulips.h"
FASTEPD epaper;
JPEGDEC jpg;
















int JPEGDraw(JPEGDRAW *pDraw)
{
  int y, iPitch, shift;
  uint8_t *s, *d, *pBuffer = epaper.currentBuffer();
  if (jpg.getPixelType() == ONE_BIT_DITHERED) {
    shift = 3;
  } else {
    shift = 1;
  }
  iPitch = epaper.width() >> shift;
  for (y=0; y<pDraw->iHeight; y++) {


    d = &pBuffer[((pDraw->y + y)*iPitch) + (pDraw->x >> shift)];


    s = (uint8_t *)pDraw->pPixels;
    s += (y * (pDraw->iWidth >> shift));

    memcpy(d, s, pDraw->iWidth >> shift);
  }
  return 1;
} /* JPEGDraw() */

void setup()
{
  int rc, w, h, xoff, yoff;
  uint8_t *pDither;
  Serial.begin(115200);
  delay(3000);

  rc = epaper.initPanel(BB_PANEL_M5PAPERS3);
  if (rc != BBEP_SUCCESS) {
    Serial.println("Error initializing eink display!");
    while (1) {};
  }
  epaper.fillScreen(BBEP_WHITE);
  epaper.setFont(FONT_12x16);
  epaper.setTextColor(BBEP_BLACK);
  epaper.setCursor(312, 6);
  epaper.print("1-bit Floyd Steinberg Dither");
  if (jpg.openFLASH((uint8_t *)tulips, sizeof(tulips), JPEGDraw)) {

      jpg.setPixelType(ONE_BIT_DITHERED);
      w = jpg.getWidth();
      h = jpg.getHeight();


      pDither = (uint8_t *)malloc(w * 16);

      xoff = (epaper.width() - w)/2;
      yoff = (epaper.height() - h)/2;
      jpg.decodeDither(xoff, yoff, pDither, 0);
      jpg.close();
      free(pDither);
      epaper.fullUpdate(true);
  }
  delay(3000);

  epaper.setMode(BB_MODE_4BPP);
  epaper.fillScreen(0xf);
  epaper.setCursor(312, 6);
  epaper.print("4-bit Floyd Steinberg Dither");

  if (jpg.openFLASH((uint8_t *)tulips, sizeof(tulips), JPEGDraw)) {

      jpg.setPixelType(FOUR_BIT_DITHERED);
      w = jpg.getWidth();
      h = jpg.getHeight();




      pDither = (uint8_t *)malloc(w * 16);

      xoff = (epaper.width() - w)/2;
      yoff = (epaper.height() - h)/2;
      jpg.decodeDither(xoff, yoff, pDither, 0);
      jpg.close();
      free(pDither);
      epaper.fullUpdate(true);
  }

} /* setup() */

void loop()
{

} /* loop() */

