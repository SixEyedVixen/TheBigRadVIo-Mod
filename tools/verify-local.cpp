#define main spotifyRadioMain
#include "../src/spatial-radio/SpatialAudio.cpp"
#undef main
#include <cassert>
#include <functional>
#include <set>

static bool until(const std::function<bool()>& check, unsigned timeout = 2500) {
    const auto end = GetTickCount64() + timeout;
    do {
        if (check()) return true;
        Sleep(10);
    } while (GetTickCount64() < end);
    return false;
}

static void verifyRenderQueue() {
    SpotifyRenderQueue queue;
    constexpr auto period = SpotifyRenderQueue::framesPer10ms;
    assert(queue.empty() && !queue.ready() && !queue.fits(0));
    for (unsigned i = 0; i < 3; ++i) queue.submitted(period);
    assert(queue.ready() && queue.queuedFrames() == 3 * period);
    queue.retire(1);
    assert(queue.queuedFrames() == period && queue.nextSlot() == 3);
    queue.submitted(2 * period);
    queue.retire(1);
    assert(queue.queuedFrames() == 2 * period);
    for (unsigned i = 0; i < 5; ++i) queue.underrun();
    assert(queue.prerollFrames() == 6 * period && !queue.ready());
    assert(queue.fits(6 * period) && !queue.fits(7 * period));
    queue.submitted(6 * period);
    assert(queue.ready() && !queue.fits(period));
    queue.retire(0);
    assert(queue.empty() && queue.fits(SpotifyRenderQueue::slotFrames) &&
           !queue.fits(SpotifyRenderQueue::slotFrames + 1));
    std::puts("Render queue PASS: frame limits, FIFO retirement and adaptive pre-roll.");
}

static void verifySpatialSampleAge() {
    SpatialBridge bridge{};
    SpatialReader reader;
    const auto live = [&](ULONGLONG age) {
        return reader.read(bridge, static_cast<ULONGLONG>(bridge.tick) + age).gain.left != 0;
    };
    assert(!live(0));
    publishSpatial(bridge, {1, 1}, true, false, false, false, true);
    assert(live(399) && live(900) && live(2200) && !live(2501));
    // The writer updates mode and gain independently. The consumer must keep
    // the last coherent state through an in-flight update.
    const auto stable = bridge.mode;
    InterlockedExchange(&bridge.mode, stable | spatialWriting | cinematicMode);
    const auto pending = reader.read(bridge);
    assert(pending.gain.left == 1 && !(pending.mode & cinematicMode));
    InterlockedExchange(&bridge.mode, stable);
    setSpatialPause(bridge, 2);
    assert(!live(100) && !live(900));
    setSpatialPause(bridge, 0);
    assert(!live(150));
    setSpatialPause(bridge, 1);
    assert(live(900));
    publishSpatial(bridge, {}, true, false, false, true, true);
    assert(!live(0) && !live(900));
    publishSpatial(bridge, {}, true, false, false, false, false);
    assert(!live(0));
    publishSpatial(bridge, {}, true, false, false, false, true); // Retuning or stock power gate.
    assert(!live(900));
    publishSpatial(bridge, {0.1f, 0.1f}, false, false, false, false, true); // Exterior.
    assert(live(399) && !live(401));
    std::puts("Spatial sample age PASS: coherent publication, bounded cabin gaps, exterior expiry, power, mute and pause.");
}

