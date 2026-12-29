// LARP native-loader prototype. New runtime entry; no archive or save writes.
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <intrin.h>
#include <thread>

#ifdef SPOTIFY_VISE
#define RADIO_IMPORT
#else
#define RADIO_IMPORT __declspec(dllimport)
extern "C" RADIO_IMPORT void scriptRegister(HMODULE, void (*)());
#endif
extern "C" {
RADIO_IMPORT void scriptWait(DWORD);
RADIO_IMPORT uint32_t getGameVersion();
RADIO_IMPORT void* getGameBase();
RADIO_IMPORT BOOL nativeExists(uint64_t);
RADIO_IMPORT void nativeInit(uint64_t);
RADIO_IMPORT void nativePush64(uint64_t);
RADIO_IMPORT uint64_t* nativeCall();
RADIO_IMPORT void logLine(const char*);
RADIO_IMPORT void showNotification(const char*);
}

#include "../spatial-radio/AudioSource.h"
#include "../spatial-radio/FolderControls.h"
#include "../spatial-radio/ModuleDirectory.h"
#include "../spatial-radio/RadioLifetime.h"
#include "DesktopBridge.h"
#include "RadioClaim.h"
#include "../spatial-radio/VehiclePosition.h"
#include "../spatial-radio/SpatialSettings.h"
#include "PortableUi.h"
#include "PersonalRadioInput.h"
#include "StationSkip.h"
#include "../spatial-radio/ControlBridge.h"
#include "RadioControls.h"
#include "StockRadioVolume.h"
#include "LockEntry.h"
#include "WorldRadio.h"
namespace {
std::atomic<bool> radioStopping{false};
HANDLE stopEvent = nullptr;
bool stationInstalled = false;
constexpr uint32_t xboxBuild = 1794606036;
constexpr uint32_t spotifyKey = 0x8aa15692; // WKTT
uint32_t spotifyIndex = 20; // WKTT position; looked up again before registration
uintptr_t replacementStation = 0;
constexpr uint32_t templateKey = 0xc774fde1;
constexpr uint32_t templateCategory = 0x10;
constexpr uint32_t templateTracks = 0;
constexpr size_t templateSize = 80;
constexpr uint32_t noStation = 255;
constexpr uint32_t stockCount = 141;
constexpr uint32_t stockUnlocked = 22;
constexpr uint32_t categoryMask = 0x3c;

constexpr uintptr_t managerGlobal = 0xab5cdf8;
constexpr uintptr_t nativeLock = 0xaad44e0;
constexpr uintptr_t enterLockCode = 0x4b40;
constexpr uintptr_t leaveLockCode = 0x4d9dab0;
constexpr uintptr_t stationAllocator = 0x4f97130;
constexpr uintptr_t stationConstructor = 0x1984410;
constexpr uintptr_t stationInitializer = 0x242ecb0;
constexpr size_t tableOffset = 0x40;
constexpr size_t tableCountOffset = 0x840;
constexpr size_t unlockedOffset = 0x964;
constexpr size_t tableCapacity = (tableCountOffset - tableOffset) / sizeof(uintptr_t);
static_assert(stockCount + 1 <= tableCapacity);
constexpr size_t stationMetadataOffset = 0x360;
constexpr size_t metadataFlagsOffset = 1;
constexpr size_t metadataKeyOffset = 8;
constexpr size_t metadataOrderOffset = 12;
constexpr size_t metadataTrackCountOffset = 0x3c;
constexpr size_t stationSize = 0x660;
constexpr uint64_t countNative = 0xAF1FE2180E9DF134ull;
constexpr uint64_t indexNative = 0x3F95236C1750883Bull;
constexpr uint64_t nameNative = 0xFB9357464D7135EAull;
constexpr uint64_t retuningNative = 0xB5DEB19A5EAE58C6ull;
constexpr uintptr_t localRadioPowerQuery = 0x4c083b0;
constexpr uint64_t pedNative = 0x6471F11FF69D8A77ull;
constexpr uint64_t seatedNative = 0x124601077D955A79ull;

template <class T>
bool read(uintptr_t address, T& result) {
    SIZE_T got = 0;
    return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
                                         &result, sizeof(result), &got) && got == sizeof(result);
}

template <size_t N>
bool matches(uintptr_t address, const uint8_t (&wanted)[N]) {
    uint8_t actual[N]{};
    return read(address, actual) && std::memcmp(actual, wanted, N) == 0;
}

#include "MetadataPreview.h"
#include "NativeMetadata.h"

bool supported(uintptr_t base) {
    constexpr uint8_t count[]{0x48,0x8b,0x05,0x61,0x4a,0xf5,0x05,0x8b,0x80,0x64,0x09,0,0,0xc3};
    constexpr uint8_t lookup[]{0x39,0x91,0x40,0x08,0,0,0x76,0x08,0x89,0xd0,0x48,0x8b,0x44,0xc1,0x40,0xc3,0x31,0xc0,0xc3};
    constexpr uint8_t allocate[]{0xba,0x10,0,0,0,0xe9,0x36,0x50,0xe0,0xff};
    constexpr uint8_t construct[]{0x41,0x56,0x56,0x57,0x53,0x48,0x83,0xec,0x38,0xc5,0xf8,0x29,0x74,0x24,0x20,0x48,0x89,0xd7,0x48,0x89,0xce,0xe8};
    constexpr uint8_t initialize[]{0x41,0x57,0x41,0x56,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x81,0xec,0x80,0,0,0,0xc5,0xf9,0x7f,0x7c,0x24,0x70,0xc5};
    constexpr uint8_t append[]{0x48,0x63,0x87,0x40,0x08,0,0,0x8d,0x48,0x01,0x89,0x8f,0x40,0x08,0,0,0x4c,0x89,0x64,0xc7,0x40};
    constexpr uint8_t enter[]{0x41,0x57,0x41,0x56,0x56,0x57,0x55,0x53,0x48,0x83,0xec,0x28,0x8b,0x69,0x1c,0x48};
    constexpr uint8_t leave[]{0x48,0x8b,0x01,0xff,0x49,0x10,0x75,0x2a,0x49,0xb8,0,0,0,0,0xff,0xff};
    using Lock = lock_entry::State;
    const auto acquire = base ? lock_entry::inspect(base + enterLockCode, enter) : Lock::Unknown;
    const auto release = base ? lock_entry::inspect(base + leaveLockCode, leave) : Lock::Unknown;
    if (acquire == Lock::Unknown || release == Lock::Unknown)
        logLine("[TheBigRadVIo] The game's lock routines were not recognized.");
    else if (acquire == Lock::Replaced || release == Lock::Replaced)
        logLine("[TheBigRadVIo] The runner replaces the game's lock routines; using its versions.");
    return base && getGameVersion() == xboxBuild &&
        matches(base + 0x4c08390, count) && matches(base + 0x5335960, lookup) &&
        matches(base + stationAllocator, allocate) && matches(base + stationConstructor, construct) &&
        matches(base + stationInitializer, initialize) && matches(base + 0x19843c9, append) &&
        acquire != Lock::Unknown && release != Lock::Unknown &&
        nativeExists(countNative) && nativeExists(indexNative) && nativeExists(nameNative) &&
        nativeExists(retuningNative) && nativeExists(pedNative) && nativeExists(seatedNative);
}

#include "PauseSignal.h"

uint32_t call(uint64_t id) {
    nativeInit(id);
    return static_cast<uint32_t>(nativeCall()[0]);
}

