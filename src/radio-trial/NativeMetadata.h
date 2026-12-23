#pragma once

#include <array>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace metadata_native {

// Experimental native-query backend. All offsets and call contracts below are
// guarded by byte checks against the currently loaded game image.
constexpr uintptr_t songQueryRva = 0x4C0BBD0;
constexpr uintptr_t artistQueryRva = 0x4C0BD00;
constexpr uintptr_t dictionaryLookupRva = 0x4FFE10;
constexpr uintptr_t songCallerRva = 0x4BF3A10;
constexpr uintptr_t artistCallerRva = 0x4BF39B0;
constexpr size_t imageSizeExpected = 0x0B06D000;
constexpr size_t redirectBytes = 5; // push rsi; sub rsp, imm8
constexpr size_t historySize = 8;

constexpr uint8_t songSignature[]{0x56,0x48,0x83,0xEC,0x50,0x48,0x8B,0x01,0x48,0x8B,0x49,0x08,0x48,0x89,0x44,0x24,0x28};
constexpr uint8_t artistSignature[]{0x56,0x48,0x83,0xEC,0x50,0x48,0x8B,0x01,0x48,0x8B,0x49,0x08,0x48,0x89,0x44,0x24,0x28};
constexpr uint8_t dictionarySignature[]{0x56,0x48,0x83,0xEC,0x20,0x89,0xC8,0xF7,0xD0,0xA9,0xFF,0xFF,0x3F,0x00};
constexpr uint8_t songCallerArguments[]{0x48,0x8B,0x06,0x48,0x8D,0x4C,0x24,0x20,0xC5,0xF8,0x10,0x00,0xC5,0xF8,0x29,0x01};
constexpr uint8_t artistCallerArguments[]{0x48,0x8B,0x06,0x48,0x8D,0x4C,0x24,0x20,0xC5,0xF8,0x10,0x00,0xC5,0xF8,0x29,0x01};
constexpr uint8_t callerReturn[]{0x48,0x8B,0x4E,0x08,0x48,0x98,0x48,0x89,0x01};

using SongQuery = uint32_t(__fastcall*)(const uint64_t* entity);
using DictionaryLookup = void*(__fastcall*)(uint32_t dictionary, uint32_t label);

struct TextObject {
    uint64_t vtable;
    volatile LONG64 text;
};
static_assert(sizeof(TextObject) == 16 && offsetof(TextObject, text) == 8);

struct LabelPair {
    TextObject titleObject{};
    TextObject artistObject{};
    alignas(8) char title[512]{};
    alignas(8) char artist[512]{};
    uint32_t titleLabel = 0;
    uint32_t artistLabel = 0;
    LONG sequence = 0;
    std::atomic<bool> ready{false};
};

struct InlineHook {
    uint8_t* target = nullptr;
    uint8_t* relay = nullptr;
    uint8_t* trampoline = nullptr;
    uint64_t originalWord = 0;
    uint64_t installedWord = 0;
    bool installed = false;
};

std::atomic<bool> requested{false};
std::atomic<bool> resolverInstalled{false};
std::atomic<bool> hooksReady{false};
std::atomic<bool> overrideEnabled{true};
std::atomic<bool> hookFailed{false};
std::atomic<bool> targetActive{false};
std::atomic<uint64_t> targetLo{0}, targetHi{0};
std::atomic<LONG> targetSequence{0};
volatile LONG g_textEncoding = 0;
std::atomic<ULONGLONG> lastNativeQuery{0};
std::atomic<LONG> queriedTitleSequence{0}, queriedArtistSequence{0};
std::atomic<LONG> resolvedTitleSequence{0}, resolvedArtistSequence{0};
std::atomic<void*> verifiedVtable{nullptr};
std::array<LabelPair, historySize> labels{};
std::atomic<LabelPair*> currentPair{nullptr};
std::atomic<uint32_t> nextRevision{1};
std::atomic_flag publishLock = ATOMIC_FLAG_INIT;
uintptr_t gameBase = 0;
size_t gameImageSize = 0;
std::atomic<DictionaryLookup> originalDictionary{nullptr};
std::atomic<SongQuery> originalSong{nullptr}, originalArtist{nullptr};
InlineHook dictionaryHook{}, songHook{}, artistHook{};

bool readMemory(uintptr_t address, void* output, size_t bytes) {
    SIZE_T received = 0;
    return address && output && bytes && ReadProcessMemory(GetCurrentProcess(),
        reinterpret_cast<const void*>(address), output, bytes, &received) && received == bytes;
}

