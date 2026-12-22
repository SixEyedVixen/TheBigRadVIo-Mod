#include <windows.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <audioclientactivationparams.h>
#include <avrt.h>
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <xaudio2.h>
#include <wrl.h>
#include <cstdio>
#include <cmath>
#include <array>
#include <algorithm>
#include <vector>
#include <string_view>
#include <atomic>
#include <memory>
#include <new>
#include <thread>
#include <tlhelp32.h>
#include "SpatialMix.h"
#include "SpatialBridge.h"
#include "SpatialProcessor.h"
#include "FolderPlayer.h"
#include "FolderControls.h"
#include "RadioLifetime.h"
#include "AudioSource.h"
#include "SpotifyRenderQueue.h"
#include "ControlBridge.h"
#include "MixerDuck.h"
#include <shellapi.h>

#pragma comment(lib, "avrt.lib")
#pragma comment(lib, "shell32.lib")

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::ClassicCom;
using radio_control::ControlLink;

class Completion final : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
    IActivateAudioInterfaceCompletionHandler, Microsoft::WRL::FtmBase> {
public:
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HRESULT result = E_PENDING;
    ComPtr<IAudioClient> client;
    ~Completion() { if (event) CloseHandle(event); }
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* operation) override {
        ComPtr<IUnknown> device;
        HRESULT activation = E_FAIL;
        const HRESULT status = operation->GetActivateResult(&activation, &device);
        result = FAILED(status) ? status : activation;
        if (SUCCEEDED(result)) result = device.As(&client);
        SetEvent(event);
        return S_OK;
    }
};

bool checkMutedCapture(IAudioClient* capture, IMMDeviceEnumerator* devices, const wchar_t* sink = nullptr) {
    ComPtr<IMMDevice> endpoint;
    ComPtr<IAudioClient> render;
    const HRESULT endpointStatus = sink ? devices->GetDevice(sink, &endpoint)
                                        : devices->GetDefaultAudioEndpoint(eRender, eMultimedia, &endpoint);
    if (FAILED(endpointStatus) ||
        FAILED(endpoint->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr,
                                 reinterpret_cast<void**>(render.GetAddressOf())))) return false;
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 44100, 176400, 4, 16, 0};
    constexpr DWORD convert = AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
    GUID session{};
    CoCreateGuid(&session);
    HRESULT status = render->Initialize(AUDCLNT_SHAREMODE_SHARED, convert, 2000000, 0, &format, &session);
    if (SUCCEEDED(status)) status = capture->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                                                      2000000, 0, &format, nullptr);
    std::printf("PCM stream initialization=%08lx\n", status);
    if (FAILED(status)) return false;
    ComPtr<IAudioRenderClient> writer;
    ComPtr<IAudioCaptureClient> reader;
    ComPtr<ISimpleAudioVolume> volume;
    if (FAILED(render->GetService(IID_PPV_ARGS(&writer))) || FAILED(capture->GetService(IID_PPV_ARGS(&reader))) ||
        FAILED(render->GetService(IID_PPV_ARGS(&volume)))) return false;
    UINT32 capacity = 0;
    if (FAILED(render->GetBufferSize(&capacity)) || !capacity) return false;
    if (FAILED(capture->Start())) return false;
    if (FAILED(render->Start())) {
        capture->Stop();
        return false;
    }
    unsigned phase = 0;
    bool audibleCapture = false;
    constexpr BOOL muteStates[]{FALSE, TRUE};
    for (BOOL muted : muteStates) {
        if (sink && muted) break;
        double energy = 0;
        unsigned packets = 0;
        if (FAILED(volume->SetMute(muted, nullptr))) break;
        for (unsigned step=0; step<65; ++step) {
            UINT32 padding = 0;
            BYTE* data = nullptr;
            if (SUCCEEDED(render->GetCurrentPadding(&padding)) && padding <= capacity) {
                const auto queued = capacity-padding;
                if (queued && SUCCEEDED(writer->GetBuffer(queued, &data))) {
                    auto* pcm = reinterpret_cast<short*>(data);
                    for (UINT32 i=0; i<queued; ++i) {
                        const auto sample = static_cast<short>(64.0 * std::sin(phase++ * (6.283185307179586 / 100.0)));
                        pcm[2*i]=pcm[2*i+1]=sample;
                    }
                    writer->ReleaseBuffer(queued, 0);
                }
            }
            UINT32 frames = 0;
            while (SUCCEEDED(reader->GetNextPacketSize(&frames)) && frames) {
                DWORD flags = 0;
                if (FAILED(reader->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) break;
                if (step >= 20) {
                    ++packets;
                    if (!(flags & AUDCLNT_BUFFERFLAGS_SILENT) && data) {
                        const auto* pcm = reinterpret_cast<const short*>(data);
                        for (UINT32 i=0;i<2*frames;++i) energy += double(pcm[i])*pcm[i];
                    }
                }
                if (FAILED(reader->ReleaseBuffer(frames))) break;
            }
            Sleep(10);
        }
        std::printf("Session muted=%d packets=%u captured energy=%.0f\n", muted, packets, energy);
        if (!muted) audibleCapture = packets && energy > 1000000.0;
    }
    render->Stop();
    capture->Stop();
    return audibleCapture;
}

DWORD sharedProcessTree(DWORD first, DWORD second) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    std::vector<std::pair<DWORD, DWORD>> parents;
    PROCESSENTRY32W process{};
    process.dwSize = sizeof(process);
    for (BOOL more = Process32FirstW(snapshot, &process); more; more = Process32NextW(snapshot, &process)) {
        parents.emplace_back(process.th32ProcessID, process.th32ParentProcessID);
    }
    CloseHandle(snapshot);
    const auto root = [&](DWORD pid) {
        for (size_t depth = 0; depth < parents.size(); ++depth) {
            auto current = std::find_if(parents.begin(), parents.end(), [pid](const auto& entry) {
                return entry.first == pid;
            });
            if (current == parents.end()) return DWORD{0};
            auto parent = std::find_if(parents.begin(), parents.end(), [current](const auto& entry) {
                return entry.first == current->second;
            });
            if (parent == parents.end()) return pid;
            pid = parent->first;
        }
        return DWORD{0};
    };
    const DWORD rootPid = root(first);
    return rootPid == root(second) ? rootPid : 0;
}

DWORD desktopSession(IMMDevice* endpoint, HRESULT& failure, const AudioSource& source) {
    ComPtr<IAudioSessionManager2> manager;
    ComPtr<IAudioSessionEnumerator> sessions;
    failure = endpoint->Activate(__uuidof(IAudioSessionManager2), CLSCTX_INPROC_SERVER, nullptr,
                                 reinterpret_cast<void**>(manager.GetAddressOf()));
    if (SUCCEEDED(failure)) failure = manager->GetSessionEnumerator(&sessions);
    if (FAILED(failure)) return 0xffffffff;
    int count = 0;
    failure = sessions->GetCount(&count);
    if (FAILED(failure)) return 0xffffffff;
    DWORD result = 0;
    for (int i = 0; i < count; ++i) {
        ComPtr<IAudioSessionControl> session;
        ComPtr<IAudioSessionControl2> process;
        DWORD pid = 0, size = MAX_PATH;
        wchar_t path[MAX_PATH]{};
        AudioSessionState state{};
        if (FAILED(sessions->GetSession(i, &session)) || FAILED(session->GetState(&state)) ||
            state != AudioSessionStateActive || FAILED(session.As(&process)) ||
            FAILED(process->GetProcessId(&pid)) || !pid) continue;
        const HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!handle) continue;
        const BOOL found = QueryFullProcessImageNameW(handle, 0, path, &size);
        CloseHandle(handle);
        if (!found) continue;
        if (source.matches(path)) {
            if (result && result != pid)
                result = source.mode == AudioSource::Mode::Spotify || source.isYtmSource()
                    ? sharedProcessTree(result, pid) : 0;
            else result = pid;
            if (!result) return 0xffffffff;
        }
    }
    return result;
}

#include "AudioRouting.h"
#include "AudioDiagnostics.h"

HRESULT openProcessCapture(DWORD pid, ComPtr<IAudioClient>& capture) {
    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams = {pid, PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE};
    PROPVARIANT args{};
    args.vt = VT_BLOB;
    args.blob = {sizeof(params), reinterpret_cast<BYTE*>(&params)};
    auto completion = Microsoft::WRL::Make<Completion>();
    if (!completion || !completion->event) return E_OUTOFMEMORY;
    ComPtr<IActivateAudioInterfaceAsyncOperation> operation;
    HRESULT status = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient),
                                                  &args, completion.Get(), &operation);
    if (SUCCEEDED(status)) {
        const DWORD wait = WaitForSingleObject(completion->event, 5000);
        if (wait != WAIT_OBJECT_0) std::printf("[diag] WASAPI activation wait=%lu\n", wait);
        status = wait == WAIT_OBJECT_0 ? completion->result : E_ABORT;
    }
    if (SUCCEEDED(status)) capture = completion->client;
    return status;
}

