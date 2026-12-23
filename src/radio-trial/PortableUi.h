// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include "../spatial-radio/PersonalRadio.h"

namespace portable_ui {
inline std::atomic<bool> enabled{false};
inline std::atomic<bigradvio::PortableStation> station{bigradvio::PortableStation::Unknown};
inline std::atomic<bigradvio::PowerPrompt> prompt{bigradvio::PowerPrompt::Unknown};
inline std::atomic<unsigned> level{0};
inline std::atomic<bool> styleOff{false};
inline std::atomic<uint64_t> labelAt{0};
inline std::atomic<uint64_t> promptAt{0};

inline void reset() {
    station.store(bigradvio::PortableStation::Unknown);
    prompt.store(bigradvio::PowerPrompt::Unknown);
    level.store(0);
    styleOff.store(false);
    labelAt.store(0);
    promptAt.store(0);
}

inline void setEnabled(bool value) {
    if (enabled.exchange(value) && !value) reset();
}

inline void observeStation(bigradvio::PortableStation kind, uint64_t now) {
    if (!enabled.load(std::memory_order_relaxed)) return;
    if (station.exchange(kind) != kind) {
        prompt.store(bigradvio::PowerPrompt::Unknown);
        level.store(0);
        styleOff.store(false);
        promptAt.store(0);
    }
    labelAt.store(kind == bigradvio::PortableStation::Ours ? now : 0);
}

inline void observeLayout(uint64_t now) {
    if (enabled.load(std::memory_order_relaxed) && station.load() == bigradvio::PortableStation::Ours)
        labelAt.store(now);
}

inline void observeStyle(bool off) {
    if (enabled.load(std::memory_order_relaxed) && station.load() == bigradvio::PortableStation::Ours)
        styleOff.store(off);
}

inline void observePrompt(const char* text, uint64_t now) {
    if (!enabled.load(std::memory_order_relaxed) || station.load() != bigradvio::PortableStation::Ours) return;
    const auto value = bigradvio::portablePrompt(text);
    if (value.power != bigradvio::PowerPrompt::Unknown) {
        prompt.store(value.power);
        promptAt.store(now);
    }
    if (value.volume) level.store(value.volume);
}

inline bigradvio::PortableHints current() {
    return {station.load(), prompt.load(), level.load(), styleOff.load(), labelAt.load(), promptAt.load()};
}
}
