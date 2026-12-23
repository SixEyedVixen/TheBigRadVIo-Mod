#include <cassert>
#include <cmath>
#include <cstdio>
#include "../src/spatial-radio/PersonalRadio.h"

using namespace bigradvio;

static bool closeTo(float a, float b) { return std::abs(a - b) < 0.0001f; }

static void verifyHeadgear() {
    PersonalRadio radio;
    PersonalRadioInput state{};
    state.eligible = state.nativeOnFoot = true;
    state.now = 1000;
    state.selected = true;
    for (int i = 0; i < 30; ++i) {
        state.now += 50;
        radio.step(state);
    }
    assert(radio.current() == FootMode::Off); // Leaving a tuned car is not a new headset tune.
    state.selected = false;
    for (int i = 0; i < 10; ++i) radio.step(state);
    state.selected = state.retuning = true;
    for (int i = 0; i < 10; ++i) radio.step(state);
    assert(radio.current() == FootMode::Off);
    state.retuning = false;
    for (int i = 0; i < 3; ++i) radio.step(state);
    const auto stereo = radio.gain({100, 0, 0}, {}, {}, 35);
    assert(radio.current() == FootMode::Headgear && stereo.left == 1 && stereo.right == 1);
    state.selected = false;
    state.otherStation = true;
    radio.step(state);
    assert(radio.current() == FootMode::Off);

    state.otherStation = false;
    state.nativeOnFoot = false; // Explicit fallback when only the ped/seat checks are available.
    state.shortcut = FootMode::Headgear;
    radio.step(state);
    assert(radio.current() == FootMode::Headgear);
    state.eligible = false;
    radio.step(state);
    assert(radio.current() == FootMode::Off);
}

static void verifyPortable() {
    PersonalRadio radio;
    PersonalRadioInput state{};
    state.eligible = state.nativeOnFoot = state.tunerIdle = true;
    state.now = 1000;
    assert(!radio.step(state));
    state.hints.station = PortableStation::Ours;
    state.hints.prompt = PowerPrompt::TurnOff;
    state.hints.volume = 30;
    state.now = 1900;
    assert(!radio.step(state));
    state.now = 2540;
    assert(!radio.step(state));
    state.now = 2550;
    assert(radio.step(state));
    radio.place({10, 0, 0});
    assert(radio.current() == FootMode::Portable && radio.portableVolume() == 30);
    auto gain = radio.gain({}, {}, {1,0,0}, 35);
    const auto full = spatialGain({10,0,0}, {}, {}, {1,0,0}, false, true, 35);
    assert(gain.left == full.left && closeTo(gain.right, full.right * 0.3f));
    for (const unsigned level : {60u, 100u}) {
        state.hints.volume = level;
        assert(!radio.step(state));
        gain = radio.gain({}, {}, {1,0,0}, 35);
        assert(closeTo(gain.right, full.right * level / 100.0f));
    }
    assert(radio.gain({44.9f, 0, 0}, {}, {1,0,0}, 35).right > 0);
    assert(radio.gain({45, 0, 0}, {}, {1,0,0}, 35).right == 0);

    state.paused = true;
    state.hints.station = PortableStation::Other;
    radio.step(state);
    assert(radio.current() == FootMode::Portable); // Pause does not retune the radio.
    state.paused = false;
    state.hints.station = PortableStation::Ours;
    state.hints.labelAt = 1000;
    state.powerButton = true;
    radio.step(state);
    assert(radio.current() == FootMode::Portable); // Stale menu cannot authorize a power-button fallback.
    state.powerButton = false;
    radio.step(state);
    state.powerButton = true;
    state.hints.labelAt = 2510;
    radio.step(state);
    assert(radio.current() == FootMode::Portable); // A recent layout alone is insufficient.
    state.hints.promptAt = 2510;
    radio.step(state);
    assert(radio.current() == FootMode::Off);
    state.powerButton = false;
    state.hints.prompt = PowerPrompt::TurnOn;
    state.hints.styleOff = true;
    radio.step(state);
    state.hints.prompt = PowerPrompt::TurnOff;
    state.hints.styleOff = false;
    assert(!radio.step(state)); // Power-on resumes at the old anchor.
    assert(radio.current() == FootMode::Portable);
    gain = radio.gain({}, {}, {1,0,0}, 35);
    assert(closeTo(gain.right, full.right));
    state.hints.station = PortableStation::Other;
    radio.step(state);
    assert(radio.current() == FootMode::Off);

    // Unavailable/surpassing position samples cannot create a source.
    state.shortcut = FootMode::Portable;
    assert(radio.step(state));
    radio.place({NAN, 0, 0});
    assert(radio.gain({}, {}, {1,0,0}, 35).right == 0);
    radio.place({10, 0, 0});
    assert(closeTo(radio.gain({}, {}, {1,0,0}, 35).right, full.right));
    state.eligible = false;
    radio.step(state);
    assert(radio.current() == FootMode::Off);
}

