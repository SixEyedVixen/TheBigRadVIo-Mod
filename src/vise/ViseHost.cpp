// SPDX-License-Identifier: GPL-3.0-or-later
// Fiber scheduling and native translation adapted from Yannam-Builds, PR #3 (9ee19eb).
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cstring>
#include "../vise-sdk/vise.h"

extern void runRadio(HMODULE module);
extern void requestRadioStop();

namespace {
constexpr DWORD imageTimestamp = 1794606036;
constexpr DWORD imageSize = 184995840;
const vise_host_api_v1* host = nullptr;
vise_handle_t tickHandle{};
HMODULE module = nullptr;
void* scriptFiber = nullptr;
void* callingFiber = nullptr;
DWORD tickThread = 0;
ULONGLONG wakeAt = 0;
bool finished = false;
bool stopping = false;
bool tickRegistered = false;
void* gameBase = nullptr;
uint64_t nativeHash = 0;
vise_native_ctx_v1 nativeContext{};
uint64_t result[VISE_NATIVE_MAX_RETURNS]{};

constexpr struct { uint64_t id; const char* name; } natives[] = {
    {0xAF1FE2180E9DF134ull, "AUDIO::GET_NUM_UNLOCKED_RADIO_STATIONS"},
    {0x3F95236C1750883Bull, "AUDIO::GET_PLAYER_RADIO_STATION_INDEX"},
    {0xFB9357464D7135EAull, "AUDIO::GET_RADIO_STATION_NAME"},
    {0xB5DEB19A5EAE58C6ull, "AUDIO::IS_RADIO_RETUNING"},
    {0x6471F11FF69D8A77ull, "PLAYER::PLAYER_PED_ID"},
    {0x124601077D955A79ull, "PED::IS_PED_SITTING_IN_ANY_VEHICLE"},
    {0x4C80A64DFE011982ull, "PED::IS_PED_ON_FOOT"},
    {0xE5D157829F6B52FEull, "PED::GET_VEHICLE_PED_IS_USING"},
    {0xD1F0E9882BD42914ull, "ENTITY::DOES_ENTITY_EXIST"},
    {0x6C660BB25792A0F9ull, "ENTITY::GET_ENTITY_COORDS"},
    {0x0045375EEF69681Dull, "AUDIO::DOES_PLAYER_VEH_HAVE_RADIO"},
    {0x0FE6A1905D353621ull, "AUDIO::_IS_ANY_SPEECH_OR_CONVERSATION_PLAYING"},
    {0xCE552407408387F8ull, "CAMERA::IS_CINEMATIC_CAM_RENDERING"},
    {0xBB4785FF35F169D8ull, "AUDIO::_CHANGE_ENTITY_RADIO_STATION"},
    {0x54A9D57ABE784094ull, "AUDIO::_GET_ENTITY_TUNED_RADIO_STATION"},
    {0x2D6C7D8A73506B74ull, "AUDIO::_GET_ENTITY_RADIO_IS_ON"},
    {0xC9BAE7E4AD0BA2FCull, "VEHICLE::GET_CLOSEST_VEHICLE"},
    {0x8F49AC9944BF22DDull, "VEHICLE::GET_PED_IN_VEHICLE_SEAT"},
};

bool matchesImage(const void* base) {
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    SIZE_T read = 0;
    return ReadProcessMemory(GetCurrentProcess(), base, &dos, sizeof dos, &read) && read == sizeof dos &&
        dos.e_magic == IMAGE_DOS_SIGNATURE && dos.e_lfanew >= sizeof dos && dos.e_lfanew <= 4096 &&
        ReadProcessMemory(GetCurrentProcess(), static_cast<const BYTE*>(base) + dos.e_lfanew, &nt, sizeof nt, &read) &&
        read == sizeof nt && nt.Signature == IMAGE_NT_SIGNATURE &&
        nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 && nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
        nt.FileHeader.TimeDateStamp == imageTimestamp && nt.OptionalHeader.SizeOfImage == imageSize;
}

void* findImage() {
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    auto address = reinterpret_cast<uintptr_t>(system.lpMinimumApplicationAddress);
    const auto end = reinterpret_cast<uintptr_t>(system.lpMaximumApplicationAddress);
    MEMORY_BASIC_INFORMATION region{};
    while (address < end && VirtualQuery(reinterpret_cast<void*>(address), &region, sizeof region) == sizeof region) {
        if (region.State == MEM_COMMIT && region.BaseAddress == region.AllocationBase &&
            !(region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) && matchesImage(region.BaseAddress)) return region.BaseAddress;
        const auto next = reinterpret_cast<uintptr_t>(region.BaseAddress) + region.RegionSize;
        if (next <= address) break;
        address = next;
    }
    return nullptr;
}

void CALLBACK fiberMain(void*) {
    runRadio(module);
    finished = true;
    SwitchToFiber(callingFiber);
}

void resumeScript() {
    const bool wasFiber = IsThreadAFiber() != FALSE;
    callingFiber = wasFiber ? GetCurrentFiber() : ConvertThreadToFiberEx(nullptr, FIBER_FLAG_FLOAT_SWITCH);
    if (!callingFiber) return;
    SwitchToFiber(scriptFiber);
    callingFiber = nullptr;
    if (!wasFiber) ConvertFiberToThread();
    if (finished) {
        DeleteFiber(scriptFiber);
        scriptFiber = nullptr;
    }
}

void VISE_CALL tick(void*, double) {
    if (finished || stopping || GetTickCount64() < wakeAt) return;
    const auto thread = GetCurrentThreadId();
    if (tickThread && thread != tickThread) return;
    if (!scriptFiber) {
        int32_t available = 0;
        if (host->query_capability(host->ctx, {"natives", 7}, &available) != VISE_OK || !available ||
            !(gameBase = findImage())) {
            wakeAt = GetTickCount64() + 3000;
            return;
        }
        scriptFiber = CreateFiberEx(0, 0, FIBER_FLAG_FLOAT_SWITCH, fiberMain, nullptr);
        if (!scriptFiber) { finished = true; return; }
        tickThread = thread;
    }
    resumeScript();
}
}