class AudioThreadPriority {
public:
    AudioThreadPriority() {
        DWORD index = 0;
        task = AvSetMmThreadCharacteristicsW(L"Audio", &index);
        const DWORD error = task ? ERROR_SUCCESS : GetLastError();
        const bool high = task && AvSetMmThreadPriority(task, AVRT_PRIORITY_HIGH);
        std::printf("[diag] audio scheduler mmcss=%d high=%d error=%lu\n", !!task, high,
                    task && !high ? GetLastError() : error);
    }
    ~AudioThreadPriority() { if (task) AvRevertMmThreadCharacteristics(task); }
    AudioThreadPriority(const AudioThreadPriority&) = delete;
    AudioThreadPriority& operator=(const AudioThreadPriority&) = delete;

private:
    HANDLE task = nullptr;
};

HRESULT configureSpotifyCapture(DWORD spotify, const WAVEFORMATEX& format, ComPtr<IAudioClient>& capture,
                                HANDLE& ready) {
    auto status = openProcessCapture(spotify, capture);
    if (FAILED(status)) return status;
    ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (ready) {
        status = capture->Initialize(AUDCLNT_SHAREMODE_SHARED,
            AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_EVENTCALLBACK, 0, 0, &format, nullptr);
        if (SUCCEEDED(status)) status = capture->SetEventHandle(ready);
        if (SUCCEEDED(status)) return status;
        std::printf("[diag] capture event unavailable hr=%08lx; using polling\n", status);
        capture.Reset();
        CloseHandle(ready);
        ready = nullptr;
        // An initialized client cannot be initialized again with different flags.
        status = openProcessCapture(spotify, capture);
        if (FAILED(status)) return status;
    }
    return capture->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK,
                               2000000, 0, &format, nullptr);
}

