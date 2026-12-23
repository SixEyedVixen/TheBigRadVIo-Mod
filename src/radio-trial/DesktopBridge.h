#include <string>
#include "MetadataRefresh.h"

HMODULE radioModule;

DesktopBridge* startDesktop() {
    wchar_t path[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(radioModule, path, MAX_PATH);
    if (!length || length >= MAX_PATH) return nullptr;
    const std::wstring modulePath(path, length);
    const auto slash = modulePath.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return nullptr;
    const auto folder = modulePath.substr(0, slash);
    const auto pid = std::to_wstring(GetCurrentProcessId());
    const auto name = L"Local\\TheBigRadVIo-Desktop-" + pid;
    HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                        sizeof(DesktopBridge), name.c_str());
    if (!mapping) return nullptr;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mapping);
        return nullptr;
    }

    auto* bridge = static_cast<DesktopBridge*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0,
                                                              sizeof(DesktopBridge)));
    if (!bridge) {
        CloseHandle(mapping);
        return nullptr;
    }

    const auto executable = folder + L"\\TheBigRadVIoMetadata.exe";
    auto command = L"\"" + executable + L"\" " + pid;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    bridge->magic = 0x53505231;
    if (CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                       nullptr, folder.c_str(), &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        // The native station and shared state both live until the game exits.
        return bridge;
    }

    char message[92]{};
    std::snprintf(message, sizeof(message), "[RadioTrial] Spotify helper start failed: Windows %lu.",
                  GetLastError());
    logLine(message);
    UnmapViewOfFile(bridge);
    CloseHandle(mapping);
    return nullptr;
}

struct NotificationSettings {
    bool station;
    bool track;
    bool multimedia;

    static NotificationSettings load() {
        const auto directory = moduleDirectory(radioModule);
        if (directory.empty()) return {};
        const auto file = directory + L"TheBigRadVIo.ini";
        const auto read = [&](const wchar_t* key, int fallback) {
            return GetPrivateProfileIntW(L"UI", key, fallback, file.c_str()) == 1;
        };
        const bool legacy = read(L"ShowInGameNotifications", 0);
        const bool card = GetPrivateProfileIntW(L"Card", L"Enabled", 0, file.c_str()) == 1;
        wchar_t mode[32]{};
        GetPrivateProfileStringW(L"Source", L"Mode", L"app", mode, ARRAYSIZE(mode), file.c_str());
        const bool ytmDesktop = !_wcsicmp(mode, L"ytmdesktop") || !_wcsicmp(mode, L"youtube-music-desktop");
        const bool ytmRs = !_wcsicmp(mode, L"ytmrs") || !_wcsicmp(mode, L"ytm-rs");
        const bool ytmPopups = (ytmDesktop && GetPrivateProfileIntW(L"YTMDesktop", L"Popups", 0, file.c_str()) == 1) ||
            (ytmRs && GetPrivateProfileIntW(L"YTMRs", L"Popups", 0, file.c_str()) == 1);
        const bool track = !card && (ytmPopups || read(L"TrackNotifications", legacy));
        return {read(L"StationNotifications", legacy), track, read(L"MediaNotices", 0)};
    }
};

void showNowPlaying(const DesktopBridge& bridge, LONG& previous) {
    const LONG sequence = bridge.sequence;
    if (!sequence || (sequence & 1) || sequence == previous) return;
    MemoryBarrier();
    const auto titleSize = bridge.titleSize, artistSize = bridge.artistSize;
    if (titleSize >= textCapacity || artistSize >= textCapacity) return;
    char title[textCapacity]{}, artist[textCapacity]{};
    std::memcpy(title, bridge.title, titleSize);
    std::memcpy(artist, bridge.artist, artistSize);
    MemoryBarrier();
    if (bridge.sequence != sequence) return;
    previous = sequence;
    if (!titleSize) return;

    char notice[420]{};
    std::snprintf(notice, sizeof(notice), "TheBigRadVIo | %s%s%s",
                  title, artistSize ? " - " : "", artist);
    showNotification(notice);
}
