#pragma once
#include <windows.h>
#include <string>

struct AudioSource {
    enum class Mode { Spotify, Folder, External, YTMusicDesktop, YTMRs, Disabled };
    Mode mode = Mode::Spotify;
    std::wstring executable;

    static AudioSource load(const wchar_t* ini) {
        wchar_t mode[32]{};
        GetPrivateProfileStringW(L"Source", L"Mode", L"app", mode, ARRAYSIZE(mode), ini);
        if (!_wcsicmp(mode, L"app") || !_wcsicmp(mode, L"spotify")) return {};
        if (!_wcsicmp(mode, L"folder") || !_wcsicmp(mode, L"local")) return {Mode::Folder, {}};
        if (!_wcsicmp(mode, L"ytmdesktop") || !_wcsicmp(mode, L"youtube-music-desktop"))
            return {Mode::YTMusicDesktop, {}};
        if (!_wcsicmp(mode, L"ytmrs") || !_wcsicmp(mode, L"ytm-rs"))
            return {Mode::YTMRs, {}};
        if (_wcsicmp(mode, L"external")) return {Mode::Disabled, {}};
        wchar_t path[32768]{};
        const DWORD size = GetPrivateProfileStringW(L"Source", L"ExecutablePath", L"", path, ARRAYSIZE(path), ini);
        if (size < 4 || size >= ARRAYSIZE(path) - 1 || path[1] != L':' || path[2] != L'\\')
            return {Mode::Disabled, {}};
        const auto* separator = wcsrchr(path, L'\\');
        const auto* name = separator ? separator + 1 : path;
        const DWORD attributes = GetFileAttributesW(path);
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) return {Mode::Disabled, {}};
        for (const auto* allowed : {L"vlc.exe", L"AppleMusic.exe", L"TIDAL.exe", L"Deezer.exe"}) {
            if (!_wcsicmp(name, allowed))
                return {Mode::External, path};
        }
        return {Mode::Disabled, {}};
    }

    bool matches(const wchar_t* image) const {
        if (mode == Mode::External) return !_wcsicmp(image, executable.c_str());
        if (mode == Mode::YTMusicDesktop) {
            const auto* slash = wcsrchr(image, L'\\');
            return slash && !_wcsicmp(slash + 1, L"youtube-music-desktop-app.exe");
        }
        if (mode == Mode::YTMRs) {
            const auto* slash = wcsrchr(image, L'\\');
            return slash && !_wcsicmp(slash + 1, L"ytm-rs.exe");
        }
        if (mode != Mode::Spotify) return false;
        const auto* slash = wcsrchr(image, L'\\');
        return slash && !_wcsicmp(slash + 1, L"Spotify.exe");
    }

    const wchar_t* processName() const {
        if (mode == Mode::YTMusicDesktop) return L"youtube-music-desktop-app.exe";
        if (mode == Mode::YTMRs) return L"ytm-rs.exe";
        return L"Spotify.exe";
    }

    bool isDesktopSource() const {
        return mode == Mode::Spotify || mode == Mode::YTMusicDesktop || mode == Mode::YTMRs || mode == Mode::External;
    }

    bool isYtmSource() const { return mode == Mode::YTMusicDesktop || mode == Mode::YTMRs; }
};
