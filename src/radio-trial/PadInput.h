// SPDX-License-Identifier: GPL-3.0-or-later
// PadInput.h  --  one controller state from XInput, or from a Sony pad read directly through WinMM.
//
// XInput covers Xbox pads and anything Steam Input or DS4Windows presents as one. Without an XInput pad,
// DualShock 4, DualSense and DualSense Edge are read through the Windows joystick API, which only reads input
// reports: nothing is written to the controller. Sony buttons are mapped to their XInput positions.
#pragma once
#include <windows.h>
#include <Xinput.h>
#include <mmsystem.h>
#include <climits>
#include <cstdint>

namespace radio_pad {

// XInput buttons, plus the two triggers as digital bits that XInput leaves unused.
constexpr uint32_t kLeftTrigger = 0x10000;
constexpr uint32_t kRightTrigger = 0x20000;
constexpr BYTE kTriggerThreshold = 96;

struct PadState {
    uint32_t buttons = 0;
    bool connected = false;
    bool sony = false;
};

// Sony pads on the Windows joystick API number their buttons Square, Cross, Circle, Triangle, L1, R1, L2, R2,
// Share/Create, Options, L3, R3, PS, touchpad.
inline uint32_t sonyButtons(DWORD joy, DWORD pov) {
    constexpr uint32_t map[]{
        XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_Y,
        XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, kLeftTrigger, kRightTrigger,
        XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB,
    };
    uint32_t result = 0;
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); ++i)
        if (joy & (1u << i)) result |= map[i];
    if (pov != JOY_POVCENTERED && pov < 36000) {
        if (pov >= 31500 || pov <= 4500) result |= XINPUT_GAMEPAD_DPAD_UP;
        if (pov >= 4500 && pov <= 13500) result |= XINPUT_GAMEPAD_DPAD_RIGHT;
        if (pov >= 13500 && pov <= 22500) result |= XINPUT_GAMEPAD_DPAD_DOWN;
        if (pov >= 22500 && pov <= 31500) result |= XINPUT_GAMEPAD_DPAD_LEFT;
    }
    return result;
}

inline bool sonyPad(const JOYCAPSW& caps) {
    // Sony's USB vendor ID; DualShock 4 (05C4, 09CC, wireless adapter 0BA0), DualSense (0CE6) and Edge (0DF2).
    return caps.wMid == 0x054c;
}

class Pad {
public:
    PadState read(ULONGLONG now) {
        PadState state;
        if (now >= nextScan) scan(now);
        XINPUT_STATE x{};
        if (xinput < XUSER_MAX_COUNT && XInputGetState(xinput, &x) == ERROR_SUCCESS) {
            state.connected = true;
            state.buttons = x.Gamepad.wButtons;
            if (x.Gamepad.bLeftTrigger >= kTriggerThreshold) state.buttons |= kLeftTrigger;
            if (x.Gamepad.bRightTrigger >= kTriggerThreshold) state.buttons |= kRightTrigger;
            return state;
        }
        if (xinput < XUSER_MAX_COUNT) nextScan = 0; // unplugged: look again next time
        if (sony == UINT_MAX) return state;
        JOYINFOEX info{};
        info.dwSize = sizeof(info);
        info.dwFlags = JOY_RETURNBUTTONS | JOY_RETURNPOV;
        if (joyGetPosEx(sony, &info) != JOYERR_NOERROR) {
            sony = UINT_MAX;
            nextScan = 0;
            return state;
        }
        state.connected = state.sony = true;
        state.buttons = sonyButtons(info.dwButtons, info.dwPOV);
        return state;
    }

private:
    void scan(ULONGLONG now) {
        nextScan = now + 3000;
        xinput = XUSER_MAX_COUNT;
        XINPUT_STATE x{};
        for (DWORD slot = 0; slot < XUSER_MAX_COUNT; ++slot) {
            if (XInputGetState(slot, &x) == ERROR_SUCCESS) { xinput = slot; return; }
        }
        sony = UINT_MAX;
        const UINT count = joyGetNumDevs();
        for (UINT slot = 0; slot < count && slot < 16; ++slot) {
            JOYCAPSW caps{};
            if (joyGetDevCapsW(slot, &caps, sizeof(caps)) != JOYERR_NOERROR || !sonyPad(caps)) continue;
            JOYINFOEX info{};
            info.dwSize = sizeof(info);
            info.dwFlags = JOY_RETURNBUTTONS;
            if (joyGetPosEx(slot, &info) == JOYERR_NOERROR) { sony = slot; return; }
        }
    }

    DWORD xinput = XUSER_MAX_COUNT;
    UINT sony = UINT_MAX;
    ULONGLONG nextScan = 0;
};

} // namespace radio_pad