uint32_t selectedName(uint32_t index) {
    nativeInit(nameNative);
    nativePush64(index);
    return static_cast<uint32_t>(nativeCall()[0]);
}

using LockRoutine = void (*)(void*);
using Allocate = void* (*)(size_t);
using Construct = void* (*)(void*, const void*);
using Initialize = void (*)(void*);

class RadioLock {
public:
    explicit RadioLock(uintptr_t base)
        : release(reinterpret_cast<LockRoutine>(base + leaveLockCode)),
          object(reinterpret_cast<void*>(base + nativeLock)) {
        reinterpret_cast<LockRoutine>(base + enterLockCode)(object);
    }
    ~RadioLock() { release(object); }
    RadioLock(const RadioLock&) = delete;
    RadioLock& operator=(const RadioLock&) = delete;
private:
    LockRoutine release;
    void* object;
};

bool localRadioPowerSupported(uintptr_t base) {
    constexpr uint8_t query[]{0x48,0x83,0xec,0x28,0x48,0x8b,0x05,0x3d,0x4a,0xf5,0x05};
    constexpr uint8_t power[]{0x48,0x85,0xc0,0x74,0x08,0x8a,0x80,0xd7,0x03,0,0};
    return matches(base + localRadioPowerQuery, query) && matches(base + 0x4c083cd, power);
}

bool localRadioOff(uintptr_t base) {
    RadioLock guard(base); // AUDIO::_GET_LOCAL_PLAYER_RADIO_IS_ON uses the same lock and query.
    return reinterpret_cast<uint8_t (*)()>(base + localRadioPowerQuery)() == 0;
}

struct MetadataHeader {
    uint32_t flags;
    uint32_t key;
    uint32_t order;
};

bool readHeader(uintptr_t station, uintptr_t& address, MetadataHeader& out) {
    uint8_t classId = 0;
    return read(station + stationMetadataOffset, address) && address &&
        read(address, classId) && classId == 0x10 &&
        read(address + metadataFlagsOffset, out.flags) &&
        read(address + metadataKeyOffset, out.key) &&
        read(address + metadataOrderOffset, out.order);
}

template <class T>
void store(void* address, size_t offset, const T& value) {
    std::memcpy(static_cast<uint8_t*>(address) + offset, &value, sizeof(value));
}

bool replaceWktt(uintptr_t base, uintptr_t manager) {
    RadioLock guard(base);
    uintptr_t currentManager = 0;
    uint32_t total = 0, unlocked = 0;
    std::array<uintptr_t, stockCount> stations{};
    if (!read(base + managerGlobal, currentManager) || currentManager != manager) {
        logLine("[RadioTrial] Radio manager changed while entering the native lock.");
        return false;
    }
    if (!read(manager + tableCountOffset, total) || total != stockCount ||
        !read(manager + unlockedOffset, unlocked) || unlocked < stockUnlocked || unlocked > total) {
        logLine("[RadioTrial] Station counts changed while entering the native lock.");
        return false;
    }
    if (!read(manager + tableOffset, stations)) {
        logLine("[RadioTrial] Could not read the active station pointers.");
        return false;
    }

    std::array<uint8_t, templateSize> descriptor{};
    uintptr_t templateAddress = 0;
    uint32_t order = 0;
    for (uint32_t i = 0; i < total; ++i) {
        uintptr_t data = 0;
        MetadataHeader header{};
        if (!stations[i] || !readHeader(stations[i], data, header) || (header.key == spotifyKey) != (i == spotifyIndex) ||
            (i < stockUnlocked && (header.flags & categoryMask) != 0)) {
            char detail[160]{};
            std::snprintf(detail, sizeof(detail),
                "[RadioTrial] Registry identity/category check failed: index=%u key=%08x flags=%08x.",
                i, header.key, header.flags);
            logLine(detail);
            return false;
        }
        if (i == spotifyIndex) order = header.order;
        if (header.key == templateKey && (header.flags & categoryMask) == templateCategory) {
            uint32_t tracks = UINT32_MAX;
            if (read(data + metadataTrackCountOffset, tracks) && tracks == templateTracks &&
                read(data, descriptor)) {
                templateAddress = data;
            }
        }
    }
    if (!templateAddress || order != 22000) {
        char detail[160]{};
        std::snprintf(detail, sizeof(detail), "[RadioTrial] Template found=%d, WKTT order=%u (need 22000).",
            templateAddress != 0, order);
        logLine(detail);
        return false;
    }

    // Keep our descriptor alive until process exit, including after script reload.
    void* metadata = VirtualAlloc(nullptr, descriptor.size(), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!metadata) return false;
    std::memcpy(metadata, descriptor.data(), descriptor.size());
    uint32_t flags = 0;
    std::memcpy(&flags, descriptor.data() + metadataFlagsOffset, sizeof(flags));
    flags &= ~categoryMask; // use the same broadcast category as the 22 originals
    store(metadata, metadataFlagsOffset, flags);
    store(metadata, metadataKeyOffset, spotifyKey);
    store(metadata, metadataOrderOffset, order);

    void* station = reinterpret_cast<Allocate>(base + stationAllocator)(stationSize);
    if (!station) {
        VirtualFree(metadata, 0, MEM_RELEASE);
        return false;
    }
    reinterpret_cast<Construct>(base + stationConstructor)(station, metadata);
    reinterpret_cast<Initialize>(base + stationInitializer)(station);

    auto* table = reinterpret_cast<uintptr_t*>(manager + tableOffset);
    replacementStation = reinterpret_cast<uintptr_t>(station);
    table[spotifyIndex] = replacementStation;
    return true;
}

[[maybe_unused]] bool isSeated() {
    nativeInit(pedNative);
    const auto* cells = nativeCall();
    const auto first = cells[0], second = cells[1];
    if (!first && !second) return false;
    nativeInit(seatedNative);
    nativePush64(first);
    nativePush64(second);
    return (nativeCall()[0] & 0xff) != 0;
}

constexpr uintptr_t resolveRadioEntity = 0x350170;
constexpr uintptr_t resolveEntityReceiver = 0x1be5130;
constexpr uintptr_t vehicleRadioCanPlay = 0x51235f0;
constexpr uintptr_t vehicleEngineAudioBit = 0x260400;

struct EntryRadioSample {
    int engineAudio = -1;
    int receiverEnabled = -1;
    int powerRequest = -1;
    int stockCanPlay = -1;
    uint32_t stationKey = 0;
    bool spotifyReceiver = false;
    bool receiverAllowed = false;
};

bool receiverSupported(uintptr_t base) {
    constexpr uint8_t entity[]{0x56,0x48,0x83,0xec,0x20,0xe8,0x56,0x71,0x0e,0x00};
    constexpr uint8_t receiver[]{0x0f,0xb6,0x41,0x30,0x49,0x89,0xc8,0x83,0xf8,0x02,0x75,0x08};
    constexpr uint8_t enabled[]{0x8a,0x80,0xd7,0x03,0,0};
    constexpr uint8_t station[]{0x48,0x8b,0x80,0xc0,0x01,0,0,0x48,0x85,0xc0};
    return matches(base + resolveRadioEntity, entity) && matches(base + resolveEntityReceiver, receiver) &&
           matches(base + 0x4c083d2, enabled) && matches(base + 0x4c087fe, station);
}

