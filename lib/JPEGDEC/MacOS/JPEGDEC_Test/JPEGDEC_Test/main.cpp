






#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include "../../../src/JPEGDEC.cpp"
#include "../../../test_images/tulips.h"
#include "../../../test_images/thumb_test.h"
#include "corrupt1.h"
#include "corrupt2.h"
#include "corrupt3.h"
#include "corrupt4.h"
#include "corrupt5.h"
#define LOOP_COUNT 100

JPEGDEC jpg;
int x1, y1, x2, y2;
int iWidth, iHeight;
uint16_t *pOldPixels;
int bDMAFailed;
int iTotal = 0;
int iTotalFail = 0, iTotalPass = 0;



int Micros(void)
{
int iTime;
struct timespec res;
                        
    clock_gettime(CLOCK_MONOTONIC, &res);
    iTime = (int)(1000000*res.tv_sec + res.tv_nsec/1000);
                
    return iTime;
} /* Micros() */




void JPEGLOG(int line, char *string, const char *result)
{
    printf("Line: %d: msg: %s%s\n", line, string, result);
} /* JPEGLOG() */


int JPEGDraw(JPEGDRAW *pDraw)
{
    if (pDraw->pPixels == pOldPixels) {
        bDMAFailed = 1;
    }
    pOldPixels = pDraw->pPixels;
    

    if (pDraw->x < x1) x1 = pDraw->x;
    if (pDraw->y < y1) y1 = pDraw->y;
    if (pDraw->x + pDraw->iWidthUsed -1 > x2) x2 = pDraw->x + pDraw->iWidthUsed -1;
    if (pDraw->y + pDraw->iHeight-1 > y2) y2 = pDraw->y + pDraw->iHeight-1;
    return 1;
} /* JPEGDraw() */

