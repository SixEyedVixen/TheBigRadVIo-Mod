#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "../src/spatial-radio/AudioSource.h"
#include "../src/radio-trial/MetadataRefresh.h"
#include "../src/radio-trial/PortableUi.h"

namespace {
ULONGLONG clockMs = 1000;
uintptr_t dispatchSite = 0;
constexpr uintptr_t replacementStation = 1;
constexpr uint32_t testTextProperty = 0xb5a7cd47;
constexpr uint32_t testRawProperty = 0x6844ca32;
std::vector<char> propertyEvents;
std::vector<std::string> traceLines;
bool emitSynchronousRaw = true;
void (*emitRawNotification)(uintptr_t) = nullptr;

ULONGLONG testClock() { return clockMs; }
void* testReturnAddress() { return reinterpret_cast<void*>(dispatchSite); }
void logLine(const char* line) { traceLines.emplace_back(line); }

bool sawTrace(const char* fragment) {
    return std::any_of(traceLines.begin(), traceLines.end(), [fragment](const std::string& line) {
        return line.find(fragment) != std::string::npos;
    });
}

template<class T>
bool read(uintptr_t address, T& value) {
    SIZE_T bytes = 0;
    return address && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(address),
        &value, sizeof(value), &bytes) && bytes == sizeof(value);
}

template<size_t N>
bool matches(uintptr_t address, const uint8_t (&wanted)[N]) {
    uint8_t actual[N]{};
    return read(address, actual) && !std::memcmp(actual, wanted, N);
}

#define GetTickCount64 testClock
#define _ReturnAddress testReturnAddress
#include "../src/radio-trial/MetadataPreview.h"
#undef _ReturnAddress
#undef GetTickCount64

using namespace metadata_preview;

void emitRaw(uintptr_t address) { update(address, &rawProperty); }

template<class T, size_t N>
void field(std::array<uint8_t, N>& memory, size_t offset, T value) {
    assert(offset + sizeof(value) <= memory.size());
    std::memcpy(memory.data() + offset, &value, sizeof(value));
}

struct Widget {
    std::array<uint8_t, 0x1a0> object{};
    char visible[textCapacity]{};
    unsigned writes = 0;
    bool drawn = true; // the game can stop drawing a line without changing its text

    Widget(uint32_t name, uint32_t index, const char* value) {
        field(object, 0, gameBase + textClass);
        field(object, 0x80, screenId);
        field(object, 0x130, index);
        field(object, 0x134, name);
        field(object, 0x190, reinterpret_cast<uintptr_t>(visible));
        replace(value);
    }

    uintptr_t address() { return reinterpret_cast<uintptr_t>(object.data()); }
    void replace(const char* value) { strcpy_s(visible, value); }
    bool shows(const char* value) const { return !std::strcmp(visible, value); }
    void notify(uint32_t property) { update(address(), &property); }
};
static_assert(offsetof(Widget, object) == 0);

struct Layout {
    std::array<uint8_t, 0x12f0> context{};
    std::array<uintptr_t, 600> registry{};

    explicit Layout(uint32_t count = 8) {
        assert(count <= registry.size());
        field(context, 0x12e4, count);
        field(context, 0x12e8, reinterpret_cast<uintptr_t>(registry.data()));
    }

    void pass(DWORD elapsed = 16) {
        clockMs += elapsed;
        layoutPass(reinterpret_cast<uintptr_t>(context.data()));
    }
};

Widget* overwritten = nullptr;
uintptr_t* rebuiltSlot = nullptr;
uintptr_t rebuiltWidget = 0;
Widget* labelReplacedInOriginal = nullptr;
uintptr_t* slotReplacedInText = nullptr;

void originalLayout(uintptr_t) {
    if (overwritten) overwritten->replace("Title from game");
    overwritten = nullptr;
}

void nativeSetter(uintptr_t address, const char* text) {
    auto& widget = *reinterpret_cast<Widget*>(address);
    widget.replace(text);
    ++widget.writes;
    widget.drawn = true;
    if (rebuiltSlot) {
        *rebuiltSlot = rebuiltWidget;
        rebuiltSlot = nullptr;
    }
    if (emitSynchronousRaw && emitRawNotification) emitRawNotification(address);
}