template <size_t N>
bool matches(uintptr_t address, const uint8_t (&expected)[N]) {
    uint8_t actual[N]{};
    return readMemory(address, actual, N) && std::memcmp(actual, expected, N) == 0;
}

bool imageRange(uintptr_t address, size_t bytes) {
    return address >= gameBase && bytes <= gameImageSize && address - gameBase <= gameImageSize - bytes;
}

bool readableRange(uintptr_t address, size_t bytes, bool executable = false) {
    if (!address || !bytes) return false;
    MEMORY_BASIC_INFORMATION info{};
    if (!VirtualQuery(reinterpret_cast<const void*>(address), &info, sizeof(info)) ||
        info.State != MEM_COMMIT || (info.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
    if (executable && !(info.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) return false;
    return address + bytes >= address && address + bytes <= reinterpret_cast<uintptr_t>(info.BaseAddress) + info.RegionSize;
}

uint32_t labelHash(const char* text) {
    uint32_t hash = 0;
    for (; *text; ++text) {
        uint8_t value = static_cast<uint8_t>(*text);
        if (value >= 'A' && value <= 'Z') value = static_cast<uint8_t>(value + ('a' - 'A'));
        hash += value;
        hash += hash << 10;
        hash ^= hash >> 6;
    }
    hash += hash << 3;
    hash ^= hash >> 11;
    hash += hash << 15;
    return hash;
}

bool relativeCallTargets(uintptr_t callAddress, uintptr_t wanted) {
    uint8_t op[5]{};
    if (!readMemory(callAddress, op, sizeof(op)) || op[0] != 0xE8) return false;
    int32_t displacement = 0;
    std::memcpy(&displacement, op + 1, sizeof(displacement));
    return static_cast<uintptr_t>(static_cast<intptr_t>(callAddress + 5) + displacement) == wanted;
}

bool validateImage(uintptr_t base) {
    IMAGE_DOS_HEADER dos{};
    if (!readMemory(base, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0) return false;
    IMAGE_NT_HEADERS64 nt{};
    if (!readMemory(base + static_cast<uintptr_t>(dos.e_lfanew), &nt, sizeof(nt)) ||
        nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt.OptionalHeader.ImageBase != 0x140000000ull || nt.OptionalHeader.SizeOfImage != imageSizeExpected) return false;
    gameImageSize = nt.OptionalHeader.SizeOfImage;
    return true;
}

bool validateStaticAbi(uintptr_t base) {
    gameBase = base;
    if (!validateImage(base) ||
        !matches(base + songQueryRva, songSignature) ||
        !matches(base + artistQueryRva, artistSignature) ||
        !matches(base + dictionaryLookupRva, dictionarySignature)) return false;

    // These call sites copy the 16-byte entity handle to stack, pass its address
    // in RCX, then sign-extend EAX into the native's 64-bit return cell.
    constexpr uintptr_t songCall = songCallerRva + 0x2E;
    constexpr uintptr_t artistCall = artistCallerRva + 0x2E;
    if (!matches(base + songCall - sizeof(songCallerArguments), songCallerArguments) ||
        !relativeCallTargets(base + songCall, base + songQueryRva) ||
        !matches(base + songCall + 5, callerReturn) ||
        !matches(base + artistCall - sizeof(artistCallerArguments), artistCallerArguments) ||
        !relativeCallTargets(base + artistCall, base + artistQueryRva) ||
        !matches(base + artistCall + 5, callerReturn)) return false;
    return (base + songQueryRva) % 8 == 0 && (base + artistQueryRva) % 8 == 0 &&
           (base + dictionaryLookupRva) % 8 == 0;
}

uint8_t* allocateNear(uint8_t* address) {
    const auto kernel = GetModuleHandleW(L"KernelBase.dll");
    if (!kernel) return nullptr;
    using Allocate2 = PVOID(WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
    const auto allocate = reinterpret_cast<Allocate2>(GetProcAddress(kernel, "VirtualAlloc2"));
    if (!allocate) return nullptr;
    MEM_ADDRESS_REQUIREMENTS range{};
    range.LowestStartingAddress = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(address) - 0x70000000ull);
    range.HighestEndingAddress = reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(address) + 0x70000000ull);
    MEM_EXTENDED_PARAMETER parameter{};
    parameter.Type = MemExtendedParameterAddressRequirements;
    parameter.Pointer = &range;
    return static_cast<uint8_t*>(allocate(GetCurrentProcess(), nullptr, 4096,
        MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, &parameter, 1));
}

void absoluteJump(uint8_t* at, uintptr_t destination) {
    constexpr uint8_t op[]{0xFF,0x25,0,0,0,0};
    std::memcpy(at, op, sizeof(op));
    const uint64_t address = destination;
    std::memcpy(at + sizeof(op), &address, sizeof(address));
}

bool installHook(InlineHook& hook, uint8_t* target, const uint8_t* expected, size_t expectedBytes, void* detour) {
    if (hook.installed || !target || !expected || expectedBytes < redirectBytes ||
        reinterpret_cast<uintptr_t>(target) % alignof(LONG64)) return false;
    uint8_t signature[32]{}, before[8]{};
    if (expectedBytes > sizeof(signature) || !readMemory(reinterpret_cast<uintptr_t>(target), signature, expectedBytes) ||
        std::memcmp(signature, expected, expectedBytes) != 0) return false;
    std::memcpy(before, signature, sizeof(before));

    uint8_t* relay = allocateNear(target);
    if (!relay) return false;
    uint8_t* trampoline = relay + 64;
    absoluteJump(relay, reinterpret_cast<uintptr_t>(detour));
    std::memcpy(trampoline, before, redirectBytes);
    absoluteJump(trampoline + redirectBytes, reinterpret_cast<uintptr_t>(target + redirectBytes));
    DWORD protection = 0;
    if (!VirtualProtect(relay, 4096, PAGE_EXECUTE_READ, &protection) ||
        !FlushInstructionCache(GetCurrentProcess(), relay, 4096)) {
        VirtualFree(relay, 0, MEM_RELEASE);
        return false;
    }

    uint64_t original = 0;
    std::memcpy(&original, before, sizeof(original));
    const auto distance = reinterpret_cast<intptr_t>(relay) - reinterpret_cast<intptr_t>(target + 5);
    if (distance < INT32_MIN || distance > INT32_MAX) {
        VirtualFree(relay, 0, MEM_RELEASE);
        return false;
    }
    const int32_t rel = static_cast<int32_t>(distance);
    uint8_t replacement[8]{};
    replacement[0] = 0xE9;
    std::memcpy(replacement + 1, &rel, sizeof(rel));
    std::memcpy(replacement + 5, before + 5, 3);
    uint64_t patch = 0;
    std::memcpy(&patch, replacement, sizeof(patch));

    DWORD targetProtection = 0;
    if (!VirtualProtect(target, sizeof(patch), PAGE_EXECUTE_READWRITE, &targetProtection)) {
        VirtualFree(relay, 0, MEM_RELEASE);
        return false;
    }
    // Publish the trampoline before making the detour reachable. The game can
    // call the patched resolver on another thread immediately after the CAS.
    hook = {target, relay, trampoline, original, patch, false};
    if (&hook == &dictionaryHook) originalDictionary.store(reinterpret_cast<DictionaryLookup>(trampoline), std::memory_order_release);
    if (&hook == &songHook) originalSong.store(reinterpret_cast<SongQuery>(trampoline), std::memory_order_release);
    if (&hook == &artistHook) originalArtist.store(reinterpret_cast<SongQuery>(trampoline), std::memory_order_release);
    const auto observed = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(target),
        static_cast<LONG64>(patch), static_cast<LONG64>(original));
    DWORD ignored = 0;
    VirtualProtect(target, sizeof(patch), targetProtection, &ignored);
    if (static_cast<uint64_t>(observed) != original) {
        hook = {};
        if (&hook == &dictionaryHook) originalDictionary.store(nullptr, std::memory_order_release);
        VirtualFree(relay, 0, MEM_RELEASE);
        return false;
    }
    FlushInstructionCache(GetCurrentProcess(), target, sizeof(patch));
    hook.installed = true;
    return true;
}

bool restoreHook(InlineHook& hook) {
    if (!hook.installed) return true;
    DWORD protection = 0;
    if (!VirtualProtect(hook.target, sizeof(uint64_t), PAGE_EXECUTE_READWRITE, &protection)) return false;
    const auto patch = InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(hook.target),
        static_cast<LONG64>(hook.originalWord), static_cast<LONG64>(hook.installedWord));
    DWORD ignored = 0;
    VirtualProtect(hook.target, sizeof(uint64_t), protection, &ignored);
    if (static_cast<uint64_t>(patch) != hook.installedWord) return false;
    FlushInstructionCache(GetCurrentProcess(), hook.target, sizeof(uint64_t));
    hook.installed = false;
    return true;
}

bool validateTextObject(void* value, uint64_t& vtableOut, int& encodingOut) {
    const auto object = reinterpret_cast<uintptr_t>(value);
    uint64_t vtable = 0, text = 0, getter = 0;
    if (!readableRange(object, sizeof(TextObject)) || !readMemory(object, &vtable, sizeof(vtable)) ||
        !readMemory(object + 8, &text, sizeof(text)) || !imageRange(vtable, 16) ||
        !readMemory(vtable + 8, &getter, sizeof(getter)) || !imageRange(getter, 1) ||
        !readableRange(static_cast<uintptr_t>(text), 4)) return false;
    MEMORY_BASIC_INFORMATION getterPage{};
    if (!VirtualQuery(reinterpret_cast<const void*>(getter), &getterPage, sizeof(getterPage)) ||
        !(getterPage.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY))) return false;

    MEMORY_BASIC_INFORMATION textPage{};
    if (!VirtualQuery(reinterpret_cast<const void*>(text), &textPage, sizeof(textPage)) ||
        textPage.State != MEM_COMMIT || (textPage.Protect & (PAGE_GUARD | PAGE_NOACCESS))) return false;
    const auto available = reinterpret_cast<uintptr_t>(textPage.BaseAddress) + textPage.RegionSize - static_cast<uintptr_t>(text);
    const size_t amount = (std::min)(static_cast<size_t>(available), size_t{512});
    if (amount < 4) return false;
    uint8_t sample[512]{};
    SIZE_T got = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(text), sample, amount, &got) || got != amount) return false;

    size_t utf8Length = 0;
    while (utf8Length < amount && sample[utf8Length]) ++utf8Length;
    if (utf8Length > 1 && utf8Length < amount &&
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, reinterpret_cast<const char*>(sample),
                            static_cast<int>(utf8Length), nullptr, 0) > 0) {
        encodingOut = 1;
        vtableOut = vtable;
        return true;
    }
    size_t utf16Length = 0;
    while (utf16Length + 1 < amount && sample[utf16Length] != 0 && sample[utf16Length + 1] == 0)
        utf16Length += 2;
    if (utf16Length >= 2 && utf16Length + 1 < amount && sample[utf16Length] == 0 && sample[utf16Length + 1] == 0) {
        encodingOut = 2;
        vtableOut = vtable;
        return true;
    }
    return false;
}