bool vehicleRadioPowerSupported(uintptr_t base) {
    constexpr uint8_t stockCall[]{0xe8,0x6b,0xe0,0x0c,0x05,0x84,0xc0,0x74,0x38};
    constexpr uint8_t predicate[]{0x56,0x57,0x48,0x83,0xec,0x28,0x48,0x85,0xc9,0x74,0x3f};
    constexpr uint8_t powerPath[]{0x8b,0x80,0x00,0x02,0x00,0x00,0x85,0xc0,0x0f,0x45,0xf8};
    return matches(base + 0x55580, stockCall) && matches(base + vehicleRadioCanPlay, predicate) &&
           matches(base + 0x5123651, powerPath);
}

bool spotifyReceiverOn(uintptr_t base, const vehicle_position::Entity& handle, bool& off,
                       bool seated, bool canCheckVehiclePower, bool canReadEngineAudio,
                       bool& powerSuppressed, EntryRadioSample& sample) {
    // These are the same read-only lookups used by the title's per-entity radio query.
    RadioLock guard(base);
    uintptr_t manager = 0;
    if (!read(base + managerGlobal, manager) || !manager) return false;
    using ResolveEntity = uintptr_t (*)(const vehicle_position::Entity*);
    using ResolveReceiver = uintptr_t (*)(uintptr_t);
    const auto entity = reinterpret_cast<ResolveEntity>(base + resolveRadioEntity)(&handle);
    if (!entity) return false;
    using Query = uint8_t (*)(uintptr_t);
    if (seated && canReadEngineAudio) {
        sample.engineAudio = reinterpret_cast<Query>(base + vehicleEngineAudioBit)(entity) != 0;
    }
    if (seated && canCheckVehiclePower) {
        sample.stockCanPlay = reinterpret_cast<Query>(base + vehicleRadioCanPlay)(entity) != 0;
    }
    const auto receiver = reinterpret_cast<ResolveReceiver>(base + resolveEntityReceiver)(entity);
    uint8_t enabled = 0;
    if (!receiver || !read(receiver + 0x3d7, enabled)) return false;
    sample.receiverEnabled = enabled;
    uint32_t powerRequest = 0;
    if (seated && read(receiver + 0x200, powerRequest) && powerRequest <= 2) {
        sample.powerRequest = static_cast<int>(powerRequest);
    }
    off = enabled != 1;
    uintptr_t station = 0, descriptor = 0;
    uint32_t key = 0;
    const bool hasStation = read(receiver + 0x1c0, station) && station &&
        read(station + stationMetadataOffset, descriptor) && descriptor &&
        read(descriptor + metadataKeyOffset, key);
    if (hasStation) sample.stationKey = key;
    sample.spotifyReceiver = hasStation && station == replacementStation && key == spotifyKey;
    if (off || !sample.spotifyReceiver) return false;
    if (seated) {
        // The station and enabled flag can be retained while the stock
        // receiver is unable to emit. Require a definite positive sample.
        powerSuppressed = sample.stockCanPlay != 1;
    } else if (canCheckVehiclePower) {
        powerSuppressed = !reinterpret_cast<Query>(base + vehicleRadioCanPlay)(entity);
    }
    sample.receiverAllowed = !powerSuppressed;
    return sample.receiverAllowed;
}

// The plugin owns the control block; both helpers open it after they start.
radio_control::ControlBridge* createControl() {
    const auto name = radio_control::mappingName(GetCurrentProcessId());
    const HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                              sizeof(radio_control::ControlBridge), name.c_str());
    if (!mapping) return nullptr;
    if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(mapping); return nullptr; }
    auto* control = static_cast<radio_control::ControlBridge*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0,
                                                                             sizeof(radio_control::ControlBridge)));
    if (!control) { CloseHandle(mapping); return nullptr; }
    control->version = 1;
    control->source = -1;
    MemoryBarrier();
    control->magic = radio_control::kMagic;
    return control; // kept for the game session, like the other bridges
}

inline bool paused0(SpatialBridge* spatial) { return spatial && spatialPaused(*spatial); }

bool gameFocused(DWORD pid) {
    DWORD owner = 0;
    const HWND front = GetForegroundWindow();
    return front && GetWindowThreadProcessId(front, &owner) && owner == pid;
}

SpatialBridge* startSpatial() {
    const auto pid = std::to_wstring(GetCurrentProcessId());
    const auto name = L"Local\\TheBigRadVIo-Spatial-" + pid;
    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                        sizeof(SpatialBridge), name.c_str());
    if (!mapping) return nullptr;
    if (GetLastError() == ERROR_ALREADY_EXISTS) { CloseHandle(mapping); return nullptr; }
    auto* bridge = static_cast<SpatialBridge*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(SpatialBridge)));
    wchar_t modulePath[MAX_PATH]{};
    const auto length = GetModuleFileNameW(radioModule, modulePath, MAX_PATH);
    if (bridge && length && length < MAX_PATH) {
        const std::wstring full(modulePath, length);
        const auto slash = full.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            const auto executable = full.substr(0, slash) + L"\\TheBigRadVIoAudio.exe";
            auto command = L"\"" + executable + L"\" " + pid;
            STARTUPINFOW startup{sizeof(STARTUPINFOW)};
            PROCESS_INFORMATION process{};
            if (CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                               nullptr, nullptr, &startup, &process)) {
                CloseHandle(process.hThread);
                CloseHandle(process.hProcess);
                return bridge;
            }
        }
    }
    if (bridge) UnmapViewOfFile(bridge);
    CloseHandle(mapping);
    return nullptr;
}

