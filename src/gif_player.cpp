/**
 * @file gif_player.cpp
 * @author your name (you@domain.com)
 * @brief Given a GIF file, this code will play the GIF on the HUB75 LED matrix display.
 * 
 */

#include "GIFPlayer.hpp"
#include <littlefs_config.h>


GIFPlayer *GIFPlayer::instance = nullptr;

// --------------------------------------------------
// Custom Allocator Callbacks Required by AnimatedGIF
// --------------------------------------------------

// PSRAM allocator for the GIF file and COOKED frame buffer
static void *GIFAlloc(uint32_t u32Size)
{
    // Allocate in PSRAM if available, otherwise internal SRAM
    return psramFound() ? ps_malloc(u32Size) : malloc(u32Size);
}

static void GIFfree(void *p)
{
    if (p) {
        free(p);
        p = nullptr;
    }
}

// constructor
GIFPlayer::GIFPlayer(MatrixPanel_I2S_DMA *display) 
  : x_offset(0),
    y_offset(0),
    dma_display(display),
    currentGIFIndex(0),
    frameBuffer(nullptr),
    frameBufferSize(0)
{   
    instance = this;
    gif.begin(LITTLE_ENDIAN_PIXELS); // Initialise GIF decoder

    if (psramFound()) {
        Serial.printf("PSRAM ready! Free PSRAM: %u bytes\n", ESP.getFreePsram());
    }

    playlistMutex = xSemaphoreCreateMutex();

    Serial.printf("GIFPlayer initialised successfully\n");
}

// to free up PSRAM when GIFPlayer is destroyed
GIFPlayer::~GIFPlayer()
{   
    GIFfree(frameBuffer);
    clearPlaylist();
    if (playlistMutex) {
        vSemaphoreDelete(playlistMutex);
    }
}

// --------------------------------------------------
// Clear existing playlist from PSRAM
// --------------------------------------------------
void GIFPlayer::clearPlaylist()
{
    xSemaphoreTake(playlistMutex, portMAX_DELAY);
    // for (auto &gif : playlist) {
    //    GIFfree(gif.gifBuffer);
    // }
    playlist.clear();
    currentGIFIndex = 0;
    xSemaphoreGive(playlistMutex);
}

// --------------------------------------------------
// Load all GIFs from a folder into PSRAM  
// --------------------------------------------------
bool GIFPlayer::loadPlaylistFromFolder(const char *folderPath)
{
    // 1. Scan folderPath and close root BEFORE opening any GIF files
    vector<String> gifPaths;
    File root = FILESYSTEM.open(folderPath);

    if (!root || !root.isDirectory()) {
        Serial.printf("GIF directory not found: %s\n", folderPath);
        if (root) {
            root.close();
        }
        delay(3000);
        return false;
    }

    File entry = root.openNextFile();
    while (entry) {
        if (!entry.isDirectory()) {
            String path = entry.path();
            if (path.endsWith(".gif") || path.endsWith(".GIF")) {
                gifPaths.push_back(path);
            }
        }
        entry.close();
        entry = root.openNextFile();
    }

    root.close();

    if (gifPaths.empty()) {
        Serial.printf("No GIFs found in %s\n", folderPath);
        return false;
    }

    // 2. Free previous PSRAM playlist before loading the new set
    clearPlaylist();

    // 3. Now build the playlist in PSRAM
    for (auto &path:gifPaths) {
        File file = FILESYSTEM.open(path, FILE_READ);
        if (!file) {
            Serial.printf("Failed to open GIF: %s\n", path.c_str());
            continue;
        }

        size_t fileSize = file.size();
        if (fileSize == 0) {
            file.close();
            return false;
        }

        uint8_t *gifBuffer = (uint8_t *) GIFAlloc(fileSize);

        if (!gifBuffer) {
            Serial.printf("PSRAM alloc failed for %s (%u bytes)\n", path.c_str(), fileSize);
            file.close();
            continue;
        }

        size_t bytesRead = file.read(gifBuffer, fileSize);
        file.close();

        if (bytesRead != fileSize || fileSize < 6 || memcmp(gifBuffer, "GIF8", 4) != 0) {
            Serial.printf("Invalid or incomplete GIF: %s\n", path.c_str());
            GIFfree(gifBuffer);
            continue;
        }

        CachedGIF cachedGif = { path, gifBuffer, fileSize };
        playlist.push_back(cachedGif);

        Serial.printf("Cached in PSRAM: %s (%u bytes)\n", path.c_str(), fileSize);
    }

    Serial.printf("Loaded %u GIFs into PSRAM. Free PSRAM: %lu bytes\n", playlist.size(), ESP.getFreePsram());
    return !playlist.empty();
}

