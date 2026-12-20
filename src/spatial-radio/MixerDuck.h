// SPDX-License-Identifier: GPL-3.0-or-later
// MixerDuck.h  --  silences the selected desktop player in the Windows Volume Mixer instead of a separate output.
//
// Process loopback records a player after its mixer level, so a muted player would also be silent in the radio.
// The player's mixer level is lowered to a tiny level instead (0.1 % by default, about -60 dB) and the capture is
// taken in 32-bit float and raised by the same amount, which keeps full quality. The original level is restored
// when the source changes or the helper exits, unless the user changed it meanwhile. A journal next to
// SpotifyRadio.ini restores levels left lowered by a crash: Windows remembers per-app levels across restarts.
#pragma once
#include <windows.h>
#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <wrl.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include "AudioSource.h"

class MixerDuck {
public:
    MixerDuck(const wchar_t* ini, const AudioSource& source, float level)
        : source_(source), level_(std::clamp(level, 0.0001f, 0.05f)) {
        journal_ = ini;
        const auto slash = journal_.find_last_of(L"\\/");
        journal_.resize(slash == std::wstring::npos ? 0 : slash + 1);
        journal_ += L"SpotifyMixerRecovery.ini";
    }
    ~MixerDuck() { restore(); }
    MixerDuck(const MixerDuck&) = delete;
    MixerDuck& operator=(const MixerDuck&) = delete;

    float level() const { return level_; }

    // Restores levels a previous helper left lowered (crash or power loss). Call once before apply().
    void recover(IMMDeviceEnumerator& devices) {
        const UINT count = GetPrivateProfileIntW(L"Lowered", L"Count", 0, journal_.c_str());
        if (!count) return;
        std::vector<Held> pending;
        for (UINT i = 0; i < count && i < 64; ++i) {
            wchar_t key[32]{}, id[1024]{}, value[32]{};
            swprintf_s(key, L"Session%u", i);
            GetPrivateProfileStringW(L"Lowered", key, L"", id, ARRAYSIZE(id), journal_.c_str());
            swprintf_s(key, L"Level%u", i);
            GetPrivateProfileStringW(L"Lowered", key, L"", value, ARRAYSIZE(value), journal_.c_str());
            const float original = static_cast<float>(_wtof(value));
            if (*id && original > 0 && original <= 1) pending.push_back({id, original, 0});
        }
        unsigned restored = 0;
        forEachSession(devices, [&](IAudioSessionControl2& control, ISimpleAudioVolume& volume, DWORD) {
            const auto id = sessionId(control);
            for (const auto& held : pending) {
                float current = 0;
                if (held.id == id && SUCCEEDED(volume.GetMasterVolume(&current)) && current <= kRecoveryCeiling &&
                    SUCCEEDED(volume.SetMasterVolume(held.original, nullptr))) ++restored;
            }
        });
        std::printf("[mixer] Restored %u player level(s) left lowered by an earlier session.\n", restored);
        DeleteFileW(journal_.c_str());
    }

    // Lowers every session of the selected player. Returns the level the capture must undo (1 = nothing lowered),
    // taken from the player's active session.
    float apply(IMMDeviceEnumerator& devices, DWORD activeProcess) {
        float compensate = 1.0f;
        bool changed = false;
        forEachSession(devices, [&](IAudioSessionControl2& control, ISimpleAudioVolume& volume, DWORD pid) {
            if (!matches(pid)) return;
            const auto id = sessionId(control);
            if (id.empty()) return;
            float current = 1;
            if (FAILED(volume.GetMasterVolume(&current))) return;
            auto held = std::find_if(held_.begin(), held_.end(), [&](const Held& h) { return h.id == id; });
            if (held == held_.end()) {
                if (current > level_ * 1.5f) {
                    held_.push_back({id, current, pid});
                    changed = true;
                    if (!saveJournal() || FAILED(volume.SetMasterVolume(level_, nullptr))) {
                        held_.pop_back();
                        return;
                    }
                    std::printf("[mixer] Lowered the player's mixer level from %.0f%% to %.2f%%.\n", current * 100, level_ * 100);
                    current = level_;
                }
            } else if (std::fabs(current - level_) > level_ * 0.5f && !held->released) {
                // The user moved the slider: leave it, and undo exactly what is set now.
                held->released = true;
                std::printf("[mixer] Player level changed by the user to %.0f%%; it will be left there.\n", current * 100);
            }
            if (pid == activeProcess && current > 0) compensate = (std::min)(compensate, current);
        });
        if (changed) saveJournal();
        return compensate > 0 ? 1.0f / compensate : 1.0f;
    }