void trial() {
    const auto base = reinterpret_cast<uintptr_t>(getGameBase());
    auto* control = createControl();
    if (!control) logLine("[RadioTrial] Control block unavailable; volume, seek, repeat, shuffle and source switching are off.");
    auto* spatial = startSpatial();
    if (!spatial) {
        logLine("[RadioSpatial] Could not launch spatial audio helper.");
        return;
    }
    vehicle_position::Emitter emitter;
    constexpr uint8_t cameraFrameSignature[]{
        0xc5,0xf9,0x6f,0x15,0xd8,0x11,0xe2,0x04,0xc5,0xfc,0x10,0x05,0xb0,0x11,0xe2,0x04,
        0xc5,0xfc,0x10,0x1d,0x98,0x11,0xe2,0x04
    };
    const bool hasCameraFrame = matches(base + vehicle_position::cameraFrameCode, cameraFrameSignature);
    if (!hasCameraFrame) logLine("[RadioSpatial] Camera transform unavailable. Exterior pan is centered.");
    const auto readCamera = [base, hasCameraFrame] {
        vehicle_position::CameraFrame frame{};
        if (hasCameraFrame) {
            // Match the game's camera native, which holds this lock around the accessor.
            RadioLock guard(base);
            using GetFrame = void (*)(vehicle_position::CameraFrame*);
            reinterpret_cast<GetFrame>(base + vehicle_position::cameraFrameCode)(&frame);
        }
        return frame;
    };
    bool lastReceiverOff = false;
    bool lastPowerSuppressed = false;
    const bool canCheckVehiclePower = vehicleRadioPowerSupported(base);
    constexpr uint8_t engineBitSignature[]{
        0x8a,0x40,0x10,0x24,0x04,0xc0,0xe8,0x02
    };
    const bool canReadEngineAudio = matches(base + 0x260419, engineBitSignature);
    if (!canCheckVehiclePower) logLine("[RadioSpatial] Vehicle radio power predicate unavailable.");
    float radioRange = bigradvio::SpatialSettings::load(radioModule).range; // reloaded with the other live settings
    constexpr uint64_t dialogueNative = 0x0FE6A1905D353621ull;
    constexpr uint64_t cinematicNative = 0xCE552407408387F8ull;
    const bool canReadDialogue = nativeExists(dialogueNative) != FALSE;
    const bool canReadCinematic = nativeExists(cinematicNative) != FALSE;
    logLine(canReadDialogue && canReadCinematic ? "[RadioSpatial] Dialogue and cinematic signals available."
                                               : "[RadioSpatial] A dialogue or cinematic signal is unavailable.");

    logLine("[RadioTrial] Armed. Waiting for the original registry and no active station.");
    std::array<uint32_t, 3> lastSeen{UINT32_MAX - 1, UINT32_MAX - 1, UINT32_MAX - 1};
    while (!radioStopping.load()) {
        uintptr_t manager = 0;
        uint32_t total = 0;
        if (read(base + managerGlobal, manager) && manager &&
            read(manager + tableCountOffset, total) && total != 0) {
            const std::array<uint32_t, 3> seen{total, call(countNative), call(indexNative)};
            if (seen != lastSeen) {
                char waiting[160]{};
                std::snprintf(waiting, sizeof(waiting),
                    "[RadioTrial] Waiting: stations=%u (need %u) unlocked=%u (need %u or more) active=%u (need %u).",
                    seen[0], stockCount, seen[1], stockUnlocked, seen[2], noStation);
                logLine(waiting);
                lastSeen = seen;
            }
            if (seen[0] == stockCount && seen[1] >= stockUnlocked && seen[1] <= stockCount && seen[2] == noStation) {
                uint32_t found = noStation;
                for (uint32_t i = 0; i < seen[1]; ++i) {
                    if (selectedName(i) == spotifyKey) { found = i; break; }
                }
                char where[128]{};
                std::snprintf(where, sizeof(where), "[RadioTrial] WKTT found at index %u (%u = not found).", found, noStation);
                logLine(where);
                if (found != noStation) spotifyIndex = found;
                if (found == noStation || !replaceWktt(base, manager)) {
                    logLine("[RadioTrial] Registration refused; no entry published.");
                    return;
                }
                stationInstalled = true;
                break;
            }
        }
        scriptWait(250);
    }

    if (radioStopping.load()) return;
    char message[128]{};
    std::snprintf(message, sizeof(message), "[RadioTrial] Replaced WKTT at runtime (0x%08x), index %u, native unlocked=%u.",
                  spotifyKey, spotifyIndex, call(countNative));
    logLine(message);
    const auto settingsFile = moduleDirectory(radioModule) + L"TheBigRadVIo.ini";
    auto sourceMode = AudioSource::load(settingsFile.c_str()).mode;
    {
        wchar_t customName[64]{};
        GetPrivateProfileStringW(L"Station", L"Name", L"", customName, ARRAYSIZE(customName), settingsFile.c_str());
        metadata_preview::setCustomName(customName);
    }
    metadata_preview::setStationSource(sourceMode);
    wchar_t metadataBackend[48]{};
    GetPrivateProfileStringW(L"Compatibility", L"MetadataBackend", L"LayoutRefresh",
        metadataBackend, static_cast<DWORD>(std::size(metadataBackend)), settingsFile.c_str());
    const bool useNativeMetadata = _wcsicmp(metadataBackend, L"NativeQuery") == 0;
    if (!useNativeMetadata && _wcsicmp(metadataBackend, L"LayoutRefresh") != 0) {
        logLine("[SpotifyMetadata] Unknown MetadataBackend value; using LayoutRefresh.");
    }
    const bool metadataStaticAbiValid = !useNativeMetadata || metadata_native::validateStaticAbi(base);
    if (useNativeMetadata && !metadataStaticAbiValid) {
        logLine("[SpotifyMetadataNative] Static executable signature/ABI check failed; metadata hooks will not be installed.");
    }
    metadata_preview::setNativeBackend(useNativeMetadata);
    bool selectorUiAvailable = false;
    bool nativeBackendActive = false;
    if (!metadata_preview::install(base)) {
        logLine("[SpotifyMetadataPreview] Native UI verification failed.");
    } else if (useNativeMetadata) {
        if (metadataStaticAbiValid && metadata_native::start(base)) {
            nativeBackendActive = true;
            logLine("[SpotifyMetadataNative] Waiting for a runtime-validated text object before enabling title/artist queries.");
        } else {
            metadata_preview::setNativeBackend(false);
            selectorUiAvailable = metadata_preview::installUiPass(base);
            logLine(selectorUiAvailable
                ? "[SpotifyMetadataNative] Native setup was unavailable; LayoutRefresh fallback enabled."
                : "[SpotifyMetadataNative] Native setup and LayoutRefresh fallback are unavailable.");
        }
    } else if (!(selectorUiAvailable = metadata_preview::installUiPass(base))) {
        logLine("[SpotifyMetadataPreview] Live refresh unavailable on this executable.");
    }
    auto* bridge = startDesktop();
    metadata_preview::desktop.store(bridge, std::memory_order_release);
    if (!bridge) logLine("[RadioTrial] Spotify desktop audio is unavailable.");
    auto notifications = NotificationSettings::load();
    const bool entryDiagnostics = GetPrivateProfileIntW(L"Diagnostics", L"RadioEntry", 0, settingsFile.c_str()) == 1;
    const bool controlsEnabled = GetPrivateProfileIntW(L"Controls", L"Enabled", 1, settingsFile.c_str()) == 1;
    const bool personalEnabled = GetPrivateProfileIntW(L"PersonalRadio", L"Enabled", 1, settingsFile.c_str()) == 1;
    const bool canReadLocalRadioPower = personalEnabled && localRadioPowerSupported(base);
    const bool canReadRadioSelector = controlsEnabled && pause_signal::selectorSupported(base);
    if (!controlsEnabled) logLine("[RadioTrial] Controls are off in TheBigRadVIo.ini: no track buttons and no volume slider.");
    if (controlsEnabled && !canReadRadioSelector) logLine("[RadioTrial] Native radio selector unavailable; direct track controls disabled.");
    radio_controls::Controls controls(settingsFile);
    radio_pad::Pad pad;
    stock_radio::Volume stockVolume;
    station_skip::Skipper stationSkip;
    unsigned stationSkipsLogged = 0;
    bool stockVolumeReported = false, stockVolumeSeen = false, stockVolumeChanged = false;
    uint32_t wheelPage = 0;
    unsigned wheelPagesLogged = 0;
    // The original mod does the same job; two of them would count every press twice.
    const bool stockVolumeElsewhere = GetModuleHandleW(L"RadioVolume.asi") != nullptr;
    if (stockVolumeElsewhere) logLine("[RadioVolume] RadioVolume.asi is loaded; the built-in radio volume is off.");
    const DWORD pid = GetCurrentProcessId();
    const auto pidText = std::to_wstring(pid);
    bool folderSource = sourceMode == AudioSource::Mode::Folder;
    const auto folderMapping = L"Local\\TheBigRadVIo-Folder-" + pidText;
    const auto transportName = L"Local\\TheBigRadVIo-Transport-" + pidText;
    const HANDLE trackReady = controlsEnabled ? CreateEventW(nullptr, FALSE, FALSE, transportName.c_str()) : nullptr;
    // Settings that apply while playing; reloadSettings() reads them again when TheBigRadVIo.ini changes.
    LONG seekSeconds = 10;
    bool autoTune = true;
    enum class Outside { DoubleTap, Always, Never };
    Outside outside = Outside::DoubleTap;
    world_radio::Traffic traffic;
    const bool closestVehicleSafe = world_radio::installClosestVehicleGuard(base);
    logLine(closestVehicleSafe
        ? "[RadioWorld] GET_CLOSEST_VEHICLE null guard installed."
        : "[RadioWorld] GET_CLOSEST_VEHICLE null guard unavailable; traffic radio disabled.");
    const auto readLiveSettings = [&] {
        const wchar_t* ini = settingsFile.c_str();
        notifications = NotificationSettings::load();
        controls.load(ini);
        stockVolume.load(ini);
        radioRange = bigradvio::SpatialSettings::load(radioModule).range;
        seekSeconds = static_cast<LONG>(std::clamp<UINT>(GetPrivateProfileIntW(L"Controls", L"SeekSeconds", 10, ini), 1, 120));
        // [Vehicle]: tune on entry, outside playback after leaving, traffic on the station.
        autoTune = GetPrivateProfileIntW(L"Vehicle", L"AutoTune", 1, ini) == 1 && world_radio::tuneSupported();
        wchar_t outsideText[16]{};
        GetPrivateProfileStringW(L"Vehicle", L"OutsidePlayback", L"DoubleTap", outsideText, ARRAYSIZE(outsideText), ini);
        outside = !_wcsicmp(outsideText, L"Always") ? Outside::Always
                : !_wcsicmp(outsideText, L"Never") ? Outside::Never : Outside::DoubleTap;
        traffic.configure(GetPrivateProfileIntW(L"Vehicle", L"NpcChance", 10, ini),
                          GetPrivateProfileIntW(L"Vehicle", L"NpcRadio", 1, ini) == 1,
                          closestVehicleSafe);
        pause_signal::pauseOnFocusLoss = GetPrivateProfileIntW(L"Behavior", L"PauseOnFocusLoss", 0, ini) == 1;
        wchar_t customName[64]{};
        GetPrivateProfileStringW(L"Station", L"Name", L"", customName, ARRAYSIZE(customName), ini);
        metadata_preview::setCustomName(customName);
        // The settings window or a text editor can change the source too.
        sourceMode = AudioSource::load(ini).mode;
        folderSource = sourceMode == AudioSource::Mode::Folder;
        metadata_preview::setStationSource(sourceMode);
    };
    readLiveSettings();
    logLine(traffic.enabled() ? "[RadioWorld] Traffic radio enabled." : "[RadioWorld] Traffic radio off or unavailable.");
    FILETIME settingsStamp{};
    {
        WIN32_FILE_ATTRIBUTE_DATA attributes{};
        if (GetFileAttributesExW(settingsFile.c_str(), GetFileExInfoStandard, &attributes)) settingsStamp = attributes.ftLastWriteTime;
    }
    ULONGLONG nextSettingsCheck = 0;
    ULONGLONG enteredAt = 0, exitTapAt = 0, leftSeatAt = 0;
    vehicle_position::Entity lastVehicle{}; // the car the player sat in last; traffic never plays it
    bool autoTuned = false, keepOutside = false, outsideMuted = false;
    LONG seenUpdate = 0;
    const auto sendFolder = [&](LONG command) {
        const HANDLE mapping = OpenFileMappingW(FILE_MAP_WRITE, FALSE, folderMapping.c_str());
        if (!mapping) return;
        if (auto* folder = static_cast<folder_radio::Bridge*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0,
                                                                            sizeof(folder_radio::Bridge)))) {
            if (folder->magic == folder_radio::kMagic) {
                if (command & (folder_radio::kPlay | folder_radio::kPause))
                    command = (command & ~(folder_radio::kPlay | folder_radio::kPause)) |
                        (InterlockedCompareExchange(&folder->status, 0, 0) == 3 ? folder_radio::kPause : folder_radio::kPlay);
                InterlockedOr(&folder->cmd, command);
            }
            UnmapViewOfFile(folder);
        }
        CloseHandle(mapping);
    };
    const auto switchSource = [&] {
        if (!control) return;
        wchar_t mode[32]{};
        GetPrivateProfileStringW(L"Source", L"Mode", L"app", mode, ARRAYSIZE(mode), settingsFile.c_str());
        const LONG current = radio_control::sourceFromMode(mode);
        const LONG next = radio_control::nextSource(current, radio_control::cycleMask(settingsFile.c_str()),
                                                    InterlockedCompareExchange(&control->sources, 0, 0));
        if (next < 0 || next == current) {
            showNotification("TheBigRadVIo: no other source is running. Start one, or set LaunchPlayer=1.");
            return;
        }
        if (!WritePrivateProfileStringW(L"Source", L"Mode", radio_control::modeName(next), settingsFile.c_str())) return;
        sourceMode = AudioSource::load(settingsFile.c_str()).mode;
        folderSource = sourceMode == AudioSource::Mode::Folder;
        metadata_preview::setStationSource(sourceMode);
        char line[96]{};
        std::snprintf(line, sizeof line, "TheBigRadVIo: %s", radio_control::displayName(next));
        showNotification(line);
        std::snprintf(line, sizeof line, "[RadioTrial] Source switched to %s.", radio_control::displayName(next));
        logLine(line);
        radio_control::announce(*control, radio_control::SourceSwitch);
    };
    constexpr uint64_t onFootNative = 0x4C80A64DFE011982ull;
    const bool hasOnFoot = personalEnabled && nativeExists(onFootNative);
    if (personalEnabled) logLine(hasOnFoot
        ? "[SpotifyPersonal] Native on-foot tuning enabled."
        : "[SpotifyPersonal] On-foot native unavailable. Manual device shortcuts only.");
    bigradvio::PersonalRadio personal;
    bigradvio::ReceiverTransport receiverTransport;
    personal_radio_input::Input personalInput;
    auto previousDevice = bigradvio::FootMode::Off;
    auto previousIntent = bigradvio::DeviceTransport::Idle;
    unsigned previousPortableVolume = 100;
    uint32_t deviceSerial = 0;
    if ((bridge || spatial) && pause_signal::supported(base)) {
        try {
            std::thread(pause_signal::run, base, bridge, stopEvent, spatial).detach();
        } catch (...) {
            logLine("[RadioTrial] Could not start pause synchronization.");
        }
    }
    LONG displayedSequence = 0;
    bool wasSelected = false;
    bool wasSeated = false;
    uint32_t lastStationIndex = noStation;
    std::array<int64_t, 11> previousEntryState{};
    LONG observedBridgeSequence = 0;
    ULONGLONG observedSelectorLabelAt = 0;
    ULONGLONG nativeFallbackDeadline = 0;
    while (!radioStopping.load()) {
        ULONGLONG now = GetTickCount64();
        if (now >= nextSettingsCheck) {
            nextSettingsCheck = now + 500;
            WIN32_FILE_ATTRIBUTE_DATA attributes{};
            if (GetFileAttributesExW(settingsFile.c_str(), GetFileExInfoStandard, &attributes) &&
                CompareFileTime(&attributes.ftLastWriteTime, &settingsStamp) != 0) {
                settingsStamp = attributes.ftLastWriteTime;
                readLiveSettings();
                logLine("[RadioTrial] TheBigRadVIo.ini changed; settings reloaded.");
            }
        }
        if (nativeBackendActive && metadataStaticAbiValid) {
            metadata_native::tick();
            selectorUiAvailable = metadata_native::ready();
        }
        // Stations can unlock or lock mid-session, which moves WKTT in the list.
        if (selectedName(spotifyIndex) != spotifyKey) {
            const uint32_t unlockedNow = call(countNative);
            for (uint32_t i = 0; i < unlockedNow && i < stockCount; ++i) {
                if (selectedName(i) != spotifyKey) continue;
                char moved[128]{};
                std::snprintf(moved, sizeof(moved), "[RadioTrial] WKTT moved from index %u to %u (unlocked=%u).",
                    spotifyIndex, i, unlockedNow);
                logLine(moved);
                spotifyIndex = i;
                break;
            }
        }
        const uint32_t index = call(indexNative);
        const bool selected = index == spotifyIndex && selectedName(index) == spotifyKey;
        if (nativeBackendActive && bridge) {
            if (selected && !wasSelected) nativeFallbackDeadline = now + 400;
            const LONG sequence = InterlockedCompareExchange(const_cast<volatile LONG*>(&bridge->sequence), 0, 0);
            if (sequence && !(sequence & 1) && sequence != observedBridgeSequence) {
                observedBridgeSequence = sequence;
                if (selected) nativeFallbackDeadline = now + 400;
            }
            const auto selectorLabelAt = metadata_preview::selectorLabelAt.load(std::memory_order_acquire);
            if (selectorLabelAt != observedSelectorLabelAt) {
                observedSelectorLabelAt = selectorLabelAt;
                if (selected && selectorLabelAt) nativeFallbackDeadline = now + 400;
            }
            if (metadata_native::pairResolvedFor(sequence)) {
                nativeFallbackDeadline = 0;
            } else if (selected && nativeFallbackDeadline && now >= nativeFallbackDeadline) {
                metadata_native::disableOverride();
                metadata_preview::setNativeBackend(false);
                selectorUiAvailable = metadata_preview::installUiPass(base);
                nativeBackendActive = false;
                nativeFallbackDeadline = 0;
                logLine(selectorUiAvailable
                    ? "[SpotifyMetadataNative] Current title/artist labels were not resolved; native substitution disabled and LayoutRefresh fallback enabled."
                    : "[SpotifyMetadataNative] Current title/artist labels were not resolved and LayoutRefresh could not be installed.");
            }
        }
        const bool seated = isSeated();
        bool receiverOff = false;
        bool powerSuppressed = false;
        vehicle_position::Entity nativeTarget{};
        EntryRadioSample sample;
        const bool retuning = (call(retuningNative) & 0xff) != 0;
        auto gain = emitter.update(seated, selected, retuning, radioRange, receiverOff,
            [&](const auto& vehicle, bool& off) {
                const bool isSpotifyReceiver = spotifyReceiverOn(base, vehicle, off, seated,
                    canCheckVehiclePower, canReadEngineAudio, powerSuppressed, sample);
                if (isSpotifyReceiver && selected) nativeTarget = vehicle;
                return isSpotifyReceiver;
            }, readCamera);
        if (nativeBackendActive && metadataStaticAbiValid)
            metadata_native::setTargetEntity(nativeTarget.a, nativeTarget.b);
        if (seated && !wasSeated) {
            enteredAt = now;
            autoTuned = false;
            keepOutside = false;
            outsideMuted = false;
            exitTapAt = 0;
        }
        if (!seated && wasSeated) leftSeatAt = now;
        if (!seated && wasSeated)
            outsideMuted = outside == Outside::Never || (outside == Outside::DoubleTap && !keepOutside);
        if (seated && autoTune && !autoTuned && now - enteredAt >= 800) {
            // Once per entry, so a station picked afterwards stays.
            autoTuned = true;
            const auto ped = vehicle_position::call<vehicle_position::Entity>(vehicle_position::player);
            const auto car = ped ? vehicle_position::call<vehicle_position::Entity>(vehicle_position::usingVehicle, ped.a, ped.b, 0ull)
                                 : vehicle_position::Entity{};
            if (car && !selected && (vehicle_position::call<uint32_t>(vehicle_position::hasRadio) & 0xff))
                logLine(world_radio::tune(car, spotifyKey) ? "[RadioWorld] Tuned the vehicle on entry."
                                                           : "[RadioWorld] The game refused tuning on entry.");
        }
        if (!seated && outsideMuted) gain = {};
        if (traffic.enabled() && !paused0(spatial)) {
            const auto ped = vehicle_position::call<vehicle_position::Entity>(vehicle_position::player);
            if (seated && ped) {
                const auto car = vehicle_position::call<vehicle_position::Entity>(vehicle_position::usingVehicle, ped.a, ped.b, 0ull);
                if (car) lastVehicle = car;
            }
            const auto own = lastVehicle;
            const auto heard = traffic.update(ped, own, spotifyKey, radioRange, now, readCamera);
            if (!(seated && selected)) {
                gain = {(std::max)(gain.left, heard.left), (std::max)(gain.right, heard.right)};
                if (!seated && (heard.left > 0 || heard.right > 0)) {
                    receiverOff = false; // The last vehicle cannot mute a car driving past.
                    powerSuppressed = false;
                }
            }
        }

        const bool paused = spatialPaused(*spatial);
        const bool vehicleAudio = gain.left > 0 || gain.right > 0;
        using bigradvio::FootMode;
        auto device = FootMode::Off;
        bool headgearMuted = false;
        if (personalEnabled) {
            vehicle_position::Entity ped{};
            if (!seated) ped = vehicle_position::call<vehicle_position::Entity>(vehicle_position::player);
            const bool onFoot = ped && hasOnFoot && (vehicle_position::call<uint32_t>(onFootNative, ped.a, ped.b) & 0xff);
            if (!paused) portable_ui::setEnabled(onFoot);
            bigradvio::PersonalRadioInput input{};
            input.now = GetTickCount64();
            input.eligible = ped && (onFoot || !hasOnFoot);
            input.nativeOnFoot = onFoot;
            input.tunerIdle = index == noStation;
            input.selected = selected;
            input.otherStation = index < stockCount && !selected;
            input.retuning = retuning;
            input.headgearReceiverOff = canReadLocalRadioPower && onFoot && !paused && !retuning &&
                input.tunerIdle && personal.current() == FootMode::Headgear && localRadioOff(base);
            input.paused = paused;
            input.hints = portable_ui::current();
            input.shortcut = personalInput.shortcut(input.eligible && !paused && controlsEnabled);
            if (controlsEnabled && !paused && personal.pollPowerButton(input))
                input.powerButton = personalInput.powerButton(pad.read(input.now));
            const bool place = personal.step(input);
            device = personal.current();
            headgearMuted = personal.headgearMuted(input);
            if (headgearMuted) {
                gain = {};
            } else if (device == FootMode::Headgear) {
                gain = {1, 1};
            } else if (device == FootMode::Portable && ped) {
                const auto here = vehicle_position::call<vehicle_position::Vector>(vehicle_position::coords, ped.a, ped.b, 1ull).xyz();
                if (place) personal.place(here);
                const auto camera = readCamera();
                gain = personal.gain(here, camera.position.xyz(), camera.right.xyz(), radioRange);
            }
            if (device != FootMode::Off) {
                receiverOff = false; // The last vehicle cannot mute a personal device.
                powerSuppressed = false;
            }
            const auto portableVolume = personal.portableVolume();
            if (device != previousDevice || portableVolume != previousPortableVolume) {
                char line[176]{};
                const char* name = device == FootMode::Headgear ? "headgear" : device == FootMode::Portable ? "portable" : "off";
                std::snprintf(line, sizeof(line), "[SpotifyPersonal] device=%s level=%u nativeOnFoot=%d station=%u prompt=%u.",
                    name, portableVolume, onFoot, static_cast<unsigned>(input.hints.station),
                    static_cast<unsigned>(input.hints.prompt));
                logLine(line);
                previousDevice = device;
                previousPortableVolume = portableVolume;
            }
        }
        if (!paused) {
            const bool vehicleListening = !headgearMuted &&
                (vehicleAudio || (seated && selected && sample.spotifyReceiver && !receiverOff));
            const bool switchedOff = seated && receiverOff && (selected || sample.spotifyReceiver || index == noStation);
            const bool otherStation = index < stockCount && !selected;
            const bool stationChanging = retuning || otherStation;
            // During an inconclusive headset tuner sample retain the receiver,
            // but keep its game audio muted until our station is confirmed.
            const bool personalListening = device != FootMode::Off && (!headgearMuted || !stationChanging);
            receiverTransport.step(vehicleListening || personalListening,
                !stationChanging && (switchedOff || personal.poweredOff()), GetTickCount64());
        }
        if (powerSuppressed && !lastPowerSuppressed) {
            logLine(seated ? "[RadioSpatial] Stock vehicle radio predicate blocked cabin playback."
                           : "[RadioSpatial] Stock vehicle radio predicate blocked exterior playback.");
        }
        lastPowerSuppressed = powerSuppressed;
        metadata_preview::receiverOff.store(receiverOff, std::memory_order_relaxed);
        if (receiverOff != lastReceiverOff) {
            logLine(receiverOff ? "[RadioSpatial] Native receiver off; Spotify output muted."
                                : "[RadioSpatial] Native receiver mute cleared.");
            lastReceiverOff = receiverOff;
        }
        const bool audible = gain.left > 0 || gain.right > 0;
        if (entryDiagnostics && seated) {
            const std::array<int64_t, 11> state{sample.engineAudio, sample.receiverEnabled,
                sample.powerRequest, sample.stockCanPlay, sample.stationKey, index, selected,
                sample.spotifyReceiver, sample.receiverAllowed, retuning, audible};
            if (!wasSeated || state != previousEntryState) {
                char entryLog[480]{};
                std::snprintf(entryLog, sizeof(entryLog),
                    "[RadioEntryDiag] %s lastIndex=%u engineAudio=%d receiverEnabled=%d powerRequest=%d "
                    "stockCanPlay=%d receiverKey=%08x nativeIndex=%u selected=%d spotifyReceiver=%d allowed=%d "
                    "retuning=%d spatial=%d bridgeActive=%d Emitter::update=%s",
                    wasSeated ? "state" : "entry", lastStationIndex, sample.engineAudio, sample.receiverEnabled,
                    sample.powerRequest, sample.stockCanPlay, sample.stationKey, index, selected,
                    sample.spotifyReceiver, sample.receiverAllowed, retuning, audible, bridge && audible,
                    audible ? "cabin_gain_1: receiverAllowed+selected+notRetuning" : "silent");
                logLine(entryLog);
                previousEntryState = state;
            }
        }
        if (index != noStation) lastStationIndex = index;
        wasSeated = seated;
        const bool dialogue = audible && canReadDialogue &&
            (vehicle_position::call<uint32_t>(dialogueNative, 0ull) & 0xff) != 0;
        const bool cinematic = audible && canReadCinematic && (call(cinematicNative) & 0xff) != 0;
        const bool gameplay = bridge && InterlockedCompareExchange(&bridge->pauseStatus, 0, 0) == 1;
        const bool personalActive = device != FootMode::Off && !headgearMuted;
        const bool listening = selected || personalActive;
        const bool watchSelector = controlsEnabled && ((seated && selected) || personalActive) && !receiverOff && bridge &&
            gameplay && selectorUiAvailable;
        metadata_preview::watchSelector.store(watchSelector, std::memory_order_relaxed);
        if (!watchSelector) metadata_preview::selectorLayoutAt.store(0, std::memory_order_relaxed);
        const bool trackContext = canReadRadioSelector && selected && gameplay && bridge;
        const auto ownSelectorOpen = [&] {
            return trackContext && metadata_preview::selectorOwnLabel.load(std::memory_order_relaxed) &&
                !spatialPaused(*spatial) && pause_signal::selectorOpen(base);
        };
        const bool selector = ownSelectorOpen();
        publishSpatial(*spatial, gain, seated || device == FootMode::Headgear, dialogue, cinematic,
            receiverOff || headgearMuted, listening, selector);
        if (bridge) {
            metadata_preview::diagnosticSelected.store(listening, std::memory_order_relaxed);
            metadata_preview::queueTrackChange(*bridge, ((selected && seated) || personalActive) && !receiverOff);
            const bool active = gain.left > 0 || gain.right > 0;
            InterlockedExchange(&bridge->active, active ? 1 : 0);
            InterlockedExchange(&bridge->selected, listening ? 1 : 0);
            InterlockedExchange64(&bridge->tick, static_cast<LONG64>(GetTickCount64()));
            const auto intent = receiverTransport.current();
            if (intent != previousIntent) {
                const auto command = bigradvio::deviceTransportWord(++deviceSerial, intent);
                InterlockedExchange(&bridge->deviceTransport, static_cast<LONG>(command));
                previousIntent = intent;
            }
            if (notifications.multimedia && listening && InterlockedExchange(&bridge->mediaNotice, 0))
                showNotification("TheBigRadVIo: media session unavailable.");
            if (notifications.track && listening && active) showNowPlaying(*bridge, displayedSequence);
            if (!listening) displayedSequence = 0;
        }
        if (selected && !wasSelected) {
            logLine("[RadioTrial] Confirmed selection: bigradvio.");
            if (notifications.station) showNotification("TheBigRadVIo");
        } else if (!selected && wasSelected) {
            logLine("[RadioTrial] Left bigradvio.");
        }
        wasSelected = selected;
        if (control) { // [Updates] Check decides whether the metadata helper ever reports one
            const LONG update = InterlockedCompareExchange(&control->updateSerial, 0, 0);
            if (update && update != seenUpdate && gameplay) {
                seenUpdate = update;
                char tag[48]{};
                std::memcpy(tag, const_cast<const char*>(control->updateTag), sizeof control->updateTag);
                tag[sizeof control->updateTag] = 0;
                char line[128]{};
                std::snprintf(line, sizeof line, "TheBigRadVIo %s is available on GitHub.", tag);
                showNotification(line);
            }
        }
        // Sample direct input on the game thread. The remaining work keeps its 50 ms cadence.
        const auto nextUpdate = GetTickCount64() + 50;
        do {
            const bool open = ownSelectorOpen();
            const auto sampleAt = GetTickCount64();
            radio_controls::Context context;
            context.focused = gameFocused(pid);
            context.wheel = open;
            context.listening = listening && gameplay && !spatialPaused(*spatial);
            // The second tap of a double-tapped exit can land just after the game has taken the player out of the seat.
            context.seated = gameplay && (seated || (leftSeatAt && sampleAt - leftSeatAt <= 600));
            const auto buttons = controlsEnabled ? pad.read(sampleAt).buttons : 0u;
            const auto pressed = controlsEnabled ? controls.poll(context, buttons, sampleAt) : 0u;
            // The volume slider of the open wheel: this source's own volume here, the game's on its stations.
            stock_radio::Result stock;
            // In a vehicle and on foot alike: on foot there is no device of ours while a game station plays, so the page of
            // the open wheel alone decides.
            if (controlsEnabled) {
                const bool ownStation = call(indexNative) == spotifyIndex;
                stock = stockVolume.poll(base, {context.focused && !spatialPaused(*spatial), ownStation, buttons,
                                               controls.stationSkipPads(), !stockVolumeElsewhere}, sampleAt);
                if (control) {
                    if (ownStation && stock.step) InterlockedExchangeAdd(&control->volumeSteps, stock.step);
                    if (stock.level >= 0) InterlockedExchange(&control->stockVolume, stock.level);
                }
                if (stock.step && stock.level >= 0 && !stockVolumeChanged) {
                    stockVolumeChanged = true;
                    char line[96]{};
                    std::snprintf(line, sizeof line, "[RadioVolume] Game radio volume set to %d of 10 (%s).", stock.level, seated ? "vehicle" : "on foot");
                    logLine(line);
                }
                if (stock.held && !stockVolumeSeen) {
                    stockVolumeSeen = true;
                    logLine("[RadioVolume] Radio wheel recognized; the volume slider is available.");
                }
                if (stock.page && stock.page != wheelPage && wheelPagesLogged < 6) {
                    wheelPage = stock.page;
                    ++wheelPagesLogged;
                    char line[96]{};
                    std::snprintf(line, sizeof line, "[RadioVolume] Wheel page %08x (%s).", stock.page, seated ? "vehicle" : "on foot");
                    logLine(line);
                }
                // The buttons that skip on TheBigRadVIo skip on the game's stations too.
                const bool gameStation = !ownStation && !retuning && gameplay;
                if (const uint32_t skip = controls.pollStation(stock.radio && gameStation, buttons)) {
                    const bool next = (skip & radio_controls::Next) != 0;
                    const auto done = stationSkip.run(next, sampleAt,
                        [](uint64_t id, auto... cells) { return vehicle_position::call<uint64_t>(id, cells...); },
                        [](uint64_t id) { return nativeExists(id) != FALSE; });
                    if (done.station && stationSkipsLogged < 12) {
                        ++stationSkipsLogged;
                        char line[128]{};
                        std::snprintf(line, sizeof line, "[RadioSkip] %s on station 0x%08x, %.1f s left: %s.",
                                      next ? "Next song" : "Song from its start", done.station, done.left,
                                      done.accepted ? "ok" : "refused by the game");
                        logLine(line);
                    }
                }
                if (stockVolume.failed() && !stockVolumeReported) {
                    stockVolumeReported = true;
                    logLine("[RadioVolume] Unexpected game values; the game's radio volume control and song skip are off for this session.");
                }
            }
            if (control) InterlockedExchange(&control->wheel, !stock.held ? 0 :
                (stock.level >= 0 ? radio_control::kWheelStock : radio_control::kWheelOwn) | (stock.pad ? radio_control::kWheelPad : 0));
            if ((pressed & radio_controls::ExitTap) && !stock.held) { // Y raises the volume on the open wheel
                if (exitTapAt && sampleAt - exitTapAt <= 550) {
                    keepOutside = true;
                    outsideMuted = false;
                    logLine("[RadioWorld] Double-tapped exit: the radio keeps playing outside.");
                }
                exitTapAt = sampleAt;
            }
            // Wheel actions are confirmed again right before they are sent.
            const bool stillOurs = !open || (call(indexNative) == spotifyIndex && selectedName(spotifyIndex) == spotifyKey &&
                                             ownSelectorOpen());
            const uint32_t actions = stillOurs ? (pressed & ~radio_controls::ExitTap) : 0u;
            if (actions & (radio_controls::Next | radio_controls::Previous | radio_controls::PlayPause)) {
                if (folderSource) {
                    sendFolder(((actions & radio_controls::Next) ? folder_radio::kNext : 0) |
                               ((actions & radio_controls::Previous) ? folder_radio::kPrev : 0) |
                               ((actions & radio_controls::PlayPause) ? folder_radio::kPlay : 0));
                } else if (bridge) {
                    folder_radio::publishDesktopCommand(bridge->commands,
                        ((actions & radio_controls::PlayPause) ? 1u : 0u) | ((actions & radio_controls::Next) ? 2u : 0u) |
                        ((actions & radio_controls::Previous) ? 4u : 0u));
                    if (trackReady) SetEvent(trackReady);
                }
                if (control) radio_control::announce(*control, (actions & radio_controls::Next) ? radio_control::Next :
                    (actions & radio_controls::Previous) ? radio_control::Previous : radio_control::PlayPause);
            }
            if (control) {
                if (actions & radio_controls::VolumeUp) InterlockedIncrement(&control->volumeSteps);
                if (actions & radio_controls::VolumeDown) InterlockedDecrement(&control->volumeSteps);
                if (actions & radio_controls::SeekForward) InterlockedAdd(&control->seekSeconds, seekSeconds);
                if (actions & radio_controls::SeekBack) InterlockedAdd(&control->seekSeconds, -seekSeconds);
                if (actions & radio_controls::Repeat) InterlockedOr(&control->commands, radio_control::kRepeatToggle);
                if (actions & radio_controls::Shuffle) InterlockedOr(&control->commands, radio_control::kShuffleToggle);
                if (actions & (radio_controls::SeekForward | radio_controls::SeekBack | radio_controls::Repeat |
                               radio_controls::Shuffle)) {
                    if (trackReady) SetEvent(trackReady); // the desktop helper handles these for desktop players
                }
                if (actions & radio_controls::Source) switchSource();
            }
            const auto sampledAt = GetTickCount64();
            if (sampledAt >= nextUpdate) break;
            const auto remaining = static_cast<DWORD>(nextUpdate - sampledAt);
            scriptWait(open || stock.radio ? (std::min)(remaining, folder_radio::selectorInputInterval) : remaining);
        } while (!radioStopping.load() && GetTickCount64() < nextUpdate);
    }
    if (trackReady) CloseHandle(trackReady);
}
}