// --------------------------------------------------
// Play Next Cached GIF in PSRAM Loop. Round robin through the playlist.
// --------------------------------------------------
void GIFPlayer::playNext()
{
    if (!dma_display) {
        delay(100);
        return;
    }

    CachedGIF currentCopy = { "", nullptr, 0 };

    xSemaphoreTake(playlistMutex, portMAX_DELAY);
    // Swap in pendingPlaylist ONLY when we have finished a full cycle (index == 0)
    if (currentGIFIndex == 0 && !pendingPlaylist.empty()) {
        playlist = std::move(pendingPlaylist);
        pendingPlaylist.clear();
        activeSet = pendingSet; // Exposes the new active set!
        pendingSet = '\0';
        Serial.printf("[GIFPlayer] Switched to staged PSRAM playlist (%u GIFs)\n", playlist.size());
    }

    if (!playlist.empty()) {
        if (currentGIFIndex >= playlist.size()) {
            currentGIFIndex = 0;
        }
        currentCopy = playlist[currentGIFIndex];
        currentGIFIndex = (currentGIFIndex + 1) % playlist.size();
    }
    xSemaphoreGive(playlistMutex);

    if (!currentCopy.gifBuffer) {
        delay(100);
        return;
    }

    playGIF(currentCopy);
}

// --------------------------------------------------
// Play one GIF
// --------------------------------------------------
void GIFPlayer::playGIF(const CachedGIF &cachedGif)
{
    if (!dma_display) {
        return;
    }

    Serial.printf("Playing: %s\n", cachedGif.name.c_str());

    // 1. Open GIF directly from PSRAM
    if (!gif.open(cachedGif.gifBuffer, cachedGif.gifBufferSize, GIFDraw)) {
        Serial.println("AnimatedGIF failed to open buffer");
        return;
    }

    int gifWidth = gif.getCanvasWidth();
    int gifHeight = gif.getCanvasHeight();

    Serial.printf(
        "GIF size: %d x %d\n",
        gifWidth,
        gifHeight
    );

    // 2. Allocate & attach COOKED FrameBuf in PSRAM (3 bytes/pixel + safety margin)
    size_t neededFrameBytes = ((size_t)(gifWidth) * gifHeight * 3) + 64;
    if (neededFrameBytes > frameBufferSize) {
        GIFfree(frameBuffer);
        frameBuffer = (uint8_t *) GIFAlloc(neededFrameBytes);
        if (!frameBuffer) {
            Serial.println("Failed to allocate FrameBuf in PSRAM");
            frameBufferSize = 0;
            gif.close();
            return;
        }
        frameBufferSize = neededFrameBytes;
    }

    gif.setFrameBuf(frameBuffer);
    gif.setDrawType(GIF_DRAW_COOKED);

    x_offset = (dma_display->width() - gifWidth) / 2;
    y_offset = (dma_display->height() - gifHeight) / 2;

    dma_display->clearScreen();

    uint32_t gifStartMs = millis();

    // 4. Unthrottled decode + precise frame timing
    int frameDelayMs = 0;

    do {
        while (true) {
            unsigned long frameStart = millis();

            // 'false' prevents AnimatedGIF from blocking inside delay()
            int result = gif.playFrame(false, &frameDelayMs);
            if (result <= 0) {
                break; // GIF finished or error
            }

            // Wait only the remaining time after decoding & DMA push finished
            unsigned long elapsed = millis() - frameStart;
            if (frameDelayMs > (int)elapsed) {
                delay(frameDelayMs - elapsed);
            }
            yield();
        }
    } while (millis() - gifStartMs < 20000);

    gif.close();
    Serial.println("GIF finished");
}

// --------------------------------------------------
// GIF drawing callback
// --------------------------------------------------
void GIFPlayer::GIFDraw(GIFDRAW *pDraw)
{
    if (!instance->dma_display || !pDraw) {
        return;
    }

    int y = instance->y_offset + pDraw->iY + pDraw->y;

    if (y < 0 || y >= instance->dma_display->height()) {
        return;
    }

    int startX = instance->x_offset + pDraw->iX;
    int width = pDraw->iWidth;

    // Clip horizontally
    int sourceStart = 0;

    if (startX < 0) {
        sourceStart = -startX;
        width -= sourceStart;
        startX = 0;
    }

    if (startX + width > instance->dma_display->width()) {
        width = instance->dma_display->width() - startX;
    }

    if (width <= 0) {
        return;
    }

    // In GIF_DRAW_COOKED mode, pPixels already contains 16-bit RGB565 pixels
    // with transparency and frame disposal already composited!
    uint16_t *cookedPixels = (uint16_t *)(pDraw->pPixels) + sourceStart;

    instance->dma_display->drawRGBBitmap(startX, y, cookedPixels, width, 1);
}

void GIFPlayer::setExternalPlaylist(char setName, std::vector<CachedGIF> &&newPlaylist)
{
    if (newPlaylist.empty()) return;

    xSemaphoreTake(playlistMutex, portMAX_DELAY);
    if (playlist.empty()) {
        // First boot: activate immediately since nothing is playing yet
        playlist = std::move(newPlaylist);
        activeSet = setName;
        currentGIFIndex = 0;
        Serial.printf("[GIFPlayer] Activated initial PSRAM playlist (%u GIFs)\n", playlist.size());
    } else {
        // Stage for swap after the current 5-GIF cycle completes
        pendingPlaylist = std::move(newPlaylist);
        pendingSet = setName;
        Serial.printf("[GIFPlayer] Staged next PSRAM playlist (%u GIFs) — will switch after current set\n", pendingPlaylist.size());
    }
    xSemaphoreGive(playlistMutex);

    Serial.printf("[GIFPlayer] Activated new PSRAM playlist (%u GIFs)\n", playlist.size());
}