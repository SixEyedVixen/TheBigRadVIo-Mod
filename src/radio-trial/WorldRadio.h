// SPDX-License-Identifier: GPL-3.0-or-later
// WorldRadio.h  --  vehicle behaviour around the station: tuning on entry, staying on after a double-tapped exit,
// and traffic that plays the station.
//
// Traffic: now and then the nearest driven vehicle is tuned to the station ([Vehicle] NpcChance percent per new
// vehicle). Any nearby vehicle the game reports on the station is heard through the same spatial mixer as the
// player's car. Every call runs on the script thread. Native layouts are from the VISE research notes (MIT).
#pragma once
#include <windows.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <climits>
#include <random>
#include "../spatial-radio/VehiclePosition.h"

namespace world_radio {

constexpr uint64_t closestVehicle = 0xC9BAE7E4AD0BA2FCull; // VEHICLE::GET_CLOSEST_VEHICLE(v3, f32, u64, i32)
constexpr uint64_t pedInSeat = 0x8F49AC9944BF22DDull;      // VEHICLE::GET_PED_IN_VEHICLE_SEAT(h, i32)
constexpr uint64_t changeStation = 0xBB4785FF35F169D8ull;  // AUDIO::_CHANGE_ENTITY_RADIO_STATION(h, u32, b, b)
constexpr uint64_t tunedStation = 0x54A9D57ABE784094ull;   // AUDIO::_GET_ENTITY_TUNED_RADIO_STATION(h)
constexpr uint64_t radioIsOn = 0x2D6C7D8A73506B74ull;      // AUDIO::_GET_ENTITY_RADIO_IS_ON(h, b)

inline uint64_t floatCell(float value) {
    uint32_t bits = 0;
    std::memcpy(&bits, &value, sizeof bits);
    return bits;
}

inline uint64_t pairCell(float low, float high) { return floatCell(low) | (floatCell(high) << 32); }

inline bool tuneSupported() { return nativeExists(changeStation) != FALSE; }

// Tunes a vehicle to the station. Returns false when the game refused.
inline bool tune(const vehicle_position::Entity& vehicle, uint32_t station) {
    return vehicle && (vehicle_position::call<uint32_t>(changeStation, vehicle.a, vehicle.b,
                                                        static_cast<uint64_t>(station), 1ull, 0ull) & 0xff) != 0;
}

template <size_t N>
inline bool matchBytes(uintptr_t address, const uint8_t (&expected)[N]) {
    uint8_t actual[N]{};
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address), actual, N, &got) &&
           got == N && std::memcmp(actual, expected, N) == 0;
}

// Builds an x64 relay stub for build 1.0.2.1's GET_CLOSEST_VEHICLE occupant filter (RVA 0x4BEBB60).
// The game calls 0x4DA10F0([ped+0x9C]) and immediately reads [rax+0x650] without a null check while
// holding nativeLock (0xAAD44E0). Returning through reject (0x4BEBBB1) matches the function's other
// null checks and avoids an SEH unwind that would leave nativeLock deadlocked.
inline void buildClosestVehicleGuardStub(uint8_t (&stub)[45], uintptr_t resume, uintptr_t reject) {
    const uint8_t code[45]{
        0x48, 0x85, 0xC0,                         // 0x00: test rax, rax
        0x74, 0x1A,                               // 0x03: je   0x1F (reject)
        0x48, 0x8B, 0x80, 0x50, 0x06, 0x00, 0x00, // 0x05: mov  rax, [rax+0x650]
        0x48, 0x85, 0xC0,                         // 0x0C: test rax, rax
        0x74, 0x0E,                               // 0x0F: je   0x1F (reject)
        0xFF, 0x25, 0x00, 0x00, 0x00, 0x00,       // 0x11: jmp  qword ptr [rip+0] -> resume
        0, 0, 0, 0, 0, 0, 0, 0,
        0xFF, 0x25, 0x00, 0x00, 0x00, 0x00,       // 0x1F: jmp  qword ptr [rip+0] -> reject
        0, 0, 0, 0, 0, 0, 0, 0,
    };
    std::memcpy(stub, code, sizeof(stub));
    const uint64_t resumeAddress = resume;
    const uint64_t rejectAddress = reject;
    std::memcpy(stub + 0x17, &resumeAddress, sizeof(resumeAddress));
    std::memcpy(stub + 0x25, &rejectAddress, sizeof(rejectAddress));
}