extern "C" {
void scriptWait(DWORD milliseconds) {
    wakeAt = GetTickCount64() + milliseconds;
    SwitchToFiber(callingFiber);
}

void nativeInit(uint64_t id) {
    nativeHash = id;
    nativeContext = {};
    nativeContext.size = sizeof nativeContext;
}
void nativePush64(uint64_t value) {
    if (nativeContext.arg_count < VISE_NATIVE_MAX_ARGS) nativeContext.args[nativeContext.arg_count++] = value;
}
uint64_t* nativeCall() {
    std::fill_n(result, VISE_NATIVE_MAX_RETURNS, 0);
    if (host && host->invoke_native(host->ctx, nativeHash, &nativeContext) == VISE_OK)
        std::copy_n(nativeContext.returns, (std::min)(nativeContext.return_count, VISE_NATIVE_MAX_RETURNS), result);
    return result;
}
BOOL nativeExists(uint64_t id) {
    for (const auto& native : natives) {
        if (native.id != id) continue;
        uint64_t mapped = 0;
        return host && host->resolve_native_name(host->ctx, {native.name, std::strlen(native.name)}, &mapped) == VISE_OK &&
            mapped == id;
    }
    return FALSE;
}
uint32_t getGameVersion() { return gameBase ? imageTimestamp : 0; }
void* getGameBase() { return gameBase; }
void logLine(const char* text) {
    if (host && host->log && text) host->log(host->ctx, VISE_LOG_INFO, {text, std::strlen(text)});
}
void showNotification(const char* text) { logLine(text); }
}

VISE_PLUGIN_ENTRY(const vise_host_api_v1* api, vise_plugin_info_v1* info) {
    if (!api || !info) return VISE_ERR_INVALID_ARG;
    if (api->size < sizeof *api || api->abi_major != VISE_ABI_MAJOR || api->abi_minor < VISE_ABI_MINOR)
        return VISE_ERR_ABI_MISMATCH;
    if (host || stopping) return VISE_ERR_ALREADY_REGISTERED;
    if (!api->register_tick || !api->unregister_tick || !api->query_capability ||
        !api->invoke_native || !api->resolve_native_name) return VISE_ERR_NOT_SUPPORTED;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&tick), &module)) return VISE_ERR_INTERNAL;
    *info = {sizeof *info, VISE_ABI_MAJOR, VISE_ABI_MINOR,
             {"TheBigRadVIo", 12}, {"2.2.2", 5}, {"SixEyedVixen / Alex Guale / Yannam-Builds", 41}};
    host = api;
    const auto status = host->register_tick(host->ctx, tick, nullptr, &tickHandle);
    tickRegistered = status == VISE_OK;
    if (!tickRegistered) host = nullptr;
    return status;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* api) {
    if (!host || api != host) return;
    stopping = true;
    if (tickRegistered) host->unregister_tick(host->ctx, tickHandle);
    requestRadioStop();
    if (scriptFiber && GetCurrentThreadId() == tickThread) resumeScript();
    // VISE can shut down on a different thread. Never resume game script on that thread.
    if (scriptFiber) { DeleteFiber(scriptFiber); scriptFiber = nullptr; }
    host = nullptr;
}
