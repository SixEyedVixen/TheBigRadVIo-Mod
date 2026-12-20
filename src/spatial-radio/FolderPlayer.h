// FolderPlayer.h  --  Spotify Radio local music source: plays the audio files in a folder.
//
// The helper (SpotifySpatialAudio.exe) uses this instead of recording another app when SpotifyRadio.ini has
// [Source] Mode=folder. FolderDecoder.h decodes MP3, FLAC, WAV, M4A/MP4, AAC, WMA and OGG to 44.1 kHz stereo; the
// helper feeds that into the same spatial mixer the recording path uses. The track, its tags, its cover and its
// position go to the plugin through the shared memory below, and the plugin's skip / play / pause go back the same way.
#pragma once
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <shobjidl.h>
#include <propkey.h>
#include <propsys.h>
#include <propvarutil.h>
#include <wincodec.h>
#include <wrl.h>
#include <algorithm>
#include <cmath>
#include <memory>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <deque>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "FolderBridge.h"
#include "FolderDecoder.h"
#include "Loudness.h"

namespace folder_radio {

using Microsoft::WRL::ComPtr;

inline std::wstring absoluteFolder(const std::wstring& path) {
    if (path.empty()) return {};
    const DWORD needed = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (!needed || needed > 32768) return {};
    std::wstring full(needed, L'\0');
    const DWORD length = GetFullPathNameW(path.c_str(), needed, full.data(), nullptr);
    if (!length || length >= needed) return {};
    full.resize(length);
    return full;
}

inline std::wstring lowered(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(towlower(c));
    return s;
}

inline bool audioFile(const std::wstring& name) {
    const auto dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    const auto ext = lowered(name.substr(dot + 1));
    for (const wchar_t* ok : {L"mp3", L"flac", L"wav", L"m4a", L"mp4", L"aac", L"wma", L"ogg", L"oga"})
        if (ext == ok) return true;
    return false;
}

inline void scan(const std::wstring& dir, bool subfolders, std::vector<std::wstring>& out, int depth = 0) {
    if (dir.empty() || depth > 8) return;
    WIN32_FIND_DATAW fd;
    const HANDLE h = FindFirstFileExW((dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const std::wstring name = fd.cFileName;
        if (name == L"." || name == L"..") continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (subfolders && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) scan(dir + L"\\" + name, true, out, depth + 1);
        } else if (audioFile(name)) {
            out.push_back(dir + L"\\" + name);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

inline std::string utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n > 0 ? n : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), (int)w.size(), out.data(), n, nullptr, nullptr);
    return out;
}

inline void copyText(char* dst, size_t cap, const std::string& s) {
    size_t n = (std::min)(s.size(), cap - 1);
    while (n > 0 && n < s.size() && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;  // not mid-character
    std::memcpy(dst, s.data(), n);
    dst[n] = 0;
}

struct Tags { std::wstring title, artist; };

// Title and artist from the file's own tags (the shell's property store reads ID3, Vorbis comments and MP4 atoms).
inline Tags readTags(const std::wstring& path) {
    Tags t;
    ComPtr<IPropertyStore> store;
    if (SUCCEEDED(SHGetPropertyStoreFromParsingName(path.c_str(), nullptr, GPS_DEFAULT, IID_PPV_ARGS(&store)))) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(store->GetValue(PKEY_Title, &v)) && v.vt == VT_LPWSTR && v.pwszVal) t.title = v.pwszVal;
        PropVariantClear(&v);
        if (SUCCEEDED(store->GetValue(PKEY_Music_Artist, &v))) {
            if (v.vt == VT_LPWSTR && v.pwszVal) t.artist = v.pwszVal;
            else if (v.vt == (VT_VECTOR | VT_LPWSTR) && v.calpwstr.cElems > 0) t.artist = v.calpwstr.pElems[0];
        }
        PropVariantClear(&v);
    }
    if (t.title.empty()) {
        const auto slash = path.find_last_of(L"\\/");
        t.title = path.substr(slash == std::wstring::npos ? 0 : slash + 1);
        const auto dot = t.title.find_last_of(L'.');
        if (dot != std::wstring::npos) t.title.resize(dot);
    }
    return t;
}