static void verifyGainParity(const std::wstring& root) {
    using namespace spotify_radio;
    const auto ini = root + L"\\volume.ini";
    auto write = [&](const wchar_t* section, const wchar_t* key, const wchar_t* value) {
        assert(WritePrivateProfileStringW(section, key, value, ini.c_str()));
    };
    write(L"Spatial", L"RadioVolume", L"0.75");
    write(L"YTMDesktop", L"MasterVolume", L"75 ; numeric percent");
    write(L"YTMRs", L"MasterVolume", L"75");
    const auto almostEqual = [](float a, float b) { return std::abs(a - b) < 0.00001f; };
    for (const auto source : {AudioSource::Mode::Spotify, AudioSource::Mode::YTMusicDesktop,
                              AudioSource::Mode::YTMRs, AudioSource::Mode::Folder}) {
        const auto settings = SpatialSettings::load(ini.c_str(), source);
        assert(almostEqual(settings.radioVolume, 0.75f) && settings.range == 35.0f);
        const unsigned frames = source == AudioSource::Mode::Folder ? 882 : 441;
        const auto exterior = spatialGain({8, 0, 0}, {}, {}, {1, 0, 0}, false, true, settings.range);
        assert(exterior.right > 0 &&
               spatialGain({34.9f, 0, 0}, {}, {}, {1, 0, 0}, false, true, settings.range).right > 0 &&
               spatialGain({35, 0, 0}, {}, {}, {1, 0, 0}, false, true, settings.range).right == 0);
        SpatialProcessor reference(settings), viceHook(settings), vise(settings);
        SpatialBridge regular{}, delayed{};
        SpatialReader regularReader, delayedReader;
        std::array<short, 1764> input{}, expected{}, outputVice{}, outputVise{};
        double sumVice = 0, sumVise = 0;
        int peak = 0, maxBoundary = 0;
        short previousRight = 0;
        for (unsigned block = 0; block < 420; ++block) {
            const bool cabin = block < 260;
            const bool dialogue = block >= 80 && block < 145;
            const bool cinematic = block >= 170 && block < 195;
            const auto gain = cabin ? StereoGain{1, 1} : exterior;
            LONG flags = (cabin ? cabinMode : 0) | (dialogue ? dialogueMode : 0) | (cinematic ? cinematicMode : 0);
            const auto age = cabin ? 80 + (block * 71ull) % 1531 : 80;
            const int amplitude = block < 205 ? 9600 : 30400;
            for (unsigned sample = 0; sample < 2 * frames; ++sample)
                input[sample] = static_cast<short>(amplitude * std::sin(0.047 * (block * 2 * frames + sample)));
            publishSpatial(regular, gain, cabin, dialogue, cinematic, false, true);
            publishSpatial(delayed, gain, cabin, dialogue, cinematic, false, true);
            const auto a = regularReader.read(regular, static_cast<ULONGLONG>(regular.tick) + 80);
            const auto b = delayedReader.read(delayed, static_cast<ULONGLONG>(delayed.tick) + age);
            if (age > spatialSampleMaxAge) assert(b.holdingCabin && !b.expiredAudible);
            assert(reference.render(input.data(), expected.data(), frames, gain, flags));
            assert(viceHook.render(input.data(), outputVice.data(), frames, a.gain, a.mode));
            assert(vise.render(input.data(), outputVise.data(), frames, b.gain, b.mode));
            assert(expected == outputVice && outputVice == outputVise);
            if (block) maxBoundary = (std::max)(maxBoundary, std::abs(int(outputVise[1]) - previousRight));
            previousRight = outputVise[2 * frames - 1];
            for (unsigned i = 0; i < 2 * frames; ++i) {
                sumVice += double(outputVice[i]) * outputVice[i];
                sumVise += double(outputVise[i]) * outputVise[i];
                peak = (std::max)(peak, std::abs(int(outputVise[i])));
            }
        }
        assert(sumVice > 0 && peak <= static_cast<int>(0.94f * 32767) && maxBoundary < 4300);
        std::printf("Volume parity PASS: source=%d ViceHook/VISE %.2f dB, peak=%d, max boundary=%d.\n",
            static_cast<int>(source), 10 * std::log10(sumVise / sumVice), peak, maxBoundary);
    }
    const RadioVolumeSetting desktop(AudioSource::Mode::Spotify), ytm(AudioSource::Mode::YTMusicDesktop);
    const RadioVolumeSetting ytmRs(AudioSource::Mode::YTMRs);
    std::atomic<float> volume{desktop.read(ini.c_str())};
    desktop.adjust(ini.c_str(), 0.05f, volume);
    assert(almostEqual(volume.load(), 0.8f) && almostEqual(desktop.read(ini.c_str()), 0.8f));
    assert(almostEqual(ytm.read(ini.c_str()), 0.75f) && almostEqual(ytmRs.read(ini.c_str()), 0.75f));
    volume.store(ytm.read(ini.c_str()));
    ytm.adjust(ini.c_str(), 0.05f, volume);
    assert(almostEqual(volume.load(), 0.8f) && almostEqual(ytm.read(ini.c_str()), 0.8f));
    assert(almostEqual(ytmRs.read(ini.c_str()), 0.75f));
    volume.store(ytmRs.read(ini.c_str()));
    ytmRs.adjust(ini.c_str(), 0.05f, volume);
    assert(almostEqual(volume.load(), 0.8f) && almostEqual(ytmRs.read(ini.c_str()), 0.8f));
    assert(almostEqual(ytm.read(ini.c_str()), 0.8f));
    write(L"YTMDesktop", L"MasterVolume", L"150");
    assert(almostEqual(ytm.read(ini.c_str()), 1.5f) && almostEqual(ytmRs.read(ini.c_str()), 0.8f) &&
           almostEqual(desktop.read(ini.c_str()), 0.8f));
    write(L"YTMDesktop", L"MasterVolume", L"202");
    assert(ytm.read(ini.c_str()) == 2.0f && almostEqual(ytmRs.read(ini.c_str()), 0.8f));
    write(L"YTMRs", L"MasterVolume", L"202");
    assert(ytmRs.read(ini.c_str()) == 2.0f);
    write(L"YTMRs", L"MasterVolume", L"75");
    write(L"YTMDesktop", L"MasterVolume", L"75");
    write(L"Spatial", L"InteriorVolume", L"2.0");
    write(L"Spatial", L"TargetRms", L"0");
    const auto boosted = SpatialSettings::load(ini.c_str(), AudioSource::Mode::YTMusicDesktop);
    SpatialProcessor limiter(boosted);
    std::array<short, 882> loud{}, limited{};
    loud.fill(32767);
    for (unsigned i = 0; i < 200; ++i)
        assert(limiter.render(loud.data(), limited.data(), 441, {1, 1}, cabinMode));
    assert(limited.back() >= static_cast<int>(0.93f * 32767) &&
           limited.back() <= static_cast<int>(0.94f * 32767));
    std::puts("Volume headroom PASS: 200% YTMDesktop and maximum cabin gain remain under the PCM limit.");
    write(L"YTMDesktop", L"MasterVolume", L"150invalid");
    assert(ytm.read(ini.c_str()) == 1.0f);
}

