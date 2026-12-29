// SPDX-License-Identifier: GPL-3.0-or-later
// RadioControls.h  --  control presets for the radio wheel, optional "anytime" chords, and the exit button.
//
// Pad bindings come from a preset ([Controls] Preset=Standard, Classic or Custom); keyboard keys apply to every
// preset. While the TheBigRadVIo wheel is open the keys work alone; Ctrl+Alt plus the same key works anytime the
// station is playing. Pad chords with the wheel closed are opt-in ([Controls] AnytimeChords=1): hold the
// modifier (View/Back, Share/Create) and press the action's button.
#pragma once
#include <windows.h>
#include <Xinput.h>
#include <array>
#include <cstdint>
#include <string>
#include "PadInput.h"

namespace radio_controls {

enum Bits : uint32_t {
    Next = 1u << 0, Previous = 1u << 1, PlayPause = 1u << 2, VolumeUp = 1u << 3, VolumeDown = 1u << 4,
    SeekForward = 1u << 5, SeekBack = 1u << 6, Shuffle = 1u << 7, Source = 1u << 8,
    Repeat = 1u << 9,   // holding play/pause for two seconds
    ExitTap = 1u << 10, // the vehicle exit button, while seated
};
constexpr size_t kActions = 9; // Next .. Source; Repeat comes from the play/pause hold
constexpr ULONGLONG kRepeatHoldMs = 2000;

enum class Preset { Standard, Classic, Custom };

struct Context {
    bool focused = false;   // the game window is in front
    bool wheel = false;     // the radio wheel is open on TheBigRadVIo
    bool listening = false; // TheBigRadVIo is playing in the car or on a personal device
    bool seated = false;
};

class Controls {
public:
    explicit Controls(const std::wstring& ini) { load(ini.c_str()); }

