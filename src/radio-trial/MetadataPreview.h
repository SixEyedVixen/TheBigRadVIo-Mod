namespace metadata_preview {
constexpr uintptr_t textClass = 0x61a2c90;
constexpr uintptr_t updateRva = 0x22b8850;
constexpr uintptr_t setterRva = 0xb84d20;
constexpr uintptr_t dispatchReturn = 0x2a2239a;
constexpr uint32_t screenId = 0x2c790e9c;
constexpr uint32_t mediaTitle = 0xf73ec61a;
constexpr uint32_t songTitle = 0x9809dd82;
constexpr uint32_t artistName = 0x9cd9cb41;
constexpr uint32_t textProperty = 0xb5a7cd47;
constexpr uint32_t rawProperty = 0x6844ca32;
constexpr uint32_t styleProperty = 0xb90f95b4;
// The prefab binds this style to the false branch of _isAudioEnabled.
constexpr uint32_t radioOffStyle = 0x44fe7615;
constexpr char spotifyLabel[] = "Spotify Radio";
constexpr char ytmLabel[] = "YT Music Radio";
constexpr char localLabel[] = "Local Music Radio";
std::atomic<const char*> brandedLabel{spotifyLabel};
// [Station] Name: one label for every source. It can change while playing, so the label hooks read it through a
// pointer to one of several buffers; a buffer is only rewritten three changes after it was last published.
char customLabels[4][64]{};
std::atomic<unsigned> customSlot{0};
std::atomic<const char*> customLabel{customLabels[0]};

void setCustomName(const wchar_t* name) {
    char utf8[64]{};
    if (name && *name && WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8, sizeof utf8, nullptr, nullptr) <= 0)
        utf8[0] = 0; // longer than the label allows: keep the source name
    if (!std::strcmp(utf8, customLabel.load())) return;
    char* slot = customLabels[(customSlot.fetch_add(1) + 1) % 4];
    std::memcpy(slot, utf8, sizeof utf8);
    customLabel.store(slot);
}

void setStationSource(AudioSource::Mode mode) {
    const char* name = spotifyLabel;
    if (mode == AudioSource::Mode::YTMusicDesktop || mode == AudioSource::Mode::YTMRs) name = ytmLabel;
    else if (mode == AudioSource::Mode::Folder) name = localLabel;
    if (const char* custom = customLabel.load(); custom[0]) name = custom;
    brandedLabel.store(name, std::memory_order_relaxed);
}

const char* stationName() {
    return brandedLabel.load(std::memory_order_relaxed);
}

using Update = void (*)(uintptr_t, const uint32_t*);
using SetRaw = void (*)(uintptr_t, const char*);

uintptr_t gameBase = 0;
Update original = nullptr;
SetRaw setRaw = nullptr;
volatile LONG reported = 0;
std::atomic<const DesktopBridge*> desktop{nullptr};
std::atomic<bool> receiverOff{false};
std::atomic<uint32_t> mediaIndex{UINT32_MAX}, titleIndex{UINT32_MAX}, artistIndex{UINT32_MAX};
std::atomic<bool> watchSelector{false};
std::atomic<bool> selectorOwnLabel{false};
std::atomic<bool> nativeBackend{false};
std::atomic<ULONGLONG> selectorLabelAt{0}, selectorLayoutAt{0};
constexpr ULONGLONG selectorLifetimeMs = 250;

bool selectorRecent(ULONGLONG sample, ULONGLONG now) {
    return sample && sample <= now && now - sample <= selectorLifetimeMs;
}

void setNativeBackend(bool enabled) {
    nativeBackend.store(enabled, std::memory_order_release);
}
thread_local bool settingText = false;
thread_local uintptr_t refreshingWidget = 0;
thread_local bool sawRawUpdate = false;
thread_local MetadataRefresh metadata;
std::atomic<bool> diagnosticSelected{false};

enum class TracePoint {
    LabelMatched, LabelRejected, LayoutNearLabel, Queue, NoLayoutAfterLabel, Ineligible, Registry,
    MissingLabel, OtherLabel, MissingTitle, MissingArtist, Style, Metadata, TextStorage,
    WidgetChanged, Rebind, AfterLayout, Count
};

