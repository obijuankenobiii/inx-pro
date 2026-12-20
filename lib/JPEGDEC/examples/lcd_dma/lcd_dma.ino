
























#include <bb_spi_lcd.h>
#include <JPEGDEC.h>
#include "../../test_images/zebra.h"

JPEGDEC jpg;
BB_SPI_LCD lcd;
bool bDMA;












int JPEGDraw(JPEGDRAW *pDraw)
{
  lcd.setAddrWindow(pDraw->x, pDraw->y, pDraw->iWidth, pDraw->iHeight);
  lcd.pushPixels((uint16_t *)pDraw->pPixels, pDraw->iWidth * pDraw->iHeight, (bDMA) ? DRAW_TO_LCD | DRAW_WITH_DMA : DRAW_TO_LCD);
  return 1;
} /* JPEGDraw() */

void setup()
{
  int xoff, yoff;
  long lTime;

  lcd.begin(DISPLAY_WS_AMOLED_18);
  lcd.fillScreen(TFT_BLACK);
  lcd.setTextColor(TFT_GREEN, TFT_BLACK);
  lcd.setFont(FONT_12x16);
  lcd.setCursor((lcd.width() - 192)/2, 0);
  lcd.println("JPEG DMA Example");
  lcd.setCursor((lcd.width() - 264)/2, 16);
  lcd.println("Decode + center on LCD");
  bDMA = false;
  if (jpg.openFLASH((uint8_t *)zebra, sizeof(zebra), JPEGDraw)) {
      jpg.setPixelType(RGB565_BIG_ENDIAN);

      xoff = (lcd.width() - jpg.getWidth())/2;
      yoff = (lcd.height() - jpg.getHeight())/2;
      lTime = millis();
      jpg.decode(xoff,yoff,0);
      lTime = millis() - lTime;
      lcd.setCursor(20, lcd.height()-16);
      lcd.printf("W/O DMA, decoded in %d ms", (int)lTime);
      delay(5000);
  }
  bDMA = true;
  if (jpg.openFLASH((uint8_t *)zebra, sizeof(zebra), JPEGDraw)) {
      jpg.setPixelType(RGB565_BIG_ENDIAN);

      xoff = (lcd.width() - jpg.getWidth())/2;
      yoff = (lcd.height() - jpg.getHeight())/2;
      lTime = millis();
      jpg.decode(xoff,yoff, JPEG_USES_DMA);
      lTime = millis() - lTime;
      lcd.setCursor(20, lcd.height()-16);
      lcd.printf("With DMA, decoded in %d ms", (int)lTime);
  }
} /* setup() */

void loop()
{

} /* loop() */