static void verifyWasapiEvents() {
    assert(SUCCEEDED(RoInitialize(RO_INIT_MULTITHREADED)));
    {
        std::array<short, 2 * 8820> silence{};
        FolderOutput output;
        assert(SUCCEEDED(output.open()));
        const WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 44100, 176400, 4, 16, 0};
        ComPtr<IAudioClient> capture;
        HANDLE ready = nullptr;
        assert(SUCCEEDED(configureSpotifyCapture(GetCurrentProcessId(), format, capture, ready)) && ready);
        ComPtr<IAudioCaptureClient> reader;
        assert(SUCCEEDED(capture->GetService(IID_PPV_ARGS(&reader))));
        assert(SUCCEEDED(capture->Start()));
        XAUDIO2_BUFFER buffer{};
        buffer.AudioBytes = sizeof silence;
        buffer.pAudioData = reinterpret_cast<const BYTE*>(silence.data());
        assert(SUCCEEDED(output.source->SubmitSourceBuffer(&buffer)));
        assert(SUCCEEDED(output.source->Start()));
        assert(until([&] {
            UINT32 frames = 0;
            return WaitForSingleObject(ready, 30) == WAIT_OBJECT_0 &&
                   SUCCEEDED(reader->GetNextPacketSize(&frames)) && frames > 0;
        }));
        assert(SUCCEEDED(capture->Stop()));
        reader.Reset();
        capture.Reset();
        CloseHandle(ready);
    }
    RoUninitialize();
    std::puts("WASAPI PASS: process loopback signalled its event and supplied audio frames.");
}