// Store a single current thumbnail per helper process.
inline std::wstring extractCover(const std::wstring& path) {
    ComPtr<IShellItemImageFactory> item;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item)))) return {};
    HBITMAP hbmp = nullptr;
    if (FAILED(item->GetImage(SIZE{256, 256}, SIIGBF_THUMBNAILONLY | SIIGBF_BIGGERSIZEOK, &hbmp)) || !hbmp) return {};
    std::wstring result;
    ComPtr<IWICImagingFactory> wic;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) {
        ComPtr<IWICBitmap> bmp;
        UINT w = 0, h = 0;
        if (SUCCEEDED(wic->CreateBitmapFromHBITMAP(hbmp, nullptr, WICBitmapUseAlpha, &bmp)) &&
            SUCCEEDED(bmp->GetSize(&w, &h)) && w && h && w <= 1024 && h <= 1024) {
            std::vector<uint8_t> px(size_t(w) * h * 4);
            if (SUCCEEDED(bmp->CopyPixels(nullptr, w * 4, (UINT)px.size(), px.data()))) {
                wchar_t tmp[MAX_PATH]{};
                const DWORD length = GetTempPathW(MAX_PATH, tmp);
                if (length && length < MAX_PATH) {
                    const std::wstring dir = std::wstring(tmp) + L"SpotifyRadio\\";
                    CreateDirectoryW(dir.c_str(), nullptr);
                    const std::wstring file = dir + L"cover-" + std::to_wstring(GetCurrentProcessId()) + L".png";
                    DeleteFileW(file.c_str());
                    {
                        ComPtr<IWICStream> stream;
                        ComPtr<IWICBitmapEncoder> enc;
                        ComPtr<IWICBitmapFrameEncode> frame;
                        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
                        if (SUCCEEDED(wic->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(file.c_str(), GENERIC_WRITE)) &&
                            SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
                            SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
                            SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr)) &&
                            SUCCEEDED(frame->SetSize(w, h)) && SUCCEEDED(frame->SetPixelFormat(&fmt)) &&
                            SUCCEEDED(frame->WritePixels(h, w * 4, (UINT)px.size(), px.data())) &&
                            SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit()))
                            result = file;
                    }
                }
            }
        }
    }
    DeleteObject(hbmp);
    return result;
}

class Player {
public:
    ~Player() { stopAndJoin(); }

    // Folder and options; safe to call again when the INI changes (the playlist is rebuilt).
    void configure(const std::wstring& folder, bool shuffle, bool subfolders, bool cover = true) {
        std::lock_guard<std::mutex> g(m_);
        const auto full = absoluteFolder(folder);
        if (full == folder_ && shuffle == shuffle_ && subfolders == subfolders_ && cover == readCover_ && started_) return;
        folder_ = full; shuffle_ = shuffle; subfolders_ = subfolders;
        readCover_ = cover;
        ring_.clear();
        dirty_ = true;
        jump_ = 0; hasJump_ = true;  // new folder: start over with its first track
        ready_.notify_all();
    }

    // gainMode: 0 off, 1 track, 2 album. repeatCount: plays added by the repeat toggle, 0 = until turned off.
    // An empty cache path turns the background loudness pass off.
    void setOptions(int gainMode, int repeatCount, const std::wstring& loudnessCache) {
        gainMode_ = std::clamp(gainMode, 0, 2);
        repeatCount_ = std::clamp(repeatCount, 0, 99);
        {
            std::lock_guard<std::mutex> g(m_);
            if (loudnessCache != cachePath_) {
                cachePath_ = loudnessCache;
                if (!cachePath_.empty()) cache_.open(cachePath_);
            }
            loudness_ = !cachePath_.empty();
        }
        analyzeWake_.notify_all();
    }

    void start() {
        if (started_) return;
        started_ = true;
        thread_ = std::thread([this] { run(); });
        analyzer_ = std::thread([this] { analyze(); });
    }