int checkSpotifyRoute(AudioRouting& routing, SpatialBridge* spatial, const RadioLifetime* game, int& previousStatus,
                      std::wstring& checkedSink, bool& sinkCaptures, const std::atomic<float>* radioVolume = nullptr) {
    ComPtr<IMMDeviceEnumerator> devices;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&devices)))) return 1;
    const auto endpoints = routing.inspect(*devices.Get());
    if (!endpoints.sessionsComplete) {
        if (previousStatus != 4) std::printf("Spatial %ls disabled: endpoint sessions could not be verified (%08lx).\n",
                                            routing.sourceLabel(), endpoints.scanError);
        previousStatus = 4;
        return 3;
    }
    if (!routing.releaseIfDifferent(endpoints.sink)) return 3;
    if (endpoints.output.empty() || endpoints.sink.empty()) {
        if (previousStatus != 3)
            std::printf("Spatial %ls disabled: no verified alternate output (%s). Close the runner and verify the "
                        "selected app's output in the installer.\n", routing.sourceLabel(), endpoints.sinkProblem);
        previousStatus = 3;
        return 3;
    }
    if (endpoints.otherProcess || !endpoints.targetProcess) {
        if (endpoints.otherProcess && !endpoints.targetProcess && routing.autoRouting()) {
            if (checkedSink != endpoints.sink) {
                checkedSink = endpoints.sink;
                ComPtr<IAudioClient> capture;
                sinkCaptures = SUCCEEDED(openProcessCapture(GetCurrentProcessId(), capture)) &&
                    checkMutedCapture(capture.Get(), devices.Get(), endpoints.sink.c_str());
                if (!sinkCaptures) std::printf("Muted endpoint did not preserve process capture. %ls route unchanged.\n", routing.sourceLabel());
            }
            const auto confirmed = routing.inspect(*devices.Get());
            if (sinkCaptures && confirmed.sessionsComplete && confirmed.sink == endpoints.sink &&
                confirmed.otherProcess == endpoints.otherProcess && !confirmed.targetProcess &&
                game->alive()) {
                routing.redirect(endpoints.otherProcess, endpoints.sink);
            }
        }
        if (previousStatus != 2)
            std::printf("Waiting for one selected media session on the alternate endpoint.\n");
        previousStatus = 2;
        return 3;
    }
    const DWORD spotify = endpoints.targetProcess;
    previousStatus = 0;
    logMixFormat(*devices.Get(), endpoints.output, "output");
    logMixFormat(*devices.Get(), endpoints.sink, "alternate");
    ComPtr<IXAudio2> audio;
    IXAudio2MasteringVoice* master = nullptr;
    HRESULT status = XAudio2Create(&audio);
    if (SUCCEEDED(status)) status = audio->CreateMasteringVoice(&master, 2, 44100, 0, endpoints.output.c_str());
    if (FAILED(status)) {
        std::printf("Could not open the main Windows output for XAudio2 (%08lx).\n", status);
        return 4;
    }
    WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 44100, 176400, 4, 16, 0};
    IXAudio2SourceVoice* source = nullptr;
    status = audio->CreateSourceVoice(&source, &format);
    unsigned captured = 0, submitted = 0;
    double energy = 0;
    if (SUCCEEDED(status)) {
        ComPtr<IAudioClient> capture;
        HANDLE samplesReady = nullptr;
        status = configureSpotifyCapture(spotify, format, capture, samplesReady);
        ComPtr<IAudioCaptureClient> reader;
        if (SUCCEEDED(status)) status = capture->GetService(IID_PPV_ARGS(&reader));
        using RenderBuffers = std::array<std::array<short, 2 * SpotifyRenderQueue::slotFrames>,
                                         SpotifyRenderQueue::slotCount>;
        const std::unique_ptr<RenderBuffers> buffers(new (std::nothrow) RenderBuffers{});
        if (SUCCEEDED(status) && !buffers) status = E_OUTOFMEMORY;
        if (SUCCEEDED(status)) {
            UINT32 bufferFrames = 0;
            REFERENCE_TIME devicePeriod = 0, minimumPeriod = 0;
            const auto bufferResult = capture->GetBufferSize(&bufferFrames);
            const auto periodResult = capture->GetDevicePeriod(&devicePeriod, &minimumPeriod);
            std::printf("[diag] capture_pcm hz=%lu channels=%u bits=%u master_input_hz=44100 "
                "captureBufferFrames=%u bufferHr=%08lx period100ns=%lld periodHr=%08lx "
                "eventCapture=%d renderQueueLimit=%u renderSlotFrames=%u\n", format.nSamplesPerSec, format.nChannels,
                format.wBitsPerSample, bufferFrames, bufferResult, devicePeriod, periodResult, !!samplesReady,
                SpotifyRenderQueue::slotCount, SpotifyRenderQueue::slotFrames);
            status = capture->Start();
        }
        if (SUCCEEDED(status)) std::printf("Spatial %ls active: verified alternate source and main Windows output.\n", routing.sourceLabel());
        SpotifyRenderQueue queue;
        spotify_radio::StereoGain previous{};
        spotify_radio::SpatialProcessor processor(spatial ? spotify_radio::SpatialSettings::load()
                                                          : spotify_radio::SpatialSettings{});
        spotify_radio::SettingsWatch settingsWatch;
        spotify_radio::SpatialSettings liveSettings;
        SpatialReader spatialReader;
        bool receiverMuted = false;
        bool sourceStarted = false;
        bool expectedAudio = false;
        AudioDiagnostics diagnostics;
        const HANDLE spotifyProcess = OpenProcess(SYNCHRONIZE, FALSE, spotify);
        const HANDLE stopRouteCheck = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        std::atomic<bool> routeValid{true};
        std::atomic<UINT64> lastRouteUs{0};
        std::thread routeCheck;
        if (SUCCEEDED(status) && stopRouteCheck) {
            try {
                routeCheck = std::thread([&] {
                    if (FAILED(RoInitialize(RO_INIT_MULTITHREADED))) {
                        routeValid.store(false, std::memory_order_release);
                        return;
                    }
                    {
                        ComPtr<IMMDeviceEnumerator> routeDevices;
                        if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                                   IID_PPV_ARGS(&routeDevices)))) {
                            routeValid.store(false, std::memory_order_release);
                        } else {
                            do {
                                diagnostics.report();
                                const auto start = AudioDiagnostics::now();
                                const auto current = routing.inspect(*routeDevices.Get());
                                const auto elapsed = diagnostics.micros(AudioDiagnostics::now() - start);
                                lastRouteUs.store(elapsed, std::memory_order_relaxed);
                                if (!current.sessionsComplete || current.sink != endpoints.sink ||
                                    current.output != endpoints.output || current.targetProcess != spotify ||
                                    current.otherProcess) {
                                    routeValid.store(false, std::memory_order_release);
                                    std::printf("[diag] route_abort scanComplete=%d scanHr=%08lx sinkChanged=%d outputChanged=%d "
                                        "spotifyMissing=%d spotifyChanged=%d otherSpotify=%d scanUs=%llu\n",
                                        current.sessionsComplete, current.scanError, current.sink != endpoints.sink,
                                        current.output != endpoints.output, !current.targetProcess,
                                        current.targetProcess && current.targetProcess != spotify, !!current.otherProcess, elapsed);
                                    break;
                                }
                            } while (WaitForSingleObject(stopRouteCheck, 150) == WAIT_TIMEOUT);
                        }
                    }
                    RoUninitialize();
                });
            } catch (...) {
                status = E_FAIL;
            }
        } else if (SUCCEEDED(status)) {
            status = HRESULT_FROM_WIN32(GetLastError());
        }
        if (SUCCEEDED(status)) {
            const AudioThreadPriority priority;
            for (unsigned step = 0; SUCCEEDED(status) &&
                 (game ? game->alive() : step < 650); ++step) {
                diagnostics.beginLoop(spatial);
                const auto scanUs = lastRouteUs.exchange(0, std::memory_order_relaxed);
                diagnostics.count.maxRouteUs = (std::max)(diagnostics.count.maxRouteUs, scanUs);
                diagnostics.count.prerollFrames = queue.prerollFrames();
                diagnostics.snapshot();
                const auto playback = spatial ? spatialReader.read(*spatial) : SpatialPlayback{};
                diagnostics.spatialState(playback);
                if (playback.mute != receiverMuted) {
                    status = source->SetVolume(playback.mute ? 0.0f : 1.0f);
                    if (FAILED(status)) break;
                    receiverMuted = playback.mute;
                    if (receiverMuted && !sourceStarted) {
                        status = source->FlushSourceBuffers();
                        if (FAILED(status)) break;
                    }
                }
                if (receiverMuted) expectedAudio = false;
                if (spotifyProcess && WaitForSingleObject(spotifyProcess, 0) != WAIT_TIMEOUT) {
                    break;
                }
                if (!routeValid.load(std::memory_order_acquire)) {
                    status = E_ABORT;
                    break;
                }
                UINT32 frames = 0;
                HRESULT nextPacket = S_OK;
                const auto processStart = AudioDiagnostics::now();
                while (SUCCEEDED(nextPacket = reader->GetNextPacketSize(&frames)) && frames) {
                    BYTE* data = nullptr;
                    DWORD flags = 0;
                    UINT64 position = 0;
                    status = reader->GetBuffer(&data, &frames, &flags, &position, nullptr);
                    if (FAILED(status)) {
                        ++diagnostics.count.captureErrors;
                        break;
                    }
                    if (!frames) break;
                    diagnostics.packet(position, frames, flags);
                    ++captured;
                    XAUDIO2_VOICE_STATE voice{};
                    source->GetState(&voice, XAUDIO2_VOICE_NOSAMPLESPLAYED);
                    queue.retire(voice.BuffersQueued);
                    auto& pcm = (*buffers)[queue.nextSlot()];
                    const bool fits = queue.fits(frames);
                    bool render = fits && !playback.paused;
                    if (playback.paused) ++diagnostics.count.quiet;
                    if (render) {
                        const auto gain = spatial ? playback.gain : spotify_radio::spatialGain(
                            {step < 325 ? -5.0f : 5.0f, 2, 0}, {}, {}, {1,0,0}, false, true);
                        const bool silent = !data || (flags & AUDCLNT_BUFFERFLAGS_SILENT);
                        const auto* input = reinterpret_cast<const short*>(data);
                        if (spatial) {
                            if (spatial && settingsWatch.poll(liveSettings)) processor.setSettings(liveSettings);
                            if (radioVolume) processor.setRadioVolume(radioVolume->load(std::memory_order_relaxed));
                            render = processor.render(receiverMuted || silent ? nullptr : input, pcm.data(), frames,
                                                      gain, playback.mode);
                            if (!render) {
                                ++diagnostics.count.quiet;
                                expectedAudio = false;
                            }
                        } else for (UINT32 frame = 0; frame < frames; ++frame) {
                            const float mono = silent ? 0.0f : (float(input[2*frame]) + input[2*frame+1]) * 0.5f;
                            energy += mono * mono;
                            const float mix = float(frame + 1) / frames;
                            const float left = previous.left + (gain.left - previous.left) * mix;
                            const float right = previous.right + (gain.right - previous.right) * mix;
                            pcm[2*frame] = static_cast<short>(mono * left * 0.15f);
                            pcm[2*frame+1] = static_cast<short>(mono * right * 0.15f);
                        }
                        previous = gain;
                    }
                    status = reader->ReleaseBuffer(frames);
                    if (FAILED(status)) {
                        ++diagnostics.count.captureErrors;
                        break;
                    }
                    if (render) {
                        if (sourceStarted && queue.empty()) {
                            if (expectedAudio) {
                                ++diagnostics.count.underruns;
                                queue.underrun();
                            }
                            status = source->Stop();
                            if (FAILED(status)) break;
                            sourceStarted = false;
                        }
                        XAUDIO2_BUFFER buffer{};
                        buffer.AudioBytes = frames * 4;
                        buffer.pAudioData = reinterpret_cast<const BYTE*>(pcm.data());
                        if (SUCCEEDED(source->SubmitSourceBuffer(&buffer))) {
                            queue.submitted(frames);
                            ++submitted;
                            ++diagnostics.count.submitted;
                            diagnostics.queued(voice.BuffersQueued + 1, queue.queuedFrames());
                            if (!sourceStarted && queue.ready()) {
                                status = source->Start();
                                if (FAILED(status)) break;
                                sourceStarted = true;
                            }
                            expectedAudio = !receiverMuted;
                        } else {
                            ++diagnostics.count.submitErrors;
                            diagnostics.count.droppedFrames += frames;
                        }
                    } else if (!fits && !playback.paused) {
                        diagnostics.queued(voice.BuffersQueued, queue.queuedFrames());
                        if (frames > SpotifyRenderQueue::slotFrames) ++diagnostics.count.oversized;
                        else ++diagnostics.count.queueFull;
                        diagnostics.count.droppedFrames += frames;
                        // Variable-size packets can reach the cap before the
                        // pre-roll target. Drain the queued PCM in that case.
                        if (!sourceStarted && !queue.empty() && frames <= SpotifyRenderQueue::slotFrames) {
                            status = source->Start();
                            if (FAILED(status)) break;
                            sourceStarted = true;
                        }
                    } else if (!sourceStarted && !queue.empty()) {
                        // An intentional quiet period must not retain old audio
                        // in a stopped voice for the next time the radio plays.
                        status = source->FlushSourceBuffers();
                        if (FAILED(status)) break;
                    }
                }
                if (FAILED(nextPacket)) {
                    ++diagnostics.count.captureErrors;
                    status = nextPacket;
                }
                diagnostics.count.maxProcessUs = (std::max)(diagnostics.count.maxProcessUs,
                    diagnostics.micros(AudioDiagnostics::now() - processStart));
                if (FAILED(status)) break;
                if (samplesReady) {
                    const DWORD wake = WaitForSingleObject(samplesReady, 10);
                    if (wake == WAIT_OBJECT_0) ++diagnostics.count.eventWakes;
                    else if (wake == WAIT_TIMEOUT) ++diagnostics.count.timeoutWakes;
                    else status = HRESULT_FROM_WIN32(GetLastError());
                } else {
                    Sleep(10);
                }
            }
        }
        if (stopRouteCheck) SetEvent(stopRouteCheck);
        if (spotifyProcess) CloseHandle(spotifyProcess);
        if (capture) capture->Stop();
        source->DestroyVoice();
        if (routeCheck.joinable()) routeCheck.join();
        if (stopRouteCheck) CloseHandle(stopRouteCheck);
        reader.Reset();
        capture.Reset();
        if (samplesReady) CloseHandle(samplesReady);
        diagnostics.report();
        diagnostics.count.prerollFrames = queue.prerollFrames();
        diagnostics.snapshot(true);
        diagnostics.report();
    }
    master->DestroyVoice();
    std::printf("%ls WASAPI -> XAudio2: hr=%08lx capture=%u output=%u energy=%.0f\n",
                routing.sourceLabel(), status, captured, submitted, energy);
    return SUCCEEDED(status) && submitted && (spatial || energy > 0) ? 0 : 5;
}

// ---- Volume Mixer mode: the player stays on the normal output, lowered in the mixer (MixerDuck.h) ----

// The selected player's process when exactly one process tree of it is playing on an active output.
DWORD findPlayer(IMMDeviceEnumerator& devices, const AudioSource& source) {
    ComPtr<IMMDeviceCollection> all;
    UINT count = 0;
    if (FAILED(devices.EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &all)) || FAILED(all->GetCount(&count))) return 0;
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IMMDevice> device;
        if (FAILED(all->Item(i, &device))) continue;
        HRESULT failure = S_OK;
        const DWORD pid = desktopSession(device.Get(), failure, source);
        if (pid && pid != 0xffffffff) return pid;
    }
    return 0;
}

bool processRunning(const AudioSource& source) {
    const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W process{};
    process.dwSize = sizeof(process);
    bool found = false;
    for (BOOL more = Process32FirstW(snapshot, &process); more && !found; more = Process32NextW(snapshot, &process)) {
        if (source.mode == AudioSource::Mode::External) {
            const auto* slash = wcsrchr(source.executable.c_str(), L'\\');
            found = slash && !_wcsicmp(process.szExeFile, slash + 1);
        } else {
            found = !_wcsicmp(process.szExeFile, source.processName());
        }
    }
    CloseHandle(snapshot);
    return found;
}

