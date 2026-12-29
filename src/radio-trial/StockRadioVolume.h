// SPDX-License-Identifier: GPL-3.0-or-later
// StockRadioVolume.h  --  the volume while the radio wheel is open: the game's own on its stations, else the source's.
//
// Hold the radio-wheel button (D-Pad Left / Q) and press D-Pad Up / Down or the arrow keys; Y / B also work on the
// game's stations unless they skip songs. The idea, the hold and repeat behaviour
// and the safety checks follow RadioVolume by LoronsoDev (MIT, https://github.com/LoronsoDev/gta6-vise-mods), which
// takes the two game offsets below from SpurgtFuglen's Radio Volume Control (MIT). See CREDITS.md.
#pragma once
#include <windows.h>
#include <Xinput.h>
#include <cstdint>

namespace stock_radio {

constexpr uintptr_t kVolume = 0x9F15E98; // int32, the game's media volume, 0..10
constexpr uintptr_t kWheel = 0x9E2FF10;  // byte, 1 while the radio wheel or the weapon wheel is open
// Both wheels are pages of one app (HUD_QUICK_SELECT). It keeps a stack of page ids; the top one is on screen. The game
// itself compares it with these two ids (0x11763c0). The weapon wheel shows another page.
constexpr uintptr_t kAppManager = 0x999ABD8;
constexpr uintptr_t kAppStateGetter = 0x4DF8430;
constexpr uint32_t kWheelApp = 0x2C790E9C;
constexpr uint32_t kRadioPages[]{0x9A00EF05, 0x392E6CCB};
constexpr int kMaxLevel = 10;
constexpr ULONGLONG kRepeatMs = 160;

struct Input {
    bool focused = false;    // the game window is in front, and the game is not paused
    bool ownStation = false; // TheBigRadVIo is tuned: it has its own volume, so the game's is left alone
    uint32_t pad = 0;        // XInput buttons (PadInput.h)
    uint32_t skipPads = 0;   // pad buttons that skip songs on the game's stations
    bool volume = true;      // false: only look which wheel is open
};

struct Result {
    bool held = false;       // the wheel was opened with its button and is still open
    bool pad = false;        // with the controller, not the keyboard
    int step = 0;            // -1 or +1 when a press or a repeat counted
    int level = -1;          // the game's volume now, on its own stations
    uint32_t page = 0;       // the wheel page on screen while a wheel is open
    bool radio = false;      // it is the radio wheel
};

class Volume {
public:
    void load(const wchar_t* ini) {
        const auto number = [&](const wchar_t* key, UINT fallback, UINT limit) {
            const UINT value = GetPrivateProfileIntW(L"RadioVolume", key, fallback, ini);
            return value <= limit ? value : 0u;
        };
        enabled_ = number(L"Enabled", 1, 1) != 0;
        padUp_ = number(L"PadUp", XINPUT_GAMEPAD_Y, 0x3ffff);
        padDown_ = number(L"PadDown", XINPUT_GAMEPAD_B, 0x3ffff);
        keyUp_ = number(L"KeyUp", VK_UP, 254);
        keyDown_ = number(L"KeyDown", VK_DOWN, 254);
    }

    // Set once when a value does not look like the expected game build. Nothing is written after that.
    bool failed() const { return failed_; }

