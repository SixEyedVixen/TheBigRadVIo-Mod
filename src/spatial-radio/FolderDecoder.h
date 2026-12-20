// SPDX-License-Identifier: GPL-3.0-or-later
// FolderDecoder.h  --  decodes one local file to 44.1 kHz stereo 16-bit PCM.
//
// Media Foundation handles MP3, FLAC, WAV, M4A/MP4, AAC and WMA. OGG Vorbis uses stb_vorbis (public domain /
// MIT, src/third-party/stb_vorbis.c), because Windows has no Vorbis decoder of its own.
#pragma once
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <wrl.h>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>
#include "ReplayGain.h"

// The declarations only; build.cmd compiles stb_vorbis.c itself as C.
#define STB_VORBIS_HEADER_ONLY
#include "../third-party/stb_vorbis.c"
#undef STB_VORBIS_HEADER_ONLY

namespace folder_radio {

constexpr unsigned kRate = 44100;

class Decoder {
public:
    virtual ~Decoder() = default;
    // Up to `frames` stereo frames; 0 at the end of the file. False on a decode error.
    virtual bool read(short* out, size_t frames, size_t& got) = 0;
    virtual bool seek(long long milliseconds) = 0;
    virtual long long durationMs() const = 0;
    // Title/artist and ReplayGain found by the decoder itself (Vorbis comments); empty otherwise.
    std::wstring title, artist;
    replay_gain::Gains gains;
};

inline std::wstring extensionOf(const std::wstring& path) {
    const auto dot = path.find_last_of(L'.');
    std::wstring ext = dot == std::wstring::npos ? L"" : path.substr(dot + 1);
    for (auto& c : ext) c = static_cast<wchar_t>(towlower(c));
    return ext;
}

class MediaFoundationDecoder final : public Decoder {
public:
    static std::unique_ptr<Decoder> open(const std::wstring& path) {
        Microsoft::WRL::ComPtr<IMFAttributes> attrs;
        MFCreateAttributes(&attrs, 1);
        if (attrs) attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, FALSE);
        Microsoft::WRL::ComPtr<IMFSourceReader> reader;
        if (FAILED(MFCreateSourceReaderFromURL(path.c_str(), attrs.Get(), &reader))) return nullptr;
        reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS), FALSE);
        reader->SetStreamSelection(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), TRUE);
        Microsoft::WRL::ComPtr<IMFMediaType> want;
        if (FAILED(MFCreateMediaType(&want))) return nullptr;
        want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
        want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
        want->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
        want->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, kRate);
        want->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
        want->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
        want->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, kRate * 4);
        if (FAILED(reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), nullptr, want.Get())))
            return nullptr;
        auto decoder = std::make_unique<MediaFoundationDecoder>();
        decoder->reader = reader;
        PROPVARIANT pv;
        PropVariantInit(&pv);
        if (SUCCEEDED(reader->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE), MF_PD_DURATION, &pv)) &&
            pv.vt == VT_UI8)
            decoder->duration = static_cast<long long>(pv.uhVal.QuadPart / 10000);
        PropVariantClear(&pv);
        return decoder;
    }

    bool read(short* out, size_t frames, size_t& got) override {
        got = 0;
        while (got < frames) {
            if (pending.size() > used) {
                const size_t take = (std::min)((pending.size() - used) / 2, frames - got);
                std::copy_n(pending.data() + used, take * 2, out + got * 2);
                used += take * 2;
                got += take;
                continue;
            }
            pending.clear();
            used = 0;
            if (ended) return true;
            DWORD flags = 0;
            Microsoft::WRL::ComPtr<IMFSample> sample;
            if (FAILED(reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM), 0, nullptr, &flags, nullptr, &sample)) ||
                (flags & MF_SOURCE_READERF_ERROR))
                return false;
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) ended = true;
            if (!sample) continue;
            Microsoft::WRL::ComPtr<IMFMediaBuffer> buffer;
            if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) continue;
            BYTE* data = nullptr;
            DWORD length = 0;
            if (FAILED(buffer->Lock(&data, nullptr, &length))) continue;
            const size_t count = (length / sizeof(short)) & ~size_t(1);
            pending.assign(reinterpret_cast<const short*>(data), reinterpret_cast<const short*>(data) + count);
            buffer->Unlock();
        }
        return true;
    }

    bool seek(long long milliseconds) override {
        PROPVARIANT position;
        if (FAILED(InitPropVariantFromInt64(milliseconds * 10000, &position))) return false;
        const HRESULT status = reader->SetCurrentPosition(GUID_NULL, position);
        PropVariantClear(&position);
        pending.clear();
        used = 0;
        ended = false;
        return SUCCEEDED(status);
    }

    long long durationMs() const override { return duration; }

