#pragma once

#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <AnimatedGIF.h>
#include <littlefs_config.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

class GIFPlayer {
    private:
        int x_offset, y_offset;
        File gifFile;
        MatrixPanel_I2S_DMA *dma_display;
        AnimatedGIF gif;
        
        static GIFPlayer *instance;

        // --------------------------------------------------
        // GIF file callbacks
        // --------------------------------------------------
        static void *GIFOpenFile(const char *fname, int32_t *pSize);
        static void GIFCloseFile(void *pHandle);
        static int32_t GIFReadFile(GIFFILE *pFile, uint8_t *pBuf, int32_t iLen);
        static int32_t GIFSeekFile(GIFFILE *pFile, int32_t iPosition);
        
        // --------------------------------------------------
        // GIF drawing callback
        // --------------------------------------------------
        static void GIFDraw(GIFDRAW *pDraw);

    public:
        GIFPlayer(MatrixPanel_I2S_DMA *display);
        void showGIF(const char *name);
};