void nativeProperty(uintptr_t widget, const uint32_t* property) {
    if (property) {
        if (*property == testTextProperty) propertyEvents.push_back('T');
        else if (*property == testRawProperty) propertyEvents.push_back('R');
        if (*property == testRawProperty && labelReplacedInOriginal &&
            widget == labelReplacedInOriginal->address()) {
            labelReplacedInOriginal->replace("");
            labelReplacedInOriginal = nullptr;
        }
        if (*property == testTextProperty && slotReplacedInText) {
            *slotReplacedInText = rebuiltWidget;
            slotReplacedInText = nullptr;
        }
    }
}

void publish(DesktopBridge& bridge, const char* title, const char* artist) {
    InterlockedIncrement(&bridge.sequence);
    MemoryBarrier();
    strcpy_s(bridge.title, title);
    strcpy_s(bridge.artist, artist);
    bridge.titleSize = static_cast<uint32_t>(std::strlen(title));
    bridge.artistSize = static_cast<uint32_t>(std::strlen(artist));
    MemoryBarrier();
    InterlockedIncrement(&bridge.sequence);
}

void verifySnapshot() {
    DesktopBridge first{}, second{};
    MetadataRefresh reader;
    assert(!reader.latest(&first));
    publish(first, "Previous title", "Previous artist");
    const auto* track = reader.latest(&first);
    assert(track && track->sequence == 2 && !std::strcmp(track->artist, "Previous artist"));

    InterlockedIncrement(&first.sequence);
    strcpy_s(first.title, "Partially written");
    track = reader.latest(&first);
    assert(track && !std::strcmp(track->title, "Previous title") && !std::strcmp(track->artist, "Previous artist"));
    strcpy_s(first.title, "New title");
    strcpy_s(first.artist, "New artist");
    first.titleSize = 9;
    first.artistSize = 10;
    InterlockedIncrement(&first.sequence);
    assert(!std::strcmp(reader.latest(&first)->title, "New title"));

    publish(first, "", "");
    assert(reader.latest(&first)->sequence == 4);
    publish(first, "Oversized", "Discard");
    first.titleSize = textCapacity;
    assert(reader.latest(&first)->sequence == 4);
    assert(!reader.latest(&second));
    publish(second, "Local title", "");
    assert(!std::strcmp(reader.latest(&second)->title, "Local title") && !*reader.latest(&second)->artist);
    assert(!reader.latest(nullptr));
}