static void verifyPlaylist(const std::wstring& root) {
    using namespace folder_radio;
    const auto name = [](Player& player) {
        std::string title, artist;
        player.current(title, artist);
        return title;
    };
    Player player;
    player.configure(root + L"\\mixed", false, false, false);
    player.start();
    player.command(kPlay);
    assert(until([&] { return name(player) == "02-first"; }));
    assert(player.trackCount() == 2); // one damaged file, one real track
    player.configure(root + L"\\mixed", false, true, false);
    assert(until([&] { return player.trackCount() == 3 && name(player) == "02-first"; }));
    player.command(kNext);
    assert(until([&] { return name(player) == "03-second"; }));
    player.command(kPrev);
    assert(until([&] { return name(player) == "02-first"; }));
    std::array<short, 1764> input{};
    player.command(kPause);
    assert(player.read(input.data(), 882) == 0);
    player.command(kPlay);
    assert(until([&] { return player.read(input.data(), 882) > 0; }));
    player.configure(root + L"\\empty", false, true, false);
    assert(until([&] { return player.trackCount() == 0 && name(player).empty(); }));
    player.configure(root + L"\\bad", false, true, false);
    assert(until([&] { return player.trackCount() == 2 && !player.playing() && name(player).empty(); }));
    assert(player.read(input.data(), 882) == 0);
    std::set<std::string> shuffled;
    for (unsigned run = 0; run < 20 && shuffled.size() < 2; ++run) {
        Player trial;
        trial.configure(root + L"\\mixed", true, true, false);
        trial.start();
        trial.command(kPlay);
        assert(until([&] { return !name(trial).empty(); }));
        shuffled.insert(name(trial));
    }
    assert(shuffled == std::set<std::string>({"02-first", "03-second"}));
    std::puts("Playlist PASS: ordered, recursive, shuffled, next, previous, pause, damaged and empty.");
}

