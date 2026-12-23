#include "DiscRotator.hpp"
#include "littlefs_config.h"
#include <cmath>

DiscRotator *DiscRotator::instance = nullptr;


DiscRotator::DiscRotator(MatrixPanel_I2S_DMA *display)
    : dma_display(display),
      sourceImage(nullptr),
      frameBuffer(nullptr),
      currentAngleRad(0.0f),
      angularSpeedRad(3.49f), // ~33.3 RPM default
      lastUpdateMs(0),
      hasImage(false)
{
    instance = this;
    size_t bufBytes = SIZE * SIZE * sizeof(uint16_t);

    sourceImage = (uint16_t *)(psramFound() ? ps_malloc(bufBytes) : malloc(bufBytes));
    frameBuffer = (uint16_t *)(psramFound() ? ps_malloc(bufBytes) : malloc(bufBytes));

    if (sourceImage && frameBuffer) {
        memset(sourceImage, 0, bufBytes);
        memset(frameBuffer, 0, bufBytes);
        Serial.println("DiscRotator initialised successfully");
    } else {
        Serial.println("DiscRotator buffer allocation failed!");
    }
}

DiscRotator::~DiscRotator()
{
    clear();

    if (sourceImage) {
        free(sourceImage);
        sourceImage = nullptr;
    }
    if (frameBuffer) {
        free(frameBuffer);
        frameBuffer = nullptr;
    }
}

// --------------------------------------------------
// Clean Up Loaded Image & Blank Display
// --------------------------------------------------
void DiscRotator::clear()
{
    hasImage = false;
    currentAngleRad = 0.0f;
    lastUpdateMs = 0;
    isPaused = false;

    size_t bufBytes = SIZE * SIZE * sizeof(uint16_t);
    if (sourceImage) {
        memset(sourceImage, 0, bufBytes);
    }
    if (frameBuffer) {
        memset(frameBuffer, 0, bufBytes);
    }
    if (dma_display) {
        dma_display->clearScreen();
    }
}

// --------------------------------------------------
// Load 64x64 PNG from LittleFS into PSRAM
// --------------------------------------------------
bool DiscRotator::loadFromFile(const char *path)
{
    if (!sourceImage || !frameBuffer) {
        return false;
    }

    // Reset previous image state before loading the new one
    clear();

    File file = FILESYSTEM.open(path, FILE_READ);
    if (!file) {
        Serial.printf("DiscRotator: Failed to open %s\n", path);
        return false;
    }

    size_t fileSize = file.size();
    if (fileSize == 0) {
        file.close();
        return false;
    }

    // Read compressed PNG into temporary PSRAM buffer and close LittleFS immediately
    uint8_t *pngBuf = (uint8_t *)(psramFound() ? ps_malloc(fileSize) : malloc(fileSize));
    if (!pngBuf) {
        Serial.println("DiscRotator: PSRAM alloc failed for PNG file");
        file.close();
        return false;
    }

    size_t bytesRead = file.read(pngBuf, fileSize);
    file.close();

    if (bytesRead != fileSize) {
        Serial.println("DiscRotator: Incomplete PNG read");
        free(pngBuf);
        return false;
    }

    // Decode PNG from RAM into sourceImage via pngDrawCallback
    int rc = png.openRAM(pngBuf, fileSize, pngDrawCallback);
    if (rc != PNG_SUCCESS) {
        Serial.printf("DiscRotator: PNG decode open failed (err %d)\n", rc);
        free(pngBuf);
        return false;
    }

    Serial.printf("DiscRotator: Decoding %s (%d x %d)\n", path, png.getWidth(), png.getHeight());
    rc = png.decode(nullptr, 0);
    png.close();
    free(pngBuf); // Temporary file buffer no longer needed

    if (rc != PNG_SUCCESS) {
        Serial.printf("DiscRotator: PNG decode failed (err %d)\n", rc);
        clear();
        return false;
    }

    currentAngleRad = 0.0f;
    lastUpdateMs = millis();
    hasImage = true;
    Serial.printf("DiscRotator: Ready to rotate %s\n", path);
    return true;
}

