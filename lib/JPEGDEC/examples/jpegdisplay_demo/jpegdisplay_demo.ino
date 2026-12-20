










#include <JPEGDisplay.h>
#include <JPEGDisplay.inl>
#include <bb_spi_lcd.h>
#include <SPI.h>
#include <SD.h>
#include "octocat_small.h"

BB_SPI_LCD lcd, sprite;
JPEGDisplay jd;
#define USE_SDCARD
SPIClass SD_SPI;
bool bSD = false;

#define SD_CS 10
#define SD_MOSI 11
#define SD_SCK 12
#define SD_MISO 13






void setup() {
  int x, y, w, h, bpp;
  lcd.begin(DISPLAY_CYD_543);
  lcd.fillScreen(TFT_BLACK);
  lcd.setTextColor(TFT_GREEN);
  lcd.setFont(FONT_12x16);

#ifdef USE_SDCARD  
  SD_SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  if (!SD.begin(SD_CS, SD_SPI, 10000000)) {
    lcd.println("Card Mount Failed");
  } else {
    lcd.println("Card Mount Succeeded");
    bSD = true;
  }

  if (bSD) {

      jd.loadJPEG(&lcd, JPEGDISPLAY_CENTER, JPEGDISPLAY_CENTER, "/tulips_320x213.jpg");
      delay(5000);
  }
  delay(3000);
#endif






  lcd.fillScreen(TFT_BLACK);

  if (jd.getJPEGInfo(&w, &h, &bpp, octocat_small, sizeof(octocat_small))) {
    sprite.createVirtual(w, h);

    jd.loadJPEG(&sprite, 0, 0, octocat_small, sizeof(octocat_small));
    for (int y = 0; y < lcd.height(); y += h) {
        for (int x = 0; x < lcd.width(); x += w) {
          lcd.drawSprite(x, y, &sprite, 0xffffffff);
        }
    }
    sprite.freeVirtual();
  }
}

void loop() {
}