bool encodeText(char* output, const char* input, int encoding) {
    std::memset(output, 0, 512);
    if (!input || !*input) return true;
    if (encoding == 1) {
        const size_t bytes = std::strlen(input);
        if (bytes >= 512) return false;
        std::memcpy(output, input, bytes);
        return true;
    }
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, input, -1,
        reinterpret_cast<wchar_t*>(output), 256) > 0;
}

uint32_t makeLabel(uint32_t revision, char kind) {
    char spelling[48]{};
    std::snprintf(spelling, sizeof(spelling), "SPR2META%08X%c", revision, kind);
    return labelHash(spelling);
}

void publishLatest() {
    const auto* bridge = metadata_preview::desktop.load(std::memory_order_acquire);
    if (!bridge || InterlockedCompareExchange(const_cast<volatile LONG*>(&bridge->selected), 0, 0) != 1 ||
        InterlockedCompareExchange(const_cast<volatile LONG*>(&bridge->pauseStatus), 0, 0) == 2) return;
    thread_local MetadataRefresh refresh;
    const auto* track = refresh.latest(bridge);
    if (!track || (!track->title[0] && !track->artist[0])) return;
    const auto* current = currentPair.load(std::memory_order_acquire);
    if (current && current->sequence == track->sequence) return;
    if (publishLock.test_and_set(std::memory_order_acquire)) return;
    current = currentPair.load(std::memory_order_acquire);
    if (current && current->sequence == track->sequence) {
        publishLock.clear(std::memory_order_release);
        return;
    }
    const uint32_t revision = nextRevision.fetch_add(1, std::memory_order_relaxed);
    LabelPair& slot = labels[revision % historySize];
    slot.ready.store(false, std::memory_order_relaxed);
    const int encoding = static_cast<int>(InterlockedCompareExchange(&g_textEncoding, 0, 0));
    const uint64_t vtable = reinterpret_cast<uintptr_t>(verifiedVtable.load(std::memory_order_acquire));
    if (!vtable || !encodeText(slot.title, track->title, encoding) || !encodeText(slot.artist, track->artist, encoding)) {
        publishLock.clear(std::memory_order_release);
        return;
    }
    slot.titleObject.vtable = vtable;
    slot.artistObject.vtable = vtable;
    InterlockedExchange64(&slot.titleObject.text, static_cast<LONG64>(reinterpret_cast<uintptr_t>(slot.title)));
    InterlockedExchange64(&slot.artistObject.text, static_cast<LONG64>(reinterpret_cast<uintptr_t>(slot.artist)));
    slot.sequence = track->sequence;
    slot.titleLabel = track->title[0] ? makeLabel(revision, 'T') : 0;
    slot.artistLabel = track->artist[0] ? makeLabel(revision, 'A') : 0;
    slot.ready.store(true, std::memory_order_release);
    currentPair.store(&slot, std::memory_order_release);
    publishLock.clear(std::memory_order_release);
}