std::wstring expandPath(const wchar_t* path) {
    wchar_t expanded[MAX_PATH]{};
    const DWORD size = ExpandEnvironmentStringsW(path, expanded, ARRAYSIZE(expanded));
    return size && size <= ARRAYSIZE(expanded) ? std::wstring(expanded) : std::wstring{};
}

bool fileExists(const std::wstring& path) {
    const DWORD attributes = path.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

const wchar_t* playerSection(AudioSource::Mode mode) {
    return mode == AudioSource::Mode::YTMusicDesktop ? L"YTMDesktop" :
           mode == AudioSource::Mode::YTMRs ? L"YTMRs" : L"AudioRouting";
}

// [YTMRs] / [YTMDesktop] / [AudioRouting] PlayerPath, or where the player installs itself by default.
std::wstring playerPath(const AudioSource& source, const wchar_t* ini) {
    if (source.mode == AudioSource::Mode::External) return source.executable;
    wchar_t configured[MAX_PATH]{};
    GetPrivateProfileStringW(playerSection(source.mode), L"PlayerPath", L"", configured, ARRAYSIZE(configured), ini);
    if (*configured) {
        const auto path = expandPath(configured);
        return fileExists(path) ? path : std::wstring{};
    }
    std::vector<const wchar_t*> defaults;
    if (source.mode == AudioSource::Mode::Spotify) defaults = {L"%APPDATA%\\Spotify\\Spotify.exe"};
    else if (source.mode == AudioSource::Mode::YTMusicDesktop)
        defaults = {L"%LOCALAPPDATA%\\youtube_music_desktop_app\\youtube-music-desktop-app.exe",
                    L"%LOCALAPPDATA%\\Programs\\youtube-music-desktop-app\\youtube-music-desktop-app.exe"};
    for (const auto* candidate : defaults) {
        const auto path = expandPath(candidate);
        if (fileExists(path)) return path;
    }
    return {};
}

// [Source] LaunchPlayer=1: starts the selected player, minimized, when it is not running.
void launchPlayer(const AudioSource& source, const wchar_t* ini) {
    if (!source.isDesktopSource() || !GetPrivateProfileIntW(L"Source", L"LaunchPlayer", 0, ini) || processRunning(source))
        return;
    const auto path = playerPath(source, ini);
    HINSTANCE result = nullptr;
    if (!path.empty()) {
        std::wstring folder = path.substr(0, path.find_last_of(L'\\'));
        result = ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, folder.c_str(), SW_SHOWMINNOACTIVE);
    } else if (source.mode == AudioSource::Mode::Spotify) {
        result = ShellExecuteW(nullptr, L"open", L"spotify:", nullptr, nullptr, SW_SHOWMINNOACTIVE); // Store version
    }
    std::printf("[source] Launch %ls: %s\n", source.processName(),
                reinterpret_cast<INT_PTR>(result) > 32 ? "started" : "player not found; set PlayerPath in SpotifyRadio.ini");
}

// The sources the switch button can select right now: running, or installed when LaunchPlayer=1.
LONG availableSources(const wchar_t* ini, const std::wstring& folder) {
    LONG mask = 0;
    const bool launch = GetPrivateProfileIntW(L"Source", L"LaunchPlayer", 0, ini) != 0;
    const std::pair<LONG, AudioSource::Mode> players[]{{radio_control::Spotify, AudioSource::Mode::Spotify},
        {radio_control::YTMRs, AudioSource::Mode::YTMRs}, {radio_control::YTMDesktop, AudioSource::Mode::YTMusicDesktop}};
    for (const auto& [bit, mode] : players) {
        const AudioSource source{mode, {}};
        if (processRunning(source) || (launch && (!playerPath(source, ini).empty() || mode == AudioSource::Mode::Spotify)))
            mask |= 1L << bit;
    }
    const DWORD attributes = folder.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(folder.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY)) mask |= 1L << radio_control::Folder;
    return mask;
}

// [Source] Silence: endpoint (the player outputs to a muted device), mixer (the player is lowered in the Volume
// Mixer) or auto (endpoint when the source has a SilentEndpointId, otherwise mixer).
bool useMixer(const AudioSource& source, const wchar_t* ini) {
    wchar_t silence[16]{};
    GetPrivateProfileStringW(L"Source", L"Silence", L"auto", silence, ARRAYSIZE(silence), ini);
    if (!_wcsicmp(silence, L"mixer")) return true;
    if (!_wcsicmp(silence, L"endpoint")) return false;
    wchar_t endpoint[512]{};
    GetPrivateProfileStringW(playerSection(source.mode), L"SilentEndpointId", L"", endpoint, ARRAYSIZE(endpoint), ini);
    return !*endpoint;
}

float mixerLevel(const wchar_t* ini) {
    wchar_t text[16]{};
    GetPrivateProfileStringW(L"Source", L"MixerLevel", L"0.1", text, ARRAYSIZE(text), ini);
    return std::clamp(static_cast<float>(_wtof(text)), 0.01f, 5.0f) / 100.0f; // percent in the INI
}

// The device chosen with OutputEndpointId, as in the muted-output mode. Empty for the default Windows output.
std::wstring outputEndpoint(IMMDeviceEnumerator& devices, const AudioSource& source, const wchar_t* ini) {
    wchar_t id[512]{};
    GetPrivateProfileStringW(playerSection(source.mode), L"OutputEndpointId", L"", id, ARRAYSIZE(id), ini);
    if (!*id) return {};
    ComPtr<IMMDevice> device;
    DWORD state = 0;
    if (SUCCEEDED(devices.GetDevice(id, &device)) && SUCCEEDED(device->GetState(&state)) && state == DEVICE_STATE_ACTIVE)
        return id;
    std::printf("[mixer] OutputEndpointId is not an active output; using the default Windows output.\n");
    return {};
}