void verifyLayout() {
    gameBase = 0x10000000;
    dispatchSite = gameBase + dispatchReturn;
    original = nativeProperty;
    originalPass = originalLayout;
    setRaw = nativeSetter;
    emitRawNotification = emitRaw;

    DesktopBridge spotify{};
    desktop.store(&spotify);
    Layout layout;
    Widget label(mediaTitle, 0, "WKTT"), title(songTitle, 1, "Old title"), artist(artistName, 2, "Old artist");
    label.notify(rawProperty);
    title.notify(textProperty);
    artist.notify(textProperty);
    assert(label.shows(spotifyLabel));
    layout.registry[0] = label.address();
    publish(spotify, "Spotify first", "First artist");
    queueTrackChange(spotify, true);
    for (unsigned retry = 0; retry < 15; ++retry) layout.pass(110);
    assert(title.writes == 0 && artist.writes == 0);
    layout.registry[1] = title.address();
    layout.registry[2] = artist.address();
    propertyEvents.clear();
    layout.pass(110);
    assert(title.shows("Spotify first") && artist.shows("First artist"));
    assert((propertyEvents == std::vector<char>{'T', 'R', 'T', 'R'}));
    for (unsigned frame = 0; frame < 20; ++frame) layout.pass();
    assert(title.writes == 1 && artist.writes == 1);

    publish(spotify, "Manual skip", "Second artist");
    queueTrackChange(spotify, true);
    overwritten = &title; // The game writes its own value during the original layout.
    layout.pass();
    assert(title.shows("Title from game") && artist.shows("Second artist"));
    layout.pass(300); // A bounded retry repairs the game's later layout write.
    if (!(title.shows("Manual skip") && title.writes == 3 && artist.writes == 2))
        std::fprintf(stderr, "manual metadata state: title='%s' artist='%s' writes=%u/%u\n", title.visible, artist.visible, title.writes, artist.writes);
    assert(title.shows("Manual skip") && title.writes == 3 && artist.writes == 2);

    // Some native setters do not emit RawText synchronously. The adapted
    // sequence still reports one Text and one RawText notification per field.
    emitSynchronousRaw = false;
    publish(spotify, "No synchronous raw event", "Fallback artist");
    queueTrackChange(spotify, true);
    propertyEvents.clear();
    layout.pass();
    assert(title.shows("No synchronous raw event") && artist.shows("Fallback artist"));
    assert((propertyEvents == std::vector<char>{'T', 'R', 'T', 'R'}));
    emitSynchronousRaw = true;

    // Wheel closed. Multiple publications leave only the latest pair upon reconstruction.
    publish(spotify, "Automatic advance", "Third artist");
    publish(spotify, "Next automatic track", "Fourth artist");
    queueTrackChange(spotify, true);
    Layout rebuilt;
    Widget newLabel(mediaTitle, 3, spotifyLabel), newTitle(songTitle, 4, ""), newArtist(artistName, 5, "");
    rebuilt.registry[3] = newLabel.address();
    rebuilt.registry[4] = newTitle.address();
    rebuilt.registry[5] = newArtist.address();
    newLabel.notify(rawProperty);
    newTitle.notify(textProperty);
    newArtist.notify(textProperty);
    rebuilt.pass(2000);
    assert(newTitle.shows("Next automatic track") && newArtist.shows("Fourth artist"));
    assert(title.writes == 4 && artist.writes == 3);

    Widget replacementArtist(artistName, 5, "");
    rebuiltSlot = &rebuilt.registry[5];
    rebuiltWidget = replacementArtist.address();
    publish(spotify, "Setter rebuilt the wheel", "New widget artist");
    queueTrackChange(spotify, true);
    rebuilt.pass();
    assert(newArtist.writes == 1 && replacementArtist.writes == 1);
    assert(replacementArtist.shows("New widget artist"));

    newLabel.replace("Other station");
    publish(spotify, "While tuned away", "Spotify artist");
    queueTrackChange(spotify, true);
    rebuilt.pass();
    assert(newTitle.shows("Setter rebuilt the wheel") && replacementArtist.shows("New widget artist"));
    newLabel.notify(rawProperty);
    assert(selectorLabelAt.load() == 0);
    newLabel.replace(spotifyLabel);
    newLabel.notify(rawProperty);
    queueTrackChange(spotify, true);
    field(newTitle.object, 0x12c, radioOffStyle);
    rebuilt.pass();
    assert(newTitle.shows("Setter rebuilt the wheel"));
    field(newTitle.object, 0x12c, 0u);
    spotify.pauseStatus = 2;
    queueTrackChange(spotify, false);
    rebuilt.pass(110);
    assert(newTitle.shows("Setter rebuilt the wheel"));
    spotify.pauseStatus = 1;
    queueTrackChange(spotify, true);
    rebuilt.pass();
    assert(newTitle.shows("While tuned away"));

    DesktopBridge local{};
    desktop.store(&local);
    rebuilt.pass();
    assert(newTitle.shows("While tuned away"));
    publish(local, "Local file", "");
    queueTrackChange(local, true);
    rebuilt.pass();
    assert(newTitle.shows("Local file") && replacementArtist.shows(""));
    publish(local, "Local automatic advance", "Local artist");
    queueTrackChange(local, true);
    rebuilt.pass();
    assert(newTitle.shows("Local automatic advance") && replacementArtist.shows("Local artist"));
    field(replacementArtist.object, 0x190, uintptr_t{1});
    publish(local, "Invalid native data", "Will be retried");
    queueTrackChange(local, true);
    rebuilt.pass();
    assert(newTitle.shows("Local automatic advance"));
    field(replacementArtist.object, 0x190, reinterpret_cast<uintptr_t>(replacementArtist.visible));
    rebuilt.pass(300); // Retry a transiently invalid live text pointer without holding a stale widget.
    assert(newTitle.shows("Invalid native data") && replacementArtist.shows("Will be retried"));

    // Property notifications may be absent when the wheel is rebuilt with the station still selected.
    Widget lateTitle(songTitle, 6, ""), lateArtist(artistName, 7, "");
    rebuilt.registry[4] = rebuilt.registry[5] = 0;
    rebuilt.registry[6] = lateTitle.address();
    rebuilt.registry[7] = lateArtist.address();
    diagnosticSelected.store(true);
    selectorLabelAt.store(0);
    publish(local, "New native slots", "Artist at new slot");
    queueTrackChange(local, true);
    rebuilt.pass();
    assert(lateTitle.shows("New native slots") && lateArtist.shows("Artist at new slot"));

    // A game Text binding can overwrite our result even after the layout hook ran.
    newLabel.notify(rawProperty);
    lateTitle.replace("Original title");
    lateArtist.replace("Original artist");
    lateTitle.notify(textProperty);
    publish(local, "Concurrent publication", "Different artist");
    queueTrackChange(local, true);
    lateArtist.notify(textProperty);
    assert(lateTitle.shows("Original title") && lateArtist.shows("Original artist"));
    rebuilt.pass();
    assert(lateTitle.shows("Concurrent publication") && lateArtist.shows("Different artist"));
    newLabel.replace("Other station");
    newLabel.notify(rawProperty);
    lateTitle.replace("Other station title");
    lateTitle.notify(textProperty);
    rebuilt.pass();
    assert(lateTitle.shows("Other station title"));
    desktop.store(nullptr);
}

