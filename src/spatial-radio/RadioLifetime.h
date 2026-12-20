#pragma once
#include <windows.h>
#include <string>

inline std::wstring radioStopName(DWORD pid) {
    return L"Local\\SpotifyRadio-Stop-" + std::to_wstring(pid);
}

class RadioLifetime {
public:
    // interrupt (optional, not owned): an event that also ends this lifetime, such as a source switch.
    explicit RadioLifetime(DWORD pid, HANDLE interrupt = nullptr)
        : game(OpenProcess(SYNCHRONIZE, FALSE, pid)),
          stop(OpenEventW(SYNCHRONIZE, FALSE, radioStopName(pid).c_str())), interrupt(interrupt) {}
    ~RadioLifetime() {
        if (stop) CloseHandle(stop);
        if (game) CloseHandle(game);
    }
    RadioLifetime(const RadioLifetime&) = delete;
    RadioLifetime& operator=(const RadioLifetime&) = delete;
    explicit operator bool() const { return game && stop; }
    bool alive(DWORD milliseconds = 0) const {
        if (!*this) return false;
        const HANDLE signals[]{game, stop, interrupt};
        return WaitForMultipleObjects(interrupt ? 3 : 2, signals, FALSE, milliseconds) == WAIT_TIMEOUT;
    }
private:
    HANDLE game, stop, interrupt;
};
