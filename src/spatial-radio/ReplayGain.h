// SPDX-License-Identifier: GPL-3.0-or-later
// ReplayGain.h  --  reads REPLAYGAIN_TRACK_GAIN / REPLAYGAIN_ALBUM_GAIN from a local file's tags.
//
// Supported: ID3v2.3/2.4 TXXX frames (MP3), FLAC Vorbis comments, MP4/M4A "----" freeform atoms, and Vorbis
// comments handed over by the OGG decoder. Only the tag areas are read, never the audio.
#pragma once
#include <windows.h>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

namespace replay_gain {

struct Gains {
    float track = 0, album = 0;
    bool hasTrack = false, hasAlbum = false;
};

inline std::string lowerAscii(std::string text) {
    for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

// "-7.21 dB" -> -7.21. Rejects text that does not start with a number.
inline bool parseDb(const std::string& text, float& out) {
    size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start]))) ++start;
    if (start == text.size()) return false;
    char* end = nullptr;
    const double value = std::strtod(text.c_str() + start, &end);
    if (end == text.c_str() + start || !(value > -60.0 && value < 60.0)) return false;
    out = static_cast<float>(value);
    return true;
}

inline void apply(Gains& gains, std::string key, const std::string& value) {
    key = lowerAscii(key);
    float db = 0;
    if (key == "replaygain_track_gain" && parseDb(value, db)) { gains.track = db; gains.hasTrack = true; }
    else if (key == "replaygain_album_gain" && parseDb(value, db)) { gains.album = db; gains.hasAlbum = true; }
}

// One "KEY=value" Vorbis comment.
inline void applyComment(Gains& gains, const char* comment, size_t length) {
    const std::string text(comment, length);
    const auto equals = text.find('=');
    if (equals != std::string::npos) apply(gains, text.substr(0, equals), text.substr(equals + 1));
}

class File {
public:
    explicit File(const std::wstring& path)
        : handle(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)) {}
    ~File() { if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle); }
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    explicit operator bool() const { return handle != INVALID_HANDLE_VALUE; }
    uint64_t size() const {
        LARGE_INTEGER value{};
        return GetFileSizeEx(handle, &value) ? static_cast<uint64_t>(value.QuadPart) : 0;
    }
    bool read(uint64_t offset, void* out, size_t length) const {
        LARGE_INTEGER at{};
        at.QuadPart = static_cast<LONGLONG>(offset);
        if (!SetFilePointerEx(handle, at, nullptr, FILE_BEGIN)) return false;
        auto* bytes = static_cast<uint8_t*>(out);
        while (length) {
            DWORD got = 0;
            const DWORD chunk = static_cast<DWORD>((std::min)(length, size_t{1} << 20));
            if (!ReadFile(handle, bytes, chunk, &got, nullptr) || !got) return false;
            bytes += got;
            length -= got;
        }
        return true;
    }
private:
    HANDLE handle;
};

inline uint32_t be32(const uint8_t* p) { return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3]; }
inline uint32_t le32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
inline uint32_t syncsafe(const uint8_t* p) { return (uint32_t(p[0] & 0x7f) << 21) | (uint32_t(p[1] & 0x7f) << 14) | (uint32_t(p[2] & 0x7f) << 7) | (p[3] & 0x7f); }

// Text of an ID3v2 field in the given encoding, reduced to ASCII for the keys and numbers needed here.
inline std::string id3Text(const uint8_t* p, size_t n, uint8_t encoding, size_t& used) {
    std::string out;
    used = n;
    if (encoding == 1 || encoding == 2) {
        bool bigEndian = encoding == 2;
        size_t i = 0;
        if (encoding == 1 && n >= 2) {
            if (p[0] == 0xfe && p[1] == 0xff) { bigEndian = true; i = 2; }
            else if (p[0] == 0xff && p[1] == 0xfe) i = 2;
        }
        for (; i + 1 < n; i += 2) {
            const unsigned unit = bigEndian ? (p[i] << 8) | p[i + 1] : p[i] | (p[i + 1] << 8);
            if (!unit) { used = i + 2; break; }
            out.push_back(unit < 128 ? static_cast<char>(unit) : '?');
        }
    } else {
        for (size_t i = 0; i < n; ++i) {
            if (!p[i]) { used = i + 1; break; }
            out.push_back(static_cast<char>(p[i]));
        }
    }
    return out;
}

inline void readId3(const File& file, Gains& gains) {
    uint8_t header[10]{};
    if (!file.read(0, header, sizeof header) || header[0] != 'I' || header[1] != 'D' || header[2] != '3') return;
    const uint8_t version = header[3];
    if (version != 3 && version != 4) return;
    const uint32_t size = syncsafe(header + 6);
    if (!size || size > 32u << 20) return;
    std::vector<uint8_t> tag(size);
    if (!file.read(10, tag.data(), tag.size())) return;
    size_t at = 0;
    if (header[5] & 0x40) { // extended header
        if (tag.size() < 4) return;
        const uint32_t extended = version == 4 ? syncsafe(tag.data()) : be32(tag.data()) + 4;
        at = extended;
    }
    while (at + 10 <= tag.size()) {
        const uint8_t* frame = tag.data() + at;
        if (!frame[0]) break; // padding
        const uint32_t length = version == 4 ? syncsafe(frame + 4) : be32(frame + 4);
        if (length > tag.size() - at - 10) break;
        if (frame[0] == 'T' && frame[1] == 'X' && frame[2] == 'X' && frame[3] == 'X' && length > 1) {
            const uint8_t encoding = frame[10];
            size_t used = 0;
            const std::string key = id3Text(frame + 11, length - 1, encoding, used);
            size_t rest = 0;
            const std::string value = used < length - 1 ? id3Text(frame + 11 + used, length - 1 - used, encoding, rest) : "";
            apply(gains, key, value);
        }
        at += 10 + length;
    }
}

