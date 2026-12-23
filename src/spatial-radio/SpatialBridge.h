#pragma once
#include <windows.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include "SpatialMix.h"

struct SpatialBridge {
    volatile LONG64 tick;
    volatile LONG64 stereo;
    volatile LONG mode;
    volatile LONG paused; // Previously padding, zero with an older adapter.
};
static_assert(sizeof(SpatialBridge) == 24 && offsetof(SpatialBridge, paused) == 20);

inline constexpr LONG cabinMode = 1;
inline constexpr LONG dialogueMode = 2;
inline constexpr LONG cinematicMode = 4;
inline constexpr LONG receiverOffMode = 8;
inline constexpr LONG selectedMode = 16;
inline constexpr LONG radioSelectorMode = 32;
inline constexpr LONG verifiedCabinMode = 64;
inline constexpr ULONGLONG spatialSampleMaxAge = 400;
inline constexpr ULONGLONG cabinSampleMaxAge = 2500;
inline constexpr LONG spatialModeMask = 0x7f;
inline constexpr LONG spatialWriting = 0x80;

inline void setSpatialPause(SpatialBridge& bridge, LONG status) {
    // If the native signal is temporarily unavailable, retain the last confirmed state.
    if (status == 1 || status == 2) InterlockedExchange(&bridge.paused, status == 2 ? 1 : 0);
}

inline bool spatialPaused(SpatialBridge& bridge) {
    return InterlockedCompareExchange(&bridge.paused, 0, 0) != 0;
}

inline void publishSpatial(SpatialBridge& bridge, bigradvio::StereoGain gain, bool cabin, bool dialogue, bool cinematic,
                           bool receiverOff, bool selected, bool radioSelector = false) {
    LONG64 bits = 0;
    static_assert(sizeof(bits) == sizeof(gain));
    std::memcpy(&bits, &gain, sizeof(bits));
    const bool verifiedCabin = cabin && selected && !receiverOff && gain.left > 0 && gain.right > 0;
    const LONG flags = (cabin ? cabinMode : 0) | (dialogue ? dialogueMode : 0) | (cinematic ? cinematicMode : 0) |
        (receiverOff ? receiverOffMode : 0) | (selected ? selectedMode : 0) |
        (radioSelector ? radioSelectorMode : 0) | (verifiedCabin ? verifiedCabinMode : 0);
    // The single game-thread publisher uses the high bits of mode as a
    // revision. Retain the audio/control flags and the existing bridge layout.
    const auto previous = static_cast<uint32_t>(InterlockedCompareExchange(&bridge.mode, 0, 0));
    InterlockedExchange(&bridge.mode, static_cast<LONG>(previous | spatialWriting));
    InterlockedExchange64(&bridge.stereo, bits);
    InterlockedExchange64(&bridge.tick, static_cast<LONG64>(GetTickCount64()));
    InterlockedExchange(&bridge.mode, static_cast<LONG>(((previous + 0x100u) & 0xffffff00u) | flags));
}

struct SpatialSample {
    ULONGLONG tick = 0;
    LONG mode = 0;
    bigradvio::StereoGain gain{};

    ULONGLONG ageAt(ULONGLONG now) const { return now >= tick ? now - tick : 0; }
};

inline bool readSpatialSample(SpatialBridge& bridge, SpatialSample& sample) {
    const LONG revision = InterlockedCompareExchange(&bridge.mode, 0, 0);
    if (revision & spatialWriting) return false;
    const auto tick = static_cast<ULONGLONG>(InterlockedCompareExchange64(&bridge.tick, 0, 0));
    const LONG64 bits = InterlockedCompareExchange64(&bridge.stereo, 0, 0);
    if (revision != InterlockedCompareExchange(&bridge.mode, 0, 0)) return false;
    sample = {tick, revision & spatialModeMask, {}};
    std::memcpy(&sample.gain, &bits, sizeof(bits));
    return true;
}

struct SpatialPlayback {
    bigradvio::StereoGain gain{};
    LONG mode = 0;
    bool paused = false, mute = false, holdingCabin = false, expiredAudible = false;
};

class SpatialReader {
public:
    SpatialPlayback read(SpatialBridge& bridge, ULONGLONG now = GetTickCount64()) {
        // A reader that catches the writer in flight uses the previous
        // coherent sample. Pause remains live even during a game-tick gap.
        readSpatialSample(bridge, last);
        const bool paused = spatialPaused(bridge);
        const bool mute = paused || (last.mode & receiverOffMode);
        SpatialPlayback playback{{}, last.mode, paused, mute};
        if (!last.tick || mute) return playback;
        const auto age = last.ageAt(now);
        const bool audible = last.gain.left > 0 || last.gain.right > 0;
        playback.holdingCabin = audible && age > spatialSampleMaxAge && age <= cabinSampleMaxAge &&
            (last.mode & verifiedCabinMode);
        if (age <= spatialSampleMaxAge || playback.holdingCabin) playback.gain = last.gain;
        else playback.expiredAudible = audible;
        return playback;
    }
private:
    SpatialSample last{};
};