// --------------------------------------------------
// Static PNG Row Callback -> Writes RGB565 into sourceImage
// --------------------------------------------------
int DiscRotator::pngDrawCallback(PNGDRAW *pDraw)
{
    if (!instance || !instance->sourceImage || !pDraw) {
        return 0;
    }

    int imgW = instance->png.getWidth();
    int imgH = instance->png.getHeight();

    // Center-crop or center-place image inside the 64x64 sourceImage buffer
    int offsetX = (SIZE - imgW) / 2;
    int offsetY = (SIZE - imgH) / 2;

    int dstY = offsetY + pDraw->y;
    if (dstY < 0 || dstY >= SIZE) {
        return 1; // Continue decoding remaining rows
    }

    uint16_t lineRGB565[SIZE];
    // Convert PNG scanline to little-endian RGB565 (black background for transparent pixels)
    instance->png.getLineAsRGB565(pDraw, lineRGB565, PNG_RGB565_LITTLE_ENDIAN, 0x000000);

    for (int x = 0; x < pDraw->iWidth; x++) {
        int dstX = offsetX + x;
        if (dstX >= 0 && dstX < SIZE) {
            instance->sourceImage[dstY * SIZE + dstX] = lineRGB565[x];
        }
    }

    return 1;
}

// --------------------------------------------------
// Set Rotation Speed in RPM
// --------------------------------------------------
void DiscRotator::setRPM(float rpm)
{
    angularSpeedRad = (rpm * 2.0f * PI) / 60.0f;
}