static void verifyTransport() {
    ReceiverTransport transport;
    transport.step(true, false, 100);
    assert(transport.current() == DeviceTransport::Listening);
    transport.step(false, true, 150);
    transport.step(false, true, 399);
    assert(transport.current() == DeviceTransport::Listening);
    transport.step(false, true, 400);
    assert(transport.current() == DeviceTransport::Stopped);
    transport.step(false, false, 550);
    assert(transport.current() == DeviceTransport::Stopped);
    transport.step(true, false, 600);
    assert(transport.current() == DeviceTransport::Listening);
    transport.step(false, true, 650);
    transport.step(true, false, 750);
    assert(transport.current() == DeviceTransport::Listening); // Continuous transfer.
    transport.step(false, false, 800);
    assert(transport.current() == DeviceTransport::Idle); // Out of exterior range.
    transport.step(true, false, 900);
    transport.step(false, true, 950);
    transport.step(false, true, 1200);
    assert(transport.current() == DeviceTransport::Stopped);
    assert(deviceTransportMode(deviceTransportWord(1234, DeviceTransport::Stopped)) == DeviceTransport::Stopped);
}

static void verifyHeadgearTransport() {
    PersonalRadio radio;
    ReceiverTransport transport;
    PersonalRadioInput in{};
    in.eligible = in.nativeOnFoot = true;
    auto sample = [&] {
        in.now += 50;
        radio.step(in);
        const bool changing = in.otherStation || in.retuning;
        const bool listening = radio.current() != FootMode::Off && (!radio.headgearMuted(in) || !changing);
        transport.step(listening, !changing && radio.poweredOff(), in.now);
        return transport.current();
    };
    in.otherStation = true;
    for (int i = 0; i < 10; ++i) sample();
    in.otherStation = false;
    in.selected = true;
    for (int i = 0; i < 3; ++i) sample();
    assert(radio.current() == FootMode::Headgear && transport.current() == DeviceTransport::Listening);

    in.selected = false;
    in.retuning = true;
    in.otherStation = true;
    assert(sample() == DeviceTransport::Idle && radio.headgearMuted(in));
    in.retuning = false;
    assert(sample() == DeviceTransport::Idle && radio.headgearMuted(in));
    for (int i = 0; i < 8; ++i) assert(sample() == DeviceTransport::Idle);

    in.otherStation = false;
    in.selected = true;
    for (int i = 0; i < 3; ++i) sample();
    assert(transport.current() == DeviceTransport::Listening && !radio.headgearMuted(in));
    in.selected = false;
    in.tunerIdle = true;
    // A tuner gap while the receiver is still powered cannot request pause.
    assert(sample() == DeviceTransport::Listening && radio.headgearMuted(in));
    in.selected = true;
    in.tunerIdle = false;
    assert(sample() == DeviceTransport::Listening);

    // A transient power reading must not turn a station change into a pause.
    in.selected = false;
    in.tunerIdle = in.headgearReceiverOff = true;
    assert(sample() == DeviceTransport::Listening);
    in.tunerIdle = in.headgearReceiverOff = false;
    in.otherStation = true;
    for (int i = 0; i < 8; ++i) assert(sample() == DeviceTransport::Idle);

    in.otherStation = false;
    in.selected = true;
    for (int i = 0; i < 3; ++i) sample();
    in.selected = false;
    in.tunerIdle = in.headgearReceiverOff = true;
    assert(sample() == DeviceTransport::Listening);
    for (int i = 0; i < 4; ++i) assert(sample() == DeviceTransport::Listening);
    assert(sample() == DeviceTransport::Stopped);
    in.tunerIdle = in.headgearReceiverOff = false;
    in.selected = true;
    for (int i = 0; i < 3; ++i) sample();
    assert(transport.current() == DeviceTransport::Listening);

    in.selected = false;
    in.otherStation = true;
    assert(sample() == DeviceTransport::Idle && radio.headgearMuted(in));
    in.otherStation = false;
    in.tunerIdle = true;
    for (int i = 0; i < 20; ++i) sample();
    in.hints.station = PortableStation::Ours;
    in.hints.prompt = PowerPrompt::TurnOff;
    for (int i = 0; i < 15; ++i) sample();
    assert(radio.current() == FootMode::Portable && !radio.headgearMuted(in));
    assert(transport.current() == DeviceTransport::Listening);
}

int main() {
    assert(portablePrompt("Turn On").power == PowerPrompt::TurnOn);
    assert(portablePrompt("APAGAR").power == PowerPrompt::TurnOff);
    assert(portablePrompt("VOLUME (HIGH)").volume == 100);
    assert(portablePrompt("Volume (Medium)").volume == 60);
    assert(portablePrompt("Volumen: Bajo").volume == 30);
    assert(portablePrompt("Y Volume (Low)").volume == 30);
    assert(portablePrompt("Triangle Volume (Medium)").volume == 60);
    assert(portablePrompt("Y Volume (Loud)").volume == 100);
    assert(portablePrompt("MusicVolume (Loud)").volume == 0);
    assert(portablePrompt("Volume (unknown)").volume == 0);
    verifyHeadgear();
    verifyPortable();
    verifyTransport();
    verifyHeadgearTransport();
    std::puts("Personal radio PASS: headgear retune and power-off, portable tuning and volume, distance, inactive prompts and vehicle handoff.");
}