bool traceAllowed(TracePoint point, LONG sequence, bool record = true) {
    struct TraceState { LONG sequence = 0; ULONGLONG at = 0; };
    static thread_local TraceState last[static_cast<size_t>(TracePoint::Count)]{};
    auto& state = last[static_cast<size_t>(point)];
    const auto now = GetTickCount64();
    if (state.at && state.sequence == sequence && now - state.at < 4000) return false;
    if (record) state = {sequence, now};
    return true;
}

enum class TextMatch { Equal, Different, Unavailable };

bool sameCharacter(char a, char b, bool ignoreCase) {
    const auto lower = [](char ch) { return ch >= 'A' && ch <= 'Z' ? ch + ('a' - 'A') : ch; };
    return ignoreCase ? lower(a) == lower(b) : a == b;
}

TextMatch compareText(uintptr_t widget, const char* expected, bool ignoreCase = false) {
    uintptr_t raw = 0;
    if (!read(widget + 0x190, raw)) return TextMatch::Unavailable;
    if (!raw) return *expected ? TextMatch::Different : TextMatch::Equal;
    const size_t bytes = std::strlen(expected) + 1;
    if (bytes > textCapacity) return TextMatch::Unavailable;
    char actual[textCapacity];
    SIZE_T got = 0;
    if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(raw), actual, bytes, &got) &&
        got == bytes) {
        if (!ignoreCase) return std::memcmp(actual, expected, bytes) == 0 ? TextMatch::Equal : TextMatch::Different;
        for (size_t i = 0; i < bytes; ++i)
            if (!sameCharacter(actual[i], expected[i], true)) return TextMatch::Different;
        return TextMatch::Equal;
    }
    // A shorter string can end just before an unreadable page.
    for (size_t i = 0; i < bytes; ++i) {
        char ch = 0;
        if (!read(raw + i, ch)) return TextMatch::Unavailable;
        if (!sameCharacter(ch, expected[i], ignoreCase)) return TextMatch::Different;
    }
    return TextMatch::Equal;
}

bool rawEquals(uintptr_t widget, const char* expected, bool ignoreCase = false) {
    return compareText(widget, expected, ignoreCase) == TextMatch::Equal;
}

bool radioTextName(uintptr_t widget, uint32_t& name) {
    uint32_t scope = 0;
    uintptr_t vtable = 0;
    return widget && read(widget + 0x134, name) &&
           (name == mediaTitle || name == songTitle || name == artistName) &&
           read(widget, vtable) && vtable == gameBase + textClass &&
           read(widget + 0x80, scope) && scope == screenId;
}

bool isStockWkttLabel(uintptr_t widget) {
    // Both WKTT entries in each of the 13 localization tables in the
    // verified game archive resolve to one of these six strings.
    constexpr const char* labels[]{
        "WKTT", "NSLV", "WKTT (Sabemos la verdad)", "~fo|FontName=$font7~WKTT~fo~",
        u8"\u6d1e\u82e5\u89c2\u706b", u8"\u771f\u76f8\u5927\u63ed\u79d8",
    };
    for (const auto* label : labels) {
        if (rawEquals(widget, label, true)) return true;
    }
    return false;
}

enum class StationLabel { Other, StockWktt, Branded };

StationLabel stationLabel(uintptr_t widget) {
    if (!widget) return StationLabel::Other;
    const char* name = stationName();
    if (rawEquals(widget, name, true)) return StationLabel::Branded;
    // The existing installer may already have applied this label to the
    // Spanish resource. It still identifies the WKTT slot for the other sources.
    // After a source switch the slot still shows the previous source's label.
    // Earlier custom names stay in their buffers, so a renamed slot is still recognized.
    for (const char* known : {spotifyLabel, ytmLabel, localLabel, static_cast<const char*>(customLabels[0]),
                              static_cast<const char*>(customLabels[1]), static_cast<const char*>(customLabels[2]),
                              static_cast<const char*>(customLabels[3])}) {
        if (*known && known != name && std::strcmp(known, name) && rawEquals(widget, known, true))
            return StationLabel::StockWktt;
    }
    return isStockWkttLabel(widget) ? StationLabel::StockWktt : StationLabel::Other;
}