void verifyNativeStationRecognition() {
    DesktopBridge bridge{};
    desktop.store(&bridge);
    diagnosticSelected.store(true);
    traceLines.clear();
    Layout big(600);
    Widget label(mediaTitle, 517, "WKTT"), title(songTitle, 550, ""), artist(artistName, 570, "");
    big.registry[517] = label.address();
    big.registry[550] = title.address();
    big.registry[570] = artist.address();
    title.notify(textProperty);
    artist.notify(textProperty);
    publish(bridge, "Published by Spotify", "Spotify artist");
    labelReplacedInOriginal = &label;
    label.notify(rawProperty);
    assert(label.shows("") && previewSlot.load() == 517);
    assert(sawTrace("before=<WKTT> after=<<empty>>"));
    clockMs += 800; // The selector was observed, but no layout callback followed it.
    queueTrackChange(bridge, true);
    assert(sawTrace("No layout callback within 750 ms of selector label"));
    big.pass();
    assert(title.writes == 0 && artist.writes == 0 && sawTrace("label rejected"));

    // The layout can bind an original alias without waiting for its branding update.
    label.replace("WKTT (Sabemos la verdad)");
    propertyEvents.clear();
    big.pass(300);
    assert(title.shows("Published by Spotify") && artist.shows("Spotify artist"));
    assert((propertyEvents == std::vector<char>{'T', 'R', 'T', 'R'}));
    assert(sawTrace("slots=600") && sawTrace("After layout seq=2 title=1 artist=1"));

    // All sources use the same currently published pair. A layout pass can
    // read a new sequence directly, even before the gameplay script queues it.
    label.replace("Spotify Radio");
    publish(bridge, "Published by local music", "Local artist");
    big.pass();
    assert(title.shows("Published by local music") && artist.shows("Local artist"));
    label.replace("NSLV");
    publish(bridge, "Published by YTMDesktop", "YTMDesktop artist");
    big.pass();
    assert(title.shows("Published by YTMDesktop") && artist.shows("YTMDesktop artist"));

    // Another station may be highlighted while gameplay still reports Spotify.
    // A stale Spotify label in the same registry must not authorize writing.
    Widget staleLabel(mediaTitle, 519, spotifyLabel);
    big.registry[519] = staleLabel.address();
    previewSlot.store(519);
    label.replace("Other station");
    publish(bridge, "Wrong station write", "Wrong artist");
    big.pass();
    assert(title.shows("") && artist.shows("")); // our lines go, and nothing new is written
    assert(sawTrace("received=<Other station>"));

    Layout movedLayout;
    Widget movedLabel(mediaTitle, 1, "WKTT"), movedTitle(songTitle, 2, ""), movedArtist(artistName, 3, "");
    movedLayout.registry[1] = movedLabel.address();
    movedLayout.registry[2] = movedTitle.address();
    movedLayout.registry[3] = movedArtist.address();
    movedTitle.notify(textProperty);
    publish(bridge, "New label slot", "New artist slot");
    movedLayout.pass();
    assert(movedTitle.shows("New label slot") && movedArtist.shows("New artist slot"));
    assert(sawTrace("label[f73ec61a]=1/recovered"));

    // The Text callback itself can destroy a widget. Only the next pass may
    // send RawText to a newly resolved widget, never to the obsolete one.
    Widget replacementTitle(songTitle, 2, "");
    slotReplacedInText = &movedLayout.registry[2];
    rebuiltWidget = replacementTitle.address();
    publish(bridge, "Rebuilt inside Text", "Same new track");
    propertyEvents.clear();
    movedLayout.pass();
    assert((propertyEvents == std::vector<char>{'T'}));
    assert(movedTitle.shows("New label slot") && replacementTitle.shows(""));
    assert(sawTrace("title or label moved during Text/RawText"));
    movedLayout.pass(300);
    assert(replacementTitle.shows("Rebuilt inside Text") && movedArtist.shows("Same new track"));
    desktop.store(nullptr);
}

