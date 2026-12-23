#pragma once
#include <windows.h>
#include <string>

// One radio per game. The name is the one versions before 2.2.0 used, so a leftover old plugin and this one never both run.
inline HANDLE claimRadioProcess() {
    const auto name = L"Local\\SpotifyRadio-Owner-" + std::to_wstring(GetCurrentProcessId());
    const HANDLE claim = CreateMutexW(nullptr, FALSE, name.c_str());
    if (claim && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(claim);
        return nullptr;
    }
    return claim;
}