    void command(LONG cmd) {
        std::lock_guard<std::mutex> g(m_);
        if (cmd & kPlay) { playing_ = true; ready_.notify_all(); }
        if (cmd & kPause) playing_ = false;
        if (cmd & (kNext | kPrev)) {
            if (!list_.empty() || dirty_) {
                ring_.clear();
                jump_ = (cmd & kNext) ? 1 : -1;
                hasJump_ = true;
                ++seekRevision_;
                ready_.notify_all();
            }
        }
    }

    // Moves the current track by `milliseconds` (negative = back). Past the end skips to the next track.
    void seekBy(long long milliseconds) {
        if (!milliseconds) return;
        std::lock_guard<std::mutex> g(m_);
        if (list_.empty()) return;
        seekDelta_ += milliseconds;
        ready_.notify_all();
    }

    // Repeat the current track: off -> on (RepeatCount times, or until turned off) -> off. Returns the new state.
    int toggleRepeat() {
        const int next = repeatLeft_.load() != 0 ? 0 : (repeatCount_.load() == 0 ? -1 : repeatCount_.load());
        repeatLeft_ = next;
        return next;
    }
    int repeatState() const { return repeatLeft_.load(); }

    // Shuffle for this session only; SpotifyRadio.ini is unchanged. The current track keeps playing.
    bool toggleShuffle() {
        std::lock_guard<std::mutex> g(m_);
        shuffled_ = !shuffled_;
        if (list_.empty()) return shuffled_;
        const std::wstring current = list_[index_ % list_.size()];
        if (shuffled_) {
            std::random_device rd;
            std::shuffle(list_.begin(), list_.end(), std::mt19937(rd()));
            const auto at = std::find(list_.begin(), list_.end(), current);
            if (at != list_.end()) std::iter_swap(list_.begin(), at);
            index_ = 0;
        } else {
            std::sort(list_.begin(), list_.end());
            index_ = static_cast<size_t>(std::find(list_.begin(), list_.end(), current) - list_.begin()) % list_.size();
        }
        return shuffled_;
    }
    bool shuffled() {
        std::lock_guard<std::mutex> g(m_);
        return shuffled_;
    }

    // The ReplayGain or measured gain of the track being played; false when neither is known.
    bool trackGain(float& linear) const {
        if (!gainKnown_.load(std::memory_order_relaxed)) return false;
        linear = std::pow(10.0f, gainDb_.load(std::memory_order_relaxed) / 20.0f);
        return true;
    }

    // Up to `frames` stereo frames of music at 44.1 kHz. 0 while paused or when the decoder is behind.
    size_t read(short* out, size_t frames) {
        bool busy = false;
        return read(out, frames, busy, false);
    }

    size_t read(short* out, size_t frames, bool& busy, bool nonblocking = true) {
        busy = false;
        if (!playing_) return 0;
        std::unique_lock<std::mutex> g(m_, std::defer_lock);
        if (nonblocking) {
            if (!g.try_lock()) { busy = true; return 0; }
        } else g.lock();
        if (!playing_) return 0;
        const size_t n = (std::min)(frames, ring_.size() / 2);
        for (size_t i = 0; i < 2 * n; ++i) { out[i] = ring_.front(); ring_.pop_front(); }
        played_ += n;
        if (n) ready_.notify_all();
        return n;
    }

    void publish(Bridge& b) {
        std::string title, artist;
        std::wstring cover;
        long long dur;
        size_t count;
        uint64_t trackId;
        {
            std::lock_guard<std::mutex> g(m_);
            title = title_; artist = artist_; cover = cover_; dur = durMs_; count = list_.size(); trackId = trackId_;
        }
        InterlockedExchange(&b.tracks, static_cast<LONG>(count));
        InterlockedExchange(&b.status, count == 0 ? 0 : (playing_ ? 3 : 2));
        InterlockedExchange64(&b.posMs, static_cast<LONG64>(played_.load() * 1000 / kRate));
        InterlockedExchange64(&b.durMs, dur);
        InterlockedExchange64(&b.stamp, static_cast<LONG64>(GetTickCount64()));
        if (trackId != shownTrack_) {
            InterlockedIncrement(&b.serial);  // odd: being written
            MemoryBarrier();
            copyText(b.title, sizeof b.title, title);
            copyText(b.artist, sizeof b.artist, artist);
            wcsncpy_s(b.cover, cover.c_str(), _TRUNCATE);
            MemoryBarrier();
            InterlockedIncrement(&b.serial);
            shownTrack_ = trackId;
        }
    }

