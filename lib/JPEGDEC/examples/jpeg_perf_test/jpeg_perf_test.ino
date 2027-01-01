


#include <JPEGDEC.h>
#include "../test_images/tulips.h"
JPEGDEC jpeg;

int JPEGDraw(JPEGDRAW *pDraw)
{

  return 1;
} /* JPEGDraw() */

void setup() {
  Serial.begin(115200);
  delay(100);
} /* setup() */

void loop() {
long lTime;

  Serial.printf("CPU Freq: %d MHz\n", getCpuFrequencyMhz());

  if (jpeg.openFLASH((uint8_t *)tulips, sizeof(tulips), JPEGDraw)) {
    lTime = micros();
    if (jpeg.decode(0,0,0)) {
      lTime = micros() - lTime;
      Serial.printf("full sized decode in %d us\n", (int)lTime);
    }
    jpeg.close();
  }
  if (jpeg.openFLASH((uint8_t *)tulips, sizeof(tulips), JPEGDraw)) {
    lTime = micros();
    if (jpeg.decode(0,0,JPEG_SCALE_HALF)) {
      lTime = micros() - lTime;
      Serial.printf("half sized decode in %d us\n", (int)lTime);
    }
    jpeg.close();
  }
  if (jpeg.openFLASH((uint8_t *)tulips, sizeof(tulips), JPEGDraw)) {
    lTime = micros();
    if (jpeg.decode(0,0,JPEG_SCALE_QUARTER)) {
      lTime = micros() - lTime;
      Serial.printf("quarter sized decode in %d us\n", (int)lTime);
    }
    jpeg.close();
  }
  if (jpeg.openFLASH((uint8_t *)tulips, sizeof(tulips), JPEGDraw)) {
    lTime = micros();
    if (jpeg.decode(0,0,JPEG_SCALE_EIGHTH)) {
      lTime = micros() - lTime;
      Serial.printf("eighth sized decode in %d us\n", (int)lTime);
    }
    jpeg.close();
  }
  delay(5000);
} /* loop() */