bool sameEntity(const uint64_t* entity) {
    if (!entity || !targetActive.load(std::memory_order_acquire)) return false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        const LONG before = targetSequence.load(std::memory_order_acquire);
        if (before & 1) continue;
        const uint64_t lo = targetLo.load(std::memory_order_relaxed);
        const uint64_t hi = targetHi.load(std::memory_order_relaxed);
        const LONG after = targetSequence.load(std::memory_order_acquire);
        if (before == after && !(after & 1)) return entity[0] == lo && entity[1] == hi;
    }
    return false;
}

uint32_t query(bool artist, const uint64_t* entity) {
    const SongQuery original = (artist ? originalArtist : originalSong).load(std::memory_order_acquire);
    if (!original || !entity) return 0;
    const uint32_t gameLabel = original(entity);
    if (!hooksReady.load(std::memory_order_acquire) || !overrideEnabled.load(std::memory_order_acquire) ||
        !sameEntity(entity)) return gameLabel;
    lastNativeQuery.store(GetTickCount64(), std::memory_order_release);
    auto* bridge = metadata_preview::desktop.load(std::memory_order_acquire);
    if (!bridge || InterlockedCompareExchange(const_cast<volatile LONG*>(&bridge->selected), 0, 0) != 1) return gameLabel;
    publishLatest();
    thread_local const uint64_t* pinnedEntity = nullptr;
    thread_local LabelPair* pinnedPair = nullptr;
    thread_local ULONGLONG pinUntil = 0;
    const auto now = GetTickCount64();
    LabelPair* pair = nullptr;
    if (pinnedEntity == entity && now <= pinUntil && pinnedPair && pinnedPair->ready.load(std::memory_order_acquire)) {
        pair = pinnedPair;
    } else {
        pair = currentPair.load(std::memory_order_acquire);
        if (pair && pair->ready.load(std::memory_order_acquire)) {
            pinnedEntity = entity;
            pinnedPair = pair;
            pinUntil = now + 20;
        }
    }
    if (!pair) return gameLabel;
    const uint32_t ownLabel = artist ? pair->artistLabel : pair->titleLabel;
    if (ownLabel) (artist ? queriedArtistSequence : queriedTitleSequence).store(pair->sequence, std::memory_order_release);
    return ownLabel ? ownLabel : gameLabel;
}

