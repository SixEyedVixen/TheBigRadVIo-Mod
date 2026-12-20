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
#include <cstdint>
#include <cstring>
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

class Traffic {
public:
    void configure(unsigned chance, bool enabled) {
        chance_ = chance > 100 ? 100 : chance;
        enabled_ = enabled && nativeExists(closestVehicle) && nativeExists(pedInSeat) && nativeExists(changeStation) &&
            nativeExists(tunedStation) && nativeExists(radioIsOn);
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
