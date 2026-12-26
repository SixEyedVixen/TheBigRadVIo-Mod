// SPDX-License-Identifier: GPL-3.0-or-later
// PadInput.h  --  one controller state from XInput, or from a Sony pad read directly (SonyPad.h).
//
// XInput covers Xbox pads and anything Steam Input or DS4Windows presents as one. Without an XInput pad,
// DualShock 4, DualSense and DualSense Edge are read from their own reports, mapped to the XInput positions.
#pragma once
#include "SonyPad.h"

namespace radio_pad {

constexpr BYTE kTriggerThreshold = 96;

struct PadState {
    uint32_t buttons = 0;
    bool connected = false;
    bool sony = false;
};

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
        const uint32_t native = sony.state();
        state.connected = state.sony = (native & kSonyConnected) != 0;
        state.buttons = native & ~kSonyConnected;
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
    }

    DWORD xinput = XUSER_MAX_COUNT;
    SonyPad sony;
    ULONGLONG nextScan = 0;
};

} // namespace radio_pad