// Tuning in with the radio off: the title line reads OFF, and the game drops it while it switches the style, after the
// new title was written. The text is right from then on, but the line is not on screen.
void verifyLineAfterPowerOn() {
    DesktopBridge bridge{};
    desktop.store(&bridge);
    Layout layout;
    Widget label(mediaTitle, 0, "Other station"), title(songTitle, 1, "OFF"), artist(artistName, 2, "");
    layout.registry[0] = label.address();
    layout.registry[1] = title.address();
    layout.registry[2] = artist.address();
    publish(bridge, "Meet the title", "The artist");
    clockMs += 5000;
    title.notify(textProperty);
    artist.notify(textProperty);
    field(title.object, 0x12c, radioOffStyle);
    label.replace("WKTT");
    label.notify(rawProperty);
    for (unsigned i = 0; i < 100; ++i) layout.pass();
    assert(title.shows("OFF"));

    field(title.object, 0x12c, 0u);
    title.notify(styleProperty);
    queueTrackChange(bridge, true);
    layout.pass();
    assert(title.shows("Meet the title") && artist.shows("The artist"));
    title.drawn = false;
    for (unsigned i = 0; i < 100; ++i) {
        queueTrackChange(bridge, true);
        layout.pass();
    }
    assert(title.drawn && title.shows("Meet the title") && artist.shows("The artist"));

    // Only a few rewrites: nothing keeps touching a settled wheel.
    const unsigned settled = title.writes;
    assert(settled <= 4 && artist.writes <= 4);
    for (unsigned i = 0; i < 400; ++i) {
        queueTrackChange(bridge, true);
        layout.pass();
    }
    assert(title.writes == settled);

    // Opening the wheel again repairs a line that was lost in the meantime.
    title.drawn = false;
    label.notify(rawProperty);
    for (unsigned i = 0; i < 100; ++i) layout.pass();
    assert(title.drawn);
    desktop.store(nullptr);
}