static void verifyFolderOutput(const std::wstring& root) {
    using namespace folder_radio;
    const auto ini = root + L"\\SpotifyRadio.ini";
    assert(sourceFolder(ini) == root + L"\\silent");
    const auto pid = GetCurrentProcessId();
    const HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, radioStopName(pid).c_str());
    assert(stop);
    const auto wheelName = L"Local\\LarpSpotifyRadio-" + std::to_wstring(pid);
    const HANDLE wheelMap = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                               sizeof(DesktopBridge), wheelName.c_str());
    assert(wheelMap && GetLastError() != ERROR_ALREADY_EXISTS);
    auto* wheel = static_cast<DesktopBridge*>(MapViewOfFile(wheelMap, FILE_MAP_WRITE, 0, 0, sizeof(DesktopBridge)));
    assert(wheel);
    wheel->magic = 0x53505231;
    wheel->pauseStatus = 1;
    const RadioLifetime lifetime(pid);
    SpatialBridge spatial{};
    int result = -1;
    std::thread helper([&] { result = runFolderMode(pid, lifetime, &spatial, ini); });
    const auto folderName = L"Local\\LarpRadioFolder-" + std::to_wstring(pid);
    HANDLE mapping = nullptr;
    assert(until([&] {
        publishSpatial(spatial, {1, 1}, true, false, false, false, true);
        mapping = OpenFileMappingW(FILE_MAP_WRITE, FALSE, folderName.c_str());
        return mapping != nullptr;
    }));
    auto* bridge = static_cast<Bridge*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, sizeof(Bridge)));
    assert(bridge);
    const auto pos = [&] { return InterlockedCompareExchange64(&bridge->posMs, 0, 0); };
    const auto cabin = [&] { publishSpatial(spatial, {1, 1}, true, false, false, false, true); };
    assert(until([&] { cabin(); return bridge->status == 3 && pos() >= 120; }));
    InterlockedExchange(&bridge->cmd, kPause);
    assert(until([&] { cabin(); return bridge->status == 2; }));
    const auto paused = pos();
    Sleep(160);
    assert(pos() == paused);
    cabin();
    InterlockedExchange(&bridge->cmd, kPlay);
    assert(until([&] { cabin(); return bridge->status == 3 && pos() > paused; }));
    const auto signalDevice = [&](uint32_t serial, spotify_radio::DeviceTransport state) {
        InterlockedExchange64(&wheel->tick, static_cast<LONG64>(GetTickCount64()));
        InterlockedExchange(&wheel->deviceTransport, static_cast<LONG>(spotify_radio::deviceTransportWord(serial, state)));
    };
    signalDevice(1, spotify_radio::DeviceTransport::Stopped);
    assert(until([&] { cabin(); return bridge->status == 2; }));
    const auto devicePaused = pos();
    for (unsigned i = 0; i < 15; ++i) { cabin(); Sleep(10); }
    assert(pos() == devicePaused);
    signalDevice(2, spotify_radio::DeviceTransport::Listening);
    assert(until([&] { cabin(); return bridge->status == 3 && pos() > devicePaused; }));

    InterlockedExchange(&bridge->cmd, kPause);
    assert(until([&] { cabin(); return bridge->status == 2; }));
    const auto manuallyPaused = pos();
    signalDevice(3, spotify_radio::DeviceTransport::Idle);
    for (unsigned i = 0; i < 15; ++i) { cabin(); Sleep(10); }
    signalDevice(4, spotify_radio::DeviceTransport::Listening);
    for (unsigned i = 0; i < 15; ++i) { cabin(); Sleep(10); }
    assert(bridge->status == 2 && pos() == manuallyPaused);
    InterlockedExchange(&bridge->cmd, kPlay);
    assert(until([&] { cabin(); return bridge->status == 3 && pos() > manuallyPaused; }));
    const auto nextPositionSample = [&] {
        const auto previous = InterlockedCompareExchange64(&bridge->stamp, 0, 0);
        assert(until([&] {
            cabin();
            return InterlockedCompareExchange64(&bridge->stamp, 0, 0) > previous;
        }));
    };
    setSpatialPause(spatial, 2);
    nextPositionSample();
    nextPositionSample(); // The control and render workers have both observed the pause.
    const auto gamePaused = pos();
    setSpatialPause(spatial, 0); // A transient unavailable sample must not unmute the voice.
    nextPositionSample();
    assert(spatialPaused(spatial) && pos() == gamePaused);
    setSpatialPause(spatial, 1);
    assert(until([&] { cabin(); return !spatialPaused(spatial) && pos() > gamePaused; }));
    for (unsigned i = 0; i < 32; ++i) {
        publishSpatial(spatial, {}, false, false, false, false, true);
        Sleep(10);
    }
    const auto outside = pos();
    for (unsigned i = 0; i < 16; ++i) {
        publishSpatial(spatial, {}, false, false, false, false, true);
        Sleep(10);
    }
    assert(pos() == outside);
    assert(until([&] {
        publishSpatial(spatial, {0.3f, 0.6f}, false, false, false, false, true);
        return pos() > outside;
    }));
    SetEvent(stop);
    helper.join();
    assert(result == 0);
    UnmapViewOfFile(bridge);
    CloseHandle(mapping);
    UnmapViewOfFile(wheel);
    CloseHandle(wheelMap);
    CloseHandle(stop);
    std::puts("Folder output PASS: real XAudio2, pause/resume, personal device transport and cabin/exterior/range transitions.");
}

int wmain(int argc, wchar_t** argv) {
    assert(argc == 2);
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    verifyRenderQueue();
    verifySpatialSampleAge();
    verifyGainParity(argv[1]);
    verifyWasapiEvents();
    verifyPlaylist(argv[1]);
    assert(checkSpatialProcessor());
    verifyFolderOutput(argv[1]);
    return 0;
}
