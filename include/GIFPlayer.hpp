#pragma once

#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <AnimatedGIF.h>
#include <littlefs_config.h>
#include <esp_heap_caps.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

class GIFPlayer {
    private:
        int x_offset, y_offset;
        File gifFile;
        MatrixPanel_I2S_DMA *dma_display;
        AnimatedGIF gif;

        uint8_t *gifBuffer;   // PSRAM buffer for compressed GIF file
        size_t gifBufferSize;

        uint8_t *frameBuffer;  // PSRAM buffer for COOKED RGB565 frame
        size_t frameBufferSize;

        static GIFPlayer *instance;

        // --------------------------------------------------
        // GIF drawing callback
        // --------------------------------------------------
        static void GIFDraw(GIFDRAW *pDraw);

    public:
        GIFPlayer(MatrixPanel_I2S_DMA *display);
        ~GIFPlayer();
        void showGIF(const char *name);
};