    void restore() {
        if (held_.empty()) return;
        Microsoft::WRL::ComPtr<IMMDeviceEnumerator> devices;
        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices)))) return;
        unsigned restored = 0;
        forEachSession(*devices.Get(), [&](IAudioSessionControl2& control, ISimpleAudioVolume& volume, DWORD) {
            const auto id = sessionId(control);
            for (const auto& held : held_) {
                float current = 0;
                if (held.id != id || held.released || FAILED(volume.GetMasterVolume(&current))) continue;
                if (std::fabs(current - level_) <= level_ * 0.5f && SUCCEEDED(volume.SetMasterVolume(held.original, nullptr)))
                    ++restored;
            }
        });
        std::printf("[mixer] Restored %u player level(s).\n", restored);
        held_.clear();
        DeleteFileW(journal_.c_str());
    }

private:
    static constexpr float kRecoveryCeiling = 0.05f;
    struct Held {
        std::wstring id;
        float original;
        DWORD pid;
        bool released = false;
    };

    bool matches(DWORD pid) const {
        if (!pid) return false;
        wchar_t path[MAX_PATH]{};
        DWORD size = MAX_PATH;
        const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) return false;
        const BOOL found = QueryFullProcessImageNameW(process, 0, path, &size);
        CloseHandle(process);
        return found && source_.matches(path);
    }

    static std::wstring sessionId(IAudioSessionControl2& control) {
        LPWSTR id = nullptr;
        if (FAILED(control.GetSessionIdentifier(&id)) || !id) return {};
        std::wstring result(id);
        CoTaskMemFree(id);
        return result;
    }

    template <class Visit>
    static void forEachSession(IMMDeviceEnumerator& devices, Visit visit) {
        Microsoft::WRL::ComPtr<IMMDeviceCollection> collection;
        UINT count = 0;
        if (FAILED(devices.EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &collection)) || FAILED(collection->GetCount(&count)))
            return;
        for (UINT i = 0; i < count; ++i) {
            Microsoft::WRL::ComPtr<IMMDevice> device;
            Microsoft::WRL::ComPtr<IAudioSessionManager2> manager;
            Microsoft::WRL::ComPtr<IAudioSessionEnumerator> sessions;
            int total = 0;
            if (FAILED(collection->Item(i, &device)) ||
                FAILED(device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_INPROC_SERVER, nullptr,
                                        reinterpret_cast<void**>(manager.GetAddressOf()))) ||
                FAILED(manager->GetSessionEnumerator(&sessions)) || FAILED(sessions->GetCount(&total))) continue;
            for (int s = 0; s < total; ++s) {
                Microsoft::WRL::ComPtr<IAudioSessionControl> session;
                Microsoft::WRL::ComPtr<IAudioSessionControl2> control;
                Microsoft::WRL::ComPtr<ISimpleAudioVolume> volume;
                DWORD pid = 0;
                if (FAILED(sessions->GetSession(s, &session)) || FAILED(session.As(&control)) ||
                    FAILED(session.As(&volume)) || FAILED(control->GetProcessId(&pid))) continue;
                visit(*control.Get(), *volume.Get(), pid);
            }
        }
    }

    bool saveJournal() const {
        WritePrivateProfileStringW(L"Lowered", nullptr, nullptr, journal_.c_str());
        bool ok = true;
        UINT index = 0;
        for (const auto& held : held_) {
            wchar_t key[32]{}, value[32]{};
            swprintf_s(key, L"Session%u", index);
            ok = ok && WritePrivateProfileStringW(L"Lowered", key, held.id.c_str(), journal_.c_str());
            swprintf_s(key, L"Level%u", index);
            swprintf_s(value, L"%.4f", held.original);
            ok = ok && WritePrivateProfileStringW(L"Lowered", key, value, journal_.c_str());
            ++index;
        }
        wchar_t count[16]{};
        swprintf_s(count, L"%u", index);
        ok = ok && WritePrivateProfileStringW(L"Lowered", L"Count", count, journal_.c_str());
        WritePrivateProfileStringW(nullptr, nullptr, nullptr, journal_.c_str());
        return ok;
    }

    AudioSource source_;
    float level_;
    std::wstring journal_;
    std::vector<Held> held_;
};
