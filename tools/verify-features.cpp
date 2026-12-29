// Self-test for the controls presets, source cycling, ReplayGain tags and loudness measurement.
#include <windows.h>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

static SHORT keys[256];
static SHORT mockKey(int key) { return key >= 0 && key < 256 ? keys[key] : 0; }
#define GetAsyncKeyState mockKey
#include "../src/radio-trial/RadioControls.h"
#include "../src/radio-trial/StockRadioVolume.h"
#undef GetAsyncKeyState
#include "../src/radio-trial/LockEntry.h"
#include "../src/radio-trial/StationSkip.h"
#include "../src/spatial-radio/AudioSource.h"
#include "../src/spatial-radio/ControlBridge.h"
#include "../src/spatial-radio/ReplayGain.h"
#include "../src/spatial-radio/Loudness.h"

#pragma comment(lib, "xinput.lib")

#define CHECK(x) do { if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static std::wstring writeIni(const wchar_t* name, const char* text) {
    wchar_t folder[MAX_PATH]{};
    GetTempPathW(MAX_PATH, folder);
    std::wstring path = std::wstring(folder) + name;
    FILE* f = nullptr;
    _wfopen_s(&f, path.c_str(), L"wb");
    std::fputs(text, f);
    std::fclose(f);
    return path;
}

static int sonyPadTest() {
    using namespace radio_pad;
    uint32_t state = 0;
    // D-Pad left + Triangle, then L1 + R3, at the place each connection puts the buttons.
    const auto at = [&](const SonyModel& model, uint8_t id, size_t place) {
        std::vector<uint8_t> report(model.reportBytes, 0);
        report[0] = id;
        report[place] = 0x86;
        report[place + 1] = 0x81;
        return sonyReport(model, report.data(), report.size(), state) && state ==
            (kSonyConnected | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_Y | XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_THUMB);
    };
    CHECK(at({false, 64}, 0x01, 5));  // DualShock 4, USB
    CHECK(at({false, 547}, 0x01, 5)); // Bluetooth, before a game turns the full reports on
    CHECK(at({false, 547}, 0x11, 7)); // Bluetooth, full
    CHECK(at({true, 64}, 0x01, 8));   // DualSense, USB
    CHECK(at({true, 78}, 0x01, 5));   // Bluetooth, before
    CHECK(at({true, 78}, 0x31, 9));   // Bluetooth, full
    CHECK(sonyButtons(0x08, 0) == 0);
    CHECK(sonyButtons(0x00, 0) == XINPUT_GAMEPAD_DPAD_UP);
    CHECK(sonyButtons(0x07, 0) == (XINPUT_GAMEPAD_DPAD_UP | XINPUT_GAMEPAD_DPAD_LEFT));
    CHECK(sonyButtons(0x04, 0) == XINPUT_GAMEPAD_DPAD_DOWN);
    CHECK(sonyButtons(0x28, 0) == XINPUT_GAMEPAD_A);
    CHECK(sonyButtons(0x08, 0x0c) == (kLeftTrigger | kRightTrigger));
    // The wireless adapter without a pad, a report without buttons, and a short one.
    uint8_t adapter[64]{0x01};
    adapter[31] = 4;
    CHECK(sonyReport({false, 64, true}, adapter, sizeof adapter, state) && state == 0);
    CHECK(sonyReport({false, 64}, adapter, sizeof adapter, state) && state != 0);
    const uint8_t other[64]{0x02};
    CHECK(!sonyReport({false, 64}, other, sizeof other, state));
    CHECK(!sonyReport({false, 64}, adapter, 6, state) && !sonyReport({false, 64}, adapter, 0, state));

    // The reader itself, with a pipe in place of the pad: it follows the reports, and lets go when the pad disappears.
    const auto name = L"\\\\.\\pipe\\bigradvio-pad-" + std::to_wstring(GetCurrentProcessId());
    for (const bool unplug : {true, false}) {
        const HANDLE pad = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_OUTBOUND, PIPE_TYPE_MESSAGE, 1, 4096, 4096, 0, nullptr);
        CHECK(pad != INVALID_HANDLE_VALUE);
        const HANDLE device = CreateFileW(name.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
        CHECK(device != INVALID_HANDLE_VALUE);
        SonyPad::Shared shared;
        std::thread reader([&] { SonyPad::readReports(shared, device, {false, 64}); });
        const auto becomes = [&](uint32_t wanted) {
            for (int i = 0; i < 400 && shared.state != wanted; ++i) Sleep(5);
            return shared.state == wanted;
        };
        uint8_t report[64]{0x01};
        DWORD written = 0;
        report[5] = 0x06;
        WriteFile(pad, report, sizeof report, &written, nullptr);
        const bool held = becomes(kSonyConnected | XINPUT_GAMEPAD_DPAD_LEFT);
        report[5] = 0x08;
        WriteFile(pad, report, sizeof report, &written, nullptr);
        const bool released = becomes(kSonyConnected);
        if (unplug) CloseHandle(pad);
        else SetEvent(shared.stop);
        reader.join();
        CloseHandle(device);
        if (!unplug) CloseHandle(pad);
        CHECK(held && released && shared.state == 0);
    }
    { // Looks for a real pad on this PC, and stops cleanly either way.
        Pad pad;
        for (int i = 0; i < 20; ++i, Sleep(10)) pad.read(GetTickCount64());
    }
    Sleep(50);
    return 0;
}