int runMixerCapture(const AudioSource& source, const wchar_t* ini, SpatialBridge& spatial, const RadioLifetime& session,
                    const std::atomic<float>& volume, int& previousStatus) {
    ComPtr<IMMDeviceEnumerator> devices;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices))))
        return 1;
    const DWORD target = findPlayer(*devices.Get(), source);
    if (!target) {
        if (previousStatus != 6) std::printf("Waiting for %ls to play (Volume Mixer mode).\n", source.processName());
        previousStatus = 6;
        return 3;
    }
    previousStatus = 0;
    MixerDuck duck(ini, source, mixerLevel(ini));
    std::atomic<float> compensation{duck.apply(*devices.Get())};
    ComPtr<IXAudio2> audio;
    IXAudio2MasteringVoice* master = nullptr;
    HRESULT status = XAudio2Create(&audio);
    const auto output = outputEndpoint(*devices.Get(), source, ini);
    if (SUCCEEDED(status))
        status = audio->CreateMasteringVoice(&master, 2, 44100, 0, output.empty() ? nullptr : output.c_str());
    if (FAILED(status)) {
        std::printf("Could not open the main Windows output for XAudio2 (%08lx).\n", status);
        return 4;
    }
    const WAVEFORMATEX pcmFormat{WAVE_FORMAT_PCM, 2, 44100, 176400, 4, 16, 0};
    const WAVEFORMATEX floatFormat{WAVE_FORMAT_IEEE_FLOAT, 2, 44100, 352800, 8, 32, 0};
    IXAudio2SourceVoice* voice = nullptr;
    status = audio->CreateSourceVoice(&voice, &pcmFormat);
    unsigned captured = 0, submitted = 0;
    if (SUCCEEDED(status)) {
        ComPtr<IAudioClient> capture;
        HANDLE samplesReady = nullptr;
        status = configureSpotifyCapture(target, floatFormat, capture, samplesReady);
        ComPtr<IAudioCaptureClient> reader;
        if (SUCCEEDED(status)) status = capture->GetService(IID_PPV_ARGS(&reader));
        if (SUCCEEDED(status)) status = capture->Start();
        if (SUCCEEDED(status))
            std::printf("Spatial %ls active: Volume Mixer mode, player lowered to %.2f%%.\n", source.processName(),
                        duck.level() * 100);
        else std::printf("[mixer] capture failed hr=%08lx\n", status);
        using RenderBuffers = std::array<std::array<short, 2 * SpotifyRenderQueue::slotFrames>, SpotifyRenderQueue::slotCount>;
        const std::unique_ptr<RenderBuffers> buffers(new (std::nothrow) RenderBuffers{});
        std::vector<short> converted(2 * SpotifyRenderQueue::slotFrames);
        if (!buffers) status = E_OUTOFMEMORY;
        SpotifyRenderQueue queue;
        spotify_radio::SpatialProcessor processor(spotify_radio::SpatialSettings::load(ini, source.mode));
        spotify_radio::SettingsWatch settingsWatch(ini, source.mode);
        spotify_radio::SpatialSettings liveSettings;
        SpatialReader spatialReader;
        bool receiverMuted = false, sourceStarted = false;
        const HANDLE playerProcess = OpenProcess(SYNCHRONIZE, FALSE, target);
        const HANDLE stopCheck = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        std::atomic<bool> valid{true};
        std::thread check;
        if (SUCCEEDED(status) && stopCheck) {
            check = std::thread([&] {
                if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) { valid = false; return; }
                {
                    ComPtr<IMMDeviceEnumerator> checkDevices;
                    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                                IID_PPV_ARGS(&checkDevices)))) valid = false;
                    // New sessions of the player (a new tab, a restarted renderer) are lowered too.
                    else while (WaitForSingleObject(stopCheck, 1000) == WAIT_TIMEOUT)
                        compensation.store(duck.apply(*checkDevices.Get()), std::memory_order_relaxed);
                }
                CoUninitialize();
            });
        }
        if (SUCCEEDED(status)) {
            const AudioThreadPriority priority;
            while (SUCCEEDED(status) && session.alive() && valid.load()) {
                if (playerProcess && WaitForSingleObject(playerProcess, 0) != WAIT_TIMEOUT) break;
                const auto playback = spatialReader.read(spatial);
                if (playback.mute != receiverMuted) {
                    status = voice->SetVolume(playback.mute ? 0.0f : 1.0f);
                    if (FAILED(status)) break;
                    receiverMuted = playback.mute;
                    if (receiverMuted && !sourceStarted && FAILED(status = voice->FlushSourceBuffers())) break;
                }
                UINT32 frames = 0;
                HRESULT nextPacket = S_OK;
                while (SUCCEEDED(nextPacket = reader->GetNextPacketSize(&frames)) && frames) {
                    BYTE* data = nullptr;
                    DWORD flags = 0;
                    status = reader->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
                    if (FAILED(status) || !frames) break;
                    ++captured;
                    XAUDIO2_VOICE_STATE state{};
                    voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
                    queue.retire(state.BuffersQueued);
                    const bool fits = queue.fits(frames);
                    bool render = fits && !playback.paused;
                    if (render) {
                        const bool silent = !data || (flags & AUDCLNT_BUFFERFLAGS_SILENT);
                        if (!silent) {
                            const float scale = compensation.load(std::memory_order_relaxed) * 32767.0f;
                            const auto* input = reinterpret_cast<const float*>(data);
                            for (UINT32 i = 0; i < 2 * frames; ++i) {
                                const float sample = input[i] * scale;
                                converted[i] = static_cast<short>(std::lround(std::clamp(sample, -32768.0f, 32767.0f)));
                            }
                        }
                        if (settingsWatch.poll(liveSettings)) processor.setSettings(liveSettings);
                        processor.setRadioVolume(volume.load(std::memory_order_relaxed));
                        render = processor.render(receiverMuted || silent ? nullptr : converted.data(),
                                                  (*buffers)[queue.nextSlot()].data(), frames, playback.gain, playback.mode);
                    }
                    status = reader->ReleaseBuffer(frames);
                    if (FAILED(status)) break;
                    if (render) {
                        if (sourceStarted && queue.empty()) {
                            if (FAILED(status = voice->Stop())) break;
                            sourceStarted = false;
                        }
                        XAUDIO2_BUFFER buffer{};
                        buffer.AudioBytes = frames * 4;
                        buffer.pAudioData = reinterpret_cast<const BYTE*>((*buffers)[queue.nextSlot()].data());
                        if (SUCCEEDED(voice->SubmitSourceBuffer(&buffer))) {
                            queue.submitted(frames);
                            ++submitted;
                            if (!sourceStarted && queue.ready()) {
                                if (FAILED(status = voice->Start())) break;
                                sourceStarted = true;
                            }
                        }
                    } else if (!fits && !playback.paused) {
                        if (!sourceStarted && !queue.empty() && frames <= SpotifyRenderQueue::slotFrames) {
                            if (FAILED(status = voice->Start())) break;
                            sourceStarted = true;
                        }
                    } else if (!sourceStarted && !queue.empty()) {
                        if (FAILED(status = voice->FlushSourceBuffers())) break;
                    }
                }
                if (FAILED(nextPacket)) status = nextPacket;
                if (FAILED(status)) break;
                if (samplesReady) WaitForSingleObject(samplesReady, 10);
                else Sleep(10);
            }
        }
        if (stopCheck) SetEvent(stopCheck);
        if (check.joinable()) check.join();
        if (stopCheck) CloseHandle(stopCheck);
        if (playerProcess) CloseHandle(playerProcess);
        if (capture) capture->Stop();
        voice->DestroyVoice();
        reader.Reset();
        capture.Reset();
        if (samplesReady) CloseHandle(samplesReady);
    }
    master->DestroyVoice();
    duck.restore();
    std::printf("%ls mixer capture -> XAudio2: hr=%08lx capture=%u output=%u\n", source.processName(), status, captured,
                submitted);
    return SUCCEEDED(status) && submitted ? 0 : 5;
}

bool checkSpatialProcessor() {
    using namespace spotify_radio;
    const auto config = SpatialSettings::load();
    const auto left = spatialGain({-3, 0, 0}, {}, {}, {1, 0, 0}, false, true, config.range);
    const auto right = spatialGain({3, 0, 0}, {}, {}, {1, 0, 0}, false, true, config.range);
    const auto distant = spatialGain({config.range * 0.8f, 0, 0}, {}, {}, {1, 0, 0}, false, true, config.range);
    if (!(left.left > left.right && right.right > right.left && distant.right < right.right)) return false;
    if (spatialGain({config.range, 0, 0}, {}, {}, {1, 0, 0}, false, true, config.range).right != 0) return false;

    std::array<short, 882> input{}, output{};
    for (size_t i = 0; i < input.size(); i += 2) {
        input[i] = 32767;
        input[i + 1] = -32767;
    }
    auto stressSettings = config;
    stressSettings.interior = 2;
    stressSettings.radioVolume = 1;
    SpatialProcessor processor(stressSettings);
    if (processor.render(input.data(), output.data(), 441, {}, 1)) return false;
    if (!processor.render(input.data(), output.data(), 441, {1, 1}, 1) ||
        std::abs(output[0]) >= std::abs(output[880])) return false;
    for (int block = 0; block < 200; ++block) {
        if (!processor.render(input.data(), output.data(), 441, {1, 1}, 1)) return false;
        if (std::any_of(output.begin(), output.end(), [](short sample) { return std::abs(sample) > 30802; })) return false;
    }
    if (!(output[880] > 0 && output[881] < 0)) return false;
    for (int block = 0; block < 360; ++block) {
        if (!processor.render(input.data(), output.data(), 441, {}, 0)) return true;
    }
    return false;
}

// ---- folder music ([Source] Mode=folder) ------------------------------------------------------------------------------
// The station plays the audio files of a folder instead of recording another app: no silent output needed. The files
// are decoded by FolderPlayer.h and go through the same spatial mixer. The card's buttons reach this over a shared
// memory block, and the song goes back to the card and to the radio wheel's song lines.
std::wstring sourceFolder(const std::wstring& ini) {
    wchar_t raw[32768]{};
    GetPrivateProfileStringW(L"Source", L"Folder", L"", raw, ARRAYSIZE(raw), ini.c_str());
    std::wstring s = raw;
    while (!s.empty() && (s.back() == L' ' || s.back() == L'\t' || s.back() == L'"')) s.pop_back();
    size_t a = 0;
    while (a < s.size() && (s[a] == L' ' || s[a] == L'\t' || s[a] == L'"')) ++a;
    s = s.substr(a);
    while (s.size() > 3 && (s.back() == L'\\' || s.back() == L'/')) s.pop_back();
    if (s.empty()) return s;
    const auto attributes = GetFileAttributesW(s.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY)) return s;
    const DWORD needed = ExpandEnvironmentStringsW(s.c_str(), nullptr, 0);
    if (!needed || needed > ARRAYSIZE(raw)) return {};
    const DWORD expanded = ExpandEnvironmentStringsW(s.c_str(), raw, ARRAYSIZE(raw));
    return expanded && expanded <= ARRAYSIZE(raw) ? std::wstring(raw) : std::wstring{};
}

#include "../radio-trial/MetadataRefresh.h"
#include "PersonalRadio.h"
using WheelBridge = DesktopBridge;

void publishWheel(WheelBridge& wheel, const std::string& title, const std::string& artist) {
    const LONG sequence = wheel.sequence;
    InterlockedExchange(&wheel.sequence, sequence + 1);  // odd: being written
    MemoryBarrier();
    folder_radio::copyText(wheel.title, sizeof wheel.title, title);
    folder_radio::copyText(wheel.artist, sizeof wheel.artist, artist);
    wheel.titleSize = static_cast<uint32_t>(std::strlen(wheel.title));
    wheel.artistSize = static_cast<uint32_t>(std::strlen(wheel.artist));
    MemoryBarrier();
    InterlockedExchange(&wheel.sequence, sequence + 2);
}

