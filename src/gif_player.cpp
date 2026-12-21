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

static void GIFFree(void *p)
{
    if (p) {
        free(p);
    }
}

// constructor
GIFPlayer::GIFPlayer(MatrixPanel_I2S_DMA *display) 
  : x_offset(0),
    y_offset(0),
    dma_display(display),
    gifBuffer(nullptr),
    gifBufferSize(0),
    frameBuffer(nullptr),
    frameBufferSize(0)
{   
    instance = this;
    gif.begin(LITTLE_ENDIAN_PIXELS); // Initialise GIF decoder

    if (psramFound()) {
        Serial.printf("PSRAM ready! Free PSRAM: %u bytes\n", ESP.getFreePsram());
    }

    Serial.printf("GIFPlayer initialised successfully\n");
}

// to free up PSRAM when GIFPlayer is destroyed
GIFPlayer::~GIFPlayer()
{   
    if (frameBuffer) {
        free(frameBuffer);
        frameBuffer = nullptr;
    }
    if (gifBuffer) {
        free(gifBuffer);
        gifBuffer = nullptr;
    }
}

// --------------------------------------------------
// Play one GIF
// --------------------------------------------------
void GIFPlayer::showGIF(const char *name)
{
    if (!dma_display) {
        return;
    }

    Serial.printf("Playing: %s\n", name);

    // 1. Read GIF file from LittleFS into PSRAM
    File file = FILESYSTEM.open(name, FILE_READ);
    if (!file) {
        Serial.printf("Failed to open GIF: %s\n", name);
        return;
    }

    size_t fileSize = file.size();
    if (fileSize == 0) {
        file.close();
        return;
    }

    if (fileSize > gifBufferSize) {
        if (gifBuffer) {
            free(gifBuffer);
            gifBuffer = nullptr;
        }

        gifBuffer = (uint8_t *) GIFAlloc(fileSize);
        if (!gifBuffer) {
            Serial.printf("Failed to allocate %u bytes in PSRAM\n", fileSize);
            gifBufferSize = 0;
            file.close();
            return;
        }
        gifBufferSize = fileSize;
    }

    size_t bytesRead = file.read(gifBuffer, fileSize);
    file.close();

    if (bytesRead != fileSize) {
        Serial.println("Error reading GIF into PSRAM");
        return;
    }

    // 2. Open GIF directly from PSRAM
    if (!gif.open(gifBuffer, fileSize, GIFDraw)) {
        Serial.println("AnimatedGIF failed to open buffer");
        return;
    }

    // 3. Attach Internal SRAM Turbo buffer AFTER gif.open()
    int gifWidth = gif.getCanvasWidth();
    int gifHeight = gif.getCanvasHeight();

    Serial.printf(
        "GIF size: %d x %d\n",
        gifWidth,
        gifHeight
    );

    // 4. Allocate & attach COOKED FrameBuf in PSRAM (3 bytes/pixel + safety margin)
    size_t neededFrameBytes = ((size_t)(gifWidth) * gifHeight * 3) + 64;
    if (neededFrameBytes > frameBufferSize) {
        if (frameBuffer) {
            free(frameBuffer);
            frameBuffer = nullptr;
        }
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

    // 4. Unthrottled decode + precise frame timing
    int frameDelayMs = 0;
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
    uint16_t *cookedPixels = reinterpret_cast<uint16_t *>(pDraw->pPixels) + sourceStart;

    instance->dma_display->drawRGBBitmap(startX, y, cookedPixels, width, 1);
}