    // For the radio wheel's song lines.
    void current(std::string& title, std::string& artist) {
        std::lock_guard<std::mutex> g(m_);
        title = title_; artist = artist_;
    }

    bool playing() const { return playing_; }
    uint64_t seekRevision() const { return seekRevision_.load(std::memory_order_relaxed); }
    size_t trackCount() {
        std::lock_guard<std::mutex> g(m_);
        return list_.size();
    }

private:
    void stopAndJoin() {
        { std::lock_guard<std::mutex> g(m_); stop_ = true; }
        ready_.notify_all();
        analyzeWake_.notify_all();
        if (thread_.joinable()) thread_.join();
        if (analyzer_.joinable()) analyzer_.join();
    }

    void rebuild() {
        std::wstring folder;
        bool shuffle, sub;
        {
            std::lock_guard<std::mutex> g(m_);
            folder = folder_; shuffle = shuffle_; sub = subfolders_;
            dirty_ = false;
        }
        std::vector<std::wstring> files;
        scan(folder, sub, files);
        std::sort(files.begin(), files.end());
        if (shuffle) {
            std::random_device rd;
            std::shuffle(files.begin(), files.end(), std::mt19937(rd()));
        }
        std::lock_guard<std::mutex> g(m_);
        list_ = std::move(files);
        shuffled_ = shuffle;
        index_ = 0;
        if (list_.empty()) {
            ring_.clear();
            if (!cover_.empty()) DeleteFileW(cover_.c_str());
            cover_.clear();
            title_.clear();
            artist_.clear();
            durMs_ = 0;
            played_ = 0;
            ++trackId_;
        }
        analyzeWake_.notify_all();
    }

    // Moves index_ for a skip. Previous restarts the track when more than 3 s in.
    void applyJump() {
        int jump;
        long long played;
        {
            std::lock_guard<std::mutex> g(m_);
            jump = jump_; hasJump_ = false; jump_ = 0;
            seekDelta_ = 0;
            played = played_;
            if (jump == 0 || list_.empty()) return;
            ring_.clear();
            const long long n = static_cast<long long>(list_.size());
            if (jump < 0 && played <= 3 * static_cast<long long>(kRate))
                index_ = static_cast<size_t>((static_cast<long long>(index_) + n - 1) % n);
            else if (jump > 0) index_ = static_cast<size_t>((static_cast<long long>(index_) + 1) % n);
        }
    }

    bool interrupted() const { return stop_ || dirty_ || hasJump_; }