class FolderOutput final : public IXAudio2EngineCallback, public IXAudio2VoiceCallback {
public:
    ~FolderOutput() { close(); if (ready) CloseHandle(ready); }
    HRESULT open() {
        close();
        invalid.store(false);
        HRESULT status = XAudio2Create(&audio);
        if (SUCCEEDED(status)) status = audio->RegisterForCallbacks(this);
        if (SUCCEEDED(status)) status = audio->CreateMasteringVoice(&master, 2, 44100);
        WAVEFORMATEX format{WAVE_FORMAT_PCM, 2, 44100, 176400, 4, 16, 0};
        if (SUCCEEDED(status)) status = audio->CreateSourceVoice(&source, &format, 0,
            XAUDIO2_DEFAULT_FREQ_RATIO, this);
        if (FAILED(status)) close();
        return status;
    }
    void close() {
        if (source) { source->DestroyVoice(); source = nullptr; }
        if (master) { master->DestroyVoice(); master = nullptr; }
        if (audio) { audio->UnregisterForCallbacks(this); audio.Reset(); }
    }
    void STDMETHODCALLTYPE OnProcessingPassStart() override {}
    void STDMETHODCALLTYPE OnProcessingPassEnd() override {}
    void STDMETHODCALLTYPE OnCriticalError(HRESULT) override { invalid.store(true); signal(); }
    void STDMETHODCALLTYPE OnVoiceProcessingPassStart(UINT32) override {}
    void STDMETHODCALLTYPE OnVoiceProcessingPassEnd() override {}
    void STDMETHODCALLTYPE OnStreamEnd() override {}
    void STDMETHODCALLTYPE OnBufferStart(void*) override {}
    void STDMETHODCALLTYPE OnBufferEnd(void*) override { signal(); }
    void STDMETHODCALLTYPE OnLoopEnd(void*) override {}
    void STDMETHODCALLTYPE OnVoiceError(void*, HRESULT error) override { OnCriticalError(error); }

    IXAudio2SourceVoice* source = nullptr;
    std::atomic<bool> invalid{false};
    const HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, nullptr);
private:
    void signal() { if (ready) SetEvent(ready); }
    ComPtr<IXAudio2> audio;
    IXAudio2MasteringVoice* master = nullptr;
};

void renderFolder(const RadioLifetime& game, SpatialBridge& spatial, folder_radio::Player& player,
                  spotify_radio::SpatialSettings settings, const std::atomic<float>& volume,
                  AudioDiagnostics& diagnostics) {
    if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) return;
    {
        FolderOutput output;
        spotify_radio::SpatialProcessor processor(settings);
        spotify_radio::SettingsWatch settingsWatch;
        spotify_radio::SpatialSettings liveSettings;
        SpatialReader spatialReader;
        constexpr unsigned frames = 882; // 20 ms
        std::array<std::array<short, 2 * frames>, SpotifyRenderQueue::slotCount> buffers{};
        std::array<short, 2 * frames> input{};
        while (game.alive()) {
            const auto opened = output.open();
            if (FAILED(opened)) {
                std::printf("[folder] XAudio2 output open failed hr=%08lx.\n", opened);
                if (!game.alive(1500)) break;
                continue;
            }
            SpotifyRenderQueue queue;
            bool started = false, receiverMuted = false, hadMusic = false;
            bool trackChange = false;
            auto seekRevision = player.seekRevision();
            auto* source = output.source;
            const AudioThreadPriority priority;
            while (game.alive() && !output.invalid.load(std::memory_order_relaxed)) {
                diagnostics.beginLoop(&spatial);
                diagnostics.count.prerollFrames = queue.prerollFrames();
                diagnostics.snapshot();
                const auto processStart = AudioDiagnostics::now();
                const auto playback = spatialReader.read(spatial);
                diagnostics.spatialState(playback);
                const bool paused = playback.paused;
                if (playback.mute != receiverMuted) {
                    if (FAILED(source->SetVolume(playback.mute ? 0.0f : 1.0f)) ||
                        (paused && !started && FAILED(source->FlushSourceBuffers()))) {
                        output.invalid.store(true);
                        break;
                    }
                    receiverMuted = playback.mute;
                }
                const bool audible = (playback.gain.left > 0 || playback.gain.right > 0) &&
                    !receiverMuted && player.playing();
                if (!audible) hadMusic = false;
                XAUDIO2_VOICE_STATE voice{};
                source->GetState(&voice, XAUDIO2_VOICE_NOSAMPLESPLAYED);
                queue.retire(voice.BuffersQueued);
                const auto currentSeek = player.seekRevision();
                if (currentSeek != seekRevision) {
                    seekRevision = currentSeek;
                    trackChange = true;
                }
                if (started && queue.empty() && (hadMusic || trackChange || paused)) {
                    if (!trackChange && !paused) {
                        ++diagnostics.count.underruns;
                        queue.underrun();
                    }
                    if (FAILED(source->Stop())) { output.invalid.store(true); break; }
                    started = false;
                    hadMusic = false;
                }
                while (!paused && queue.fits(frames)) {
                    bool decoderBusy = false;
                    const auto got = audible ? player.read(input.data(), frames, decoderBusy) : 0;
                    if (audible && !got) {
                        if (player.playing()) ++diagnostics.count.decoderWaits;
                        if (decoderBusy) ++diagnostics.count.decoderBusy;
                        break;
                    }
                    if (!audible) ++diagnostics.count.quiet;
                    auto& pcm = buffers[queue.nextSlot()];
                    const unsigned block = got ? static_cast<unsigned>(got) : frames;
                    if (settingsWatch.poll(liveSettings)) processor.setSettings(liveSettings);
                    processor.setRadioVolume(volume.load(std::memory_order_relaxed));
                    float trackGain = 1.0f;
                    const bool gainKnown = got && player.trackGain(trackGain);
                    processor.setTrackGain(gainKnown, trackGain);
                    if (!processor.render(got ? input.data() : nullptr, pcm.data(), block,
                                          playback.gain, playback.mode)) break;
                    XAUDIO2_BUFFER buffer{};
                    buffer.AudioBytes = block * 4;
                    buffer.pAudioData = reinterpret_cast<const BYTE*>(pcm.data());
                    if (FAILED(source->SubmitSourceBuffer(&buffer))) {
                        ++diagnostics.count.submitErrors;
                        output.invalid.store(true);
                        break;
                    }
                    queue.submitted(block);
                    hadMusic = got != 0;
                    if (hadMusic || !audible) trackChange = false;
                    ++diagnostics.count.submitted;
                    diagnostics.queued(++voice.BuffersQueued, queue.queuedFrames());
                    if (!started && queue.ready()) {
                        if (FAILED(source->Start())) { output.invalid.store(true); break; }
                        started = true;
                    }
                }
                diagnostics.count.maxProcessUs = (std::max)(diagnostics.count.maxProcessUs,
                    diagnostics.micros(AudioDiagnostics::now() - processStart));
                if (output.ready) {
                    if (WaitForSingleObject(output.ready, 10) == WAIT_OBJECT_0) ++diagnostics.count.eventWakes;
                    else ++diagnostics.count.timeoutWakes;
                } else if (!game.alive(10)) break;
            }
            if (!game.alive(1500)) break;
        }
    }
    CoUninitialize();
}

