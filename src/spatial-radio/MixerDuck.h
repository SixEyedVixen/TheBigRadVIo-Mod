// SPDX-License-Identifier: GPL-3.0-or-later
// MixerDuck.h  --  silences the selected desktop player in the Windows Volume Mixer instead of a separate output.
//
// Process loopback records a player after its mixer level, so a muted player would also be silent in the radio.
// The player's mixer level is lowered to a tiny level instead (0.1 % by default, about -60 dB) and the capture is
// taken in 32-bit float and raised by the same amount, which keeps full quality. The original level is restored
// when the source changes or the helper exits, unless the user changed it meanwhile. Windows remembers per-app levels
// across restarts, so a journal next to TheBigRadVIo.ini keeps every level that could not be restored yet (a crash, or
// a player that closed first) until that player is found again.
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
        : source_(source), level_(std::clamp(level, 0.0001f, 0.05f)), journal_(journalPath(ini)),
          pending_(loadJournal(journal_)) {}
    ~MixerDuck() { restore(); }
    MixerDuck(const MixerDuck&) = delete;
    MixerDuck& operator=(const MixerDuck&) = delete;

    float level() const { return level_; }

    // Restores levels an earlier session left lowered (crash, power loss, or a player that closed first). Windows
    // only lets a level be changed while the player has an audio session, so the others stay in the journal.
    // Returns how many are still waiting for their player.
    static size_t recover(IMMDeviceEnumerator& devices, const wchar_t* ini) {
        const auto journal = journalPath(ini);
        auto pending = loadJournal(journal);
        if (pending.empty()) return 0;
        const size_t before = pending.size();
        const unsigned restored = restoreEntries(devices, pending, kRecoveryCeiling);
        if (pending.size() != before) saveJournal(journal, {}, pending);
        if (restored || pending.size() != before)
            std::printf("[mixer] Restored %u player level(s) left lowered by an earlier session; %zu waiting for the player.\n",
                        restored, pending.size());
        return pending.size();
    }

    // Lowers every session of the selected player. Returns the gain that undoes it in the capture (1 = nothing
    // lowered), taken from the player's playing sessions: the captured process can be a parent that owns none.
    float apply(IMMDeviceEnumerator& devices) {
        float playing = 0;
        forEachSession(devices, [&](IAudioSessionControl2& control, ISimpleAudioVolume& volume, DWORD pid) {
            if (!matches(pid)) return;
            const auto id = sessionId(control), instance = instanceId(control);
            if (id.empty() || instance.empty()) return;
            float current = 1;
            if (FAILED(volume.GetMasterVolume(&current))) return;
            auto held = std::find_if(held_.begin(), held_.end(), [&](const Held& h) { return h.id == id; });
            const bool known = held != held_.end() &&
                std::find(held->instances.begin(), held->instances.end(), instance) != held->instances.end();
            if (known) {
                if (std::fabs(current - level_) > level_ * 0.5f && !held->released) {
                    // The user moved the slider: leave it, and undo exactly what is set now.
                    held->released = true;
                    std::printf("[mixer] Player level changed by the user to %.0f%%; it will be left there.\n", current * 100);
                }
            } else if (held == held_.end() || !held->released) {
                lower(volume, held, id, instance, current);
            }
            AudioSessionState state{};
            if (current > 0 && SUCCEEDED(control.GetState(&state)) && state == AudioSessionStateActive)
                playing = (std::max)(playing, current);
        });
        if (playing > 0) compensation_ = 1.0f / playing;
        return compensation_;
    }

    void restore() {
        if (held_.empty()) return;
        std::vector<Held> waiting;
        for (const auto& held : held_) if (!held.released) waiting.push_back(held);
        Microsoft::WRL::ComPtr<IMMDeviceEnumerator> devices;
        unsigned restored = 0;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices))))
            restored = restoreEntries(*devices.Get(), waiting, level_ * 1.5f);
        pending_.insert(pending_.end(), waiting.begin(), waiting.end());
        held_.clear();
        compensation_ = 1.0f;
        saveJournal(journal_, {}, pending_);
        std::printf("[mixer] Restored %u player level(s); %zu waiting for the player.\n", restored, pending_.size());
    }