    void load(const wchar_t* ini) {
        const auto number = [&](const wchar_t* key, UINT fallback, UINT limit) {
            const UINT value = GetPrivateProfileIntW(L"Controls", key, fallback, ini);
            return value <= limit ? value : 0u;
        };
        enabled_ = number(L"Enabled", 1, 1) != 0;
        wchar_t preset[16]{};
        GetPrivateProfileStringW(L"Controls", L"Preset", L"", preset, ARRAYSIZE(preset), ini);
        preset_ = !_wcsicmp(preset, L"Classic") ? Preset::Classic : !_wcsicmp(preset, L"Custom") ? Preset::Custom
                                                                                                   : Preset::Standard;
        if (!*preset) {
            // A settings file from before presets: its B/X wheel defaults are Classic, anything else is Custom.
            constexpr UINT missing = 0xffffffffu;
            const UINT next = GetPrivateProfileIntW(L"Controls", L"RadioNextPad", static_cast<INT>(missing), ini);
            const UINT previous = GetPrivateProfileIntW(L"Controls", L"RadioPreviousPad", static_cast<INT>(missing), ini);
            if (next != missing || previous != missing)
                preset_ = (next == XINPUT_GAMEPAD_B || next == missing) && (previous == XINPUT_GAMEPAD_X || previous == missing)
                    ? Preset::Classic : Preset::Custom;
        }
        using namespace radio_pad;
        constexpr uint32_t lb = XINPUT_GAMEPAD_LEFT_SHOULDER, rb = XINPUT_GAMEPAD_RIGHT_SHOULDER;
        constexpr uint32_t ls = XINPUT_GAMEPAD_LEFT_THUMB, rs = XINPUT_GAMEPAD_RIGHT_THUMB;
        constexpr uint32_t a = XINPUT_GAMEPAD_A, b = XINPUT_GAMEPAD_B, x = XINPUT_GAMEPAD_X, y = XINPUT_GAMEPAD_Y;
        //                                     Next Prev PlayPause VolUp VolDown SeekFwd       SeekBack     Shuffle Source
        constexpr std::array<uint32_t, kActions> standard{rb, lb, ls, y, b, kRightTrigger, kLeftTrigger, rs, x};
        constexpr std::array<uint32_t, kActions> classic{b, x, ls, 0, 0, kRightTrigger, kLeftTrigger, rs,
                                                         XINPUT_GAMEPAD_BACK};
        constexpr std::array<uint32_t, kActions> anytime{rb, lb, a, y, b, kRightTrigger, kLeftTrigger, rs, x};
        wheelPad_ = preset_ == Preset::Classic ? classic : standard;
        anytimePad_ = anytime;
        modifier_ = XINPUT_GAMEPAD_BACK;
        anytimeChords_ = number(L"AnytimeChords", 0, 1) != 0;
        stationSkip_ = number(L"StationSkip", 1, 1) != 0;
        if (preset_ == Preset::Custom) {
            constexpr const wchar_t* wheelNames[]{L"RadioNextPad", L"RadioPreviousPad", L"RadioPlayPausePad",
                L"RadioVolumeUpPad", L"RadioVolumeDownPad", L"RadioSeekForwardPad", L"RadioSeekBackPad",
                L"RadioShufflePad", L"RadioSourcePad"};
            constexpr const wchar_t* anytimeNames[]{L"NextPad", L"PreviousPad", L"PlayPausePad", L"VolumeUpPad",
                L"VolumeDownPad", L"SeekForwardPad", L"SeekBackPad", L"ShufflePad", L"SourcePad"};
            for (size_t i = 0; i < kActions; ++i) {
                wheelPad_[i] = number(wheelNames[i], wheelPad_[i], 0x3ffff);
                anytimePad_[i] = number(anytimeNames[i], 0, 0x3ffff);
            }
            modifier_ = number(L"PadModifier", 0, 0x3ffff);
            // Earlier versions enabled pad chords by setting PadModifier.
            if (modifier_) anytimeChords_ = true;
        }
        constexpr const wchar_t* keyNames[]{L"NextKey", L"PreviousKey", L"PlayPauseKey", L"VolumeUpKey",
            L"VolumeDownKey", L"SeekForwardKey", L"SeekBackKey", L"ShuffleKey", L"SourceKey"};
        constexpr UINT keyDefaults[]{'L', 'J', 'K', 'U', 'M', VK_OEM_6, VK_OEM_4, VK_HOME, VK_NEXT};
        for (size_t i = 0; i < kActions; ++i) keys_[i] = number(keyNames[i], keyDefaults[i], 254);
        exitKey_ = number(L"ExitKey", 'F', 254);
        exitPad_ = number(L"ExitPad", XINPUT_GAMEPAD_Y, 0x3ffff);
    }

    bool enabled() const { return enabled_; }
    Preset preset() const { return preset_; }

