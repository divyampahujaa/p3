#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <vector>
#include "GIFPlayer.hpp"
#include "secrets.h"
#include "WiFiClient.h"

class GIFManager {
public:
    static constexpr size_t BANK_CAPACITY = 2 * 1024 * 1024; // 2 MB per bank (4 MB total PSRAM)
    static constexpr int MAX_GIFS = 5;

    GIFManager(GIFPlayer *player);
    ~GIFManager();

    bool begin();

    // Parses NEW_PLAYLIST JSON, downloads all GIFs into the inactive PSRAM bank,
    // hands pointers to GIFPlayer, and returns the set name ("a" or "b") on success.
    String fetchAndActivate(const String &jsonPayload);

private:
    GIFPlayer *gifPlayer;
    uint8_t *bankBuffers[2] = { nullptr, nullptr }; // 0 = 'a', 1 = 'b'
};