uint32_t __fastcall songDetour(const uint64_t* entity) { return query(false, entity); }
uint32_t __fastcall artistDetour(const uint64_t* entity) { return query(true, entity); }

void* __fastcall dictionaryDetour(uint32_t dictionary, uint32_t label) {
    const auto original = originalDictionary.load(std::memory_order_acquire);
    if (!original) return nullptr;
    if (label && overrideEnabled.load(std::memory_order_acquire)) {
        for (auto& pair : labels) {
            if (!pair.ready.load(std::memory_order_acquire)) continue;
            if (label == pair.titleLabel) {
                resolvedTitleSequence.store(pair.sequence, std::memory_order_release);
                return &pair.titleObject;
            }
            if (label == pair.artistLabel) {
                resolvedArtistSequence.store(pair.sequence, std::memory_order_release);
                return &pair.artistObject;
            }
        }
    }
    void* result = original(dictionary, label);
    if (result && !verifiedVtable.load(std::memory_order_acquire)) {
        uint64_t vtable = 0;
        int encoding = 0;
        if (validateTextObject(result, vtable, encoding)) {
            void* empty = nullptr;
            if (verifiedVtable.compare_exchange_strong(empty, reinterpret_cast<void*>(vtable), std::memory_order_release)) {
                InterlockedExchange(&g_textEncoding, encoding);
                char message[160]{};
                std::snprintf(message, sizeof(message), "[SpotifyMetadataNative] Runtime text object validated (encoding=%s).",
                    encoding == 1 ? "UTF-8" : "UTF-16");
                logLine(message);
            }
        }
    }
    return result;
}

