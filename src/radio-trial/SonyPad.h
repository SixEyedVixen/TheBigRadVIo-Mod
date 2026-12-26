// SPDX-License-Identifier: GPL-3.0-or-later
// SonyPad.h  --  buttons of a DualShock 4, DualSense or DualSense Edge, read from its HID input reports.
//
// This replaces the Windows joystick API (joyGetDevCaps and joyGetPosEx). That API loads the old DirectInput into the
// game, and two crash reports show the heap failing inside it while it listed devices, both with no pad connected.
// Here one background thread opens the pad for reading only, shared with the game, and waits for its reports. Nothing
// is written to the pad, and the game thread only reads one number.
#pragma once
#include <windows.h>
#include <Xinput.h>
#include <initguid.h>
#include <cfgmgr32.h>
#include <hidsdi.h>
#include <atomic>
#include <cstdint>
#include <cwctype>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "hid.lib")
#pragma comment(lib, "cfgmgr32.lib")

namespace radio_pad {

// XInput buttons, plus the two triggers as digital bits that XInput leaves unused.
constexpr uint32_t kLeftTrigger = 0x10000;
constexpr uint32_t kRightTrigger = 0x20000;
constexpr uint32_t kSonyConnected = 0x80000000;

struct SonyModel {
    bool dualSense = false;
    size_t reportBytes = 0; // the longest input report; 64 over USB, more over Bluetooth
    bool adapter = false;   // Sony's wireless adapter for the DualShock 4
};

// The three button bytes have the same layout in every report: D-Pad in the low nibble, then Square, Cross, Circle,
// Triangle, L1, R1, L2, R2, Share/Create, Options, L3, R3. Mapped to their XInput positions.
inline uint32_t sonyButtons(uint8_t first, uint8_t second) {
    constexpr uint32_t map[]{
        XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_Y,
        XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, kLeftTrigger, kRightTrigger,
        XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB,
    };
    const uint32_t pressed = (first >> 4) | (static_cast<uint32_t>(second) << 4);
    uint32_t result = 0;
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); ++i)
        if (pressed & (1u << i)) result |= map[i];
    const unsigned pad = first & 15; // clockwise from up; 8 is released
    if (pad == 7 || pad <= 1) result |= XINPUT_GAMEPAD_DPAD_UP;
    if (pad >= 1 && pad <= 3) result |= XINPUT_GAMEPAD_DPAD_RIGHT;
    if (pad >= 3 && pad <= 5) result |= XINPUT_GAMEPAD_DPAD_DOWN;
    if (pad >= 5 && pad <= 7) result |= XINPUT_GAMEPAD_DPAD_LEFT;
    return result;
}

// False for a report that carries no buttons; the last state then stays.
inline bool sonyReport(const SonyModel& model, const uint8_t* report, size_t size, uint32_t& state) {
    if (!size) return false;
    size_t at = 0;
    if (report[0] == 0x01) at = model.dualSense && model.reportBytes == 64 ? 8 : 5;
    else if (model.dualSense && report[0] == 0x31) at = 9;
    else if (!model.dualSense && report[0] >= 0x11 && report[0] <= 0x19) at = 7;
    if (!at || size < at + 2) return false;
    // Sony's wireless adapter keeps sending empty reports while no pad is paired with it.
    if (model.adapter && report[0] == 0x01 && size > 31 && (report[31] & 4)) {
        state = 0;
        return true;
    }
    state = kSonyConnected | sonyButtons(report[at], report[at + 1]);
    return true;
}

class SonyPad {
public:
    SonyPad() = default;
    SonyPad(const SonyPad&) = delete;
    SonyPad& operator=(const SonyPad&) = delete;
    ~SonyPad() { if (shared_ && shared_->stop) SetEvent(shared_->stop); }

    // kSonyConnected and the buttons, or 0 without a pad. The first call starts the reader.
    uint32_t state() {
        if (!started_) {
            started_ = true;
            try {
                auto shared = std::make_shared<Shared>();
                if (shared->stop) {
                    std::thread([shared] { run(*shared); }).detach();
                    shared_ = shared;
                }
            } catch (...) {} // no thread: no pad buttons
        }
        return shared_ ? shared_->state.load(std::memory_order_relaxed) : 0;
    }

