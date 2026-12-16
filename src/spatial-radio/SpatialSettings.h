#pragma once
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cwchar>
#include <string>
#include "AudioSource.h"
#include "ModuleDirectory.h"

namespace spotify_radio {
inline float profileNumber(const wchar_t* file, const wchar_t* section, const wchar_t* key,
                           float fallback, float min, float max) {
    wchar_t raw[64]{};
    GetPrivateProfileStringW(section, key, L"", raw, ARRAYSIZE(raw), file);
    wchar_t* end = nullptr;
    const float parsed = std::wcstof(raw, &end);
    if (end == raw || !std::isfinite(parsed)) return fallback;
    while (*end == L' ' || *end == L'\t') ++end;
    return *end && *end != L';' ? fallback : std::clamp(parsed, min, max);
}

struct RadioVolumeSetting {
    explicit RadioVolumeSetting(AudioSource::Mode mode)
        : percent(mode == AudioSource::Mode::YTMusicDesktop || mode == AudioSource::Mode::YTMRs),
          ytmRs(mode == AudioSource::Mode::YTMRs) {}

    float read(const wchar_t* ini) const {
        const float units = percent ? 100.0f : 1.0f;
        return profileNumber(ini, section(), key(), units, 0.0f, units * limit()) / units;
    }

    void adjust(const wchar_t* ini, float change, std::atomic<float>& volume) const {
        const float previous = volume.load(std::memory_order_relaxed);
        const float next = std::clamp(previous + change, 0.0f, limit());
        if (next == previous) return;
        wchar_t value[16]{};
        swprintf_s(value, percent ? L"%.0f" : L"%.2f", percent ? next * 100.0f : next);
        if (WritePrivateProfileStringW(section(), key(), value, ini))
            volume.store(read(ini), std::memory_order_relaxed);
    }

private:
    const wchar_t* section() const { return ytmRs ? L"YTMRs" : percent ? L"YTMDesktop" : L"Spatial"; }
    const wchar_t* key() const { return percent ? L"MasterVolume" : L"RadioVolume"; }
    float limit() const { return percent ? 2.0f : 1.0f; }
    bool percent;
    bool ytmRs;
};

struct SpatialSettings {
    float interior = 0.65f, exterior = 0.55f, range = 35.0f, cutoff = 2300.0f;
    float radioVolume = 1.0f, dialogue = 0.48f, cinematic = 0.35f;
    float targetRms = 0.126f, fadeMs = 170.0f;

    static SpatialSettings load(const wchar_t* file, AudioSource::Mode source) {
        SpatialSettings settings;
        const auto value = [&](const wchar_t* key, float fallback, float min, float max) {
            return profileNumber(file, L"Spatial", key, fallback, min, max);
        };
        settings.interior = value(L"InteriorVolume", settings.interior, 0, 2);
        settings.exterior = value(L"ExteriorVolume", settings.exterior, 0, 2);
        settings.range = value(L"MaxDistance", settings.range, 3, 150);
        settings.cutoff = value(L"ExteriorCutoffHz", settings.cutoff, 300, 20000);
        settings.radioVolume = RadioVolumeSetting(source).read(file);
        settings.dialogue = value(L"DialogueVolume", settings.dialogue, 0, 1);
        settings.cinematic = value(L"CinematicVolume", settings.cinematic, 0, 1);
        settings.targetRms = value(L"TargetRms", settings.targetRms, 0, 0.25f);
        settings.fadeMs = value(L"TransitionMs", settings.fadeMs, 30, 1500);
        return settings;
    }

    static SpatialSettings load(HMODULE module = nullptr) {
        const auto directory = moduleDirectory(module);
        if (directory.empty()) return {};
        const auto file = directory + L"SpotifyRadio.ini";
        return load(file.c_str(), AudioSource::load(file.c_str()).mode);
    }
};
}
