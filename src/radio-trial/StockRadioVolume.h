// SPDX-License-Identifier: GPL-3.0-or-later
// StockRadioVolume.h  --  changes the game's own radio volume while the radio wheel is open on another station.
//
// Hold the radio-wheel button (D-Pad Left / Q) and press Y / B or Up / Down. The idea, the hold and repeat behaviour
// and the safety checks follow RadioVolume by LoronsoDev (MIT, https://github.com/LoronsoDev/gta6-vise-mods), which
// takes the two game offsets below from SpurgtFuglen's Radio Volume Control (MIT). See CREDITS.md.
#pragma once
#include <windows.h>
#include <Xinput.h>
#include <cstdint>

namespace stock_radio {

constexpr uintptr_t kVolume = 0x9F15E98; // int32, the game's media volume, 0..10
constexpr uintptr_t kWheel = 0x9E2FF10;  // byte, 1 while the radio wheel is open
constexpr int kMaxLevel = 10;
constexpr ULONGLONG kRepeatMs = 160;

struct Input {
    bool focused = false;    // the game window is in front, and the game is not paused
    bool ownStation = false; // Spotify Radio is tuned: it has its own volume, so only the arrow keys are used here
    uint32_t pad = 0;        // XInput buttons (PadInput.h)
};

struct Result {
    bool held = false;       // the wheel is open and its button is held
    int step = 0;            // -1 or +1 when a press or a repeat counted
    int level = -1;          // the game's volume after the step, for another station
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
        const bool padHeld = (input.pad & XINPUT_GAMEPAD_DPAD_LEFT) != 0, keyHeld = down('Q');
        uint8_t wheel = 0;
        if (!enabled_ || failed_ || !input.focused || !(padHeld || keyHeld) || !wheelOpen(base, wheel)) {
            stepping_ = false;
            return result;
        }
        result.held = true;
        const bool padSteps = padHeld && !input.ownStation;
        const bool up = (keyHeld && down(keyUp_)) || (padSteps && pressed(input.pad, padUp_));
        const bool lower = (keyHeld && down(keyDown_)) || (padSteps && pressed(input.pad, padDown_));
        if (up == lower) {
            stepping_ = false;
            return result;
        }
        if (stepping_ && now - steppedAt_ < kRepeatMs) return result;
        stepping_ = true;
        steppedAt_ = now;
        const int step = up ? 1 : -1;
        if (!input.ownStation) {
            // Read right before the write, so a value that is not a volume is never touched.
            int32_t level = 0;
            if (!copy(base + kVolume, &level, sizeof level, false) || level < 0 || level > kMaxLevel) {
                failed_ = true;
                return result;
            }
            int32_t next = level + step;
            next = next < 0 ? 0 : next > kMaxLevel ? kMaxLevel : next;
            if (next != level && !copy(base + kVolume, &next, sizeof next, true)) {
                failed_ = true;
                return result;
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

    bool wheelOpen(uintptr_t base, uint8_t& wheel) {
        if (!base || !copy(base + kWheel, &wheel, sizeof wheel, false) || wheel > 1) {
            failed_ = true;
            return false;
        }
        return wheel == 1;
    }

    bool enabled_ = true, failed_ = false, stepping_ = false;
    uint32_t padUp_ = XINPUT_GAMEPAD_Y, padDown_ = XINPUT_GAMEPAD_B;
    UINT keyUp_ = VK_UP, keyDown_ = VK_DOWN;
    ULONGLONG steppedAt_ = 0;
};

} // namespace stock_radio
