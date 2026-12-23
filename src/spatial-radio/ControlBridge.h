// SPDX-License-Identifier: GPL-3.0-or-later
// ControlBridge.h  --  shared state for live source switching, playback extras, the HUD and the update notice.
//
// "Local\\TheBigRadVIo-Control-<game pid>", created by the plugin before it starts the helpers. The plugin
// writes requests (volume steps, seeking, repeat, shuffle). TheBigRadVIoAudio.exe applies them and publishes
// what it is doing. TheBigRadVIoMetadata.exe reads the same block for the HUD and reports a newer release.
#pragma once
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <cwchar>
#include <string>

namespace radio_control {

constexpr uint32_t kMagic = 0x31435253; // "SRC1"

// Bit positions in ControlBridge::sources; also the value of ControlBridge::source.
enum Source : LONG { Spotify = 0, YTMRs = 1, YTMDesktop = 2, Folder = 3, External = 4, SourceCount = 5 };

// ControlBridge::commands
constexpr LONG kRepeatToggle = 1;
constexpr LONG kShuffleToggle = 2;

// ControlBridge::wheel
constexpr LONG kWheelStock = 1;
constexpr LONG kWheelOwn = 2;
constexpr LONG kWheelPad = 4;

// ControlBridge::lastAction, shown by the HUD.
enum Action : LONG {
    None = 0, Next, Previous, PlayPause, VolumeUp, VolumeDown, SeekForward, SeekBack,
    Repeat, Shuffle, SourceSwitch,
};

struct ControlBridge {
    uint32_t magic;
    uint32_t version;
    // plugin -> audio helper; each is consumed with InterlockedExchange(..., 0)
    volatile LONG commands;
    volatile LONG volumeSteps;   // +1 = louder by one step, -1 = quieter
    volatile LONG seekSeconds;   // signed, local music only
    // plugin -> HUD
    volatile LONG stockVolume;   // the game's own radio volume, 0 to 10
    // audio helper -> plugin and HUD
    volatile LONG sources;       // bit per Source that can be selected now
    volatile LONG source;        // Source being played, -1 while switching
    volatile LONG volumePercent; // the selected source's master volume
    volatile LONG repeat;        // local music: repeats left, -1 forever, 0 off
    volatile LONG shuffle;       // local music: 1 while shuffled
    volatile LONG hudSerial;     // changes whenever the HUD should show itself
    volatile LONG lastAction;    // Action behind the latest hudSerial
    // metadata helper -> plugin
    volatile LONG updateSerial;  // set once a newer release was found
    char updateTag[40];
    // plugin -> HUD: 0 = no slider, 1 = the game's volume, 2 = the station's own; + kWheelPad for a controller
    volatile LONG wheel;
    volatile LONG reserved[3];
};
static_assert(sizeof(ControlBridge) == 112 && offsetof(ControlBridge, updateTag) == 56);

inline std::wstring mappingName(DWORD pid) { return L"Local\\TheBigRadVIo-Control-" + std::to_wstring(pid); }

inline void announce(ControlBridge& bridge, Action action) {
    InterlockedExchange(&bridge.lastAction, action);
    InterlockedIncrement(&bridge.hudSerial);
}

// [Source] Mode values, in Source order.
inline const wchar_t* modeName(LONG source) {
    switch (source) {
    case Spotify: return L"app";
    case YTMRs: return L"ytmrs";
    case YTMDesktop: return L"ytmdesktop";
    case Folder: return L"folder";
    case External: return L"external";
    default: return L"";
    }
}

inline LONG sourceFromMode(const wchar_t* mode) {
    if (!_wcsicmp(mode, L"app") || !_wcsicmp(mode, L"spotify")) return Spotify;
    if (!_wcsicmp(mode, L"ytmrs") || !_wcsicmp(mode, L"ytm-rs")) return YTMRs;
    if (!_wcsicmp(mode, L"ytmdesktop") || !_wcsicmp(mode, L"youtube-music-desktop")) return YTMDesktop;
    if (!_wcsicmp(mode, L"folder") || !_wcsicmp(mode, L"local")) return Folder;
    if (!_wcsicmp(mode, L"external")) return External;
    return -1;
}

inline const char* displayName(LONG source) {
    switch (source) {
    case Spotify: return "Spotify";
    case YTMRs: return "ytm-rs";
    case YTMDesktop: return "YTMDesktop";
    case Folder: return "Local Music";
    case External: return "External player";
    default: return "";
    }
}

// [Source] Cycle: the sources the switch button visits, in order. Unknown names are skipped.
inline LONG cycleMask(const wchar_t* ini) {
    wchar_t raw[256]{};
    GetPrivateProfileStringW(L"Source", L"Cycle", L"app,ytmrs,ytmdesktop,folder", raw, ARRAYSIZE(raw), ini);
    LONG mask = 0;
    wchar_t* context = nullptr;
    for (wchar_t* token = wcstok_s(raw, L", \t", &context); token; token = wcstok_s(nullptr, L", \t", &context)) {
        const LONG source = sourceFromMode(token);
        if (source >= 0 && source != External) mask |= 1L << source;
    }
    return mask;
}

// The source after `current` in Spotify, ytm-rs, YTMDesktop, Local order that is both listed and available.
inline LONG nextSource(LONG current, LONG listed, LONG available) {
    const LONG wanted = listed & available;
    for (LONG step = 1; step <= SourceCount; ++step) {
        const LONG candidate = ((current < 0 ? 0 : current) + step) % SourceCount;
        if (candidate != External && (wanted & (1L << candidate))) return candidate;
    }
    return -1;
}

} // namespace radio_control

namespace radio_control {

// Opens the plugin's control block on first use; safe to call from several threads.
class ControlLink {
public:
    explicit ControlLink(DWORD pid) : name_(mappingName(pid)) { InitializeSRWLock(&lock_); }
    ~ControlLink() {
        if (view_) UnmapViewOfFile(view_);
        if (mapping_) CloseHandle(mapping_);
    }
    ControlLink(const ControlLink&) = delete;
    ControlLink& operator=(const ControlLink&) = delete;

    ControlBridge* get() {
        AcquireSRWLockExclusive(&lock_);
        const ULONGLONG now = GetTickCount64();
        if (!view_ && now >= retry_) {
            retry_ = now + 1000;
            mapping_ = OpenFileMappingW(FILE_MAP_WRITE, FALSE, name_.c_str());
            if (mapping_) view_ = static_cast<ControlBridge*>(MapViewOfFile(mapping_, FILE_MAP_WRITE, 0, 0, sizeof(ControlBridge)));
            if (view_ && view_->magic != kMagic) { UnmapViewOfFile(view_); view_ = nullptr; }
            if (!view_ && mapping_) { CloseHandle(mapping_); mapping_ = nullptr; }
        }
        ControlBridge* view = view_;
        ReleaseSRWLockExclusive(&lock_);
        return view;
    }

private:
    std::wstring name_;
    SRWLOCK lock_;
    HANDLE mapping_ = nullptr;
    ControlBridge* view_ = nullptr;
    ULONGLONG retry_ = 0;
};

} // namespace radio_control
