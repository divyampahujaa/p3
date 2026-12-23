#pragma once
#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <PNGdec.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>

class DiscRotator {
    private:
        static constexpr int SIZE = 64;
    
        MatrixPanel_I2S_DMA *dma_display;
        PNG png;

        uint16_t *sourceImage;
        uint16_t *frameBuffer;

        float currentAngleRad;
        float angularSpeedRad;
        unsigned long lastUpdateMs;
        bool hasImage;
        bool isPaused = false;

        static DiscRotator *instance;
        static int pngDrawCallback(PNGDRAW *pDraw);

    public:
        DiscRotator(MatrixPanel_I2S_DMA *display);
        ~DiscRotator();

        bool loadFromFile(const char *path);
        void clear();
        void setRPM(float rpm);
        void update();
        bool isReady() const { return hasImage; }

        void pause() { isPaused = true; }
        void resume() {
            isPaused = false;
            lastUpdateMs = millis(); // Reset timer so angle continues smoothly without jumping
        }
        bool paused() const { return isPaused; }

};