// Read only a bounded printable sample of a validated text widget.
template<size_t Size>
void describeLabel(uintptr_t widget, char (&text)[Size]) {
    uintptr_t raw = 0;
    if (!widget || !read(widget + 0x190, raw)) {
        strcpy_s(text, "<unavailable>");
        return;
    }
    if (!raw) {
        strcpy_s(text, "<empty>");
        return;
    }
    for (size_t i = 0; i + 1 < sizeof(text); ++i) {
        char value = 0;
        if (!read(raw + i, value)) {
            strcpy_s(text, "<unreadable>");
            return;
        }
        if (!value) {
            if (!i) strcpy_s(text, "<empty>");
            return;
        }
        text[i] = static_cast<unsigned char>(value) < 32 || value == '\x7f' ? ' ' : value;
    }
}

void reportOnce(LONG bit, const char* message) {
    if (!(InterlockedOr(&reported, bit) & bit)) logLine(message);
}

void writeText(uintptr_t widget, const char* value) {
    const bool wasSetting = settingText;
    settingText = true;
    setRaw(widget, value);
    settingText = wasSetting;
}

void applyText(uintptr_t widget, const char* value) {
    if (compareText(widget, value) == TextMatch::Different) writeText(widget, value);
}

#include "MetadataUiPass.h"

void update(uintptr_t widget, const uint32_t* property) {
    if (settingText) {
        if (widget == refreshingWidget && property && *property == rawProperty) sawRawUpdate = true;
        original(widget, property);
        return;
    }
    if (!property || reinterpret_cast<uintptr_t>(_ReturnAddress()) != gameBase + dispatchReturn) {
        original(widget, property);
        return;
    }
    const uint32_t key = *property;
    uint32_t name = 0;
    if ((key != rawProperty && key != textProperty && key != styleProperty) || !radioTextName(widget, name)) {
        uintptr_t table = 0;
        uint32_t scope = 0, otherName = 0;
        const auto actionLabel = [&] {
            return read(widget, table) && table == gameBase + textClass &&
                read(widget + 0x80, scope) && scope == screenId &&
                read(widget + 0x134, otherName) && otherName != mediaTitle &&
                otherName != songTitle && otherName != artistName;
        };
        const bool observe = (key == rawProperty || key == textProperty) &&
            portable_ui::enabled.load(std::memory_order_relaxed) &&
            portable_ui::station.load(std::memory_order_relaxed) == bigradvio::PortableStation::Ours &&
            actionLabel();
        char incoming[128]{};
        if (observe) describeLabel(widget, incoming);
        original(widget, property);
        if (observe && actionLabel()) {
            char text[128]{};
            describeLabel(widget, text);
            // The original setter can consume a transient volume label before returning.
            if (!bigradvio::portablePrompt(text).volume && bigradvio::portablePrompt(incoming).volume)
                portable_ui::observePrompt(incoming, GetTickCount64());
            portable_ui::observePrompt(text, GetTickCount64());
        }
        return;
    }

    const bool stationUpdate = name == mediaTitle && key == rawProperty;
    uint32_t index = UINT32_MAX;
    if (read(widget + 0x130, index)) {
        auto& slot = name == mediaTitle ? mediaIndex : name == songTitle ? titleIndex : artistIndex;
        slot.store(index, std::memory_order_relaxed);
    }
    // Match the incoming label before the original property update, as PR #5
    // does. The original can replace the raw string before it returns.
    const auto before = stationUpdate ? stationLabel(widget) : StationLabel::Other;
    char beforeText[81]{};
    const auto* bridge = stationUpdate ? desktop.load(std::memory_order_acquire) : nullptr;
    const LONG sequence = bridge ? bridge->sequence : 0;
    const bool selected = stationUpdate && diagnosticSelected.load(std::memory_order_relaxed);
    const bool mayTraceMatched = stationUpdate && traceAllowed(TracePoint::LabelMatched, sequence, false);
    const bool mayTraceRejected = selected && before == StationLabel::Other &&
        traceAllowed(TracePoint::LabelRejected, sequence, false);
    if ((mayTraceMatched && before != StationLabel::Other) || mayTraceRejected) describeLabel(widget, beforeText);
    else strcpy_s(beforeText, "<not sampled>");
    if (stationUpdate) observeLabel(before, index);

    original(widget, property);
    if (!stationUpdate) {
        if (name == songTitle && key == styleProperty) linesChanged();
        if (name == songTitle && (key == styleProperty || key == textProperty) &&
            portable_ui::enabled.load(std::memory_order_relaxed)) {
            uint32_t currentName = 0, style = 0;
            if (radioTextName(widget, currentName) && currentName == songTitle && read(widget + 0x12c, style))
                portable_ui::observeStyle(style == radioOffStyle);
        }
        return; // The layout pass alone writes track metadata.
    }
    uint32_t currentName = 0, currentIndex = UINT32_MAX;
    if (!radioTextName(widget, currentName) || currentName != name ||
        !read(widget + 0x130, currentIndex) || currentIndex != index) return;
    const auto after = stationLabel(widget);
    selectorOwnLabel.store(after != StationLabel::Other, std::memory_order_relaxed);
    if (portable_ui::enabled.load(std::memory_order_relaxed)) {
        const auto visible = compareText(widget, "");
        if (after != StationLabel::Other || (before != StationLabel::Other && visible != TextMatch::Different))
            portable_ui::observeStation(bigradvio::PortableStation::Ours, GetTickCount64());
        else if (visible == TextMatch::Different)
            portable_ui::observeStation(bigradvio::PortableStation::Other, GetTickCount64());
    }
    if (after != StationLabel::Other && before == StationLabel::Other) observeLabel(after, index);
    if (after == StationLabel::StockWktt) applyText(widget, stationName());
    if (before != StationLabel::Other || after != StationLabel::Other)
        reportOnce(1, "[SpotifyMetadataPreview] Native WKTT replacement label observed.");
    const bool matched = before != StationLabel::Other || after != StationLabel::Other;
    if (((matched && mayTraceMatched) || (!matched && mayTraceRejected)) &&
        traceAllowed(matched ? TracePoint::LabelMatched : TracePoint::LabelRejected, sequence)) {
        char afterText[81]{}, line[340]{};
        describeLabel(widget, afterText);
        std::snprintf(line, sizeof(line),
            "[SpotifyMetadataDiag] Selector label seq=%ld widget=%08x slot=%u matched=%d expected=<%s | WKTT aliases> before=<%s> after=<%s>.",
            sequence, name, index, matched, stationName(), beforeText, afterText);
        logLine(line);
    }
}