void requestRadioStop() {
    radioStopping.store(true);
    portable_ui::setEnabled(false);
    metadata_preview::watchSelector.store(false, std::memory_order_release);
    metadata_preview::desktop.store(nullptr, std::memory_order_release);
    if (stopEvent) SetEvent(stopEvent);
}

void runRadio(HMODULE module) {
    const DWORD pid = GetCurrentProcessId();
    const auto base = reinterpret_cast<uintptr_t>(getGameBase());
    if (!supported(base) || !vehicle_position::available() || !receiverSupported(base)) {
        logLine("[TheBigRadVIo] Required build signatures or natives are unavailable.");
        return;
    }
    const HANDLE claim = claimRadioProcess();
    if (!claim) {
        logLine("[TheBigRadVIo] The radio could not claim this process.");
        return;
    }
    radioModule = module;
    HMODULE pinned = nullptr;
    // The stock registry and verified UI hooks retain references for the game session.
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                           reinterpret_cast<LPCWSTR>(&runRadio), &pinned)) {
        CloseHandle(claim);
        return;
    }
    stopEvent = CreateEventW(nullptr, TRUE, FALSE, radioStopName(pid).c_str());
    if (stopEvent) {
        trial();
        requestRadioStop();
    }
    if (!stationInstalled) CloseHandle(claim);
}

#ifndef SPOTIFY_VISE
void viceHookEntry() { runRadio(radioModule); }

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        radioModule = module;
        scriptRegister(module, viceHookEntry);
    }
    return TRUE;
}
#endif
