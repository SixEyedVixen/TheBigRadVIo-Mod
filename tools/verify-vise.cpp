#include <windows.h>
#include <cstring>
#include "../src/vise-sdk/vise.h"
#include "../src/radio-trial/RadioClaim.h"
#include "../src/spatial-radio/AudioSource.h"

namespace {
vise_tick_fn callback = nullptr;
unsigned registered = 0, unregistered = 0;
void* context = reinterpret_cast<void*>(1);
bool hostContext = true;

vise_status_t VISE_CALL registerTick(void* ctx, vise_tick_fn fn, void*, vise_handle_t* handle) {
    hostContext &= ctx == context;
    ++registered;
    callback = fn;
    handle->id = 17;
    return VISE_OK;
}
vise_status_t VISE_CALL unregisterTick(void* ctx, vise_handle_t handle) {
    hostContext &= ctx == context && handle.id == 17;
    ++unregistered;
    return VISE_OK;
}
vise_status_t VISE_CALL capability(void*, vise_str_view_t, int32_t* available) { *available = 0; return VISE_OK; }
vise_status_t VISE_CALL invoke(void*, uint64_t, vise_native_ctx_v1*) { return VISE_ERR_NOT_FOUND; }
vise_status_t VISE_CALL resolve(void*, vise_str_view_t, uint64_t*) { return VISE_ERR_NOT_FOUND; }
}

int main() {
    const AudioSource alternate{AudioSource::Mode::External, LR"(C:\Players\VLC\vlc.exe)"};
    const AudioSource ytm{AudioSource::Mode::YTMusicDesktop, {}};
    const AudioSource ytmRs{AudioSource::Mode::YTMRs, {}};
    if (!alternate.matches(LR"(c:\players\vlc\vlc.exe)") ||
        alternate.matches(LR"(C:\Downloads\vlc.exe)") ||
        alternate.matches(LR"(C:\Players\Discord.exe)") ||
        !ytm.matches(LR"(C:\Program Files\YTMDesktop\youtube-music-desktop-app.exe)") ||
        ytm.matches(LR"(C:\Program Files\Browser\chrome.exe)") ||
        std::wcscmp(ytm.processName(), L"youtube-music-desktop-app.exe") ||
        !ytmRs.matches(LR"(C:\Games\YTM RS\ytm-rs.exe)") ||
        !ytmRs.matches(LR"(C:\other\YTM-RS.EXE)") ||
        ytmRs.matches(LR"(C:\Games\YTM RS\youtube-music-desktop-app.exe)") ||
        ytm.matches(LR"(C:\Games\YTM RS\ytm-rs.exe)") ||
        std::wcscmp(ytmRs.processName(), L"ytm-rs.exe") ||
        !ytmRs.isDesktopSource() || !ytmRs.isYtmSource() ||
        AudioSource{}.matches(LR"(C:\Players\chrome.exe)")) return 12;
    wchar_t ini[MAX_PATH]{};
    GetTempPathW(ARRAYSIZE(ini), ini);
    std::wstring path = std::wstring(ini) + L"spotify-radio-source-" + std::to_wstring(GetCurrentProcessId()) + L".ini";
    DeleteFileW(path.c_str());
    auto loadedMode = [&](const wchar_t* value) {
        WritePrivateProfileStringW(L"Source", L"Mode", value, path.c_str());
        return AudioSource::load(path.c_str()).mode;
    };
    const bool modes = loadedMode(L"ytmrs") == AudioSource::Mode::YTMRs &&
        loadedMode(L"YTM-RS") == AudioSource::Mode::YTMRs &&
        loadedMode(L"ytmdesktop") == AudioSource::Mode::YTMusicDesktop &&
        loadedMode(L"app") == AudioSource::Mode::Spotify;
    DeleteFileW(path.c_str());
    if (!modes) return 13;
    const HANDLE first = claimRadioProcess();
    if (!first || claimRadioProcess()) return 10;
    CloseHandle(first);
    const HANDLE released = claimRadioProcess();
    if (!released) return 11;
    CloseHandle(released);

    HMODULE module = LoadLibraryW(L"mods\\SpotifyRadioVise.asi");
    if (!module) return 1;
    const auto load = reinterpret_cast<vise_plugin_entry_fn>(GetProcAddress(module, "vise_plugin_init"));
    const auto stop = reinterpret_cast<vise_plugin_shutdown_fn>(GetProcAddress(module, "vise_plugin_shutdown"));
    if (!load || !stop) return 2;
    vise_host_api_v1 host{};
    vise_plugin_info_v1 info{};
    if (load(&host, &info) != VISE_ERR_ABI_MISMATCH) return 3;
    host.size = sizeof host;
    host.abi_major = VISE_ABI_MAJOR;
    host.abi_minor = VISE_ABI_MINOR;
    if (load(&host, &info) != VISE_ERR_NOT_SUPPORTED) return 4;
    host.ctx = context;
    host.register_tick = registerTick;
    host.unregister_tick = unregisterTick;
    host.query_capability = capability;
    host.invoke_native = invoke;
    host.resolve_native_name = resolve;
    if (load(&host, &info) != VISE_OK || registered != 1 || !callback) return 5;
    if (load(&host, &info) != VISE_ERR_ALREADY_REGISTERED || registered != 1) return 6;
    if (info.name.len != 13 || std::memcmp(info.name.data, "Spotify Radio", 13)) return 7;
    callback(nullptr, 0.016);
    stop(&host);
    stop(&host);
    FreeLibrary(module);
    return unregistered == 1 && hostContext ? 0 : 8;
}