bool install(uintptr_t base) {
    constexpr uint8_t dispatch[]{0xff,0x90,0x68,0x01,0x00,0x00};
    constexpr uint8_t updater[]{0x56,0x48,0x83,0xec,0x30,0x8b,0x02,0x3d,0x31,0xca,0x44,0x68};
    constexpr uint8_t setter[]{0x56,0x48,0x83,0xec,0x20,0x48,0x89,0xce,0xe8,0x23,0x03,0,0};
    constexpr uint8_t styleLookup[]{0x48,0x89,0xce,0x8b,0x89,0x2c,0x01,0,0};
    if (!replacementStation || !matches(base + dispatchReturn - sizeof(dispatch), dispatch) ||
        !matches(base + updateRva, updater) || !matches(base + setterRva, setter) ||
        !matches(base + 0x669f9b, styleLookup)) return false;

    const uintptr_t slotAddress = base + textClass + 0x168;
    uintptr_t current = 0;
    if (!read(slotAddress, current) || current != base + updateRva) return false;
    auto* slot = reinterpret_cast<void* volatile*>(slotAddress);
    DWORD protection = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(slotAddress), sizeof(*slot), PAGE_READWRITE, &protection)) return false;

    gameBase = base;
    original = reinterpret_cast<Update>(current);
    setRaw = reinterpret_cast<SetRaw>(base + setterRva);
    void* expected = reinterpret_cast<void*>(current);
    const bool installed = InterlockedCompareExchangePointer(slot, reinterpret_cast<void*>(&update), expected) == expected;
    DWORD temporary = 0;
    VirtualProtect(reinterpret_cast<void*>(slotAddress), sizeof(*slot), protection, &temporary);
    if (installed) logLine("[SpotifyMetadataPreview] Native UIText update installed.");
    return installed;
}
}