bool ready() { return hooksReady.load(std::memory_order_acquire); }

bool start(uintptr_t base) {
    if (resolverInstalled.load(std::memory_order_acquire)) return true;
    if (!validateStaticAbi(base)) {
        logLine("[SpotifyMetadataNative] Executable signature or native ABI validation failed; native mode is disabled.");
        return false;
    }
    if (!installHook(dictionaryHook, reinterpret_cast<uint8_t*>(base + dictionaryLookupRva),
                     dictionarySignature, sizeof(dictionarySignature), reinterpret_cast<void*>(&dictionaryDetour))) {
        logLine("[SpotifyMetadataNative] Could not install the verified text resolver hook.");
        return false;
    }
    resolverInstalled.store(true, std::memory_order_release);
    logLine("[SpotifyMetadataNative] Text resolver armed; waiting for a runtime-validated game text object.");
    return true;
}

bool tick() {
    if (hookFailed.load(std::memory_order_acquire)) return false;
    if (!resolverInstalled.load(std::memory_order_acquire) || hooksReady.load(std::memory_order_acquire) ||
        !verifiedVtable.load(std::memory_order_acquire)) return hooksReady.load(std::memory_order_acquire);
    if (!installHook(songHook, reinterpret_cast<uint8_t*>(gameBase + songQueryRva), songSignature,
                     sizeof(songSignature), reinterpret_cast<void*>(&songDetour))) {
        hookFailed.store(true, std::memory_order_release);
        logLine("[SpotifyMetadataNative] Song query hook failed validation; native mode remains disabled.");
        return false;
    }
    if (!installHook(artistHook, reinterpret_cast<uint8_t*>(gameBase + artistQueryRva), artistSignature,
                     sizeof(artistSignature), reinterpret_cast<void*>(&artistDetour))) {
        restoreHook(songHook);
        hookFailed.store(true, std::memory_order_release);
        logLine("[SpotifyMetadataNative] Artist query hook failed; both query hooks were rolled back.");
        return false;
    }
    hooksReady.store(true, std::memory_order_release);
    logLine("[SpotifyMetadataNative] Native title and artist queries are active for the selected TheBigRadVIo vehicle.");
    return true;
}

void setTargetEntity(uint64_t lo, uint64_t hi) {
    if (!overrideEnabled.load(std::memory_order_acquire)) {
        targetActive.store(false, std::memory_order_release);
        return;
    }
    targetSequence.fetch_add(1, std::memory_order_acq_rel);
    targetLo.store(lo, std::memory_order_relaxed);
    targetHi.store(hi, std::memory_order_relaxed);
    targetSequence.fetch_add(1, std::memory_order_release);
    targetActive.store((lo | hi) != 0, std::memory_order_release);
}

void disableOverride() {
    overrideEnabled.store(false, std::memory_order_release);
    targetActive.store(false, std::memory_order_release);
}

bool selectorRecent(ULONGLONG now, ULONGLONG lifetime) {
    const auto sample = lastNativeQuery.load(std::memory_order_acquire);
    return sample && sample <= now && now - sample <= lifetime;
}

bool pairResolvedFor(LONG sequence) {
    const auto* pair = currentPair.load(std::memory_order_acquire);
    if (!sequence || !pair || !pair->ready.load(std::memory_order_acquire) || pair->sequence != sequence) return false;
    const bool title = !pair->titleLabel ||
        (queriedTitleSequence.load(std::memory_order_acquire) == sequence &&
         resolvedTitleSequence.load(std::memory_order_acquire) == sequence);
    const bool artist = !pair->artistLabel ||
        (queriedArtistSequence.load(std::memory_order_acquire) == sequence &&
         resolvedArtistSequence.load(std::memory_order_acquire) == sequence);
    return title && artist;
}

} // namespace metadata_native
