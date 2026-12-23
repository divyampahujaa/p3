#include "GIFManager.hpp"

GIFManager::GIFManager(GIFPlayer *player)
    : gifPlayer(player) {
        Serial.printf("[GIFManager] Initialized with server base URL: %s\n", SERVER_BASE_URL);
    }

GIFManager::~GIFManager()
{
    for (int i = 0; i < 2; i++) {
        if (bankBuffers[i]) {
            free(bankBuffers[i]);
            bankBuffers[i] = nullptr;
        }
    }
}

bool GIFManager::begin()
{
    if (!psramFound()) {
        Serial.println("[GIFManager] PSRAM not found!");
        return false;
    }

    for (int i = 0; i < 2; i++) {
        bankBuffers[i] = (uint8_t *)ps_malloc(BANK_CAPACITY);
        if (!bankBuffers[i]) {
            Serial.printf("[GIFManager] Failed to allocate Bank %d (%u bytes)\n", i, BANK_CAPACITY);
            return false;
        }
    }

    Serial.printf("[GIFManager] Allocated 2 x %u KB PSRAM banks. Free PSRAM: %u bytes\n",
                  BANK_CAPACITY / 1024, ESP.getFreePsram());
    return true;
}

String GIFManager::fetchAndActivate(const String &jsonPayload)
{
    JsonDocument doc;
    if (deserializeJson(doc, jsonPayload) != DeserializationError::Ok) {
        Serial.println("[GIFManager] Invalid NEW_PLAYLIST JSON");
        return "";
    }

    const char *setName = doc["set"]; // "a" or "b"
    JsonArray files = doc["files"];
    if (!setName || files.isNull()) {
        return "";
    }

    int bankIdx = (strcmp(setName, "a") == 0) ? 0 : 1;
    uint8_t *targetSlab = bankBuffers[bankIdx];
    if (!targetSlab) return "";

    WiFiClientSecure client;
    client.setCACert(ISRG_ROOT_X1); // Let's Encrypt ISRG Root X1
    client.setTimeout(5000); // 5s stream read timeout
    HTTPClient http;

    std::vector<CachedGIF> newPlaylist;
    size_t writeOffset = 0;

    for (JsonVariant pathVar : files) {
        if ((int)newPlaylist.size() >= MAX_GIFS) break;

        String relPath = pathVar.as<String>();
        String fullUrl = String(SERVER_BASE_URL) + "/gifs" + relPath;

        Serial.printf("[GIFManager] Downloading -> %s\n", fullUrl.c_str());

        if (!http.begin(client, fullUrl)) {
            Serial.println("[GIFManager] HTTP begin failed");
            continue;
        }

        http.addHeader("Authorization", String("Bearer ") + SERVER_TOKEN);

        int httpCode = http.GET();
        if (httpCode == HTTP_CODE_OK) {
            int contentLen = http.getSize();
            if (contentLen > 6 && (writeOffset + contentLen) <= BANK_CAPACITY) {
                uint8_t *destPtr = targetSlab + writeOffset;
                WiFiClient *stream = http.getStreamPtr();

                // Reliable chunked read loop across multiple TLS records
                size_t totalRead = 0;
                uint32_t lastDataMs = millis();
                while (totalRead < (size_t)contentLen && (millis() - lastDataMs) < 10000) {
                    size_t avail = stream->available();
                    if (avail > 0) {
                        size_t toRead = min(avail, (size_t)contentLen - totalRead);
                        size_t n = stream->readBytes(destPtr + totalRead, toRead);
                        if (n > 0) {
                            totalRead += n;
                            lastDataMs = millis();
                        }
                    } else if (!http.connected()) {
                        break;
                    } else {
                        delay(5);
                    }
                }

                if (totalRead == (size_t)contentLen && memcmp(destPtr, "GIF8", 4) == 0) {
                    newPlaylist.push_back(CachedGIF{ relPath, destPtr, totalRead });
                    writeOffset += totalRead;
                    Serial.printf("[GIFManager] Stored %s (%u bytes) in Bank '%s'\n",
                                  relPath.c_str(), totalRead, setName);
                } else {
                    Serial.printf("[GIFManager] Incomplete/invalid GIF (%u/%d bytes): %s\n",
                                  totalRead, contentLen, relPath.c_str());
                }
            } else {
                Serial.printf("[GIFManager] File too large or bank full (%d bytes)\n", contentLen);
            }
        } else {
            Serial.printf("[GIFManager] HTTP error %d for %s\n", httpCode, fullUrl.c_str());
        }

        http.end();
        client.stop();
    }

    if (newPlaylist.empty()) {
        Serial.println("[GIFManager] No valid GIFs downloaded in batch");
        return "";
    }

    // Hand the pointers into Bank A or Bank B to GIFPlayer
    if (gifPlayer) {
        gifPlayer->setExternalPlaylist(setName[0], std::move(newPlaylist));
    }

    return String(setName);
}