static int controlsTest() {
    using namespace radio_controls;
    const auto standardIni = writeIni(L"sr-standard.ini", "[Controls]\r\nEnabled=1\r\nAnytimeChords=1\r\n");
    Controls controls(standardIni);
    CHECK(controls.preset() == Preset::Standard);
    Context wheel{true, true, true, true};
    ULONGLONG t = 1000;
    // The first sample of a context arms it; a button held across the change does nothing.
    CHECK(controls.poll(wheel, XINPUT_GAMEPAD_RIGHT_SHOULDER, t) == 0);
    CHECK(controls.poll(wheel, XINPUT_GAMEPAD_RIGHT_SHOULDER, t += 20) == 0);
    CHECK(controls.poll(wheel, 0, t += 20) == 0);
    CHECK(controls.poll(wheel, XINPUT_GAMEPAD_RIGHT_SHOULDER, t += 20) == Next);
    CHECK(controls.poll(wheel, XINPUT_GAMEPAD_LEFT_SHOULDER, t += 20) == Previous);
    CHECK(controls.poll(wheel, XINPUT_GAMEPAD_Y, t += 20) == VolumeUp);
    CHECK(controls.poll(wheel, radio_pad::kRightTrigger, t += 20) == SeekForward);
    CHECK(controls.poll(wheel, XINPUT_GAMEPAD_X, t += 20) == Source);
    // Play/pause fires on release; a two-second hold is repeat instead.
    CHECK(controls.poll(wheel, XINPUT_GAMEPAD_LEFT_THUMB, t += 20) == 0);
    CHECK(controls.poll(wheel, 0, t += 200) == PlayPause);
    CHECK(controls.poll(wheel, XINPUT_GAMEPAD_LEFT_THUMB, t += 20) == 0);
    CHECK(controls.poll(wheel, XINPUT_GAMEPAD_LEFT_THUMB, t += 2100) == Repeat);
    CHECK(controls.poll(wheel, 0, t += 20) == 0);
    // Keyboard on the wheel.
    keys['L'] = static_cast<SHORT>(0x8000);
    CHECK(controls.poll(wheel, 0, t += 20) == Next);
    keys['L'] = 0;
    CHECK(controls.poll(wheel, 0, t += 20) == 0);
    // Wheel closed while seated: the exit button counts, the wheel buttons do not.
    Context driving{true, false, true, true};
    CHECK(controls.poll(driving, 0, t += 20) == 0);
    CHECK(controls.poll(driving, XINPUT_GAMEPAD_RIGHT_SHOULDER, t += 20) == 0);
    CHECK(controls.poll(driving, 0, t += 20) == 0);
    CHECK(controls.poll(driving, XINPUT_GAMEPAD_Y, t += 20) == ExitTap);
    CHECK(controls.poll(driving, 0, t += 20) == 0);
    // An anytime chord with View: View + Y is volume, not the exit button.
    CHECK(controls.poll(driving, XINPUT_GAMEPAD_BACK, t += 20) == 0);
    CHECK(controls.poll(driving, XINPUT_GAMEPAD_BACK | XINPUT_GAMEPAD_Y, t += 20) == VolumeUp);
    CHECK(controls.poll(driving, 0, t += 20) == 0);
    // Ctrl+Alt+L anytime.
    keys[VK_CONTROL] = keys[VK_MENU] = keys['L'] = static_cast<SHORT>(0x8000);
    CHECK(controls.poll(driving, 0, t += 20) == Next);
    keys[VK_CONTROL] = keys[VK_MENU] = keys['L'] = 0;
    CHECK(controls.poll(driving, 0, t += 20) == 0);
    // Without focus nothing fires.
    Context away{false, true, true, true};
    CHECK(controls.poll(away, XINPUT_GAMEPAD_RIGHT_SHOULDER, t += 20) == 0);

    // LB + RT / LB + LT switches weapons in the same slot on the shared quick-select wheel.
    // Neither Standard nor Classic should seek when LB is held, even if LB is released first.
    CHECK(controls.poll(wheel, 0, t += 20) == 0);
    CHECK(controls.poll(wheel, XINPUT_GAMEPAD_LEFT_SHOULDER, t += 20) == Previous);
    CHECK(controls.poll(wheel, XINPUT_GAMEPAD_LEFT_SHOULDER | radio_pad::kRightTrigger, t += 20) == 0);
    CHECK(controls.poll(wheel, radio_pad::kRightTrigger, t += 20) == 0);
    CHECK(controls.poll(wheel, 0, t += 20) == 0);
    CHECK(controls.poll(wheel, radio_pad::kRightTrigger, t += 20) == SeekForward);
    CHECK(controls.poll(wheel, 0, t += 20) == 0);

    // A settings file from before presets keeps its B/X wheel layout.
    const auto legacyIni = writeIni(L"sr-legacy.ini", "[Controls]\r\nRadioNextPad=8192\r\nRadioPreviousPad=16384\r\n");
    Controls legacy(legacyIni);
    CHECK(legacy.preset() == Preset::Classic);
    CHECK(legacy.poll(wheel, 0, t += 20) == 0);
    CHECK(legacy.poll(wheel, XINPUT_GAMEPAD_B, t += 20) == Next);
    CHECK(legacy.poll(wheel, XINPUT_GAMEPAD_X, t += 20) == Previous);
    // In Classic, LB is unbound so holding LB suppresses all wheel actions (weapon wheel).
    CHECK(legacy.poll(wheel, 0, t += 20) == 0);
    CHECK(legacy.poll(wheel, XINPUT_GAMEPAD_LEFT_SHOULDER, t += 20) == 0);
    CHECK(legacy.poll(wheel, XINPUT_GAMEPAD_LEFT_SHOULDER | radio_pad::kRightTrigger, t += 20) == 0);
    CHECK(legacy.poll(wheel, radio_pad::kRightTrigger, t += 20) == 0);
    CHECK(legacy.poll(wheel, XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_B, t += 20) == 0);
    CHECK(legacy.poll(wheel, 0, t += 20) == 0);
    CHECK(legacy.poll(wheel, radio_pad::kRightTrigger, t += 20) == SeekForward);
    CHECK(legacy.poll(wheel, 0, t += 20) == 0);
    const auto customIni = writeIni(L"sr-custom.ini", "[Controls]\r\nRadioNextPad=4096\r\n");
    CHECK(Controls(customIni).preset() == Preset::Custom);
    DeleteFileW(standardIni.c_str());
    DeleteFileW(legacyIni.c_str());
    DeleteFileW(customIni.c_str());
    return 0;
}

