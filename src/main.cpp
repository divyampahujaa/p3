
#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <AnimatedGIF.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include "hub75_config.h"
#include "littlefs_config.h"
#include "GIFPlayer.hpp"
#include "DiscRotator.hpp"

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

MatrixPanel_I2S_DMA *dma_display = nullptr;
GIFPlayer *gifPlayer = nullptr;
DiscRotator *discRotator = nullptr;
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

    dma_display->setBrightness8(255);
    dma_display->clearScreen();

    gifPlayer = new GIFPlayer(dma_display);
    Serial.println("GIF player ready");
    gifPlayer->loadPlaylistFromFolder("/gifs");

    discRotator = new DiscRotator(dma_display);
    discRotator->setRPM(25.0f);
    if (!discRotator->loadFromFile("/img1.png")) {
        Serial.println("Could not load /img1.png");
    }
}
// --------------------------------------------------
// Main loop
// --------------------------------------------------

void loop()
{
//   gifPlayer->playNext();
    discRotator->update();
  
}
