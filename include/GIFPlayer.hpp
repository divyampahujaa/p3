#pragma once

#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <AnimatedGIF.h>
#include <littlefs_config.h>
#include <esp_heap_caps.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include <vector>

using std::vector;

struct CachedGIF {
    String name;
    uint8_t *gifBuffer;   // PSRAM buffer for compressed GIF file
    size_t gifBufferSize;
};

class GIFPlayer {
    private:
        int x_offset, y_offset;
        File gifFile;
        MatrixPanel_I2S_DMA *dma_display;
        AnimatedGIF gif;

        vector<CachedGIF> playlist; // Vector to hold current playlist of GIFs
        int currentGIFIndex;

        vector<CachedGIF> pendingPlaylist; // Vector to hold next playlist of GIFs
    
        uint8_t *frameBuffer;  // PSRAM buffer for COOKED RGB565 frame
        size_t frameBufferSize;

        static GIFPlayer *instance;

        SemaphoreHandle_t playlistMutex = nullptr;

        volatile char activeSet = '\0';
        char pendingSet = '\0';


        // --------------------------------------------------
        // GIF drawing callback
        // --------------------------------------------------
        static void GIFDraw(GIFDRAW *pDraw);

    public:
        GIFPlayer(MatrixPanel_I2S_DMA *display);
        ~GIFPlayer();

         // Frees old PSRAM playlist and loads all .gif files from folderPath into PSRAM
        bool loadPlaylistFromFolder(const char *folderPath);

        // Plays the next GIF in the current playlist
        void playNext();

        // Frees all cached GIFs in PSRAM
        void clearPlaylist();

        bool hasPlaylist() const { return !playlist.empty(); }
        void playGIF(const CachedGIF &cachedGif);

        void setExternalPlaylist(char setName, vector<CachedGIF> &&newPlaylist);

        char getActiveSet() const { return activeSet; }
};