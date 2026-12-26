// SPDX-License-Identifier: GPL-3.0-or-later
// Manual device shortcuts and the receiver power button, adapted from SardineCat alpha.18.
#pragma once
#include <windows.h>
#include "PadInput.h"
#include "../spatial-radio/PersonalRadio.h"

namespace personal_radio_input {
inline bool foreground() {
    DWORD owner = 0;
    const HWND window = GetForegroundWindow();
    if (window) GetWindowThreadProcessId(window, &owner);
    return owner == GetCurrentProcessId();
}

class Input {
public:
    bigradvio::FootMode shortcut(bool eligible) {
        using bigradvio::FootMode;
        if (!eligible || !foreground()) {
            accepting = false;
            return FootMode::Off;
        }
        FootMode down = FootMode::Off;
        if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) && (GetAsyncKeyState(VK_SHIFT) & 0x8000)) {
            if (GetAsyncKeyState('H') & 0x8000) down = FootMode::Headgear;
            else if (GetAsyncKeyState('P') & 0x8000) down = FootMode::Portable;
        }
        const auto command = accepting && previous == FootMode::Off ? down : FootMode::Off;
        previous = down;
        accepting = true;
        return command;
    }

    // Cross on Sony pads, A on XInput.
    static bool powerButton(const radio_pad::PadState& pad) {
        return foreground() && (pad.buttons & XINPUT_GAMEPAD_A) != 0;
    }

private:
    bigradvio::FootMode previous = bigradvio::FootMode::Off;
    bool accepting = false;
};
}