// --------------------------------------------------
// Smooth 60 FPS Inverse Fixed-Point Rotation
// --------------------------------------------------
// Helper: Scale an RGB565 color by an 8-bit alpha (0 = black, 255 = full brightness)
static inline uint16_t scaleRGB565(uint16_t color, uint8_t alpha)
{
    if (alpha == 255) return color;
    if (alpha == 0)   return 0x0000;

    uint32_t r = ((color >> 11) & 0x1F) * alpha / 255;
    uint32_t g = ((color >> 5)  & 0x3F) * alpha / 255;
    uint32_t b = (color         & 0x1F) * alpha / 255;

    return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

// Helper: Bilinear blend of 4 RGB565 pixels using 8-bit fractional weights (fx, fy in 0..255)
static inline uint16_t bilinearRGB565(uint16_t c00, uint16_t c10, uint16_t c01, uint16_t c11,
                                      uint32_t fx, uint32_t fy)
{
    uint32_t invFx = 256 - fx;
    uint32_t invFy = 256 - fy;

    uint32_t w00 = (invFx * invFy) >> 8;
    uint32_t w10 = (fx    * invFy) >> 8;
    uint32_t w01 = (invFx * fy)    >> 8;
    uint32_t w11 = (fx    * fy)    >> 8;

    uint32_t r = (((c00 >> 11) & 0x1F) * w00 + ((c10 >> 11) & 0x1F) * w10 +
                  ((c01 >> 11) & 0x1F) * w01 + ((c11 >> 11) & 0x1F) * w11) >> 8;

    uint32_t g = (((c00 >> 5)  & 0x3F) * w00 + ((c10 >> 5)  & 0x3F) * w10 +
                  ((c01 >> 5)  & 0x3F) * w01 + ((c11 >> 5)  & 0x3F) * w11) >> 8;

    uint32_t b = ((c00         & 0x1F) * w00 + (c10         & 0x1F) * w10 +
                  (c01         & 0x1F) * w01 + (c11         & 0x1F) * w11) >> 8;

    return static_cast<uint16_t>((r << 11) | (g << 5) | b);
}

void DiscRotator::update()
{
    if (!dma_display || !hasImage || !sourceImage || !frameBuffer || isPaused) {
        return;
    }

    unsigned long now = millis();
    if (lastUpdateMs == 0) {
        lastUpdateMs = now;
    }

    unsigned long dtMs = now - lastUpdateMs;
    if (dtMs < 16) {
        return; // ~60 FPS cap
    }
    lastUpdateMs = now;

    float dtSec = dtMs / 1000.0f;
    currentAngleRad += angularSpeedRad * dtSec;
    if (currentAngleRad >= 2.0f * PI) {
        currentAngleRad -= 2.0f * PI;
    } else if (currentAngleRad < 0.0f) {
        currentAngleRad += 2.0f * PI;
    }

    const int32_t FP_SHIFT = 16;
    const int32_t FP_ONE = (1 << FP_SHIFT);
    const int32_t FP_HALF = (1 << (FP_SHIFT - 1));

    int32_t cosA = static_cast<int32_t>(cosf(-currentAngleRad) * FP_ONE);
    int32_t sinA = static_cast<int32_t>(sinf(-currentAngleRad) * FP_ONE);
    const int32_t centerFP = (31 << FP_SHIFT) + FP_HALF;

    // Anti-aliased outer edge zone: full brightness up to 30.3px, smooth fade to 0 at 31.5px
    const float outerRadius = 31.5f;
    const float featherWidth = 1.2f;
    const float innerRadius = outerRadius - featherWidth;
    const float outerRadiusSq = outerRadius * outerRadius;
    const float innerRadiusSq = innerRadius * innerRadius;

    for (int dy = 0; dy < SIZE; dy++) {
        float fy = dy - 31.5f;
        float fySq = fy * fy;
        int64_t dyFP = (static_cast<int64_t>(dy) << FP_SHIFT) - centerFP;

        int32_t rowSrcX = centerFP - static_cast<int32_t>((dyFP * sinA) >> FP_SHIFT);
        int32_t rowSrcY = centerFP + static_cast<int32_t>((dyFP * cosA) >> FP_SHIFT);

        for (int dx = 0; dx < SIZE; dx++) {
            float fx = dx - 31.5f;
            float distSq = fx * fx + fySq;

            // Completely outside the disc
            if (distSq >= outerRadiusSq) {
                frameBuffer[dy * SIZE + dx] = 0x0000;
                continue;
            }

            // Compute anti-aliasing alpha (255 inside innerRadius, fades smoothly across outer 1.2px)
            uint8_t edgeAlpha = 255;
            if (distSq > innerRadiusSq) {
                float dist = sqrtf(distSq);
                float t = (outerRadius - dist) / featherWidth; // 1.0 -> 0.0
                edgeAlpha = static_cast<uint8_t>(t * 255.0f);
            }

            int64_t dxFP = (static_cast<int64_t>(dx) << FP_SHIFT) - centerFP;
            int32_t sxFP = rowSrcX + static_cast<int32_t>((dxFP * cosA) >> FP_SHIFT);
            int32_t syFP = rowSrcY + static_cast<int32_t>((dxFP * sinA) >> FP_SHIFT);

            int sx = sxFP >> FP_SHIFT;
            int sy = syFP >> FP_SHIFT;

            if (sx >= 0 && sx < SIZE - 1 && sy >= 0 && sy < SIZE - 1) {
                // Extract top 8 fractional bits (0..255) for bilinear interpolation
                uint32_t fracX = (sxFP >> 8) & 0xFF;
                uint32_t fracY = (syFP >> 8) & 0xFF;

                uint16_t c00 = sourceImage[sy * SIZE + sx];
                uint16_t c10 = sourceImage[sy * SIZE + (sx + 1)];
                uint16_t c01 = sourceImage[(sy + 1) * SIZE + sx];
                uint16_t c11 = sourceImage[(sy + 1) * SIZE + (sx + 1)];

                uint16_t blended = bilinearRGB565(c00, c10, c01, c11, fracX, fracY);
                frameBuffer[dy * SIZE + dx] = scaleRGB565(blended, edgeAlpha);
            } else if (sx >= 0 && sx < SIZE && sy >= 0 && sy < SIZE) {
                frameBuffer[dy * SIZE + dx] = scaleRGB565(sourceImage[sy * SIZE + sx], edgeAlpha);
            } else {
                frameBuffer[dy * SIZE + dx] = 0x0000;
            }
        }
    }

    dma_display->drawRGBBitmap(0, 0, frameBuffer, SIZE, SIZE);
}
