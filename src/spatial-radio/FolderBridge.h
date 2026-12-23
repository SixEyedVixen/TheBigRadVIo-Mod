// FolderBridge.h  --  the shared memory between the folder player (TheBigRadVIoAudio.exe) and the plugin.
// "Local\\TheBigRadVIo-Folder-<game pid>", made by the helper. media.cpp reads it and writes cmd.
#pragma once
#include <windows.h>
#include <cstdint>
#include <cstddef>

namespace folder_radio {

// Shared with the plugin (media.cpp reads it, the card's buttons write cmd). "Local\TheBigRadVIo-Folder-<game pid>".
constexpr uint32_t kMagic = 0x3146524c;  // "LRF1"
constexpr LONG kPlay = 1, kPause = 2, kNext = 4, kPrev = 8;
struct Bridge {
    uint32_t magic;
    volatile LONG serial;      // odd while the text below is being written
    volatile LONG status;      // 0 no music found, 2 paused, 3 playing (media::Status)
    volatile LONG cmd;         // kPlay | kPause | kNext | kPrev, set by the plugin, cleared by the helper
    volatile LONG64 posMs;     // position when read, -1 unknown
    volatile LONG64 durMs;
    volatile LONG64 stamp;     // GetTickCount64() when posMs was read
    volatile LONG tracks;      // files in the playlist
    char title[160];
    char artist[96];
    wchar_t cover[260];        // PNG of the embedded cover, "" when the file has none
};
static_assert(sizeof(Bridge) == 824 && offsetof(Bridge, title) == 44 && offsetof(Bridge, cover) == 300);

}  // namespace folder_radio
