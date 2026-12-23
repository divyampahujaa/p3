#pragma once
#include <Arduino.h>

enum class RemoteCmd {
    NONE,
    NEW_PLAYLIST,
    CLEAR_CACHE,
    REBOOT,
    PLAY_COVER,
    STOP_COVER
};

namespace ServerLink {
    void begin(const char* host, const char* bearerToken);

    // Thread-safe check for your main/playback loop (clears flag after reading)
    RemoteCmd consumePendingCommand();
    String getLastPayload();

    // send status or log messages back to your VM
    void sendMessage(const String& msg);
}