// Builds an x64 relay stub for build 1.0.2.1's GET_CLOSEST_VEHICLE occupant-container lookup (RVA 0x4AAD51E).
// The game calls 0x4EB3780([veh+0x9C]) and dereferences [r14+0x8] at 0x4AAD563 without a null check while
// holding nativeLock (0xAAD44E0). Jumping to reject (0x4AAD5E9) returns false for that vehicle cleanly.
inline void buildVehicleContainerGuardStub(uint8_t (&stub)[39], uintptr_t resume, uintptr_t reject) {
    const uint8_t code[39]{
        0x48, 0x85, 0xC0,                   // 0x00: test rax, rax
        0x74, 0x14,                         // 0x03: je   0x19 (reject)
        0x49, 0x89, 0xC7,                   // 0x05: mov  r15, rax
        0x49, 0x89, 0xC6,                   // 0x08: mov  r14, rax
        0xFF, 0x25, 0x00, 0x00, 0x00, 0x00, // 0x0B: jmp  qword ptr [rip+0] -> resume
        0, 0, 0, 0, 0, 0, 0, 0,
        0xFF, 0x25, 0x00, 0x00, 0x00, 0x00, // 0x19: jmp  qword ptr [rip+0] -> reject
        0, 0, 0, 0, 0, 0, 0, 0,
    };
    std::memcpy(stub, code, sizeof(stub));
    const uint64_t resumeAddress = resume;
    const uint64_t rejectAddress = reject;
    std::memcpy(stub + 0x11, &resumeAddress, sizeof(resumeAddress));
    std::memcpy(stub + 0x1F, &rejectAddress, sizeof(rejectAddress));
}

