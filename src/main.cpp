
#include <Arduino.h>
#include <FS.h>
#include <LittleFS.h>
#include <AnimatedGIF.h>
#include <ESP32-HUB75-MatrixPanel-I2S-DMA.h>
#include "hub75_config.h"
#include "littlefs_config.h"
#include "GIFPlayer.hpp"
#include "DiscRotator.hpp"
#include "secrets.h"
#include <WiFi.h>
#include "ServerLink.hpp"
#include "GIFManager.hpp"

// --------------------------------------------------
// WiFi
// --------------------------------------------------
void connectToWiFi() {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    WiFi.persistent(false);

    Serial.printf("[WiFi] Connecting to %s", WIFI_SSID);
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);

    while (WiFi.status() != WL_CONNECTED) {
        delay(500);
        Serial.print(".");
    }

    Serial.printf("\n[WiFi] Connected! IP: %s\n", WiFi.localIP().toString().c_str());
}


volatile bool coverMode = false;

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
GIFManager *gifManager = nullptr;
GIFPlayer *gifPlayer = nullptr;
DiscRotator *discRotator = nullptr;


// --------------------------------------------------
// Core 0 Task: Handles Downloads & Command Waiting Without Blocking Display
// --------------------------------------------------
void networkCommandTask(void *pvParameters) {
    for (;;) {
        RemoteCmd cmd = ServerLink::consumePendingCommand();

        if (cmd == RemoteCmd::NEW_PLAYLIST) {
            String payload = ServerLink::getLastPayload();
            Serial.println("[NetTask] Downloading new playlist into inactive PSRAM bank...");

            String targetSet = gifManager->fetchAndActivate(payload);
            if (!targetSet.isEmpty()) {
                char expected = targetSet[0];
                Serial.printf("[NetTask] Staged set '%c'. Waiting for current set to finish...\n", expected);

                // Safely yields Core 0 while Core 1 finishes playing the existing 5 GIFs
                while (gifPlayer->getActiveSet() != expected && gifPlayer->getActiveSet() != '\0') {
                    vTaskDelay(pdMS_TO_TICKS(200));
                }

                if (gifPlayer->getActiveSet() == expected) {
                    Serial.printf("[NetTask] Matrix switched to set '%c'. Notifying server.\n", expected);
                    ServerLink::sendMessage("SWITCH_COMPLETE:" + targetSet);
                }
            }
        } else if (cmd == RemoteCmd::CLEAR_CACHE) {
            Serial.println("[NetTask] Clearing PSRAM playlist...");
            gifPlayer->clearPlaylist();
        } else if (cmd == RemoteCmd::PLAY_COVER) {
            Serial.println("[NetTask] Switching to cover mode");
            coverMode = true;
        } else if (cmd == RemoteCmd::STOP_COVER) {
            Serial.println("[NetTask] Resuming GIF playlist");
            coverMode = false;
        } else if (cmd == RemoteCmd::REBOOT) {
            Serial.println("[NetTask] Rebooting...");
            vTaskDelay(pdMS_TO_TICKS(200));
            ESP.restart();
        }

        vTaskDelay(pdMS_TO_TICKS(50));
    }
}



// --------------------------------------------------
// Setup
// --------------------------------------------------

void setup()
{
    Serial.begin(115200);
    delay(500);

    Serial.println("\nESP32-S3 HUB75 GIF Player");

    // Connect to WiFi
    Serial.println("Connecting to WiFi...");
    connectToWiFi();

    // Start encrypted WebSocket connection to server on Core 0
    ServerLink::begin(SERVER_HOST, SERVER_TOKEN);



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
    
    // Start GIFManager on Core 1
    gifManager = new GIFManager(gifPlayer);
    gifManager->begin();
    // gifPlayer->loadPlaylistFromFolder("/gifs");

    xTaskCreatePinnedToCore(
        networkCommandTask, // Function to run
        "NetCmdTask",       // Task name for debugging
        8192,               // Stack size in bytes (8 KB needed for HTTPS/TLS)
        nullptr,            // Task parameter
        1,                  // Priority (1 is standard background priority)
        nullptr,            // Task handle (not needed)
        0                   // <-- Core ID: 0 = Core 0 (Network), 1 = Core 1 (Arduino loop)
    );

    // discRotator = new DiscRotator(dma_display);
    // discRotator->setRPM(25.0f);
    // if (!discRotator->loadFromFile("/img1.png")) {
    //     Serial.println("Could not load /img1.png");
    // }
}
// --------------------------------------------------
// Main loop
// --------------------------------------------------

void loop()
{   
    if (coverMode && discRotator) {
        discRotator->update();
    } else if (gifPlayer) {
        gifPlayer->playNext();
    } else {
        delay(50);
    }
    // Handle incoming commands from server between GIF frames
    RemoteCmd cmd = ServerLink::consumePendingCommand();
    String payload = ServerLink::getLastPayload();

    if (cmd == RemoteCmd::NEW_PLAYLIST) {
        Serial.println("[Main] Renewing playlist...");
        String activatedSet = gifManager->fetchAndActivate(payload);
        if (!activatedSet.isEmpty()) {
            Serial.printf("[Main] Activated playlist set '%s'\n", activatedSet.c_str());
            ServerLink::sendMessage("SWITCH_COMPLETE:" + activatedSet);
        }
    } else if (cmd == RemoteCmd::CLEAR_CACHE) {
        Serial.println("[Main] Clearing cache...");
        Serial.printf("[Main] payload: %s\n", payload.c_str());

        // Clean LittleFS folder here
    } else if (cmd == RemoteCmd::REBOOT) {
        Serial.println("[Main] Rebooting...");
        delay(200);
        ESP.restart();
    }
    delay(10);


// // 1. Check for Serial commands ('p' = pause, 'r' = resume, 't' = toggle)
//     if (Serial.available() > 0) {
//         char cmd = Serial.read();
//         if (cmd == 'p' || cmd == 'P') {
//             Serial.println("Pausing disc...");
//             discRotator->pause();
//         } else if (cmd == 'r' || cmd == 'R') {
//             Serial.println("Resuming disc...");
//             discRotator->resume();
//         } else if (cmd == 't' || cmd == 'T') {
//             if (discRotator->paused()) {
//                 Serial.println("Resuming disc...");
//                 discRotator->resume();
//             } else {
//                 Serial.println("Pausing disc...");
//                 discRotator->pause();
//             }
//         }
//     }

//     // 2. Keep calling update() every loop—it handles coasting down & stopping automatically
//     discRotator->update();
}
