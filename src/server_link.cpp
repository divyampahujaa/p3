#include "ServerLink.hpp"
#include <WebSocketsClient.h>
#include <WiFi.h>

namespace {
    WebSocketsClient webSocket;
    String authHeader;
    String serverHost;

    volatile RemoteCmd pendingCmd = RemoteCmd::NONE;
    String lastPayload = "";
    portMUX_TYPE cmdMux = portMUX_INITIALIZER_UNLOCKED;

    QueueHandle_t txQueue = nullptr;
    
    // ISRG Root X1 (Let's Encrypt Root CA - valid until June 2035)
    const char* ISRG_ROOT_X1 = ISRG_ROOT_X1;

    void queueCommand(RemoteCmd cmd, const String& payload) {
        portENTER_CRITICAL(&cmdMux);
        pendingCmd = cmd;
        lastPayload = payload;
        portEXIT_CRITICAL(&cmdMux);
    }

    void handleIncomingText(const String& msg) { // msg = {<cmd>:<payload>}
        int sep = msg.indexOf(':');
        String cmd = (sep == -1) ? msg : msg.substring(0, sep);
        String payload = (sep == -1) ? "" : msg.substring(sep + 1);

        if (cmd == "STATUS") {
            String reply = "SRAM:" + String(ESP.getFreeHeap()) +
                           ",PSRAM:" + String(ESP.getFreePsram()) +
                           ",RSSI:" + String(WiFi.RSSI());
            webSocket.sendTXT(reply);
        } else if (cmd == "NEW_PLAYLIST") {
            webSocket.sendTXT("ACK:NEW_PLAYLIST");
            queueCommand(RemoteCmd::NEW_PLAYLIST, payload);
        } else if (cmd == "CLEAR_CACHE") {
            webSocket.sendTXT("ACK:CLEAR_CACHE");
            queueCommand(RemoteCmd::CLEAR_CACHE, payload);
        } else if (cmd == "REBOOT") {
            webSocket.sendTXT("ACK:REBOOT");
            queueCommand(RemoteCmd::REBOOT, payload);
        } else if (cmd == "PLAY_COVER") {
            webSocket.sendTXT("ACK:PLAY_COVER");
            queueCommand(RemoteCmd::PLAY_COVER, payload);
        } else if (cmd == "STOP_COVER") {
            webSocket.sendTXT("ACK:STOP_COVER");
            queueCommand(RemoteCmd::STOP_COVER, payload);
        } else {
            webSocket.sendTXT("UNKNOWN_CMD:" + cmd);
        }
    }

    void onWebSocketEvent(WStype_t type, uint8_t* payload, size_t length) {
        switch (type) {
            case WStype_CONNECTED:
                Serial.println("[ServerLink] Connected over TLS");
                webSocket.sendTXT("ONLINE:ESP32-S3");
                break;

            case WStype_DISCONNECTED:
                Serial.println("[ServerLink] Disconnected");
                break;

            case WStype_TEXT: {
                String msg = String((char*)payload);
                Serial.printf("[ServerLink] Command: %s\n", msg.c_str());
                handleIncomingText(msg);
                break;
            }

            case WStype_ERROR:
                Serial.println("[ServerLink] TLS/WS Error");
                break;

            default:
                break;
        }
    }

    void wsTask(void* pvParameters) {
        webSocket.beginSSL(serverHost.c_str(), 443, "/ws", ISRG_ROOT_X1);
        webSocket.setExtraHeaders(authHeader.c_str());
        webSocket.onEvent(onWebSocketEvent);
        webSocket.setReconnectInterval(5000);
        webSocket.enableHeartbeat(15000, 3000, 2);

        for (;;) {
            webSocket.loop();

            // Drain any replies queued from other tasks (such as SWITCH_COMPLETE)
            char* outgoing = nullptr;
            while (txQueue && xQueueReceive(txQueue, &outgoing, 0) == pdTRUE) {
                if (outgoing) {
                    webSocket.sendTXT(outgoing);
                    free(outgoing);
                }
            }

            vTaskDelay(pdMS_TO_TICKS(10));
        }
    }
}

namespace ServerLink {
    void begin(const char* host, const char* bearerToken) {
        serverHost = host;
        authHeader = "Authorization: Bearer " + String(bearerToken);
        txQueue = xQueueCreate(8, sizeof(char*));
        
        xTaskCreatePinnedToCore(
            wsTask,
            "ServerLinkTask",
            8192,   // 8 KB stack needed for mbedTLS handshake
            nullptr,
            1,
            nullptr,
            0       // Pin to Core 0 (alongside Wi-Fi stack)
        );
    }

    RemoteCmd consumePendingCommand() {
        portENTER_CRITICAL(&cmdMux);
        RemoteCmd cmd = pendingCmd;
        pendingCmd = RemoteCmd::NONE;
        portEXIT_CRITICAL(&cmdMux);
        return cmd;
    }

    String getLastPayload() {
        portENTER_CRITICAL(&cmdMux);
        String copy = lastPayload;
        portEXIT_CRITICAL(&cmdMux);
        return copy;
    }

    void sendMessage(const String& msg) {
        if (!txQueue) return;
        char* copy = strdup(msg.c_str());
        if (copy && xQueueSend(txQueue, &copy, 0) != pdTRUE) {
            free(copy);
        }
    }
}
