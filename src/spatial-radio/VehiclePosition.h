#pragma once
#include "SpatialBridge.h"

namespace vehicle_position {
struct Entity {
    uint64_t a, b;
    explicit operator bool() const { return a || b; }
};
struct Vector {
    float x,y,z,padding;
    bigradvio::Position xyz() const { return {x,y,z}; }
};
// World-space camera-to-world basis and position, in the order returned by
// the same transform accessor that feeds the game's Euler-angle native.
struct alignas(16) CameraFrame {
    Vector right, forward, up, position;
};
static_assert(sizeof(CameraFrame) == 64 && offsetof(CameraFrame, position) == 48);
constexpr uintptr_t cameraFrameCode = 0x520bd90;
constexpr uint64_t usingVehicle = 0xE5D157829F6B52FEull;
constexpr uint64_t exists = 0xD1F0E9882BD42914ull;
constexpr uint64_t coords = 0x6C660BB25792A0F9ull;
constexpr uint64_t hasRadio = 0x0045375EEF69681Dull;
constexpr uint64_t player = 0x6471F11FF69D8A77ull;

template<class Result, class... Cells>
Result call(uint64_t id, Cells... args) {
    nativeInit(id);
    (nativePush64(args), ...);
    Result result{};
    std::memcpy(&result, nativeCall(), sizeof(result));
    return result;
}

inline bool available() {
    for (const auto id : {usingVehicle, exists, coords, hasRadio, player})
        if (!nativeExists(id)) return false;
    return true;
}

class Emitter {
public:
    template<class ReceiverIsTuned, class ReadCamera>
    bigradvio::StereoGain update(bool seated, bool tuned, bool retuning, float range, bool& receiverOff,
                                    ReceiverIsTuned receiverIsTuned, ReadCamera readCamera) {
        const auto ped = call<Entity>(player);
        if (!ped) return {};
        if (seated) {
            vehicle = call<Entity>(usingVehicle, ped.a, ped.b, 0ull);
            if (!vehicle || !(call<uint32_t>(hasRadio) & 0xff)) return {};
        }
        if (!vehicle) return {};
        if (!(call<uint32_t>(exists, vehicle.a, vehicle.b) & 0xff)) {
            vehicle = {};
            return {};
        }
        if (!receiverIsTuned(vehicle, receiverOff) || (seated && (!tuned || retuning))) return {};
        if (seated) return {1, 1};
        const auto vehiclePosition = call<Vector>(coords, vehicle.a, vehicle.b, 1ull).xyz();
        const auto playerPosition = call<Vector>(coords, ped.a, ped.b, 1ull).xyz();
        const CameraFrame camera = readCamera();
        return bigradvio::spatialGain(vehiclePosition, playerPosition, camera.position.xyz(),
                                          camera.right.xyz(), false, true, range);
    }

private:
    Entity vehicle{};
};
}