inline bool installClosestVehicleGuard(uintptr_t base) {
    static std::atomic<bool> installed{false};
    if (installed.load(std::memory_order_acquire)) return true;
    if (!base) return false;
    constexpr uintptr_t handlerCallRva = 0x4A82507;
    // Guard 1: occupant filter (0x4BEBB5B -> 0x4DA10F0, deref [rax+0x650] at 0x4BEBB60).
    constexpr uintptr_t lookupPrevRva = 0x4BEBB55;
    constexpr uintptr_t lookupCallRva = 0x4BEBB5B;
    constexpr uintptr_t derefRva = 0x4BEBB60;
    constexpr uintptr_t resumeRva = 0x4BEBB67;
    constexpr uintptr_t rejectRva = 0x4BEBBB1;
    // Guard 2: occupant container (0x4AAD519 -> 0x4EB3780, deref [r14+0x8] at 0x4AAD563).
    constexpr uintptr_t containerCallRva = 0x4AAD519;
    constexpr uintptr_t containerAssignRva = 0x4AAD51E;
    constexpr uintptr_t containerResumeRva = 0x4AAD524;
    constexpr uintptr_t containerDerefRva = 0x4AAD563;
    constexpr uintptr_t containerRejectRva = 0x4AAD5E9;

    constexpr uint8_t handlerCall[]{0xE8, 0x74, 0x12, 0x03, 0x00};
    constexpr uint8_t lookupPrev[]{0x8B, 0x8E, 0x9C, 0x00, 0x00, 0x00};
    constexpr uint8_t lookupCall[]{0xE8, 0x90, 0x55, 0x1B, 0x00};
    constexpr uint8_t derefWindow[]{0x48, 0x8B, 0x80, 0x50, 0x06, 0x00, 0x00, 0x48};
    constexpr uint8_t resumeBytes[]{0x48, 0x63, 0x48, 0x10};
    constexpr uint8_t rejectBytes[]{0x31, 0xFF, 0x89, 0xF8};
    constexpr uint8_t containerCall[]{0xE8, 0x62, 0x62, 0x40, 0x00};
    constexpr uint8_t containerWindow[]{0x49, 0x89, 0xC7, 0x49, 0x89, 0xC6, 0xB8, 0x10};
    constexpr uint8_t containerResume[]{0xB8, 0x10, 0x01, 0x00, 0x00};
    constexpr uint8_t containerDeref[]{0x49, 0x8B, 0x4E, 0x08};
    constexpr uint8_t containerReject[]{0x31, 0xED, 0x89, 0xE8};

    const uintptr_t site1 = base + derefRva;
    const uintptr_t site2 = base + containerAssignRva;
    if (site1 % alignof(LONG64) != 0 ||
        (site2 & 0x3F) > 0x38 ||
        !matchBytes(base + handlerCallRva, handlerCall) ||
        !matchBytes(base + lookupPrevRva, lookupPrev) ||
        !matchBytes(base + lookupCallRva, lookupCall) ||
        !matchBytes(site1, derefWindow) ||
        !matchBytes(base + resumeRva, resumeBytes) ||
        !matchBytes(base + rejectRva, rejectBytes) ||
        !matchBytes(base + containerCallRva, containerCall) ||
        !matchBytes(site2, containerWindow) ||
        !matchBytes(base + containerResumeRva, containerResume) ||
        !matchBytes(base + containerDerefRva, containerDeref) ||
        !matchBytes(base + containerRejectRva, containerReject)) {
        return false;
    }
    const auto allocateNear = reinterpret_cast<decltype(&VirtualAlloc2)>(
        GetProcAddress(GetModuleHandleW(L"KernelBase.dll"), "VirtualAlloc2"));
    if (!allocateNear) return false;
    MEM_ADDRESS_REQUIREMENTS range{};
    const uintptr_t low = site1 > 0x70000000ull ? (site1 - 0x70000000ull + 0xffffull) & ~0xffffull : 0x10000ull;
    range.LowestStartingAddress = reinterpret_cast<void*>(low);
    range.HighestEndingAddress = reinterpret_cast<void*>((site1 + 0x70000000ull) | 0xffffull);
    MEM_EXTENDED_PARAMETER parameter{};
    parameter.Type = MemExtendedParameterAddressRequirements;
    parameter.Pointer = &range;
    constexpr size_t pageSize = 4096;
    auto* relay = static_cast<uint8_t*>(allocateNear(GetCurrentProcess(), nullptr, pageSize,
        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, &parameter, 1));
    if (!relay) return false;
    uint8_t* stub1 = relay;
    uint8_t* stub2 = relay + 64;
    uint8_t stub1Bytes[45]{};
    uint8_t stub2Bytes[39]{};
    buildClosestVehicleGuardStub(stub1Bytes, base + resumeRva, base + rejectRva);
    buildVehicleContainerGuardStub(stub2Bytes, base + containerResumeRva, base + containerRejectRva);
    std::memcpy(stub1, stub1Bytes, sizeof(stub1Bytes));
    std::memcpy(stub2, stub2Bytes, sizeof(stub2Bytes));
    const auto dist1 = reinterpret_cast<intptr_t>(stub1) - static_cast<intptr_t>(site1 + 5);
    const auto dist2 = reinterpret_cast<intptr_t>(stub2) - static_cast<intptr_t>(site2 + 5);
    if (dist1 < INT32_MIN || dist1 > INT32_MAX || dist2 < INT32_MIN || dist2 > INT32_MAX) {
        VirtualFree(relay, 0, MEM_RELEASE);
        return false;
    }
    DWORD relayProt = 0, prot1 = 0, prot2 = 0, unused = 0;
    if (!VirtualProtect(relay, pageSize, PAGE_EXECUTE_READ, &relayProt) ||
        !FlushInstructionCache(GetCurrentProcess(), relay, pageSize)) {
        VirtualFree(relay, 0, MEM_RELEASE);
        return false;
    }
    if (!VirtualProtect(reinterpret_cast<void*>(site1), sizeof(derefWindow), PAGE_EXECUTE_READWRITE, &prot1)) {
        VirtualFree(relay, 0, MEM_RELEASE);
        return false;
    }
    if (!VirtualProtect(reinterpret_cast<void*>(site2), sizeof(containerWindow), PAGE_EXECUTE_READWRITE, &prot2)) {
        VirtualProtect(reinterpret_cast<void*>(site1), sizeof(derefWindow), prot1, &unused);
        VirtualFree(relay, 0, MEM_RELEASE);
        return false;
    }
    const auto delta1 = static_cast<int32_t>(dist1);
    uint8_t redir1[8]{0xE9, 0, 0, 0, 0, 0x90, 0x90, derefWindow[7]};
    std::memcpy(redir1 + 1, &delta1, sizeof(delta1));
    LONG64 before1 = 0, after1 = 0;
    std::memcpy(&before1, derefWindow, sizeof(before1));
    std::memcpy(&after1, redir1, sizeof(after1));

    const auto delta2 = static_cast<int32_t>(dist2);
    uint8_t redir2[8]{0xE9, 0, 0, 0, 0, 0x90, containerWindow[6], containerWindow[7]};
    std::memcpy(redir2 + 1, &delta2, sizeof(delta2));
    LONG64 before2 = 0, after2 = 0;
    std::memcpy(&before2, containerWindow, sizeof(before2));
    std::memcpy(&after2, redir2, sizeof(after2));

    const bool ok1 = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(site1), after1, before1) == before1;
    bool ok2 = false;
    if (ok1) {
        ok2 = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(site2), after2, before2) == before2;
        if (!ok2) InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(site1), before1, after1);
    }
    VirtualProtect(reinterpret_cast<void*>(site2), sizeof(containerWindow), prot2, &unused);
    VirtualProtect(reinterpret_cast<void*>(site1), sizeof(derefWindow), prot1, &unused);
    if (!ok1 || !ok2) {
        VirtualFree(relay, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(site1), sizeof(derefWindow));
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(site2), sizeof(containerWindow));
    installed.store(true, std::memory_order_release);
    return true;
}