    struct Shared {
        HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        std::atomic<uint32_t> state{0};
        Shared() = default;
        Shared(const Shared&) = delete;
        Shared& operator=(const Shared&) = delete;
        ~Shared() { if (stop) CloseHandle(stop); }
    };

    // Until the device goes away or the reader is stopped. `device` must be opened for overlapped reading.
    static void readReports(Shared& shared, HANDLE device, const SonyModel& model) {
        const HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!done) return;
        std::vector<uint8_t> report(model.reportBytes);
        for (;;) {
            OVERLAPPED request{};
            request.hEvent = done;
            DWORD size = 0;
            if (!ReadFile(device, report.data(), static_cast<DWORD>(report.size()), nullptr, &request) &&
                GetLastError() != ERROR_IO_PENDING) break;
            const HANDLE events[]{shared.stop, done};
            const bool stopped = WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1;
            if (stopped) CancelIoEx(device, &request);
            // Also waits for the cancelled read, which still owns the buffer.
            if (!GetOverlappedResult(device, &request, &size, TRUE) || stopped) break;
            uint32_t state = 0;
            if (sonyReport(model, report.data(), size, state)) shared.state.store(state, std::memory_order_relaxed);
        }
        shared.state.store(0, std::memory_order_relaxed);
        CloseHandle(done);
    }

private:
    static void run(Shared& shared) {
        do {
            SonyModel model;
            const HANDLE device = open(model);
            if (device == INVALID_HANDLE_VALUE) continue;
            readReports(shared, device, model);
            CloseHandle(device);
        } while (WaitForSingleObject(shared.stop, 2000) == WAIT_TIMEOUT);
    }

    static HANDLE open(SonyModel& model) {
        GUID hid{};
        HidD_GetHidGuid(&hid);
        ULONG length = 0;
        if (CM_Get_Device_Interface_List_SizeW(&length, &hid, nullptr, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS ||
            length < 2) return INVALID_HANDLE_VALUE;
        std::vector<wchar_t> list(length + 1);
        if (CM_Get_Device_Interface_ListW(&hid, nullptr, list.data(), length, CM_GET_DEVICE_INTERFACE_LIST_PRESENT) != CR_SUCCESS)
            return INVALID_HANDLE_VALUE;
        for (const wchar_t* path = list.data(); *path; path += std::wcslen(path) + 1) {
            // Sony's vendor ID over USB and over Bluetooth. No other device is opened.
            std::wstring name(path);
            for (auto& c : name) c = static_cast<wchar_t>(std::towlower(c));
            if (name.find(L"vid_054c") == std::wstring::npos && name.find(L"vid&0002054c") == std::wstring::npos) continue;
            const HANDLE device = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                              OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
            if (device == INVALID_HANDLE_VALUE) continue;
            if (describe(device, model)) return device;
            CloseHandle(device);
        }
        return INVALID_HANDLE_VALUE;
    }

    static bool describe(HANDLE device, SonyModel& model) {
        HIDD_ATTRIBUTES id{};
        id.Size = sizeof id;
        if (!HidD_GetAttributes(device, &id) || id.VendorID != 0x054c) return false;
        // DualSense and Edge; DualShock 4 (two versions) and its wireless adapter.
        model.dualSense = id.ProductID == 0x0ce6 || id.ProductID == 0x0df2;
        if (!model.dualSense && id.ProductID != 0x05c4 && id.ProductID != 0x09cc && id.ProductID != 0x0ba0) return false;
        model.adapter = id.ProductID == 0x0ba0;
        PHIDP_PREPARSED_DATA data = nullptr;
        if (!HidD_GetPreparsedData(device, &data)) return false;
        HIDP_CAPS caps{};
        const bool read = HidP_GetCaps(data, &caps) == HIDP_STATUS_SUCCESS;
        HidD_FreePreparsedData(data);
        model.reportBytes = caps.InputReportByteLength;
        return read && caps.UsagePage == 1 && caps.Usage == 5 && model.reportBytes >= 10; // a gamepad
    }

    std::shared_ptr<Shared> shared_;
    bool started_ = false;
};

} // namespace radio_pad
