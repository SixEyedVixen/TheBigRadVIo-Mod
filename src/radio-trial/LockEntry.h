// SPDX-License-Identifier: GPL-3.0-or-later
// LockEntry.h  --  recognizes the game's lock routines, also after the runner has replaced them.
//
// Larp More Better and Tequila put a faster acquire routine in place at startup (LARP_TTAS_SPINFIX, on by default): a
// relative jump over its first bytes, with int3 over the rest of the instructions it covers. Their optional LARP_RECOMP
// replaces acquire and release with the jump alone. Each replacement takes the same lock object and works with the
// game's own routines, so calling through it is right.
#pragma once
#include <windows.h>
#include <cstdint>
#include <cstring>

namespace lock_entry {

enum class State { Unknown, Original, Replaced };

inline bool executable(uintptr_t address) {
    MEMORY_BASIC_INFORMATION region{};
    constexpr DWORD code = PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    return VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof region) == sizeof region &&
        region.State == MEM_COMMIT && (region.Protect & code) && !(region.Protect & (PAGE_GUARD | PAGE_NOACCESS));
}

// Everything the jump and its padding do not cover must still be the known routine.
template <size_t N>
State inspect(uintptr_t address, const uint8_t (&original)[N]) {
    static_assert(N > 8);
    uint8_t actual[N]{};
    SIZE_T got = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), actual, N, &got) || got != N)
        return State::Unknown;
    if (std::memcmp(actual, original, N) == 0) return State::Original;
    if (actual[0] != 0xe9) return State::Unknown;
    size_t rest = 5;
    while (rest < N && actual[rest] == 0xcc) ++rest;
    if (rest > N - 4 || std::memcmp(actual + rest, original + rest, N - rest) != 0) return State::Unknown;
    int32_t distance = 0;
    std::memcpy(&distance, actual + 1, sizeof distance);
    return executable(address + 5 + static_cast<intptr_t>(distance)) ? State::Replaced : State::Unknown;
}

} // namespace lock_entry