static int sourceTest() {
    using namespace radio_control;
    const LONG all = (1 << Spotify) | (1 << YTMRs) | (1 << YTMDesktop) | (1 << Folder);
    CHECK(nextSource(Spotify, all, all) == YTMRs);
    CHECK(nextSource(Folder, all, all) == Spotify);
    CHECK(nextSource(YTMRs, all, (1 << YTMRs) | (1 << Folder)) == Folder);
    CHECK(nextSource(YTMRs, all, 1 << YTMRs) == YTMRs); // nothing else running
    CHECK(nextSource(-1, all, 1 << Folder) == Folder);
    const auto ini = writeIni(L"sr-cycle.ini", "[Source]\r\nCycle=ytmrs, folder, bogus\r\n");
    CHECK(cycleMask(ini.c_str()) == ((1 << YTMRs) | (1 << Folder)));
    DeleteFileW(ini.c_str());
    CHECK(sourceFromMode(L"ytm-rs") == YTMRs && sourceFromMode(L"app") == Spotify && sourceFromMode(L"x") == -1);
    CHECK(sizeof(ControlBridge) == 112);
    return 0;
}

static int aliasTest() {
    using Mode = AudioSource::Mode;
    const std::pair<const char*, Mode> names[]{{"app", Mode::Spotify}, {"spotify", Mode::Spotify}, {"folder", Mode::Folder},
        {"local", Mode::Folder}, {"ytmdesktop", Mode::YTMusicDesktop}, {"youtube-music-desktop", Mode::YTMusicDesktop},
        {"ytmrs", Mode::YTMRs}, {"ytm-rs", Mode::YTMRs}, {"unknown", Mode::Disabled}};
    for (const auto& [name, mode] : names) {
        const auto ini = writeIni(L"sr-alias.ini", (std::string("[Source]\r\nMode=") + name + "\r\n").c_str());
        CHECK(AudioSource::load(ini.c_str()).mode == mode);
        DeleteFileW(ini.c_str());
    }
    return 0;
}

