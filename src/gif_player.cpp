/**
 * @file gif_player.cpp
 * @author your name (you@domain.com)
 * @brief Given a GIF file, this code will play the GIF on the HUB75 LED matrix display.
 * 
 */

#include "GIFPlayer.hpp"
#include <littlefs_config.h>

GIFPlayer *GIFPlayer::instance = nullptr;

// constructor
GIFPlayer::GIFPlayer(MatrixPanel_I2S_DMA *display) 
  : x_offset(0),
    y_offset(0),
    dma_display(display)
{   
    instance = this;
    gif.begin(LITTLE_ENDIAN_PIXELS); // Initialise GIF decoder
    Serial.printf("GIFPlayer initialised successfully\n");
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

    if (!gif.open(
        name,
        GIFOpenFile,
        GIFCloseFile,
        GIFReadFile,
        GIFSeekFile,
        GIFDraw
    )) {
        Serial.println("Could not open GIF");
        return;
    }

    int gifWidth = gif.getCanvasWidth();
    int gifHeight = gif.getCanvasHeight();

    // Centre GIF on the matrix
    x_offset = (dma_display->width() - gifWidth) / 2;
    y_offset = (dma_display->height() - gifHeight) / 2;

    Serial.printf(
        "GIF size: %d x %d\n",
        gifWidth,
        gifHeight
    );

    dma_display->clearScreen();

    // Play until the GIF finishes
    while (gif.playFrame(true, nullptr)) {
        yield();
    }

    gif.close();

    Serial.println("GIF finished");
}

// --------------------------------------------------
// GIF file callbacks
// --------------------------------------------------
void *GIFPlayer::GIFOpenFile(const char *fname, int32_t *pSize)
{
    Serial.printf("Opening GIF: %s\n", fname);

    instance->gifFile = FILESYSTEM.open(fname, FILE_READ);

    if (!instance->gifFile) {
        Serial.println("Failed to open GIF");
        return nullptr;
    }

    *pSize = instance->gifFile.size();
    return &instance->gifFile;
}

void GIFPlayer::GIFCloseFile(void *pHandle)
{
    File *file = static_cast<File *>(pHandle);

    if (file && *file) {
        file->close();
    }
}

int32_t GIFPlayer::GIFReadFile(GIFFILE *pFile, uint8_t *pBuf, int32_t iLen)
{
    File *file = static_cast<File *>(pFile->fHandle);

    if (!file || !(*file)) {
        return 0;
    }

    int32_t bytesRead = file->read(pBuf, iLen);
    pFile->iPos = file->position();

    return bytesRead;
}

int32_t GIFPlayer::GIFSeekFile(GIFFILE *pFile, int32_t iPosition)
{
    File *file = static_cast<File *>(pFile->fHandle);

    if (!file || !(*file)) {
        return 0;
    }

    file->seek(iPosition);
    pFile->iPos = file->position();

    return pFile->iPos;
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

    uint8_t *pixels = pDraw->pPixels;
    uint16_t *palette = pDraw->pPalette;

    pixels += sourceStart;

    for (int x = 0; x < width; x++) {
        uint8_t index = pixels[x];

        // Preserve transparent pixels
        if (pDraw->ucHasTransparency &&
            index == pDraw->ucTransparent) {
            continue;
        }

        instance->dma_display->drawPixel(
            startX + x,
            y,
            palette[index]
        );
    }
}