    // `base` is the game image. Call with the radio natives' thread.
    Result poll(uintptr_t base, const Input& input, ULONGLONG now) {
        Result result;
        uint8_t wheel = 0;
        if (!failed_ && input.focused && wheelOpen(base, wheel)) result.page = wheelPage(base);
        result.radio = result.page == kRadioPages[0] || result.page == kRadioPages[1];
        if (!result.radio || !enabled_ || !input.volume) {
            stepping_ = padHold_ = keyHold_ = false;
            return result;
        }
        // The hold counts until the wheel closes: a thumb rolling from left to up can let go of left for a moment.
        const bool padNow = (input.pad & XINPUT_GAMEPAD_DPAD_LEFT) != 0, keyNow = down('Q');
        padHold_ = padHold_ || padNow;
        keyHold_ = keyHold_ || keyNow;
        if (!padHold_ && !keyHold_) return result;
        if (padNow != keyNow) usingPad_ = padNow;
        result.held = true;
        result.pad = usingPad_;
        int32_t level = 0;
        if (!input.ownStation) {
            // Read right before any write, so a value that is not a volume is never touched.
            if (!copy(base + kVolume, &level, sizeof level, false) || level < 0 || level > kMaxLevel) {
                failed_ = true;
                return {};
            }
            result.level = level;
        }
        // The D-Pad works everywhere. The extra buttons can mean something else on TheBigRadVIo, so not there, and not
        // when one of the two skips songs.
        const bool extras = !input.ownStation && !((padUp_ | padDown_) & input.skipPads);
        const auto on = [&](uint32_t arm, uint32_t extra, UINT key) {
            return (padHold_ && (pressed(input.pad, arm) || (extras && pressed(input.pad, extra)))) ||
                (keyHold_ && down(key));
        };
        const bool up = on(XINPUT_GAMEPAD_DPAD_UP, padUp_, keyUp_), lower = on(XINPUT_GAMEPAD_DPAD_DOWN, padDown_, keyDown_);
        if (up == lower) {
            stepping_ = false;
            return result;
        }
        if (stepping_ && now - steppedAt_ < kRepeatMs) return result;
        stepping_ = true;
        steppedAt_ = now;
        const int step = up ? 1 : -1;
        if (!input.ownStation) {
            int32_t next = level + step;
            next = next < 0 ? 0 : next > kMaxLevel ? kMaxLevel : next;
            if (next != level && !copy(base + kVolume, &next, sizeof next, true)) {
                failed_ = true;
                return {};
            }
            result.level = next;
        }
        result.step = step;
        return result;
    }

private:
    static bool down(UINT key) { return key && (GetAsyncKeyState(static_cast<int>(key)) & 0x8000); }
    static bool pressed(uint32_t state, uint32_t binding) { return binding && (state & binding) == binding; }

    // Fails instead of faulting when the address is not mapped.
    static bool copy(uintptr_t address, void* value, SIZE_T size, bool write) {
        SIZE_T done = 0;
        auto* target = reinterpret_cast<void*>(address);
        const BOOL ok = write ? WriteProcessMemory(GetCurrentProcess(), target, value, size, &done)
                              : ReadProcessMemory(GetCurrentProcess(), target, value, size, &done);
        return ok && done == size;
    }

    // 0 when it cannot be read; the slider then stays away.
    static uint32_t wheelPage(uintptr_t base) {
        struct Entry { uint32_t key; uintptr_t app; };
        uintptr_t manager = 0, table = 0, app = 0, vtable = 0, getter = 0, stack = 0, pages = 0, top = 0;
        uint16_t apps = 0;
        uint32_t depth = 0, page = 0;
        const auto get = [](uintptr_t address, auto& value) { return address && copy(address, &value, sizeof value, false); };
        if (!get(base + kAppManager, manager) || !manager || !get(manager + 0x20, table) || !table ||
            !get(manager + 0x28, apps) || !apps || apps > 1024) return 0;
        for (size_t first = 0, end = apps; first < end;) { // sorted by key
            const size_t middle = first + (end - first) / 2;
            Entry entry{};
            if (!get(table + middle * sizeof entry, entry)) return 0;
            if (entry.key == kWheelApp) {
                app = entry.app;
                break;
            }
            if (entry.key < kWheelApp) first = middle + 1;
            else end = middle;
        }
        if (!get(app, vtable) || !vtable || !get(vtable + 0x28, getter) || getter != base + kAppStateGetter ||
            !get(app + 0x20, stack) || !stack || !get(stack + 4, depth) || !depth || depth > 32 ||
            !get(stack + 8, pages) || !pages || !get(pages + (depth - 1) * sizeof(uintptr_t), top) || !top ||
            !get(top + 8, page)) return 0;
        return page;
    }

    bool wheelOpen(uintptr_t base, uint8_t& wheel) {
        if (!base || !copy(base + kWheel, &wheel, sizeof wheel, false) || wheel > 1) {
            failed_ = true;
            return false;
        }
        return wheel == 1;
    }

    bool enabled_ = true, failed_ = false, stepping_ = false;
    bool padHold_ = false, keyHold_ = false, usingPad_ = true;
    uint32_t padUp_ = XINPUT_GAMEPAD_Y, padDown_ = XINPUT_GAMEPAD_B;
    UINT keyUp_ = VK_UP, keyDown_ = VK_DOWN;
    ULONGLONG steppedAt_ = 0;
};

} // namespace stock_radio
