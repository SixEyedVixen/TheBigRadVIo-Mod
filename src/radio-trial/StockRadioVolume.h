// SPDX-License-Identifier: GPL-3.0-or-later
// StockRadioVolume.h  --  the volume while the radio wheel is open: the game's own on its stations, else the source's.
//
// Hold the radio-wheel button (D-Pad Left / Q) and press D-Pad Up / Down or the arrow keys; Y / B also work on the
// game's stations. The idea, the hold and repeat behaviour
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
    bool ownStation = false; // TheBigRadVIo is tuned: it has its own volume, so the game's is left alone
    uint32_t pad = 0;        // XInput buttons (PadInput.h)
};

struct Result {
    bool held = false;       // the wheel was opened with its button and is still open
    bool pad = false;        // with the controller, not the keyboard
    int step = 0;            // -1 or +1 when a press or a repeat counted
    int level = -1;          // the game's volume now, on its own stations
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
        if (!enabled_ || failed_ || !input.focused || !wheelOpen(base, wheel)) {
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
        // The D-Pad works everywhere. The extra buttons can mean something else on TheBigRadVIo, so not there.
        const auto on = [&](uint32_t arm, uint32_t extra, UINT key) {
            return (padHold_ && (pressed(input.pad, arm) || (!input.ownStation && pressed(input.pad, extra)))) ||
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