// The game has no track for WKTT. On a station that has none either, it sees no change and leaves our lines in place.
void verifyLinesAfterLeaving() {
    DesktopBridge bridge{};
    bridge.sequence = 200; // not mistaken for the bridge of an earlier test at the same address
    desktop.store(&bridge);
    Layout layout;
    Widget label(mediaTitle, 0, "WKTT"), title(songTitle, 1, ""), artist(artistName, 2, "");
    layout.registry[0] = label.address();
    layout.registry[1] = title.address();
    layout.registry[2] = artist.address();
    title.notify(textProperty);
    artist.notify(textProperty);
    const auto tune = [&](const char* station) {
        label.replace(station);
        label.notify(rawProperty);
        queueTrackChange(bridge, stationLabel(label.address()) != StationLabel::Other);
    };
    publish(bridge, "Choke hold", "Our artist");
    tune("WKTT");
    layout.pass(300);
    assert(title.shows("Choke hold") && artist.shows("Our artist"));

    tune("V-Rock");
    layout.pass();
    assert(title.shows("") && artist.shows(""));
    const unsigned writes = title.writes;
    for (unsigned i = 0; i < 50; ++i) layout.pass();
    assert(title.writes == writes);

    // Back on our station the lines return, also when nothing else changed.
    tune("WKTT");
    layout.pass(300);
    assert(title.shows("Choke hold") && artist.shows("Our artist"));

    // A station with a track fills the lines itself; its text is never touched.
    title.replace("Game song");
    tune("Worldwide FM");
    layout.pass();
    assert(title.shows("Game song") && artist.shows(""));
    title.replace("Game song");
    artist.replace("Game artist");
    for (unsigned i = 0; i < 50; ++i) layout.pass();
    assert(title.shows("Game song") && artist.shows("Game artist"));

    // The label is blank for a moment while the game changes it. That is not another station yet.
    tune("WKTT");
    layout.pass(300);
    label.replace("");
    label.notify(rawProperty);
    layout.pass();
    assert(title.shows("Choke hold"));
    label.replace("V-Rock");
    layout.pass();
    assert(title.shows("") && artist.shows(""));
    desktop.store(nullptr);
}

