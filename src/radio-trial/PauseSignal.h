// Read the same app table and state used by the game's map/pause query.
namespace pause_signal {
constexpr uintptr_t appManager = 0x999abd8;
constexpr uintptr_t appStateGetter = 0x4df8430;
constexpr uint32_t mapApp = 0x8646b488;
constexpr uint32_t pauseApp = 0x01c46ad2;

struct Entry {
    uint32_t key;
    uintptr_t app;
};
static_assert(sizeof(Entry) == 16);

inline bool supported(uintptr_t base) {
    constexpr uint8_t query[]{0x56,0x66,0x85,0xd2,0x74,0x57,0x0f,0xb7,0xd2};
    constexpr uint8_t manager[]{0x48,0x8b,0x05,0x81,0x20,0xad,0x04,0xc3};
    constexpr uint8_t state[]{0x48,0x8d,0x41,0x18,0xc3};
    constexpr uint8_t mapCall[]{0x0f,0xb7,0x50,0x28,0x48,0x8b,0x48,0x20,0x41,0xb8,0x88,0xb4,0x46,0x86};
    constexpr uint8_t pauseCall[]{0x0f,0xb7,0x50,0x28,0x48,0x8b,0x48,0x20,0x41,0xb8,0xd2,0x6a,0xc4,0x01};
    return matches(base + 0x6e640, query) && matches(base + 0x4ec8b50, manager) &&
           matches(base + appStateGetter, state) && matches(base + 0x119a790, mapCall) &&
           matches(base + 0x119a7b6, pauseCall);
}

// The radio UI itself queries app 0x2c790e9c through this read-only wrapper.
constexpr uintptr_t radioSelectorQuery = 0x12ac20;

inline bool selectorSupported(uintptr_t base) {
    constexpr uint8_t query[]{0x48,0x8b,0x05,0xb1,0xff,0x86,0x09,0x0f,0xb7,0x50,0x28,0x41,0xb8,0x9c,0x0e,0x79,0x2c,
        0x48,0x8b,0x48,0x20,0xe9,0x76,0xdb,0xfb,0xff};
    constexpr uint8_t lookup[]{0x56,0x66,0x85,0xd2,0x74,0x57,0x0f,0xb7,0xd2};
    constexpr uint8_t activeState[]{0x80,0xf9,0x02,0x0f,0x94,0xc0,0xc3};
    return matches(base + radioSelectorQuery, query) && matches(base + 0xe87b0, lookup) &&
        matches(base + 0x5229600, activeState);
}

inline bool selectorOpen(uintptr_t base) {
    uintptr_t manager = 0, entries = 0;
    uint16_t count = 0;
    if (!read(base + appManager, manager) || !manager ||
        !read(manager + 0x20, entries) || !entries || !read(manager + 0x28, count) || !count || count > 1024) return false;
    return reinterpret_cast<bool (*)()>(base + radioSelectorQuery)();
}

// 0 means unavailable, 1 means gameplay, and 2 means map or pause.
inline LONG appStatus(uintptr_t base, uintptr_t table, uint16_t count, uint32_t key) {
    size_t first = 0, end = count;
    while (first < end) {
        const size_t middle = first + (end - first) / 2;
        Entry entry{};
        if (!read(table + middle * sizeof(entry), entry)) return 0;
        if (entry.key < key) first = middle + 1;
        else end = middle;
    }
    if (first == count) return 1;
    Entry entry{};
    if (!read(table + first * sizeof(entry), entry)) return 0;
    if (entry.key != key || !entry.app) return 1;
    uintptr_t vtable = 0, getter = 0;
    uint8_t state = 0;
    if (!read(entry.app, vtable) || !vtable || !read(vtable + 0x28, getter) ||
        getter != base + appStateGetter || !read(entry.app + 0x3a, state)) return 0;
    return state >= 2 ? 2 : 1;
}

inline bool gameInFront() {
    DWORD owner = 0;
    const HWND front = GetForegroundWindow();
    return front && GetWindowThreadProcessId(front, &owner) && owner == GetCurrentProcessId();
}

// [Behavior] PauseOnFocusLoss=1 treats another window in front like the pause menu. The plugin updates it live.
inline std::atomic<bool> pauseOnFocusLoss{false};

inline void run(uintptr_t base, DesktopBridge* bridge, HANDLE stop, SpatialBridge* spatial) {
    LONG previous = 0, published = 0;
    do {
        uintptr_t manager = 0, table = 0, recheck = 0;
        uint16_t count = 0, recheckCount = 0;
        LONG status = 0;
        if (read(base + appManager, manager) && manager &&
            read(manager + 0x20, table) && table && read(manager + 0x28, count) &&
            count && count <= 1024) {
            const LONG map = appStatus(base, table, count, mapApp);
            const LONG pause = appStatus(base, table, count, pauseApp);
            if (read(manager + 0x20, recheck) && recheck == table &&
                read(manager + 0x28, recheckCount) && recheckCount == count) {
                if (map == 2 || pause == 2) status = 2;
                else if (map == 1 && pause == 1) status = 1;
                if (status == 1 && pauseOnFocusLoss.load(std::memory_order_relaxed) && !gameInFront()) status = 2;
            }
        }
        // Two consistent samples avoid acting on the gap between pause and map.
        if (status == previous && status != published) {
            if (bridge) InterlockedExchange(&bridge->pauseStatus, status);
            if (spatial) setSpatialPause(*spatial, status);
            published = status;
        }
        previous = status;
    } while (WaitForSingleObject(stop, 60) == WAIT_TIMEOUT);
}
}
