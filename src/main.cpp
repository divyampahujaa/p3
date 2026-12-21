
#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <AnimatedGIF.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include "hub75_config.h"

// --------------------------------------------------
// HUB75 configuration
// --------------------------------------------------

HUB75_I2S_CFG::i2s_pins pins = {
    HUB75_R1, HUB75_G1, HUB75_B1,
    HUB75_R2, HUB75_G2, HUB75_B2,
    HUB75_A, HUB75_B, HUB75_C,
    HUB75_D, HUB75_E,
    HUB75_LAT, HUB75_OE, HUB75_CLK
};

#define FILESYSTEM LittleFS
#define FORMAT_LITTLEFS_IF_FAILED false

MatrixPanel_I2S_DMA *dma_display = nullptr;

AnimatedGIF gif;
File gifFile;

int x_offset = 0;
int y_offset = 0;

// RGB565 colours
const uint16_t myBLACK = 0x0000;
const uint16_t myWHITE = 0xFFFF;

// GIF directory
const char *gifDir = "/gifs";

// --------------------------------------------------
// GIF file callbacks
// --------------------------------------------------

void *GIFOpenFile(const char *fname, int32_t *pSize)
{
    Serial.printf("Opening GIF: %s\n", fname);

    gifFile = FILESYSTEM.open(fname, FILE_READ);

    if (!gifFile) {
        Serial.println("Failed to open GIF");
        return nullptr;
    }

    *pSize = gifFile.size();
    return &gifFile;
}

void GIFCloseFile(void *pHandle)
{
    File *file = static_cast<File *>(pHandle);

    if (file && *file) {
        file->close();
    }
}

int32_t GIFReadFile(GIFFILE *pFile, uint8_t *pBuf, int32_t iLen)
{
    File *file = static_cast<File *>(pFile->fHandle);

    if (!file || !(*file)) {
        return 0;
    }

    int32_t bytesRead = file->read(pBuf, iLen);
    pFile->iPos = file->position();

    return bytesRead;
}

int32_t GIFSeekFile(GIFFILE *pFile, int32_t iPosition)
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

void GIFDraw(GIFDRAW *pDraw)
{
    if (!dma_display || !pDraw) {
        return;
    }

    int y = y_offset + pDraw->iY + pDraw->y;

    if (y < 0 || y >= dma_display->height()) {
        return;
    }

    int startX = x_offset + pDraw->iX;
    int width = pDraw->iWidth;

    // Clip horizontally
    int sourceStart = 0;

    if (startX < 0) {
        sourceStart = -startX;
        width -= sourceStart;
        startX = 0;
    }

    if (startX + width > dma_display->width()) {
        width = dma_display->width() - startX;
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

        dma_display->drawPixel(
            startX + x,
            y,
            palette[index]
        );
    }
}

// --------------------------------------------------
// Play one GIF
// --------------------------------------------------

void ShowGIF(const char *name)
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
// Setup
// --------------------------------------------------

void setup()
{
    Serial.begin(115200);
    delay(500);

    Serial.println("\nESP32-S3 HUB75 GIF Player");

    // Mount LittleFS
    if (!FILESYSTEM.begin(FORMAT_LITTLEFS_IF_FAILED)) {
        Serial.println("LittleFS mount failed");
        while (true) {
            delay(1000);
        }
    }
    
    Serial.println("LittleFS Mounted Successfully");

    // Configure matrix
    HUB75_I2S_CFG mxconfig(
        PANEL_WIDTH,
        PANEL_HEIGHT,
        PANEL_CHAIN,
        pins
    );

    mxconfig.driver = HUB75_DRIVER;
    mxconfig.clkphase = HUB75_CLOCK_PHASE;
    mxconfig.i2sspeed = HUB75_I2S_SPEED;
    mxconfig.line_decoder = HUB75_LINE_DECODER;

    // Start display
    dma_display = new MatrixPanel_I2S_DMA(mxconfig);

    if (!dma_display || !dma_display->begin()) {
        Serial.println("Display initialisation failed");

        while (true) {
            delay(1000);
        }
    }

    Serial.println("Display initialisation succeeded");

    dma_display->setBrightness8(180);
    dma_display->clearScreen();

    // Initialise GIF decoder
    gif.begin(LITTLE_ENDIAN_PIXELS);

    Serial.println("GIF player ready");
}

// --------------------------------------------------
// Main loop
// --------------------------------------------------

void loop()
{
    File root = FILESYSTEM.open(gifDir);

    if (!root || !root.isDirectory()) {
        Serial.println("GIF directory not found: /gifs");
        if (root) {
            root.close();
        }
        delay(3000);
        return;
    }

    File entry = root.openNextFile();

    while (entry) {
        if (!entry.isDirectory()) {
            String path = entry.path();

            entry.close();

            if (path.endsWith(".gif") ||
                path.endsWith(".GIF")) {
                ShowGIF(path.c_str());
            }
        } else {
            entry.close();
        }

        entry = root.openNextFile();
    }

    root.close();

    Serial.println("GIF playlist complete");
    delay(1000);
}