int runFolderMode(DWORD pid, const RadioLifetime& game, SpatialBridge* spatial, const std::wstring& ini,
                  std::atomic<float>* sharedVolume = nullptr, ControlLink* control = nullptr) {
    std::printf("Folder music mode.\n");
    wchar_t name[80]{};
    swprintf_s(name, L"Local\\LarpRadioFolder-%lu", pid);
    const HANDLE mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0,
                                              sizeof(folder_radio::Bridge), name);
    auto* bridge = mapping ? static_cast<folder_radio::Bridge*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0,
                                                                              sizeof(folder_radio::Bridge))) : nullptr;
    if (!bridge) {
        std::printf("Could not create the folder bridge (%lu).\n", GetLastError());
        if (mapping) CloseHandle(mapping);
        return 1;
    }
    bridge->magic = folder_radio::kMagic;
    wchar_t wheelName[80]{};
    swprintf_s(wheelName, L"Local\\LarpSpotifyRadio-%lu", pid);
    HANDLE wheelMap = nullptr;
    WheelBridge* wheel = nullptr;
    folder_radio::Player player;
    constexpr auto modeFolder = AudioSource::Mode::Folder;
    const auto initialSettings = spotify_radio::SpatialSettings::load(ini.c_str(), modeFolder);
    const spotify_radio::RadioVolumeSetting volumeSetting(modeFolder);
    std::atomic<float> localVolume{initialSettings.radioVolume};
    std::atomic<float>& radioVolume = sharedVolume ? *sharedVolume : localVolume;
    const auto applyIni = [&] {
        const bool shuffle = GetPrivateProfileIntW(L"Source", L"Shuffle", 1, ini.c_str()) != 0;
        const bool sub = GetPrivateProfileIntW(L"Source", L"Subfolders", 0, ini.c_str()) != 0;
        const auto folder = sourceFolder(ini);
        const bool cover = GetPrivateProfileIntW(L"Card", L"Enabled", 0, ini.c_str()) == 1;
        player.configure(folder, shuffle, sub, cover);
        wchar_t gainMode[16]{};
        GetPrivateProfileStringW(L"Source", L"ReplayGain", L"track", gainMode, ARRAYSIZE(gainMode), ini.c_str());
        const int gain = !_wcsicmp(gainMode, L"album") ? 2 : !_wcsicmp(gainMode, L"off") ? 0 : 1;
        const int repeatCount = static_cast<int>(GetPrivateProfileIntW(L"Source", L"RepeatCount", 0, ini.c_str()));
        const bool measure = GetPrivateProfileIntW(L"Source", L"Loudness", 1, ini.c_str()) != 0;
        const auto cache = measure ? ini.substr(0, ini.find_last_of(L"\\/") + 1) + L"loudness.txt" : std::wstring{};
        player.setOptions(gain, repeatCount, cache);
        radioVolume.store(volumeSetting.read(ini.c_str()), std::memory_order_relaxed);
        std::printf("Folder: %ls (shuffle=%d subfolders=%d)\n", folder.empty() ? L"(not set)" : folder.c_str(), shuffle, sub);
    };
    applyIni();
    player.start();
    player.command(folder_radio::kPlay);

    AudioDiagnostics diagnostics;
    std::thread audio([&] { renderFolder(game, *spatial, player, initialSettings, radioVolume, diagnostics); });
    ULONGLONG nextIni = 0, nextPublish = 0;
    FILETIME seen{};
    std::string wheelTitle = "\x01", wheelArtist;
    bool pausedByGame = false, pausedByReceiver = false;
    LONG lastDeviceCommand = 0;
    SpatialSample inputState{};
    while (game.alive()) {
        const ULONGLONG now = GetTickCount64();
        diagnostics.report();
        if (now >= nextIni) {
            nextIni = now + 400;
            WIN32_FILE_ATTRIBUTE_DATA attributes{};
            if (GetFileAttributesExW(ini.c_str(), GetFileExInfoStandard, &attributes) &&
                CompareFileTime(&attributes.ftLastWriteTime, &seen) != 0) {
                const bool first = seen.dwLowDateTime == 0 && seen.dwHighDateTime == 0;
                seen = attributes.ftLastWriteTime;
                if (!first) applyIni();
            }
        }
        LONG cmd = InterlockedExchange(&bridge->cmd, 0);
        readSpatialSample(*spatial, inputState);
        const auto age = inputState.ageAt(now);
        const bool selected = (inputState.mode & selectedMode) && inputState.tick && age <= spatialSampleMaxAge;
        if (auto* link = control ? control->get() : nullptr) {
            const LONG extra = InterlockedExchange(&link->commands, 0);
            if (extra & radio_control::kRepeatToggle) {
                const int state = player.toggleRepeat();
                std::printf("[folder] Repeat %s.\n", state ? "on" : "off");
                radio_control::announce(*link, radio_control::Repeat);
            }
            if (extra & radio_control::kShuffleToggle) {
                const bool shuffled = player.toggleShuffle();
                std::printf("[folder] Shuffle %s for this session.\n", shuffled ? "on" : "off");
                radio_control::announce(*link, radio_control::Shuffle);
            }
            if (const LONG seconds = InterlockedExchange(&link->seekSeconds, 0)) {
                player.seekBy(static_cast<long long>(seconds) * 1000);
                radio_control::announce(*link, seconds > 0 ? radio_control::SeekForward : radio_control::SeekBack);
            }
            InterlockedExchange(&link->repeat, player.repeatState());
            InterlockedExchange(&link->shuffle, player.shuffled() ? 1 : 0);
        }
        if (cmd) {
            player.command(cmd);
            if (cmd & (folder_radio::kPlay | folder_radio::kPause)) {
                pausedByGame = false;
                pausedByReceiver = false;
            }
        }
        if (wheel) {  // the game's pause or map screen pauses the music, and resumes it only if we paused it
            const LONG screen = wheel->pauseStatus;
            const LONG device = InterlockedCompareExchange(&wheel->deviceTransport, 0, 0);
            if (screen != 2 && device != lastDeviceCommand) {
                lastDeviceCommand = device;
                const auto mode = spotify_radio::deviceTransportMode(static_cast<uint32_t>(device));
                const auto tick = static_cast<ULONGLONG>(InterlockedCompareExchange64(&wheel->tick, 0, 0));
                if (tick && (now <= tick || now - tick <= 1000) && !(cmd & (folder_radio::kPlay | folder_radio::kPause))) {
                    if (mode == spotify_radio::DeviceTransport::Stopped && (player.playing() || pausedByGame)) {
                        player.command(folder_radio::kPause);
                        pausedByReceiver = true;
                        pausedByGame = false;
                    } else if (mode == spotify_radio::DeviceTransport::Listening && pausedByReceiver) {
                        player.command(folder_radio::kPlay);
                        pausedByReceiver = false;
                    }
                }
            }
            if (screen == 2 && player.playing() && !pausedByGame) { player.command(folder_radio::kPause); pausedByGame = true; }
            else if (screen == 1 && pausedByGame) { player.command(folder_radio::kPlay); pausedByGame = false; }
        }
        if (now >= nextPublish) {
            nextPublish = now + 100;
            if (!wheel) {
                wheelMap = OpenFileMappingW(FILE_MAP_WRITE, FALSE, wheelName);
                if (wheelMap) {
                    wheel = static_cast<WheelBridge*>(MapViewOfFile(wheelMap, FILE_MAP_WRITE, 0, 0, sizeof(WheelBridge)));
                    if (wheel && wheel->magic != 0x53505231) {
                        UnmapViewOfFile(wheel);
                        wheel = nullptr;
                    }
                    if (!wheel) {
                        CloseHandle(wheelMap);
                        wheelMap = nullptr;
                    }
                }
            }
            player.publish(*bridge);
            if (wheel) {
                std::string title, artist;
                player.current(title, artist);
                if (title != wheelTitle || artist != wheelArtist) {
                    publishWheel(*wheel, title, artist);
                    wheelTitle = title; wheelArtist = artist;
                }
            }
        }
        const bool selector = selected && (inputState.mode & radioSelectorMode) && age <= 150;
        if (!game.alive(selector ? folder_radio::selectorInputInterval : 25)) break;
    }
    audio.join();
    diagnostics.report();
    diagnostics.snapshot(true);
    diagnostics.report();
    if (wheel) UnmapViewOfFile(wheel);
    if (wheelMap) CloseHandle(wheelMap);
    UnmapViewOfFile(bridge);
    CloseHandle(mapping);
    return 0;
}

// --folder-test <folder> [seconds]: plays nothing, only decodes: tags, cover, duration, position, skip.
int folderTest(const std::wstring& folder, int seconds) {
    folder_radio::Player player;
    player.configure(folder, false, true);
    player.start();
    player.command(folder_radio::kPlay);
    std::vector<short> input(2 * 882);
    long long total = 0;
    std::string last;
    folder_radio::Bridge bridge{};
    bool skipped = false;
    for (int tick = 0; tick < seconds * 50; ++tick) {  // 20 ms steps, a bit faster than real time is fine
        const size_t got = player.read(input.data(), 882);
        total += static_cast<long long>(got);
        if (tick % 5 == 0) {
            player.publish(bridge);
            if (bridge.title != last) {
                last = bridge.title;
                std::printf("track: '%s' by '%s' cover=%ls dur=%lldms files=%ld\n", bridge.title, bridge.artist,
                            bridge.cover[0] ? bridge.cover : L"(none)", static_cast<long long>(bridge.durMs), bridge.tracks);
            }
        }
        if (!skipped && tick == seconds * 25) { skipped = true; std::printf("-> next\n"); player.command(folder_radio::kNext); }
        Sleep(20);
    }
    std::printf("decoded frames=%lld (%.1f s of audio in %d s) status=%ld\n", total, total / 44100.0, seconds, bridge.status);
    return total > 44100 ? 0 : 1;
}

