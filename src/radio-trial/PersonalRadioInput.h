// SPDX-License-Identifier: GPL-3.0-or-later
// XInput and native Sony controller fallback adapted from SardineCat alpha.18.
#pragma once
#include <windows.h>
#include <Xinput.h>
#include <mmsystem.h>
#include <climits>
#include <cwchar>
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

    bool powerButton(uint64_t now) {
        if (!foreground()) return false;
        XINPUT_STATE state{};
        if (now >= nextScan) {
            nextScan = now + 3000;
            pad = XUSER_MAX_COUNT;
            sony = UINT_MAX;
            for (DWORD slot = 0; slot < XUSER_MAX_COUNT; ++slot) {
                if (XInputGetState(slot, &state) != ERROR_SUCCESS) continue;
                pad = slot;
                break;
            }
            if (pad == XUSER_MAX_COUNT) {
                const UINT count = joyGetNumDevs();
                for (UINT slot = 0; slot < count && slot < 32; ++slot) {
                    JOYCAPSW caps{};
                    if (joyGetDevCapsW(slot, &caps, sizeof(caps)) == JOYERR_NOERROR &&
                        (caps.wMid == 0x054c || std::wcsstr(caps.szPname, L"Wireless Controller") ||
                         std::wcsstr(caps.szPname, L"DualSense"))) {
                        sony = slot;
                        break;
                    }
                }
            }
        }
        if (pad < XUSER_MAX_COUNT && XInputGetState(pad, &state) == ERROR_SUCCESS)
            return (state.Gamepad.wButtons & XINPUT_GAMEPAD_A) != 0;
        JOYINFOEX info{};
        info.dwSize = sizeof(info);
        info.dwFlags = JOY_RETURNBUTTONS;
        return sony != UINT_MAX && joyGetPosEx(sony, &info) == JOYERR_NOERROR && (info.dwButtons & JOY_BUTTON2);
    }

private:
    bigradvio::FootMode previous = bigradvio::FootMode::Off;
    bool accepting = false;
    DWORD pad = XUSER_MAX_COUNT;
    UINT sony = UINT_MAX;
    uint64_t nextScan = 0;
};
}