void verifySourceNames() {
    gameBase = 0x10000000;
    dispatchSite = gameBase + dispatchReturn;
    original = nativeProperty;
    originalPass = originalLayout;
    setRaw = nativeSetter;
    emitRawNotification = emitRaw;
    DesktopBridge bridge{};
    bridge.sequence = 100;
    desktop.store(&bridge);

    struct Source {
        const wchar_t* ini;
        const char* name;
    };
    const Source sources[]{
        {L"\ufeff[Source]\r\nMode=app\r\n", "Spotify Radio"},
        {L"\ufeff[Source]\r\nMode=ytmdesktop\r\n", "YT Music Radio"},
        {L"\ufeff[Source]\r\nMode=ytmrs\r\n", "YT Music Radio"},
        {L"\ufeff[Source]\r\nMode=folder\r\n", "Local Music Radio"},
    };
    // English, Brazilian Portuguese, simplified Chinese, traditional Chinese,
    // French, German, Italian, Japanese, Korean, Latin American Spanish,
    // Polish, Russian and European Spanish, in archive order.
    const char* localized[]{
        "WKTT", "WKTT", u8"\u6d1e\u82e5\u89c2\u706b", u8"\u771f\u76f8\u5927\u63ed\u79d8",
        "WKTT", "WKTT", "WKTT", "~fo|FontName=$font7~WKTT~fo~", "WKTT",
        "WKTT (Sabemos la verdad)", "WKTT", "WKTT", "NSLV"
    };
    wchar_t tempDir[MAX_PATH]{};
    const DWORD characters=GetTempPathW(ARRAYSIZE(tempDir), tempDir);
    assert(characters && characters<ARRAYSIZE(tempDir));
    for (const auto& source : sources) {
        wchar_t ini[MAX_PATH]{};
        assert(GetTempFileNameW(tempDir, L"srr", 0, ini));
        FILE* file = nullptr;
        assert(_wfopen_s(&file, ini, L"wb") == 0 && file);
        const size_t length = std::wcslen(source.ini);
        assert(std::fwrite(source.ini, sizeof(wchar_t), length, file) == length);
        assert(std::fclose(file) == 0);
        setStationSource(AudioSource::load(ini).mode);
        assert(DeleteFileW(ini));
        assert(!std::strcmp(stationName(), source.name));

        Layout layout;
        Widget label(mediaTitle, 0, ""), title(songTitle, 1, ""), artist(artistName, 2, "");
        layout.registry[0] = label.address();
        layout.registry[1] = title.address();
        layout.registry[2] = artist.address();
        title.notify(textProperty);
        artist.notify(textProperty);
        for (const auto* originalLabel : localized) {
            label.replace(originalLabel);
            label.notify(rawProperty);
            assert(label.shows(source.name));
            const unsigned nameWrites = label.writes;
            label.notify(rawProperty);
            assert(label.writes == nameWrites);

            title.replace("Previous song");
            artist.replace("Previous artist");
            publish(bridge, "Next song", "Next artist");
            propertyEvents.clear();
            layout.pass();
            assert(title.shows("Next song") && artist.shows("Next artist"));
            assert((propertyEvents == std::vector<char>{'T', 'R', 'T', 'R'}));
            publish(bridge, "Autoplay next", "Another artist");
            layout.pass();
            assert(title.shows("Autoplay next") && artist.shows("Another artist"));
            assert(label.shows(source.name) && label.writes == nameWrites);
        }

        // A data.rpf installation can supply Spotify Radio in place of WKTT.
        label.replace("Spotify Radio");
        setNativeBackend(true);
        label.notify(rawProperty);
        assert(label.shows(source.name));
        setNativeBackend(false);

        const unsigned nameWrites = label.writes;
        label.replace("WKTT News");
        label.notify(rawProperty);
        publish(bridge, "Must not appear", "Wrong station");
        queueTrackChange(bridge, true);
        layout.pass();
        assert(label.shows("WKTT News") && label.writes == nameWrites);
        assert(title.shows("") && artist.shows("")); // only our own lines are taken away
    }
    desktop.store(nullptr);
    setStationSource(AudioSource::Mode::Spotify);
}

void verifyPortableObserver() {
    using namespace bigradvio;
    portable_ui::setEnabled(true);
    Widget station(mediaTitle, 1, spotifyLabel);
    Widget action(123, 2, "Apagar");
    Widget volume(124, 3, "Volumen (Alto)");
    Widget title(songTitle, 4, "Original");
    station.notify(rawProperty);
    assert(selectorOwnLabel.load());
    action.notify(rawProperty);
    volume.notify(textProperty);
    assert(portable_ui::current().station == PortableStation::Ours);
    assert(portable_ui::current().prompt == PowerPrompt::TurnOff && portable_ui::current().volume == 100);
    assert(action.writes == 0 && volume.writes == 0);
    field(action.object, 0x80, screenId + 1);
    action.replace("Encender");
    action.notify(rawProperty); // Identical text on a different screen is ignored.
    assert(portable_ui::current().prompt == PowerPrompt::TurnOff);
    field(title.object, 0x12c, radioOffStyle);
    title.notify(styleProperty);
    assert(portable_ui::current().styleOff && title.writes == 0);
    station.replace("Another station");
    station.notify(rawProperty);
    assert(!selectorOwnLabel.load());
    assert(portable_ui::current().station == PortableStation::Other);
    assert(portable_ui::current().prompt == PowerPrompt::Unknown && portable_ui::current().volume == 0);
    portable_ui::setEnabled(false);
}
}

int main() {
    verifySnapshot();
    verifyLayout();
    verifyNativeStationRecognition();
    verifyLineAfterPowerOn();
    verifyLinesAfterLeaving();
    verifyPortableObserver();
    verifySourceNames();
    std::puts("Native metadata PASS: 13 locale entries, source names from the installer INI, automatic and manual metadata changes, widget rebuilds, station isolation, lines lost at power-on, lines left on other stations and ordered Text/RawText.");
}