// The game's own radio volume, against memory laid out like the game image.
// The game's own stations: the same buttons skip there, once per press.
static int stationSkipTest() {
    using namespace radio_controls;
    const auto poll = [](Controls& controls, uint32_t pad) { return controls.pollStation(true, pad); };
    const uint32_t b = XINPUT_GAMEPAD_B, x = XINPUT_GAMEPAD_X, left = XINPUT_GAMEPAD_DPAD_LEFT;
    const auto ini = writeIni(L"sr-skip.ini", "[Controls]\r\nEnabled=1\r\nPreset=Classic\r\n");
    Controls classic(ini);
    CHECK(classic.stationSkipPads() == (b | x));
    CHECK(poll(classic, left | b) == 0); // held before the wheel opened
    CHECK(poll(classic, left) == 0);
    CHECK(poll(classic, left | b) == Next && poll(classic, left | b) == 0); // while the wheel button is held
    CHECK(poll(classic, 0) == 0 && poll(classic, x) == Previous && poll(classic, 0) == 0);
    CHECK(poll(classic, b | x) == 0 && poll(classic, 0) == 0);
    CHECK(poll(classic, XINPUT_GAMEPAD_LEFT_SHOULDER | b) == 0 && poll(classic, 0) == 0);
    CHECK(classic.pollStation(false, b) == 0 && poll(classic, b) == 0); // another station or wheel in between
    CHECK(poll(classic, 0) == 0);
    keys['L'] = static_cast<SHORT>(0x8000);
    CHECK(poll(classic, 0) == Next && poll(classic, 0) == 0);
    keys['L'] = 0;
    // RB and LB change the station there, so Standard skips with the keys only.
    writeIni(L"sr-skip.ini", "[Controls]\r\nPreset=Standard\r\n");
    Controls standard(ini);
    CHECK(standard.stationSkipPads() == 0 && poll(standard, 0) == 0);
    CHECK(poll(standard, XINPUT_GAMEPAD_RIGHT_SHOULDER) == 0 && poll(standard, XINPUT_GAMEPAD_LEFT_SHOULDER) == 0);
    keys['J'] = static_cast<SHORT>(0x8000);
    CHECK(poll(standard, 0) == Previous);
    keys['J'] = 0;
    for (const char* text : {"[Controls]\r\nPreset=Classic\r\nStationSkip=0\r\n", "[Controls]\r\nPreset=Classic\r\nEnabled=0\r\n"}) {
        writeIni(L"sr-skip.ini", text);
        Controls off(ini);
        CHECK(off.stationSkipPads() == 0 && poll(off, 0) == 0 && poll(off, b) == 0);
    }
    DeleteFileW(ini.c_str());

    // What is asked of the game.
    using namespace station_skip;
    uint64_t station = 0x1234, missing = 0;
    float left_ = 61.5f, asked = -1;
    uint64_t used = 0;
    const auto exists = [&](uint64_t id) { return id != missing; };
    const auto call = [&](uint64_t id, auto... cells) -> uint64_t {
        const uint64_t in[]{cells..., 0, 0};
        if (id == kStation) return station;
        if (in[0] != station) return 0;
        if (id == kTimeLeft) return cell(left_) | 0xabcd00000000ull; // only the low half counts
        used = id;
        asked = seconds(in[1]);
        return 1;
    };
    Skipper skipper;
    auto done = skipper.run(true, 1000, call, exists);
    CHECK(done.accepted && done.station == 0x1234 && done.left == 61.5f && used == kForward && asked == 62.5f);
    used = 0;
    CHECK(!skipper.run(true, 1200, call, exists).station && used == 0); // the time of the new song is not known yet
    done = skipper.run(false, 1300, call, exists);
    CHECK(done.accepted && used == kSongTime && asked == 0);
    for (const float bad : {-3.0f, NAN, INFINITY, 1e9f}) CHECK(forward(bad) == 1);
    used = 0;
    station = 0; // the radio is off
    CHECK(!skipper.run(true, 5000, call, exists).station && used == 0);
    station = 0x1234;
    for (const uint64_t id : {kStation, kTimeLeft, kForward}) {
        missing = id;
        CHECK(!skipper.run(true, 6000, call, exists).station && used == 0);
    }
    missing = kSongTime;
    CHECK(!skipper.run(false, 7000, call, exists).station && used == 0);
    return 0;
}

