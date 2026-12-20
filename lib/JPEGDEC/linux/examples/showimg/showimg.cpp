



#include <string.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <JPEGDEC.h>
#include <bb_spi_lcd.h>
BB_SPI_LCD lcd;
JPEGDEC jpg;



#define DC_PIN 25


#define RESET_PIN -1

#define CS_PIN -1


#define LED_PIN 24


#define MOSI_PIN 0

#define MISO_PIN 0
#define SCK_PIN -1
#define LCD_TYPE LCD_ILI9341

int JPEGDraw(JPEGDRAW *pDraw)
{
     if (pDraw->y + pDraw->iHeight > lcd.height()) return 0;
     lcd.setAddrWindow(pDraw->x, pDraw->y, pDraw->iWidth, pDraw->iHeight);
     lcd.pushPixels(pDraw->pPixels, pDraw->iWidth * pDraw->iHeight);
     return 1;
} /* JPEGDraw() */

int main(int argc, const char *argv[])
{

    if (argc != 2) {
       printf("showimg - display a JPEG image on a SPI LCD\n");
       printf("usage: showimg <input_file>\n");
       return 0;
    }


        lcd.begin(LCD_TYPE, FLAGS_NONE, 62500000, CS_PIN, DC_PIN, RESET_PIN, LED_PIN, MISO_PIN, MOSI_PIN, SCK_PIN);
	lcd.setRotation(90);
        lcd.fillScreen(TFT_BLACK);
	lcd.setTextColor(TFT_GREEN, TFT_BLACK);
	lcd.drawStringFast("Linux JPEG Decoder Example", 0,0,FONT_12x16);
	if (jpg.open(argv[1], JPEGDraw)) {
		printf("Image opened: %dx%d\n", jpg.getWidth(), jpg.getHeight());
                jpg.setPixelType(RGB565_BIG_ENDIAN);
		jpg.decode(0, 16, 0);
	}
	return 0;
} /* main() */