private:
    static constexpr float kRecoveryCeiling = 0.05f;
    struct Held {
        std::wstring id;                     // the player on one output; Windows remembers the level under it
        float original;
        std::vector<std::wstring> instances; // sessions of it that were lowered
        bool released = false;
    };

    // Lowers a session seen for the first time and records the level to go back to.
    void lower(ISimpleAudioVolume& volume, std::vector<Held>::iterator held, const std::wstring& id,
               const std::wstring& instance, float& current) {
        const auto pending = std::find_if(pending_.begin(), pending_.end(), [&](const Held& h) { return h.id == id; });
        const bool raised = current > level_ * 1.5f;
        if (held == held_.end()) {
            float original = current;
            if (pending != pending_.end()) {
                // Still at the level an earlier session set: the recorded one is the player's own.
                if (current <= kRecoveryCeiling) original = pending->original;
                pending_.erase(pending);
            } else if (!raised) return;
            held_.push_back({id, original, {}});
            held = held_.end() - 1;
            if (!saveJournal(journal_, held_, pending_)) {
                if (current <= kRecoveryCeiling && original > current) pending_.push_back({id, original, {}});
                held_.pop_back();
                return;
            }
        }
        if (std::fabs(current - level_) > level_ * 0.5f) {
            if (FAILED(volume.SetMasterVolume(level_, nullptr))) return;
            std::printf("[mixer] Lowered the player's mixer level from %.0f%% to %.2f%%.\n", current * 100, level_ * 100);
            current = level_;
        }
        held->instances.push_back(instance);
    }

    // Raises the sessions of entries that are at or below ceiling and removes every entry whose player was found.
    static unsigned restoreEntries(IMMDeviceEnumerator& devices, std::vector<Held>& entries, float ceiling) {
        unsigned restored = 0;
        std::vector<std::wstring> found, failed;
        forEachSession(devices, [&](IAudioSessionControl2& control, ISimpleAudioVolume& volume, DWORD) {
            const auto id = sessionId(control);
            for (const auto& entry : entries) {
                if (entry.id != id) continue;
                float current = 0;
                if (FAILED(volume.GetMasterVolume(&current))) failed.push_back(id);
                else if (current > ceiling) found.push_back(id); // changed since by the user
                else if (SUCCEEDED(volume.SetMasterVolume(entry.original, nullptr))) { found.push_back(id); ++restored; }
                else failed.push_back(id);
            }
        });
        const auto has = [](const std::vector<std::wstring>& list, const std::wstring& id) {
            return std::find(list.begin(), list.end(), id) != list.end();
        };
        entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const Held& entry) {
            return has(found, entry.id) && !has(failed, entry.id);
        }), entries.end());
        return restored;
    }

    static std::wstring journalPath(const wchar_t* ini) {
        std::wstring path = ini;
        const auto slash = path.find_last_of(L"\\/");
        path.resize(slash == std::wstring::npos ? 0 : slash + 1);
        return path + L"TheBigRadVIoMixerRecovery.ini";
    }

    static std::vector<Held> loadJournal(const std::wstring& journal) {
        std::vector<Held> entries;
        const UINT count = GetPrivateProfileIntW(L"Lowered", L"Count", 0, journal.c_str());
        for (UINT i = 0; i < count && i < 64; ++i) {
            wchar_t key[32]{}, id[1024]{}, value[32]{};
            swprintf_s(key, L"Session%u", i);
            GetPrivateProfileStringW(L"Lowered", key, L"", id, ARRAYSIZE(id), journal.c_str());
            swprintf_s(key, L"Level%u", i);
            GetPrivateProfileStringW(L"Lowered", key, L"", value, ARRAYSIZE(value), journal.c_str());
            const float original = static_cast<float>(_wtof(value));
            if (*id && original > 0 && original <= 1) entries.push_back({id, original, {}});
        }
        return entries;
    }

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

    static std::wstring instanceId(IAudioSessionControl2& control) {
        LPWSTR id = nullptr;
        if (FAILED(control.GetSessionInstanceIdentifier(&id)) || !id) return {};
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

    // Writes both lists, or removes the journal when there is nothing left to restore.
    static bool saveJournal(const std::wstring& journal, const std::vector<Held>& held, const std::vector<Held>& pending) {
        if (held.empty() && pending.empty())
            return DeleteFileW(journal.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND;
        WritePrivateProfileStringW(L"Lowered", nullptr, nullptr, journal.c_str());
        bool ok = true;
        UINT index = 0;
        for (const auto* list : {&held, &pending}) {
            for (const auto& entry : *list) {
                wchar_t key[32]{}, value[32]{};
                swprintf_s(key, L"Session%u", index);
                ok = ok && WritePrivateProfileStringW(L"Lowered", key, entry.id.c_str(), journal.c_str());
                swprintf_s(key, L"Level%u", index);
                swprintf_s(value, L"%.4f", entry.original);
                ok = ok && WritePrivateProfileStringW(L"Lowered", key, value, journal.c_str());
                ++index;
            }
        }
        wchar_t count[16]{};
        swprintf_s(count, L"%u", index);
        ok = ok && WritePrivateProfileStringW(L"Lowered", L"Count", count, journal.c_str());
        WritePrivateProfileStringW(nullptr, nullptr, nullptr, journal.c_str());
        return ok;
    }

    AudioSource source_;
    float level_;
    float compensation_ = 1.0f;
    std::wstring journal_;
    std::vector<Held> held_, pending_;
};