static int stockVolumeTest() {
    using namespace stock_radio;
    auto* const image = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0xA000000, MEM_RESERVE, PAGE_READWRITE));
    CHECK(image);
    const auto base = reinterpret_cast<uintptr_t>(image);
    Volume unmapped;
    CHECK(!unmapped.poll(base, {true, false, XINPUT_GAMEPAD_DPAD_LEFT}, 1).held && unmapped.failed());
    CHECK(VirtualAlloc(image + kVolume, 4, MEM_COMMIT, PAGE_READWRITE) && VirtualAlloc(image + kWheel, 1, MEM_COMMIT, PAGE_READWRITE));
    auto& level = *reinterpret_cast<int32_t*>(image + kVolume);
    auto& wheel = image[kWheel];
    // The app table with the wheel between two other apps, and its stack of pages.
    struct App { uintptr_t vtable = 0; uint64_t pad[3]{}; uintptr_t stack = 0; };
    struct Node { uint64_t pad = 0; uint32_t id = 0; };
    struct Stack { uint32_t pad = 0, depth = 0; uintptr_t pages = 0; } stack;
    struct Manager { uint64_t pad[4]{}; uintptr_t table = 0; uint16_t count = 0; } manager;
    struct Entry { uint32_t key; uintptr_t app; };
    static_assert(offsetof(App, stack) == 0x20 && offsetof(Node, id) == 8 && offsetof(Stack, pages) == 8 && offsetof(Manager, count) == 0x28);
    uintptr_t methods[6]{};
    methods[5] = base + kAppStateGetter;
    App app;
    app.vtable = reinterpret_cast<uintptr_t>(methods);
    app.stack = reinterpret_cast<uintptr_t>(&stack);
    Node root, front;
    root.id = 0x8D96DEB4; // the weapon wheel
    uintptr_t pages[]{reinterpret_cast<uintptr_t>(&root), reinterpret_cast<uintptr_t>(&front)};
    stack.pages = reinterpret_cast<uintptr_t>(pages);
    const Entry table[]{{1, 0}, {kWheelApp, reinterpret_cast<uintptr_t>(&app)}, {0x8646B488, 0}};
    manager.table = reinterpret_cast<uintptr_t>(table);
    manager.count = 3;
    CHECK(VirtualAlloc(image + kAppManager, 8, MEM_COMMIT, PAGE_READWRITE));
    *reinterpret_cast<uintptr_t*>(image + kAppManager) = reinterpret_cast<uintptr_t>(&manager);
    const auto show = [&](uint32_t page) { front.id = page; stack.depth = page ? 2 : 1; };
    show(kRadioPages[0]);
    const uint32_t hold = XINPUT_GAMEPAD_DPAD_LEFT, y = hold | XINPUT_GAMEPAD_Y, b = hold | XINPUT_GAMEPAD_B;
    Volume volume;
    ULONGLONG t = 1000;
    level = 5;
    CHECK(!volume.poll(base, {true, false, y}, t).held && level == 5); // the wheel is closed
    wheel = 1;
    CHECK(!volume.poll(base, {false, false, y}, t).held && level == 5); // the game is not in front
    CHECK(volume.poll(base, {true, false, XINPUT_GAMEPAD_Y}, t).step == 0 && level == 5);
    // The weapon wheel sets the same flag. D-Pad Left, the arrows and B (drop) belong to the game there.
    show(0);
    for (const uint32_t buttons : {hold, y, b, hold | XINPUT_GAMEPAD_DPAD_UP}) {
        const auto weapon = volume.poll(base, {true, false, buttons}, t += 200);
        CHECK(!weapon.held && weapon.step == 0 && level == 5 && weapon.page == 0x8D96DEB4);
        CHECK(!volume.poll(base, {true, true, buttons}, t += 200).held);
    }
    manager.count = 0; // an unreadable table keeps the slider away, without turning it off for good
    CHECK(!volume.poll(base, {true, false, y}, t += 200).held && !volume.failed());
    manager.count = 3;
    show(kRadioPages[1]);
    CHECK(volume.poll(base, {true, false, hold}, t += 200).held);
    // Going from the radio to the weapon wheel ends the hold, although the wheel flag stays set.
    show(0);
    CHECK(!volume.poll(base, {true, false, hold}, t += 200).held);
    show(kRadioPages[0]);
    CHECK(!volume.poll(base, {true, false, XINPUT_GAMEPAD_DPAD_UP}, t += 200).held && level == 5);
    auto result = volume.poll(base, {true, false, y}, t);
    CHECK(result.held && result.step == 1 && result.level == 6 && level == 6);
    CHECK(volume.poll(base, {true, false, y}, t += 100).step == 0 && level == 6);
    CHECK(volume.poll(base, {true, false, y}, t += 60).step == 1 && level == 7); // held: repeats
    CHECK(volume.poll(base, {true, false, y | b}, t += 200).step == 0 && level == 7);
    CHECK(volume.poll(base, {true, false, b}, t += 1).step == -1 && level == 6);
    level = 10;
    volume.poll(base, {true, false, hold}, t += 20);
    result = volume.poll(base, {true, false, y}, t += 20);
    CHECK(result.step == 1 && result.level == 10 && level == 10);
    // D-Pad Left + Down, also after the thumb has let go of left, until the wheel closes.
    CHECK(volume.poll(base, {true, false, hold | XINPUT_GAMEPAD_DPAD_DOWN}, t += 200).step == -1 && level == 9);
    CHECK(volume.poll(base, {true, false, XINPUT_GAMEPAD_DPAD_UP}, t += 200).step == 1 && level == 10);
    wheel = 0;
    CHECK(!volume.poll(base, {true, false, XINPUT_GAMEPAD_DPAD_DOWN}, t += 200).held);
    wheel = 1;
    CHECK(!volume.poll(base, {true, false, XINPUT_GAMEPAD_DPAD_DOWN}, t += 200).held && level == 10);
    // On TheBigRadVIo only the D-Pad and the arrow keys count, and the game's volume is left alone.
    result = volume.poll(base, {true, true, hold}, t += 20);
    CHECK(result.held && result.pad && result.level == -1);
    CHECK(volume.poll(base, {true, true, b}, t += 200).step == 0 && level == 10);
    CHECK(volume.poll(base, {true, true, hold | XINPUT_GAMEPAD_DPAD_UP}, t += 200).step == 1 && level == 10);
    keys['Q'] = keys[VK_DOWN] = static_cast<SHORT>(0x8000);
    result = volume.poll(base, {true, true, 0}, t += 200);
    CHECK(result.step == -1 && result.level == -1 && level == 10);
    CHECK(volume.poll(base, {true, false, 0}, t += 200).step == -1 && level == 9);
    keys['Q'] = keys[VK_DOWN] = 0;
    // B skips songs in Classic: neither Y nor B is a volume button then, and the D-Pad still is.
    const uint32_t skips = XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_X;
    for (const uint32_t buttons : {y, b}) {
        result = volume.poll(base, {true, false, buttons, skips}, t += 200);
        CHECK(result.radio && result.held && result.step == 0 && level == 9);
    }
    CHECK(volume.poll(base, {true, false, hold | XINPUT_GAMEPAD_DPAD_DOWN, skips}, t += 200).step == -1 && level == 8);
    CHECK(volume.poll(base, {true, false, hold | XINPUT_GAMEPAD_DPAD_UP, skips}, t += 200).step == 1 && level == 9);
    // With another volume mod loaded the wheel is still recognized, and nothing else happens.
    result = volume.poll(base, {true, false, hold | XINPUT_GAMEPAD_DPAD_UP, skips, false}, t += 200);
    CHECK(result.radio && !result.held && level == 9);
    show(0);
    CHECK(!volume.poll(base, {true, false, hold, skips}, t += 200).radio);
    show(kRadioPages[0]);
    const auto off = writeIni(L"sr-volume.ini", "[RadioVolume]\r\nEnabled=0\r\n");
    volume.load(off.c_str());
    result = volume.poll(base, {true, false, y}, t += 200);
    CHECK(!result.held && result.radio && level == 9);
    const auto custom = writeIni(L"sr-volume.ini", "[RadioVolume]\r\nPadUp=512\r\n");
    volume.load(custom.c_str());
    CHECK(volume.poll(base, {true, false, y}, t += 200).step == 0);
    CHECK(volume.poll(base, {true, false, hold | XINPUT_GAMEPAD_RIGHT_SHOULDER}, t += 200).step == 1 && level == 10);
    DeleteFileW(custom.c_str());
    // A value that is not a volume is never written.
    level = 4711;
    CHECK(volume.poll(base, {true, false, b}, t += 200).step == 0 && level == 4711 && volume.failed());
    level = 5;
    CHECK(volume.poll(base, {true, false, b}, t += 200).step == 0 && level == 5);
    VirtualFree(image, 0, MEM_RELEASE);
    return 0;
}