private:
    Microsoft::WRL::ComPtr<IMFSourceReader> reader;
    std::vector<short> pending;
    size_t used = 0;
    long long duration = 0;
    bool ended = false;
};

class VorbisDecoder final : public Decoder {
public:
    ~VorbisDecoder() override { if (vorbis) stb_vorbis_close(vorbis); }

    static std::unique_ptr<Decoder> open(const std::wstring& path) {
        FILE* file = nullptr;
        if (_wfopen_s(&file, path.c_str(), L"rb") || !file) return nullptr;
        int error = 0;
        stb_vorbis* vorbis = stb_vorbis_open_file(file, 1, &error, nullptr); // closes the file when freed
        if (!vorbis) { std::fclose(file); return nullptr; }
        auto decoder = std::make_unique<VorbisDecoder>();
        decoder->vorbis = vorbis;
        const stb_vorbis_info info = stb_vorbis_get_info(vorbis);
        decoder->rate = info.sample_rate ? info.sample_rate : kRate;
        const unsigned length = stb_vorbis_stream_length_in_samples(vorbis);
        decoder->duration = length ? static_cast<long long>(length) * 1000 / decoder->rate : 0;
        const stb_vorbis_comment comments = stb_vorbis_get_comment(vorbis);
        for (int i = 0; i < comments.comment_list_length; ++i) {
            const char* comment = comments.comment_list[i];
            if (!comment) continue;
            const std::string text(comment);
            replay_gain::applyComment(decoder->gains, text.data(), text.size());
            const auto equals = text.find('=');
            if (equals == std::string::npos) continue;
            const auto key = replay_gain::lowerAscii(text.substr(0, equals));
            if (key == "title" && decoder->title.empty()) decoder->title = widen(text.substr(equals + 1));
            else if (key == "artist" && decoder->artist.empty()) decoder->artist = widen(text.substr(equals + 1));
        }
        return decoder;
    }

    bool read(short* out, size_t frames, size_t& got) override {
        got = 0;
        if (rate == kRate) {
            while (got < frames) {
                const int n = stb_vorbis_get_samples_short_interleaved(vorbis, 2, out + got * 2,
                    static_cast<int>((frames - got) * 2));
                if (n <= 0) break;
                got += static_cast<size_t>(n);
            }
            return true;
        }
        // Linear resampling from the file's rate to 44.1 kHz.
        const double step = static_cast<double>(rate) / kRate;
        while (got < frames) {
            while (position + 1.0 >= static_cast<double>(buffered)) {
                if (!refill()) return true;
            }
            const size_t i = static_cast<size_t>(position);
            const double t = position - static_cast<double>(i);
            for (int c = 0; c < 2; ++c) {
                const double a = source[2 * i + c], b = source[2 * (i + 1) + c];
                out[got * 2 + c] = static_cast<short>(std::lround(a + (b - a) * t));
            }
            ++got;
            position += step;
        }
        return true;
    }

    bool seek(long long milliseconds) override {
        const auto sample = static_cast<unsigned>((std::max)(0LL, milliseconds) * rate / 1000);
        source.clear();
        buffered = 0;
        position = 0;
        return stb_vorbis_seek(vorbis, sample) != 0;
    }

    long long durationMs() const override { return duration; }

private:
    // Keeps the last frame of the previous block so interpolation continues across blocks.
    bool refill() {
        if (buffered >= 1) {
            const size_t keep = buffered - 1;
            if (keep && position >= 1.0) {
                const size_t drop = (std::min)(keep, static_cast<size_t>(position));
                source.erase(source.begin(), source.begin() + static_cast<std::ptrdiff_t>(drop * 2));
                buffered -= drop;
                position -= static_cast<double>(drop);
            }
        }
        short block[4096];
        const int n = stb_vorbis_get_samples_short_interleaved(vorbis, 2, block, 4096);
        if (n <= 0) return false;
        source.insert(source.end(), block, block + n * 2);
        buffered += static_cast<size_t>(n);
        return true;
    }

    static std::wstring widen(const std::string& s) {
        if (s.empty()) return {};
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        std::wstring out(n > 0 ? static_cast<size_t>(n) : 0, L'\0');
        if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
        return out;
    }

    stb_vorbis* vorbis = nullptr;
    unsigned rate = kRate;
    long long duration = 0;
    std::vector<short> source;
    size_t buffered = 0;
    double position = 0;
};

inline std::unique_ptr<Decoder> openDecoder(const std::wstring& path) {
    const auto ext = extensionOf(path);
    if (ext == L"ogg" || ext == L"oga") return VorbisDecoder::open(path);
    return MediaFoundationDecoder::open(path);
}

} // namespace folder_radio