inline void readFlac(const File& file, Gains& gains) {
    uint8_t magic[4]{};
    if (!file.read(0, magic, 4) || magic[0] != 'f' || magic[1] != 'L' || magic[2] != 'a' || magic[3] != 'C') return;
    uint64_t at = 4;
    const uint64_t size = file.size();
    for (int blocks = 0; blocks < 64 && at + 4 <= size; ++blocks) {
        uint8_t header[4]{};
        if (!file.read(at, header, 4)) return;
        const bool last = (header[0] & 0x80) != 0;
        const uint32_t length = (uint32_t(header[1]) << 16) | (uint32_t(header[2]) << 8) | header[3];
        if ((header[0] & 0x7f) == 4 && length >= 8 && length <= 16u << 20) {
            std::vector<uint8_t> block(length);
            if (!file.read(at + 4, block.data(), block.size())) return;
            size_t p = 0;
            const uint32_t vendor = le32(block.data());
            p = 4 + size_t{vendor};
            if (p + 4 > block.size()) return;
            const uint32_t count = le32(block.data() + p);
            p += 4;
            for (uint32_t i = 0; i < count && p + 4 <= block.size(); ++i) {
                const uint32_t n = le32(block.data() + p);
                p += 4;
                if (n > block.size() - p) return;
                applyComment(gains, reinterpret_cast<const char*>(block.data() + p), n);
                p += n;
            }
            return;
        }
        at += 4 + uint64_t{length};
        if (last) return;
    }
}

// Walks MP4 boxes in [begin, end) of `data`, calling visit(type, payloadBegin, payloadEnd).
template <class Visit>
void boxes(const std::vector<uint8_t>& data, size_t begin, size_t end, Visit visit) {
    size_t at = begin;
    while (at + 8 <= end) {
        uint64_t size = be32(data.data() + at);
        size_t header = 8;
        if (size == 1) {
            if (at + 16 > end) return;
            size = (uint64_t(be32(data.data() + at + 8)) << 32) | be32(data.data() + at + 12);
            header = 16;
        } else if (size == 0) size = end - at;
        if (size < header || size > end - at) return;
        visit(std::string(reinterpret_cast<const char*>(data.data() + at + 4), 4), at + header, at + static_cast<size_t>(size));
        at += static_cast<size_t>(size);
    }
}

inline void readMp4(const File& file, Gains& gains) {
    const uint64_t size = file.size();
    uint64_t at = 0;
    for (int top = 0; top < 64 && at + 8 <= size; ++top) {
        uint8_t header[16]{};
        if (!file.read(at, header, 8)) return;
        uint64_t length = be32(header);
        if (length == 1) {
            if (!file.read(at + 8, header + 8, 8)) return;
            length = (uint64_t(be32(header + 8)) << 32) | be32(header + 12);
        } else if (length == 0) length = size - at;
        if (length < 8 || length > size - at) return;
        if (header[4] == 'm' && header[5] == 'o' && header[6] == 'o' && header[7] == 'v') {
            if (length > 64u << 20) return;
            std::vector<uint8_t> moov(static_cast<size_t>(length));
            if (!file.read(at, moov.data(), moov.size())) return;
            boxes(moov, 8, moov.size(), [&](const std::string& type, size_t b, size_t e) {
                if (type != "udta") return;
                boxes(moov, b, e, [&](const std::string& t2, size_t b2, size_t e2) {
                    if (t2 != "meta" || e2 - b2 < 4) return;
                    boxes(moov, b2 + 4, e2, [&](const std::string& t3, size_t b3, size_t e3) {
                        if (t3 != "ilst") return;
                        boxes(moov, b3, e3, [&](const std::string& t4, size_t b4, size_t e4) {
                            if (t4 != "----") return;
                            std::string name, value;
                            boxes(moov, b4, e4, [&](const std::string& t5, size_t b5, size_t e5) {
                                if (t5 == "name" && e5 - b5 >= 4)
                                    name.assign(reinterpret_cast<const char*>(moov.data() + b5 + 4), e5 - b5 - 4);
                                else if (t5 == "data" && e5 - b5 >= 8)
                                    value.assign(reinterpret_cast<const char*>(moov.data() + b5 + 8), e5 - b5 - 8);
                            });
                            apply(gains, name, value);
                        });
                    });
                });
            });
            return;
        }
        at += length;
    }
}

inline Gains read(const std::wstring& path) {
    Gains gains;
    File file(path);
    if (!file) return gains;
    const auto dot = path.find_last_of(L'.');
    std::wstring ext = dot == std::wstring::npos ? L"" : path.substr(dot + 1);
    for (auto& c : ext) c = static_cast<wchar_t>(towlower(c));
    if (ext == L"flac") readFlac(file, gains);
    else if (ext == L"m4a" || ext == L"mp4" || ext == L"aac") readMp4(file, gains);
    else readId3(file, gains);
    return gains;
}

// mode: 0 off, 1 track (album as fallback), 2 album (track as fallback). Returns false when no tag applies.
inline bool choose(const Gains& gains, int mode, float& db) {
    if (mode == 2 && gains.hasAlbum) { db = gains.album; return true; }
    if (mode != 0 && gains.hasTrack) { db = gains.track; return true; }
    if (mode != 0 && gains.hasAlbum) { db = gains.album; return true; }
    return false;
}

} // namespace replay_gain