// The game's lock routine as shipped, and with the jumps Larp More Better and Tequila write over it.
static int lockEntryTest() {
    using lock_entry::State;
    constexpr uint8_t original[]{0x41,0x57,0x41,0x56,0x56,0x57,0x55,0x53,0x48,0x83,0xec,0x28,0x8b,0x69,0x1c,0x48};
    auto* const code = static_cast<uint8_t*>(VirtualAlloc(nullptr, 0x3000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
    CHECK(code);
    DWORD old = 0;
    CHECK(VirtualProtect(code + 0x2000, 0x1000, PAGE_READWRITE, &old));
    const auto write = [&](int32_t target, size_t covered) {
        std::memcpy(code, original, sizeof original);
        if (!covered) return;
        std::memset(code, 0xcc, covered);
        code[0] = 0xe9;
        const int32_t distance = target - 5;
        std::memcpy(code + 1, &distance, sizeof distance);
    };
    const auto state = [&] { return lock_entry::inspect(reinterpret_cast<uintptr_t>(code), original); };
    write(0, 0);
    CHECK(state() == State::Original);
    write(0x1000, 12); // the whole prologue, as LARP_TTAS_SPINFIX does
    CHECK(state() == State::Replaced);
    write(0x1000, 5); // the jump alone, as LARP_RECOMP does
    CHECK(state() == State::Replaced);
    write(0x2000, 12); // a jump to data
    CHECK(state() == State::Unknown);
    write(0x1000, 12);
    code[13] ^= 1; // another routine
    CHECK(state() == State::Unknown);
    write(0x1000, 16);
    CHECK(state() == State::Unknown);
    write(0, 0);
    code[0] = 0x90;
    CHECK(state() == State::Unknown);
    CHECK(lock_entry::inspect(8, original) == State::Unknown);
    VirtualFree(code, 0, MEM_RELEASE);
    return 0;
}

static int replayGainTest() {
    using namespace replay_gain;
    float db = 0;
    CHECK(parseDb("-7.21 dB", db) && std::fabs(db + 7.21f) < 1e-4f);
    CHECK(parseDb(" +3 dB", db) && db == 3.0f);
    CHECK(!parseDb("dB", db) && !parseDb("", db) && !parseDb("99", db));
    Gains gains;
    applyComment(gains, "REPLAYGAIN_TRACK_GAIN=-6.50 dB", 30);
    applyComment(gains, "replaygain_album_gain=-4.00 dB", 30);
    CHECK(choose(gains, 1, db) && db == -6.5f);
    CHECK(choose(gains, 2, db) && db == -4.0f);
    CHECK(!choose(gains, 0, db));

    // ID3v2.4 with a UTF-8 TXXX frame.
    std::vector<uint8_t> tag{'I', 'D', '3', 4, 0, 0, 0, 0, 0, 0};
    const char key[] = "REPLAYGAIN_TRACK_GAIN";
    const char value[] = "-8.25 dB";
    std::vector<uint8_t> body{3};
    body.insert(body.end(), key, key + sizeof key);       // with its terminator
    body.insert(body.end(), value, value + sizeof value - 1);
    std::vector<uint8_t> frame{'T', 'X', 'X', 'X', 0, 0, 0, static_cast<uint8_t>(body.size()), 0, 0};
    frame.insert(frame.end(), body.begin(), body.end());
    tag[9] = static_cast<uint8_t>(frame.size() + 16);
    tag.insert(tag.end(), frame.begin(), frame.end());
    tag.resize(tag.size() + 16, 0); // padding
    wchar_t folder[MAX_PATH]{};
    GetTempPathW(MAX_PATH, folder);
    const std::wstring mp3 = std::wstring(folder) + L"sr-gain.mp3";
    FILE* f = nullptr;
    _wfopen_s(&f, mp3.c_str(), L"wb");
    std::fwrite(tag.data(), 1, tag.size(), f);
    std::fclose(f);
    const auto read = replay_gain::read(mp3);
    DeleteFileW(mp3.c_str());
    CHECK(read.hasTrack && std::fabs(read.track + 8.25f) < 1e-4f && !read.hasAlbum);

    // FLAC with a Vorbis comment block.
    std::vector<uint8_t> flac{'f', 'L', 'a', 'C'};
    std::vector<uint8_t> comments{4, 0, 0, 0, 't', 'e', 's', 't', 1, 0, 0, 0};
    const std::string comment = "REPLAYGAIN_ALBUM_GAIN=-2.50 dB";
    comments.push_back(static_cast<uint8_t>(comment.size()));
    comments.insert(comments.end(), {0, 0, 0});
    comments.insert(comments.end(), comment.begin(), comment.end());
    flac.insert(flac.end(), {0x84, 0, 0, static_cast<uint8_t>(comments.size())});
    flac.insert(flac.end(), comments.begin(), comments.end());
    const std::wstring flacPath = std::wstring(folder) + L"sr-gain.flac";
    _wfopen_s(&f, flacPath.c_str(), L"wb");
    std::fwrite(flac.data(), 1, flac.size(), f);
    std::fclose(f);
    const auto album = replay_gain::read(flacPath);
    DeleteFileW(flacPath.c_str());
    CHECK(album.hasAlbum && std::fabs(album.album + 2.5f) < 1e-4f);
    return 0;
}

static int loudnessTest() {
    // A 997 Hz sine at -20 dBFS in both channels measures -20 LUFS (-23 in one channel).
    loudness::Meter meter;
    std::vector<short> pcm(2 * 44100);
    for (int second = 0; second < 5; ++second) {
        for (size_t i = 0; i < 44100; ++i) {
            const double v = 0.1 * std::sin(2 * 3.14159265358979 * 997.0 * (second * 44100.0 + i) / 44100.0);
            pcm[2 * i] = pcm[2 * i + 1] = static_cast<short>(std::lround(v * 32767));
        }
        meter.add(pcm.data(), 44100);
    }
    double lufs = 0;
    CHECK(meter.integrated(lufs));
    CHECK(std::fabs(lufs + 20.0) < 0.3);
    CHECK(std::fabs(loudness::gainFor(lufs) - 2.0f) < 0.3f);
    // The cache keeps a value only while the file is unchanged.
    wchar_t folder[MAX_PATH]{};
    GetTempPathW(MAX_PATH, folder);
    const std::wstring track = std::wstring(folder) + L"sr-track.bin", cacheFile = std::wstring(folder) + L"sr-loudness.txt";
    FILE* f = nullptr;
    _wfopen_s(&f, track.c_str(), L"wb");
    std::fputs("audio", f);
    std::fclose(f);
    DeleteFileW(cacheFile.c_str());
    {
        loudness::Cache cache;
        cache.open(cacheFile);
        cache.store(track, -4.5f);
    }
    loudness::Cache reopened;
    reopened.open(cacheFile);
    float gain = 0;
    CHECK(reopened.find(track, gain) && std::fabs(gain + 4.5f) < 0.01f);
    _wfopen_s(&f, track.c_str(), L"ab");
    std::fputs("more", f);
    std::fclose(f);
    CHECK(!reopened.find(track, gain));
    DeleteFileW(track.c_str());
    DeleteFileW(cacheFile.c_str());
    return 0;
}

int main() {
    if (sonyPadTest() || controlsTest() || sourceTest() || aliasTest() || lockEntryTest() || stationSkipTest() || stockVolumeTest() || replayGainTest() || loudnessTest()) return 1;
    std::printf("Features PASS: control presets, holds, chords and exit taps, source cycling and names, replaced lock routine, radio volume, station skip, ReplayGain tags, loudness and its cache.\n");
    return 0;
}