    // Returns the actions that started this call. Buttons already held when a context begins do nothing until
    // they are released and pressed again.
    uint32_t poll(const Context& context, uint32_t pad, ULONGLONG now) {
        if (!enabled_ || !context.focused) {
            reset();
            return 0;
        }
        const bool chord = down(VK_CONTROL) && down(VK_MENU);
        const bool anytime = context.listening && !context.wheel;
        const bool modifierHeld = anytimeChords_ && modifier_ && held(pad, modifier_);
        const bool lbHeld = held(pad, XINPUT_GAMEPAD_LEFT_SHOULDER);
        uint32_t wheelBlocked = 0;
        if (context.wheel) {
            for (size_t i = 0; i < kActions; ++i) {
                const uint32_t bit = 1u << i;
                const uint32_t binding = wheelPad_[i];
                // Holding LB opens the weapon wheel, which shares HUD_QUICK_SELECT (0x2c790e9c) with
                // the radio wheel. LB + RT / LB + LT switches weapons in the same slot; never treat
                // those (or unbound-LB wheel buttons in Classic) as radio actions, even if LB is
                // released slightly before RT/LT.
                const bool isSeek = bit == SeekForward || bit == SeekBack;
                const bool conflict = binding && !(binding & XINPUT_GAMEPAD_LEFT_SHOULDER) &&
                    (preset_ == Preset::Classic || isSeek);
                if (!conflict) continue;
                const bool downNow = held(pad, binding);
                if (lbHeld && downNow) lbBlocked_ |= bit;
                else if (!downNow) lbBlocked_ &= ~bit;
                if (lbHeld || (lbBlocked_ & bit)) wheelBlocked |= bit;
            }
        } else {
            lbBlocked_ = 0;
        }
        uint32_t active = 0;
        for (size_t i = 0; i < kActions; ++i) {
            const uint32_t bit = 1u << i;
            if (context.wheel && ((!(wheelBlocked & bit) && held(pad, wheelPad_[i])) || (!chord && down(keys_[i])))) active |= bit;
            if ((context.wheel || anytime) && chord && down(keys_[i])) active |= bit;
            if (anytime && modifierHeld && held(pad, anytimePad_[i])) active |= bit;
        }
        // A chord that shares the exit button (View + Y) is not an exit.
        if (context.seated && !context.wheel && !modifierHeld && !chord && (down(exitKey_) || held(pad, exitPad_)))
            active |= ExitTap;
        const uint32_t scope = (context.wheel ? 1u : 0u) | (anytime ? 2u : 0u) | (context.seated ? 4u : 0u);
        if (!ready_ || scope != scope_) {
            ready_ = true;
            scope_ = scope;
            previous_ = active;
            holdStart_ = 0;
            holdFired_ = false;
            return 0;
        }
        uint32_t started = active & ~previous_;
        uint32_t result = started & ~PlayPause;
        if (started & PlayPause) {
            holdStart_ = now;
            holdFired_ = false;
        } else if (holdStart_ && (active & PlayPause)) {
            if (!holdFired_ && now - holdStart_ >= kRepeatHoldMs) {
                result |= Repeat;
                holdFired_ = true;
            }
        } else if (holdStart_ && !(active & PlayPause)) {
            if (!holdFired_) result |= PlayPause;
            holdStart_ = 0;
            holdFired_ = false;
        }
        previous_ = active;
        return result;
    }

    // Next and Previous with the radio wheel open on one of the game's own stations, with the same buttons and keys.
    // LB and RB change the station there, so a layout that skips with them has only the keys.
    uint32_t pollStation(bool open, uint32_t pad) {
        if (!enabled_ || !stationSkip_ || !open) {
            stationReady_ = false;
            return 0;
        }
        const uint32_t usable = stationSkipPads();
        uint32_t active = 0;
        for (size_t i = 0; i < 2; ++i)
            if ((held(pad, wheelPad_[i]) && (wheelPad_[i] & usable) == wheelPad_[i] &&
                 !held(pad, XINPUT_GAMEPAD_LEFT_SHOULDER)) || down(keys_[i])) active |= 1u << i;
        const uint32_t started = stationReady_ ? active & ~stationPrevious_ : 0; // held since before: not a press
        stationReady_ = true;
        stationPrevious_ = active;
        return started == (Next | Previous) ? 0 : started;
    }

    // The pad buttons that skip on the game's stations; nothing else may use them there.
    uint32_t stationSkipPads() const {
        uint32_t pads = 0;
        if (enabled_ && stationSkip_)
            for (size_t i = 0; i < 2; ++i)
                if (!(wheelPad_[i] & (XINPUT_GAMEPAD_LEFT_SHOULDER | XINPUT_GAMEPAD_RIGHT_SHOULDER))) pads |= wheelPad_[i];
        return pads;
    }

    void reset() {
        ready_ = false;
        previous_ = 0;
        lbBlocked_ = 0;
        holdStart_ = 0;
        holdFired_ = false;
    }

private:
    static bool down(UINT key) { return key && (GetAsyncKeyState(static_cast<int>(key)) & 0x8000); }
    static bool held(uint32_t state, uint32_t binding) { return binding && (state & binding) == binding; }

    std::array<uint32_t, kActions> wheelPad_{}, anytimePad_{};
    std::array<UINT, kActions> keys_{};
    uint32_t modifier_ = 0, exitPad_ = 0, previous_ = 0, scope_ = 0, lbBlocked_ = 0, stationPrevious_ = 0;
    UINT exitKey_ = 0;
    ULONGLONG holdStart_ = 0;
    Preset preset_ = Preset::Standard;
    bool enabled_ = false, anytimeChords_ = false, ready_ = false, holdFired_ = false;
    bool stationSkip_ = false, stationReady_ = false;
};

} // namespace radio_controls