int main(int argc, const char * argv[]) {
    int i, rc, iTime1, iTime2;
    int w, h;
    uint8_t *pFuzzData;
    char *szTestName;
    const char *szStart = " - START";

    x1 = y1 = 1000;
    x2 = y2 = 0;
    szTestName = (char *)"JPEG full image decode";
    iTotal++;
    JPEGLOG(__LINE__, szTestName, szStart);
    if (jpg.openFLASH((uint8_t *)tulips, sizeof(tulips), JPEGDraw)) {
        if (jpg.decode(0,0,0)) {
            iWidth = jpg.getWidth();
            iHeight = jpg.getHeight();
            w = 1 + x2 - x1; h = 1 + y2 - y1;
            if (iHeight == h && iWidth == w) {
                JPEGLOG(__LINE__, szTestName, " - PASSED");
                iTotalPass++;
            } else {
                iTotalFail++;
                JPEGLOG(__LINE__, szTestName, " - FAILED");
                if (iHeight != h) {
                    printf("Image Height = %d, decoded Height = %d\n", iHeight, h);
                } else {
                    printf("Image Width = %d, decoded Width = %d\n", iWidth, w);
                }
            }
        } else {
            iTotalFail++;
            JPEGLOG(__LINE__, szTestName, " - decode failed");
        }
        jpg.close();
    } else {
        iTotalFail++;
        JPEGLOG(__LINE__, szTestName, " - open failed");
    }

    szTestName = (char *)"JPEG full image decode";
    iTotal++;
    JPEGLOG(__LINE__, szTestName, szStart);
    if (jpg.openFLASH((uint8_t *)tulips, sizeof(tulips), JPEGDraw)) {
        jpg.setCropArea(50, 50, 125, 170);
        jpg.getCropArea(&x1, &y1, &iWidth, &iHeight);
        x1 = y1 = 1000;
        x2 = y2 = 0;
        if (jpg.decode(0,0,0)) {
            w = 1 + x2 - x1; h = 1 + y2 - y1;
            if (iHeight == h && iWidth == w) {
                JPEGLOG(__LINE__, szTestName, " - PASSED");
                iTotalPass++;
            } else {
                iTotalFail++;
                JPEGLOG(__LINE__, szTestName, " - FAILED");
                if (iHeight != h) {
                    printf("Image Height = %d, decoded Height = %d\n", iHeight, h);
                } else {
                    printf("Image Width = %d, decoded Width = %d\n", iWidth, w);
                }
            }
        } else {
            iTotalFail++;
            JPEGLOG(__LINE__, szTestName, " - decode failed");
        }
        jpg.close();
    } else {
        iTotalFail++;
        JPEGLOG(__LINE__, szTestName, " - open failed");
    }

    szTestName = (char *)"JPEG color->gray image decode";
    iTotal++;
    JPEGLOG(__LINE__, szTestName, szStart);
    iTime1 = Micros();
    for (i=0; i<LOOP_COUNT; i++) {
        jpg.openFLASH((uint8_t *)tulips, sizeof(tulips), JPEGDraw);
        jpg.decode(0,0,JPEG_LUMA_ONLY);
        jpg.close();
    }
    iTime1 = Micros() - iTime1;
    iTime2 = Micros();
    for (i=0; i<LOOP_COUNT; i++) {
        jpg.openFLASH((uint8_t *)tulips, sizeof(tulips), JPEGDraw);
        jpg.decode(0,0,0);
        jpg.close();
    }
    iTime2 = Micros() - iTime2;
    printf("%d iterations: color decode - %d us, grayscale decode - %d us\n", LOOP_COUNT, iTime2, iTime1);
    if (iTime1 <= (iTime2 * 5)/8) {
        JPEGLOG(__LINE__, szTestName, " - PASSED");
        iTotalPass++;
    } else {
        iTotalFail++;
        JPEGLOG(__LINE__, szTestName, " - FAILED");
    }

    szTestName = (char *)"JPEG purposely corrupt image 1";
    iTotal++;
    JPEGLOG(__LINE__, szTestName, szStart);
    if (jpg.openFLASH((uint8_t *)corrupt1, sizeof(corrupt1), JPEGDraw)) {
        jpg.decode(0,0,0);
        jpg.close();
    }
    JPEGLOG(__LINE__, szTestName, " - PASSED");
    iTotalPass++;

    szTestName = (char *)"JPEG purposely corrupt image 2";
    iTotal++;
    JPEGLOG(__LINE__, szTestName, szStart);
    if (jpg.openFLASH((uint8_t *)corrupt2, sizeof(corrupt2), JPEGDraw)) {
        jpg.decode(0,0,0);
        jpg.close();
    }
    JPEGLOG(__LINE__, szTestName, " - PASSED");
    iTotalPass++;


    szTestName = (char *)"JPEG purposely corrupt image 3";
    iTotal++;
    JPEGLOG(__LINE__, szTestName, szStart);
    if (jpg.openFLASH((uint8_t *)corrupt3, sizeof(corrupt3), JPEGDraw)) {
        jpg.decode(0,0,0);
        jpg.close();
    }
    JPEGLOG(__LINE__, szTestName, " - PASSED");
    iTotalPass++;
    

    szTestName = (char *)"JPEG purposely corrupt image 4";
    iTotal++;
    JPEGLOG(__LINE__, szTestName, szStart);
    if (jpg.openFLASH((uint8_t *)FPE1, sizeof(FPE1), JPEGDraw)) {
        jpg.decode(0,0,0);
        jpg.close();
    }
    JPEGLOG(__LINE__, szTestName, " - PASSED");
    iTotalPass++;
    

    szTestName = (char *)"JPEG purposely corrupt image 5";
    iTotal++;
    JPEGLOG(__LINE__, szTestName, szStart);
    if (jpg.openFLASH((uint8_t *)FPE2, sizeof(FPE2), JPEGDraw)) {
        jpg.decode(0,0,0);
        jpg.close();
    }
    JPEGLOG(__LINE__, szTestName, " - PASSED");
    iTotalPass++;
    

    bDMAFailed = 0;
    pOldPixels = NULL;
    szTestName = (char *)"JPEG DMA ping-pong buffer";
    iTotal++;
    JPEGLOG(__LINE__, szTestName, szStart);
    if (jpg.openFLASH((uint8_t *)tulips, sizeof(tulips), JPEGDraw)) {
        jpg.decode(0,0,JPEG_USES_DMA);
        jpg.close();
    }
    if (!bDMAFailed) {
        JPEGLOG(__LINE__, szTestName, " - PASSED");
        iTotalPass++;
    } else {
        iTotalFail++;
        JPEGLOG(__LINE__, szTestName, " - FAILED");
    }
    

    szTestName = (char *)"JPEG EXIF Thumbnail";
    iTotal++;
    JPEGLOG(__LINE__, szTestName, szStart);
    if (jpg.openFLASH((uint8_t *)thumb_test, sizeof(thumb_test), JPEGDraw)) {
        if (jpg.hasThumb()) {
            jpg.decode(0,0,JPEG_EXIF_THUMBNAIL);
            jpg.close();
            if (jpg.getWidth() != 320 || jpg.getHeight() != 240) {
                iTotalFail++;
                JPEGLOG(__LINE__, szTestName, " - FAILED");
                printf("Thumbnail not decoded successfully\n");
            } else {
                iTotalPass++;
                JPEGLOG(__LINE__, szTestName, " - PASSED");
            }
        } else {
            iTotalFail++;
            JPEGLOG(__LINE__, szTestName, " - FAILED");
            printf("Thumbnail not detected\n");
        }
    } else {
        iTotalFail++;
        JPEGLOG(__LINE__, szTestName, " - open failed");
    }




    printf("Begin fuzz testing...\n");
    szTestName = (char *)"Single Byte Sequential Corruption Test";
    iTotal++;
    pFuzzData = (uint8_t *)malloc(sizeof(tulips));
    JPEGLOG(__LINE__, szTestName, szStart);


    for (i=0; i<2000; i++) {
        memcpy(pFuzzData, tulips, sizeof(tulips));
        pFuzzData[i] = ~pFuzzData[i];
        if (jpg.openFLASH(pFuzzData, sizeof(tulips), JPEGDraw)) {
            rc = jpg.decode(0,0,0);
            jpg.close();
        }
    }
    JPEGLOG(__LINE__, szTestName, " - PASSED");
    iTotalPass++;
    

    szTestName = (char *)"Multi-Byte Random Corruption Test";
    iTotal++;
    JPEGLOG(__LINE__, szTestName, szStart);
    for (i=0; i<1000; i++) {
        int iOffset;
        memcpy(pFuzzData, tulips, sizeof(tulips));
        iOffset = rand() % sizeof(tulips);
        pFuzzData[iOffset] = (uint8_t)rand();
        iOffset = rand() % sizeof(tulips);
        pFuzzData[iOffset] = (uint8_t)rand();
        if (jpg.openFLASH((uint8_t *)tulips, sizeof(tulips), JPEGDraw)) {
            rc = jpg.decode(0,0,0);
            jpg.close();
        }
    }
    JPEGLOG(__LINE__, szTestName, " - PASSED");
    iTotalPass++;
    
    free(pFuzzData);
    printf("Total tests: %d, %d passed, %d failed\n", iTotal, iTotalPass, iTotalFail);
    return 0;
}