int main(int argc, char** argv) {
    const auto directory = moduleDirectory();
    if (directory.empty()) return 1;
    const auto ini = directory + L"SpotifyRadio.ini";
    if (argc == 2 && std::string_view(argv[1]) == "--repair-playback-output") {
        if (FAILED(RoInitialize(RO_INIT_MULTITHREADED))) return 35;
        bool repaired = false;
        {
            AudioRouting routing(ini.c_str(), false);
            ComPtr<IMMDeviceEnumerator> devices;
            repaired = SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                IID_PPV_ARGS(&devices))) && routing.repairOwnSpotifyOutput(*devices.Get());
        }
        RoUninitialize();
        return repaired ? 0 : 35;
    }
    if (argc == 3 && std::string_view(argv[1]) == "--restore-player-volume") {
        // Setup runs this before it removes or moves the helper. 0 = nothing left to restore, 3 = open the player first.
        int count = 0;
        LPWSTR* const wide = CommandLineToArgvW(GetCommandLineW(), &count);
        const std::wstring mods = wide && count == 3 ? wide[2] : L"";
        if (wide) LocalFree(wide);
        if (mods.empty() || FAILED(RoInitialize(RO_INIT_MULTITHREADED))) return 2;
        int result = 2;
        {
            ComPtr<IMMDeviceEnumerator> devices;
            if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices))))
                result = MixerDuck::recover(*devices.Get(), (mods + L"\\SpotifyRadio.ini").c_str()) ? 3 : 0;
        }
        RoUninitialize();
        return result;
    }
    const auto logPath = directory + L"SpotifySpatialAudio.log";
    FILE* output = nullptr;
    if (_wfreopen_s(&output, logPath.c_str(), L"w", stdout)) return 1;
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc >= 3 && std::string_view(argv[1]) == "--folder-test") {
        wchar_t wide[MAX_PATH]{};
        MultiByteToWideChar(CP_ACP, 0, argv[2], -1, wide, MAX_PATH);
        return folderTest(wide, argc > 3 ? std::atoi(argv[3]) : 6);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--self-test-spatial") {
        const bool verified = checkSpatialProcessor();
        std::printf("Spatial DSP: stereo direction, distance, peak limit and fade: %s\n", verified ? "PASS" : "FAIL");
        return verified ? 0 : 1;
    }
    if (FAILED(RoInitialize(RO_INIT_MULTITHREADED))) return 1;
    if (argc == 2 && std::string_view(argv[1]) == "--probe-mixer") {
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IAudioClient> capture;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&devices))) &&
            SUCCEEDED(openProcessCapture(GetCurrentProcessId(), capture))) checkMutedCapture(capture.Get(), devices.Get());
        capture.Reset();
        devices.Reset();
        RoUninitialize();
        return 0;
    }
    const auto option = argc == 2 ? std::string_view(argv[1]) : std::string_view{};
    if (option == "--probe-route" || option == "--list-endpoints" || option == "--confirm-silent-route") {
        int result = 1;
        {
            AudioRouting routing(ini.c_str(), false);
            ComPtr<IMMDeviceEnumerator> devices;
            if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                           IID_PPV_ARGS(&devices)))) {
                result = 0;
                if (option == "--list-endpoints") AudioRouting::listEndpoints(*devices.Get());
                else if (option == "--confirm-silent-route") {
                    result = routing.confirmAssignedRoute(*devices.Get(), ini.c_str()) ? 0 : 3;
                }
                else {
                    const auto endpoints = routing.inspect(*devices.Get());
                    std::printf("ManualRoute=%d Output=%d verifiedSilentEndpoint=%d SpotifyOnSink=%d otherSpotify=%d policyAvailable=%d renderDevices=%u sessionsComplete=%d scanError=%08lx\n",
                        !routing.autoRouting(), !endpoints.output.empty(), !endpoints.sink.empty(), endpoints.targetProcess != 0,
                        endpoints.otherProcess != 0, routing.activatePolicy(), endpoints.renderDevices, endpoints.sessionsComplete,
                        endpoints.scanError);
                }
            }
        }
        RoUninitialize();
        return result;
    }
    if (argc != 2) return 2;
    const auto pid = static_cast<DWORD>(std::strtoul(argv[1], nullptr, 10));
    const RadioLifetime game(pid);
    wchar_t name[70]{};
    swprintf_s(name, L"Local\\LarpSpotifySpatial-%lu", pid);
    const HANDLE mapping = OpenFileMappingW(FILE_MAP_WRITE, FALSE, name);
    auto* spatial = mapping ? static_cast<SpatialBridge*>(MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0,
                                                                         sizeof(SpatialBridge))) : nullptr;
    if (!game || !spatial) {
        if (spatial) UnmapViewOfFile(spatial);
        if (mapping) CloseHandle(mapping);
        RoUninitialize();
        return 3;
    }
    ControlLink control(pid);
    // Player levels left lowered in the Volume Mixer by a crash, or by a player that closed before its level was restored.
    const auto recoverLevels = [&] {
        ComPtr<IMMDeviceEnumerator> devices;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&devices))))
            MixerDuck::recover(*devices.Get(), ini.c_str());
    };
    recoverLevels();
    // A source switch (the plugin writes [Source] Mode) ends the current session and starts the next one.
    const HANDLE switched = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    std::atomic<LONG> runningSource{-2};
    std::atomic<float> volume{1.0f};
    std::atomic<int> volumeMode{-1};
    std::thread watcher([&] {
        ULONGLONG nextSources = 0;
        FILETIME stamp{};
        while (game.alive(250)) {
            {
                // Volume edited in the settings window or a text editor.
                WIN32_FILE_ATTRIBUTE_DATA attributes{};
                const int current = volumeMode.load();
                if (GetFileAttributesExW(ini.c_str(), GetFileExInfoStandard, &attributes) &&
                    CompareFileTime(&attributes.ftLastWriteTime, &stamp) != 0) {
                    const bool first = !stamp.dwLowDateTime && !stamp.dwHighDateTime;
                    stamp = attributes.ftLastWriteTime;
                    if (!first && current >= 0 && current != static_cast<int>(AudioSource::Mode::Folder))
                        volume = spotify_radio::RadioVolumeSetting(static_cast<AudioSource::Mode>(current)).read(ini.c_str());
                }
            }
            wchar_t mode[32]{};
            GetPrivateProfileStringW(L"Source", L"Mode", L"app", mode, ARRAYSIZE(mode), ini.c_str());
            const LONG wanted = radio_control::sourceFromMode(mode);
            const LONG running = runningSource.load();
            if (running != -2 && wanted != running && switched) SetEvent(switched);
            auto* bridge = control.get();
            if (!bridge) continue;
            const ULONGLONG now = GetTickCount64();
            if (now >= nextSources) {
                nextSources = now + 2000;
                InterlockedExchange(&bridge->sources, availableSources(ini.c_str(), sourceFolder(ini)));
            }
            const int current = volumeMode.load();
            if (current >= 0) {
                const spotify_radio::RadioVolumeSetting setting(static_cast<AudioSource::Mode>(current));
                if (const LONG steps = InterlockedExchange(&bridge->volumeSteps, 0)) {
                    setting.adjust(ini.c_str(), 0.05f * static_cast<float>(steps), volume);
                    radio_control::announce(*bridge, steps > 0 ? radio_control::VolumeUp : radio_control::VolumeDown);
                }
                InterlockedExchange(&bridge->volumePercent, std::lround(volume.load() * 100.0f));
            }
        }
    });
    int result = 0;
    while (game.alive()) {
        if (switched) ResetEvent(switched);
        const auto source = AudioSource::load(ini.c_str());
        wchar_t mode[32]{};
        GetPrivateProfileStringW(L"Source", L"Mode", L"app", mode, ARRAYSIZE(mode), ini.c_str());
        const LONG sourceId = radio_control::sourceFromMode(mode);
        runningSource = sourceId;
        const spotify_radio::RadioVolumeSetting setting(source.mode);
        volume = setting.read(ini.c_str());
        volumeMode = source.mode == AudioSource::Mode::Disabled ? -1 : static_cast<int>(source.mode);
        if (auto* bridge = control.get()) {
            InterlockedExchange(&bridge->source, sourceId);
            InterlockedExchange(&bridge->repeat, 0);
            InterlockedExchange(&bridge->shuffle, 0);
        }
        const RadioLifetime session(pid, switched);
        const auto settings = spotify_radio::SpatialSettings::load(ini.c_str(), source.mode);
        std::printf("[spatial] source=%d volume=%.3f interior=%.3f exterior=%.3f range=%.1f targetRms=%.3f fadeMs=%.0f\n",
            static_cast<int>(source.mode), settings.radioVolume, settings.interior, settings.exterior,
            settings.range, settings.targetRms, settings.fadeMs);
        if (source.mode == AudioSource::Mode::Folder) {
            result = runFolderMode(pid, session, spatial, ini, &volume, &control);
        } else if (source.isDesktopSource()) {
            launchPlayer(source, ini.c_str());
            SetLastError(ERROR_SUCCESS);
            const HANDLE owner = CreateMutexW(nullptr, TRUE, L"Local\\LarpSpotifyAudioRouteOwner");
            if (owner && GetLastError() != ERROR_ALREADY_EXISTS) {
                const bool mixer = useMixer(source, ini.c_str());
                std::printf("[source] %ls via %s.\n", source.processName(), mixer ? "the Volume Mixer" : "a muted output");
                AudioRouting routing(ini.c_str());
                int previousStatus = 0;
                std::wstring checkedSink;
                bool sinkCaptures = false;
                while (session.alive()) {
                    if (mixer) runMixerCapture(source, ini.c_str(), *spatial, session, volume, previousStatus);
                    else checkSpotifyRoute(routing, spatial, &session, previousStatus, checkedSink, sinkCaptures, &volume);
                    if (!session.alive(2000)) break;
                }
            } else {
                std::printf("Another Spotify Radio helper owns the audio route.\n");
                session.alive(INFINITE);
            }
            if (owner) CloseHandle(owner);
        } else {
            std::printf("Invalid media source configuration.\n");
            result = 3;
            session.alive(INFINITE); // until the source is changed or the game ends
        }
        runningSource = -2;
        volumeMode = -1;
        if (auto* bridge = control.get()) InterlockedExchange(&bridge->source, -1);
        recoverLevels(); // the player may have been opened again since
        if (game.alive()) std::printf("[source] Switching source.\n");
    }
    if (watcher.joinable()) watcher.join();
    if (switched) CloseHandle(switched);
    UnmapViewOfFile(spatial);
    CloseHandle(mapping);
    RoUninitialize();
    return result;
}