class Traffic {
public:
    void configure(unsigned chance, bool enabled, bool closestVehicleSafe = true) {
        chance_ = chance > 100 ? 100 : chance;
        enabled_ = enabled && closestVehicleSafe && nativeExists(closestVehicle) && nativeExists(pedInSeat) &&
            nativeExists(changeStation) && nativeExists(tunedStation) && nativeExists(radioIsOn);
    }
    bool enabled() const { return enabled_; }

    // Stereo gain of the nearest traffic vehicle playing the station; zero when there is none.
    template<class ReadCamera>
    spotify_radio::StereoGain update(const vehicle_position::Entity& ped, const vehicle_position::Entity& own,
                                     uint32_t station, float range, ULONGLONG now, ReadCamera readCamera) {
        using namespace vehicle_position;
        if (!enabled_ || !ped) {
            tracked_ = {};
            return {};
        }
        const auto here = call<Vector>(coords, ped.a, ped.b, 1ull);
        if (now >= nextScan_) {
            nextScan_ = now + 1000;
            const auto nearest = call<Entity>(closestVehicle, pairCell(here.x, here.y), pairCell(here.z, 0.0f),
                                              floatCell(range), 0ull, 70ull);
            if (nearest && !same(nearest, own) && (call<uint32_t>(exists, nearest.a, nearest.b) & 0xff)) {
                if (!seen(nearest)) {
                    remember(nearest);
                    const auto driver = call<Entity>(pedInSeat, nearest.a, nearest.b, 0xffffffffull);
                    if (driver && !same(driver, ped) && chance_ && roll_(random_) < chance_) tune(nearest, station);
                }
                if (playing(nearest, station)) tracked_ = nearest;
            }
        }
        if (!tracked_ || same(tracked_, own) || !(call<uint32_t>(exists, tracked_.a, tracked_.b) & 0xff) ||
            (now >= nextCheck_ && !playing(tracked_, station))) {
            tracked_ = {};
            return {};
        }
        if (now >= nextCheck_) nextCheck_ = now + 500;
        const auto where = call<Vector>(coords, tracked_.a, tracked_.b, 1ull).xyz();
        const CameraFrame camera = readCamera();
        return spotify_radio::spatialGain(where, here.xyz(), camera.position.xyz(), camera.right.xyz(), false, true, range);
    }

private:
    static bool same(const vehicle_position::Entity& a, const vehicle_position::Entity& b) {
        return a.a == b.a && a.b == b.b;
    }
    static bool playing(const vehicle_position::Entity& vehicle, uint32_t station) {
        using vehicle_position::call;
        return call<uint32_t>(tunedStation, vehicle.a, vehicle.b) == station &&
            (call<uint32_t>(radioIsOn, vehicle.a, vehicle.b, 1ull) & 0xff) != 0;
    }
    bool seen(const vehicle_position::Entity& vehicle) const {
        for (const auto& entry : recent_) if (same(entry, vehicle)) return true;
        return false;
    }
    void remember(const vehicle_position::Entity& vehicle) {
        recent_[next_] = vehicle;
        next_ = (next_ + 1) % recent_.size();
    }

    bool enabled_ = false;
    unsigned chance_ = 10;
    ULONGLONG nextScan_ = 0, nextCheck_ = 0;
    vehicle_position::Entity tracked_{};
    std::array<vehicle_position::Entity, 64> recent_{};
    size_t next_ = 0;
    std::mt19937 random_{std::random_device{}()};
    std::uniform_int_distribution<unsigned> roll_{0, 99};
};

} // namespace world_radio