    void run() {
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return;
        if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) {
            CoUninitialize();
            return;
        }
        size_t failures = 0;
        std::unique_ptr<Decoder> prepared;
        std::wstring preparedPath;
        while (!stop_) {
            if (dirty_) { prepared.reset(); rebuild(); failures = 0; }
            std::wstring path;
            {
                std::lock_guard<std::mutex> g(m_);
                if (list_.empty()) path.clear(); else path = list_[index_ % list_.size()];
            }
            if (path.empty()) {
                std::unique_lock<std::mutex> lock(m_);
                ready_.wait(lock, [&] { return stop_.load() || dirty_.load(); });
                continue;
            }
            if (hasJump_) {
                // A skip that arrived while the decoder was between tracks.
                prepared.reset();
                applyJump();
                std::lock_guard<std::mutex> g(m_);
                if (list_.empty()) continue;
                path = list_[index_ % list_.size()];
            }
            if (prepared && preparedPath != path) prepared.reset(); // shuffle changed the order meanwhile
            auto decoder = prepared ? std::move(prepared) : openDecoder(path);
            prepared.reset();
            const bool ended = decoder && playOne(path, *decoder);
            decoder.reset();
            if (stop_) break;
            if (dirty_) continue;
            if (hasJump_) { applyJump(); failures = 0; continue; }
            if (ended) {
                std::wstring next;
                bool again;
                {
                    std::lock_guard<std::mutex> g(m_);
                    again = repeatLeft_ != 0;
                    next = list_[(index_ + (again ? 0 : 1)) % list_.size()];
                }
                // Open only the upcoming decoder while the outgoing PCM drains.
                prepared = openDecoder(next);
                preparedPath = next;
                std::unique_lock<std::mutex> g(m_);
                ready_.wait(g, [&] { return ring_.empty() || interrupted(); });
                if (interrupted()) continue;
                if (again) {
                    if (repeatLeft_ > 0) --repeatLeft_;
                } else {
                    index_ = (index_ + 1) % list_.size();
                }
                failures = 0;
                continue;
            }
            std::printf("[folder] Windows could not decode: %ls\n", path.c_str());
            std::unique_lock<std::mutex> g(m_);
            if (dirty_ || hasJump_) continue;
            ring_.clear();
            if (!list_.empty()) index_ = (index_ + 1) % list_.size();
            if (++failures >= list_.size()) {
                const auto oldCover = std::move(cover_);
                cover_.clear(); title_.clear(); artist_.clear();
                durMs_ = 0; played_ = 0; playing_ = false;
                ++trackId_;
                g.unlock();
                if (!oldCover.empty()) DeleteFileW(oldCover.c_str());
                std::printf("[folder] No playable files. Check the folder or restart after replacing the files.\n");
                g.lock();
                ready_.wait(g, [&] { return stop_ || dirty_ || hasJump_ || playing_; });
                failures = 0;
            }
        }
        prepared.reset();
        if (!cover_.empty()) DeleteFileW(cover_.c_str());
        MFShutdown();
        CoUninitialize();
    }

    void chooseGain(const std::wstring& path, const Decoder& decoder) {
        float db = 0;
        bool known = false;
        const int mode = gainMode_.load();
        if (mode) {
            const auto gains = decoder.gains.hasTrack || decoder.gains.hasAlbum ? decoder.gains : replay_gain::read(path);
            known = replay_gain::choose(gains, mode, db);
        }
        if (!known && loudness_) known = cache_.find(path, db);
        gainDb_ = db;
        gainKnown_ = known;
    }

    void publishTrack(const std::wstring& path, const Decoder& decoder) {
        Tags tags = readTags(path);
        if (!decoder.title.empty()) tags.title = decoder.title;
        if (!decoder.artist.empty()) tags.artist = decoder.artist;
        if (interrupted()) return;
        std::wstring cover = readCover_ ? extractCover(path) : std::wstring{};
        bool publish;
        {
            std::lock_guard<std::mutex> g(m_);
            publish = !interrupted();
            if (publish) {
                if (!cover_.empty() && cover_ != cover) DeleteFileW(cover_.c_str());
                title_ = utf8(tags.title); artist_ = utf8(tags.artist); cover_ = cover;
                durMs_ = decoder.durationMs();
                ++trackId_;
            }
        }
        if (!publish && !cover.empty()) DeleteFileW(cover.c_str());
    }

    // Prime audio ahead of shell properties. Existing PCM can play while the decoder reads tags and the optional cover.
    bool playOne(const std::wstring& path, Decoder& decoder) {
        constexpr size_t ringCap = 2 * 33000;
        constexpr size_t metadataLead = 2 * 13230; // 300 ms decoded before optional cover work.
        constexpr size_t chunk = 4096;
        std::vector<short> pcm(chunk * 2);
        size_t decoded = 0;
        bool published = false;
        played_ = 0;
        seekDelta_ = 0; // a seek pressed while the previous track drained belongs to that track
        chooseGain(path, decoder);
        while (!interrupted()) {
            if (const long long delta = seekDelta_.exchange(0)) {
                const long long duration = decoder.durationMs();
                const long long target = (std::max)(0LL, played_.load() * 1000 / static_cast<long long>(kRate) + delta);
                if (duration > 0 && target >= duration - 500) return true; // past the end: the next track
                if (decoder.seek(target)) {
                    std::lock_guard<std::mutex> g(m_);
                    ring_.clear();
                    played_ = target * static_cast<long long>(kRate) / 1000;
                    ++seekRevision_;
                }
            }
            size_t got = 0;
            if (!decoder.read(pcm.data(), chunk, got)) return decoded != 0;
            if (!got) break;
            const size_t count = got * 2;
            size_t done = 0;
            while (done < count) {
                std::unique_lock<std::mutex> lock(m_);
                ready_.wait(lock, [&] { return ring_.size() < ringCap || interrupted() || seekDelta_ != 0; });
                if (interrupted() || seekDelta_ != 0) break;
                const size_t take = (std::min)(ringCap - ring_.size(), count - done);
                ring_.insert(ring_.end(), pcm.data() + done, pcm.data() + done + take);
                done += take;
                if (!published) {
                    decoded += take;
                    if (decoded >= metadataLead) {
                        lock.unlock();
                        publishTrack(path, decoder);
                        published = true;
                    }
                }
            }
        }
        if (!published && decoded && !interrupted()) publishTrack(path, decoder);
        return decoded != 0;
    }

    // Measures files without ReplayGain once, slowly, and stores the result in loudness.txt.
    void analyze() {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE);
        if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return;
        if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) { CoUninitialize(); return; }
        std::vector<std::wstring> done;
        while (!stop_) {
            std::vector<std::wstring> order;
            {
                std::unique_lock<std::mutex> g(m_);
                analyzeWake_.wait_for(g, std::chrono::seconds(5), [&] { return stop_.load(); });
                if (stop_) break;
                if (!loudness_ || list_.empty()) continue;
                // Upcoming tracks first.
                for (size_t i = 1; i <= list_.size(); ++i) order.push_back(list_[(index_ + i) % list_.size()]);
            }
            for (const auto& path : order) {
                if (stop_ || dirty_) break;
                if (std::find(done.begin(), done.end(), path) != done.end()) continue;
                done.push_back(path);
                float cached = 0;
                if (cache_.find(path, cached)) continue;
                const int mode = gainMode_.load();
                if (mode && extensionOf(path) != L"ogg" && extensionOf(path) != L"oga") {
                    float tagged = 0;
                    if (replay_gain::choose(replay_gain::read(path), mode, tagged)) continue;
                }
                measure(path);
                break; // one file per wake-up keeps the pass light
            }
        }
        MFShutdown();
        CoUninitialize();
    }

    void measure(const std::wstring& path) {
        auto decoder = openDecoder(path);
        if (!decoder) return;
        const int mode = gainMode_.load();
        float tagged = 0;
        if (mode && replay_gain::choose(decoder->gains, mode, tagged)) return; // OGG with tags
        loudness::Meter meter;
        std::vector<short> pcm(2 * 8192);
        for (;;) {
            if (stop_ || dirty_) return;
            size_t got = 0;
            if (!decoder->read(pcm.data(), 8192, got)) return;
            if (!got) break;
            meter.add(pcm.data(), got);
            Sleep(2);
        }
        double lufs = 0;
        if (!meter.integrated(lufs)) return;
        const float gain = loudness::gainFor(lufs);
        cache_.store(path, gain);
        std::printf("[folder] Measured %.1f LUFS, gain %+.1f dB: %ls\n", lufs, gain, path.c_str());
    }

    std::mutex m_;
    std::condition_variable ready_, analyzeWake_;
    std::deque<short> ring_;
    std::vector<std::wstring> list_;
    size_t index_ = 0;
    std::wstring folder_;
    bool shuffle_ = true, subfolders_ = true, shuffled_ = false;
    std::string title_, artist_;
    std::wstring cover_;
    long long durMs_ = 0;
    int jump_ = 0;
    std::atomic<bool> hasJump_{false}, dirty_{true}, stop_{false}, playing_{false};
    std::atomic<long long> played_{0};  // stereo frames the mixer has taken from the current track
    std::atomic<long long> seekDelta_{0};
    std::atomic<uint64_t> seekRevision_{0};
    std::atomic<int> gainMode_{1}, repeatCount_{0}, repeatLeft_{0};
    std::atomic<float> gainDb_{0};
    std::atomic<bool> gainKnown_{false};
    std::atomic<bool> loudness_{false};
    std::wstring cachePath_;
    loudness::Cache cache_;
    bool started_ = false;
    std::thread thread_, analyzer_;
    std::atomic<bool> readCover_{true};
    uint64_t trackId_ = 0, shownTrack_ = 0;
};

}  // namespace folder_radio
