// SPDX-License-Identifier: GPL-3.0-or-later
// StationSkip.h  --  next song, or this one from its start, on the game's own radio stations.
//
// The method for the next song is the one Kerosene's "Radio: Next Track" uses, which follows WorldSmith Trainer by
// worldsmithh (GPL-3.0): skip the station by the time its song has left, plus a second. The stations keep no list of
// what they played, so there is no song to go back to; Previous starts the current one again.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

namespace station_skip {

constexpr uint64_t kStation = 0x0329D4DB2FC4C2D5ull;  // AUDIO: the player's station as a hash, 0 while the radio is off
constexpr uint64_t kTimeLeft = 0xC5B48E0FBDE625BFull; // AUDIO: (station), seconds left of its song
constexpr uint64_t kForward = 0x26B0B99597630CA0ull;  // AUDIO: (station, seconds), skips ahead
constexpr uint64_t kSongTime = 0xB5F36A8274590B89ull; // AUDIO: (station, seconds), moves within its song
constexpr uint64_t kPauseMs = 300;                    // until the game shows the time of the new song

inline uint64_t cell(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

inline float seconds(uint64_t cell) {
    const auto bits = static_cast<uint32_t>(cell);
    float value = 0;
    std::memcpy(&value, &bits, sizeof value);
    return value;
}

// The time to skip for the next song. A value that is no time left skips one second only.
inline float forward(float left) { return (std::isfinite(left) && left > 0 && left < 7200 ? left : 0) + 1; }

struct Result {
    uint32_t station = 0; // 0: nothing was asked of the game
    float left = 0;
    bool accepted = false;
};

class Skipper {
public:
    // `call` runs a native with integer cells and returns its first result cell; `exists` tells whether the game has it.
    template <class Call, class Exists>
    Result run(bool next, uint64_t now, const Call& call, const Exists& exists) {
        Result result;
        if (ranAt_ && now - ranAt_ < kPauseMs) return result;
        if (!exists(kStation) || !(next ? exists(kTimeLeft) && exists(kForward) : exists(kSongTime))) return result;
        const auto station = static_cast<uint32_t>(call(kStation));
        if (!station) return result;
        ranAt_ = now;
        result.station = station;
        if (next) {
            result.left = seconds(call(kTimeLeft, uint64_t{station}));
            result.accepted = (call(kForward, uint64_t{station}, cell(forward(result.left))) & 0xff) != 0;
        } else {
            result.accepted = (call(kSongTime, uint64_t{station}, cell(0)) & 0xff) != 0;
        }
        return result;
    }

private:
    uint64_t ranAt_ = 0;
};

} // namespace station_skip
