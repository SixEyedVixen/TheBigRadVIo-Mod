// SPDX-License-Identifier: GPL-3.0-or-later
// Loudness.h  --  ITU-R BS.1770 integrated loudness and the loudness.txt cache for local music.
//
// Files without ReplayGain tags are measured once in the background. The result is stored as a gain to the
// ReplayGain 2.0 reference (-18 LUFS) next to SpotifyRadio.ini, keyed by path, size and modification time.
#pragma once
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace loudness {

constexpr double kReferenceLufs = -18.0;

class Biquad {
public:
    void set(double b0_, double b1_, double b2_, double a1_, double a2_) { b0 = b0_; b1 = b1_; b2 = b2_; a1 = a1_; a2 = a2_; }
    double step(double x) {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
private:
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
};

// K-weighting (high shelf, then high pass) for any sample rate, as in libebur128.
inline void kWeighting(double rate, Biquad& shelf, Biquad& highPass) {
    constexpr double pi = 3.14159265358979323846;
    {
        const double f0 = 1681.974450955533, gain = 3.999843853973347, q = 0.7071752369554196;
        const double k = std::tan(pi * f0 / rate);
        const double vh = std::pow(10.0, gain / 20.0), vb = std::pow(vh, 0.4996667741545416);
        const double a0 = 1.0 + k / q + k * k;
        shelf.set((vh + vb * k / q + k * k) / a0, 2.0 * (k * k - vh) / a0, (vh - vb * k / q + k * k) / a0,
                  2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0);
    }
    {
        const double f0 = 38.13547087602444, q = 0.5003270373238773;
        const double k = std::tan(pi * f0 / rate);
        const double a0 = 1.0 + k / q + k * k;
        highPass.set(1.0, -2.0, 1.0, 2.0 * (k * k - 1.0) / a0, (1.0 - k / q + k * k) / a0);
    }
}

class Meter {
public:
    explicit Meter(double rate = 44100.0) : blockFrames(static_cast<size_t>(rate / 10.0)) {
        for (auto& channel : filters) kWeighting(rate, channel[0], channel[1]);
    }

    // Interleaved stereo 16-bit PCM.
    void add(const short* pcm, size_t frames) {
        for (size_t i = 0; i < frames; ++i) {
            for (int c = 0; c < 2; ++c) {
                const double x = pcm[2 * i + c] / 32768.0;
                const double y = filters[c][1].step(filters[c][0].step(x));
                sum += y * y;
            }
            if (++count == blockFrames) {
                subBlocks.push_back(sum / static_cast<double>(blockFrames));
                sum = 0;
                count = 0;
            }
        }
    }

    // Integrated loudness in LUFS; false when there is too little audio.
    bool integrated(double& lufs) const {
        if (subBlocks.size() < 4) return false;
        std::vector<double> blocks;
        blocks.reserve(subBlocks.size());
        for (size_t i = 3; i < subBlocks.size(); ++i) // 400 ms blocks, 75 % overlap
            blocks.push_back((subBlocks[i - 3] + subBlocks[i - 2] + subBlocks[i - 1] + subBlocks[i]) / 4.0);
        const auto loudnessOf = [](double power) { return -0.691 + 10.0 * std::log10(power); };
        double total = 0;
        size_t kept = 0;
        for (const double power : blocks)
            if (power > 0 && loudnessOf(power) > -70.0) { total += power; ++kept; }
        if (!kept) return false;
        const double relative = loudnessOf(total / kept) - 10.0;
        total = 0;
        kept = 0;
        for (const double power : blocks)
            if (power > 0 && loudnessOf(power) > -70.0 && loudnessOf(power) > relative) { total += power; ++kept; }
        if (!kept) return false;
        lufs = loudnessOf(total / kept);
        return true;
    }

private:
    Biquad filters[2][2];
    size_t blockFrames;
    size_t count = 0;
    double sum = 0;
    std::vector<double> subBlocks;
};

// loudness.txt: one "gainDb<TAB>size<TAB>lastWrite<TAB>path" line per measured file, UTF-8.
class Cache {
public:
    void open(const std::wstring& file) {
        std::lock_guard<std::mutex> lock(m);
        path = file;
        entries.clear();
        FILE* f = nullptr;
        if (_wfopen_s(&f, path.c_str(), L"rb") || !f) return;
        char line[8192];
        while (std::fgets(line, sizeof line, f)) {
            float gain = 0;
            unsigned long long size = 0, stamp = 0;
            int used = 0;
            if (sscanf_s(line, "%f\t%llu\t%llu\t%n", &gain, &size, &stamp, &used) != 3 || used <= 0) continue;
            std::string name = line + used;
            while (!name.empty() && (name.back() == '\n' || name.back() == '\r')) name.pop_back();
            const auto wide = widen(name);
            if (!wide.empty()) entries[wide] = {gain, size, stamp};
        }
        std::fclose(f);
    }

    bool find(const std::wstring& file, float& gain) {
        Stamp stamp{};
        if (!stat(file, stamp)) return false;
        std::lock_guard<std::mutex> lock(m);
        const auto found = entries.find(file);
        if (found == entries.end() || found->second.size != stamp.size || found->second.stamp != stamp.stamp) return false;
        gain = found->second.gain;
        return true;
    }

    void store(const std::wstring& file, float gain) {
        Stamp stamp{};
        if (!stat(file, stamp)) return;
        std::lock_guard<std::mutex> lock(m);
        entries[file] = {gain, stamp.size, stamp.stamp};
        if (path.empty()) return;
        const std::wstring temporary = path + L".tmp";
        FILE* f = nullptr;
        if (_wfopen_s(&f, temporary.c_str(), L"wb") || !f) return;
        bool ok = true;
        for (const auto& [name, entry] : entries) {
            const auto narrow = utf8(name);
            ok = ok && std::fprintf(f, "%.2f\t%llu\t%llu\t%s\n", entry.gain, entry.size, entry.stamp, narrow.c_str()) > 0;
        }
        ok = std::fclose(f) == 0 && ok;
        if (ok) MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING);
        else DeleteFileW(temporary.c_str());
    }

private:
    struct Entry { float gain; unsigned long long size, stamp; };
    struct Stamp { unsigned long long size, stamp; };

    static bool stat(const std::wstring& file, Stamp& out) {
        WIN32_FILE_ATTRIBUTE_DATA data{};
        if (!GetFileAttributesExW(file.c_str(), GetFileExInfoStandard, &data)) return false;
        out.size = (static_cast<unsigned long long>(data.nFileSizeHigh) << 32) | data.nFileSizeLow;
        out.stamp = (static_cast<unsigned long long>(data.ftLastWriteTime.dwHighDateTime) << 32) | data.ftLastWriteTime.dwLowDateTime;
        return true;
    }
    static std::wstring widen(const std::string& s) {
        if (s.empty()) return {};
        const int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring out(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
        return out;
    }
    static std::string utf8(const std::wstring& w) {
        if (w.empty()) return {};
        const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        std::string out(n > 0 ? static_cast<size_t>(n) : 0, '\0');
        if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
        return out;
    }

    std::mutex m;
    std::wstring path;
    std::map<std::wstring, Entry> entries;
};

inline float gainFor(double lufs) {
    return static_cast<float>(std::clamp(kReferenceLufs - lufs, -15.0, 12.0));
}

} // namespace loudness
