
















#include <bb_spi_lcd.h>
#include "JPEGDEC.h"
#include "croptest.h"
BB_SPI_LCD lcd;
JPEGDEC jpeg;









int drawMCUs(JPEGDRAW *pDraw)
{
  int iPixelCount;
  iPixelCount = pDraw->iWidth * pDraw->iHeight;
  lcd.setAddrWindow(pDraw->x, pDraw->y, pDraw->iWidth, pDraw->iHeight);
  lcd.pushPixels(pDraw->pPixels, iPixelCount, DRAW_TO_LCD);
  return 1;
} /* drawMCUs() */

void setup()
{
  Serial.begin(115200);
  while (!Serial) {};
  lcd.begin(DISPLAY_WS_AMOLED_18);
  Serial.printf("LCD size = %dx%d\n", lcd.width(), lcd.height());
  lcd.setFont(FONT_12x16);
  lcd.setTextColor(TFT_GREEN, TFT_BLACK);
  Serial.println("Starting...");
} /* loop() */

void loop()
{
long lTime;
char szTemp[128];
int x, y, cx, cy;
int iXOff, iYOff;

  lcd.fillScreen(TFT_BLACK);
  lcd.println("JPEG Crop Example");
  lcd.println("Full image decode:");
  if (jpeg.openFLASH((uint8_t *)croptest, sizeof(croptest), drawMCUs)) {
    Serial.println("Successfully opened JPEG image");
    Serial.printf("Image size: %d x %d, orientation: %d, bpp %d, sub %02x\n", jpeg.getWidth(),
      jpeg.getHeight(), jpeg.getOrientation(), jpeg.getBpp(), jpeg.getSubSample());
    jpeg.setPixelType(RGB565_BIG_ENDIAN);

    iXOff = (lcd.width() - jpeg.getWidth())/2;
    if (iXOff < 0) iXOff = 0;
    iYOff = (lcd.height() - jpeg.getHeight())/2;
    if (iYOff < 0) iYOff = 0;
    lTime = millis();

    if (jpeg.decode(iXOff,iYOff, 0)) {
      lTime = millis() - lTime;
      sprintf(szTemp, "Successfully decoded image in %d ms", (int)lTime);
      Serial.println(szTemp);
      lcd.setCursor(0, lcd.height() - 16);
      lcd.printf("Decode+display: %d ms", (int)lTime);
    }
    jpeg.close();
  } else {
    Serial.println("Failed to open image");
  }
  delay(4000);

  lcd.fillScreen(TFT_BLACK);
  lcd.println("JPEG Crop Example");
  lcd.println("Cropped image decode:");
  if (jpeg.openFLASH((uint8_t *)croptest, sizeof(croptest), drawMCUs)) {
    jpeg.setPixelType(RGB565_BIG_ENDIAN);
    jpeg.setCropArea(120, 65, 119, 110);
    lcd.printf("Requested: (120,65,119,110)\n");
    jpeg.getCropArea(&x, &y, &cx, &cy);
    lcd.printf("Actual: (%d,%d,%d,%d)\n", x, y, cx, cy);



    iXOff = (lcd.width() - cx)/2;
    if (iXOff < 0) iXOff = 0;
    iYOff = (lcd.height() - cy)/2;
    if (iYOff < 0) iYOff = 0;
    lTime = millis();

    if (jpeg.decode(iXOff,iYOff, 0)) {
      lTime = millis() - lTime;
      sprintf(szTemp, "Successfully decoded image in %d ms", (int)lTime);
      Serial.println(szTemp);
      lcd.setCursor(0, lcd.height() - 16);
      lcd.printf("Decode+display: %d ms", (int)lTime);
    }
    jpeg.close();
  } else {
    Serial.println("Failed to open image");
  }
  delay(10000);
} /* loop() */
