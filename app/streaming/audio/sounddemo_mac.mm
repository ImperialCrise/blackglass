#include "sounddemo.h"
#include "renderers/sdl.h"
#include "streaming/relay/maccamera.h"
#include "streaming/relay/macmedia.h"
#include "streaming/relay/macsound.h"
#include "streaming/relay/mickeeper.h"

#include <CoreAudio/CoreAudio.h>
#include <Foundation/Foundation.h>

#include <atomic>
#include <cmath>
#include <functional>
#include <memory>
#include <thread>

static const char TEST_NAME[] = "Blackglass test";
static const char TEST_ID[] = "io.github.imperialcrise.blackglass.test";

static int s_Failures = 0;

static void check(bool good, const char* what)
{
    SDL_Log("Sound: %s %s", good ? "good  " : "FAILED", what);
    s_Failures += !good;
}

static bool within(int milliseconds, const std::function<bool()>& done)
{
    for (const Uint32 end = SDL_GetTicks() + milliseconds; !SDL_TICKS_PASSED(SDL_GetTicks(), end); SDL_Delay(20)) {
        if (done()) {
            return true;
        }
    }
    return done();
}

static bool isInUse(AudioObjectID device)
{
    const AudioObjectPropertyAddress address = {kAudioDevicePropertyDeviceIsRunningSomewhere, kAudioObjectPropertyScopeGlobal, kAudioObjectPropertyElementMain};
    UInt32 running = 0, size = sizeof(running);
    return AudioObjectGetPropertyData(device, &address, 0, nullptr, &size, &running) == noErr && running != 0;
}

static bool lists(MacSound::Way way, bool present)
{
    for (const SoundDevice& device : MacSound::list(way).devices) {
        if (device.id == TEST_ID && device.present == present) {
            return true;
        }
    }
    return false;
}

static std::unique_ptr<SdlAudioRenderer> openOutput()
{
    OPUS_MULTISTREAM_CONFIGURATION config = {};
    config.sampleRate = 48000;
    config.samplesPerFrame = 240;
    config.channelCount = 2;
    auto renderer = std::make_unique<SdlAudioRenderer>();
    if (!renderer->prepareForPlayback(&config)) {
        renderer.reset();
    }
    return renderer;
}

// False once the renderer asks to be replaced
static bool play(SdlAudioRenderer& renderer, int milliseconds)
{
    for (int frame = 0; frame < milliseconds / 5; frame++) {
        int size = 240 * 2 * sizeof(float);
        float* samples = (float*)renderer.getAudioBuffer(&size);
        for (int i = 0; i < 480; i++) {
            samples[i] = 0.05f * std::sin((frame * 240 + i / 2) * 440 * 2 * M_PI / 48000);
        }
        if (renderer.isOutdated() || !renderer.submitAudio(size)) {
            return false;
        }
        SDL_Delay(5);
    }
    return true;
}

// A second device made of an existing one: test machines rarely have two
static AudioObjectID addDevice(const QString& basis)
{
    NSDictionary* made = @{
        @kAudioAggregateDeviceNameKey: @(TEST_NAME),
        @kAudioAggregateDeviceUIDKey: @(TEST_ID),
        @kAudioAggregateDeviceSubDeviceListKey: @[@{@kAudioSubDeviceUIDKey: basis.toNSString()}],
        @kAudioAggregateDeviceMainSubDeviceKey: basis.toNSString(),
    };
    AudioObjectID device = kAudioObjectUnknown;
    const OSStatus status = AudioHardwareCreateAggregateDevice((CFDictionaryRef)made, &device);
    if (status != noErr) {
        SDL_Log("Sound: AudioHardwareCreateAggregateDevice(): %d", (int)status);
        return kAudioObjectUnknown;
    }
    return device;
}

static void show(const char* title, const SoundList& list)
{
    SDL_Log("Sound: %s, macOS uses \"%s\"", title, qPrintable(list.standard));
    for (const SoundDevice& device : list.devices) {
        SDL_Log("Sound:   %s (kind %d)", qPrintable(device.name), (int)device.kind);
    }
}

static void testOutput()
{
    const SoundList before = MacSound::list(MacSound::Way::Output);
    show("outputs", before);
    if (before.devices.isEmpty()) {
        check(false, "this Mac has an output");
        return;
    }
    const AudioObjectID device = addDevice(before.devices.first().id);
    check(device != kAudioObjectUnknown && within(3000, [] { return lists(MacSound::Way::Output, true); }), "a new output shows up by itself");

    std::unique_ptr<SdlAudioRenderer> renderer = openOutput();
    check(renderer && play(*renderer, 500) && !isInUse(device), "without a choice, the output of macOS plays");
    if (!renderer) {
        return;
    }
    MacSound::choose(MacSound::Way::Output, TEST_ID);
    check(!play(*renderer, 100), "a choice is noticed at once");
    renderer.reset();
    renderer = openOutput();
    check(renderer && play(*renderer, 500) && isInUse(device), "the chosen output plays");

    MacSound::choose(MacSound::Way::Output, QString());
    check(renderer && !play(*renderer, 100), "going back to the one of macOS is noticed");
    renderer.reset();
    renderer = openOutput();
    check(renderer && play(*renderer, 300) && !isInUse(device), "the chosen output is released");

    MacSound::choose(MacSound::Way::Output, TEST_ID);
    renderer.reset();
    renderer = openOutput();
    check(renderer && play(*renderer, 300), "it plays again");
    AudioHardwareDestroyAggregateDevice(device);
    check(renderer && !play(*renderer, 8000), "unplugging it is noticed");
    renderer.reset();
    renderer = openOutput();
    check(renderer && play(*renderer, 500), "the output of macOS takes over");
    check(lists(MacSound::Way::Output, false), "the missing output stays in the list");
    renderer.reset();

    const AudioObjectID again = addDevice(before.devices.first().id);
    check(within(3000, [] { return MacSound::wanted(MacSound::Way::Output).id == TEST_ID; }), "plugged in again, it is the chosen one again");
    renderer = openOutput();
    check(renderer && play(*renderer, 300) && isInUse(again), "and it plays");
    renderer.reset();
    MacSound::choose(MacSound::Way::Output, QString());
    AudioHardwareDestroyAggregateDevice(again);
    check(within(3000, [] { return !lists(MacSound::Way::Output, true) && !lists(MacSound::Way::Output, false); }), "no longer chosen, it leaves the list");
}

// As a Bluetooth headset does when its mic turns on
static AudioObjectID leaveAndComeBack(AudioObjectID device, const QString& basis, int away)
{
    AudioHardwareDestroyAggregateDevice(device);
    SDL_Delay(away);
    return addDevice(basis);
}

// What the picture waits for: never macOS
static int slowestList(int milliseconds)
{
    Uint64 slowest = 0;
    for (const Uint32 end = SDL_GetTicks() + milliseconds; !SDL_TICKS_PASSED(SDL_GetTicks(), end); SDL_Delay(5)) {
        const Uint64 start = SDL_GetPerformanceCounter();
        MacSound::list(MacSound::Way::Input);
        MacSound::list(MacSound::Way::Output);
        slowest = SDL_max(slowest, SDL_GetPerformanceCounter() - start);
    }
    return int(slowest * 1000 / SDL_GetPerformanceFrequency());
}

static void testHeadset()
{
    const SoundList inputs = MacSound::list(MacSound::Way::Input);
    if (inputs.devices.isEmpty() || MacMedia::access(MacMedia::Device::Mic) != MacMedia::Access::Granted) {
        SDL_Log("Sound: headset not tested, %s", inputs.devices.isEmpty() ? "there is no mic" : "macOS does not allow it here");
        return;
    }
    const QString basis = inputs.devices.first().id;
    AudioObjectID device = addDevice(basis);
    within(3000, [] { return lists(MacSound::Way::Input, true); });
    MacSound::choose(MacSound::Way::Input, TEST_ID);

    std::atomic<int> bytes {0}, starts {0};
    std::atomic<bool> live {false};
    auto mic = std::make_shared<MacMic>([&](const QByteArray& samples) { bytes += samples.size(); });
    {
        MicKeeper keeper({[&, mic] { starts++; return mic->start(); }, [mic] { mic->stop(); },
                          [mic](bool standard) { return mic->isOutdated(standard); }, [mic] { return mic->quietFor(); }},
                         [&](bool on) { live = on; });
        std::atomic<int> refusals {0};
        MacSound::watchInput([&](MacSound::Change change) {
            if (change == MacSound::Change::Refused) {
                refusals++;
                return;
            }
            keeper.changed(change == MacSound::Change::Chosen ? MicKeeper::Change::Chosen : MicKeeper::Change::Devices);
        });
        keeper.want(true);
        check(within(5000, [&] { return live && bytes > 20000 && isInUse(device); }), "the mic of the headset is heard");
        std::atomic<bool> moving {true};
        std::thread moves([&] {
            for (int i = 0; i < 6; i++) {
                device = leaveAndComeBack(device, basis, 300);
                SDL_Delay(700);
            }
            moving = false;
        });
        int slowest = 0;
        while (moving) {
            slowest = SDL_max(slowest, slowestList(200));
        }
        moves.join();
        SDL_Log("Sound: 6 departures, %d mic start(s), lists in %d ms at worst", starts.load(), slowest);
        check(starts <= 4, "a headset that comes and goes does not make the mic go round in circles");
        check(slowest < 100, "the picture never waits for macOS");
        bytes = 0;
        check(within(20000, [&] { return bytes > 20000 && isInUse(device); }), "the mic of the headset is heard again");
        const int before = starts;
        SDL_Delay(6000);
        check(starts == before, "then nothing moves any more");

        MacSound::refuse(MacSound::Way::Input);
        check(refusals == 1 && MacSound::refusedName() == TEST_NAME, "a refusal is told");
        check(MacSound::wanted(MacSound::Way::Input).id.isEmpty() && MacSound::list(MacSound::Way::Input).chosen == TEST_ID, "a refused headset stays chosen without being used");
        MacSound::choose(MacSound::Way::Input, TEST_ID);
        check(MacSound::wanted(MacSound::Way::Input).id == TEST_ID, "choosing it again gives it another chance");
        MacSound::refuse(MacSound::Way::Input);
        check(!within(8000, [] { return !MacSound::wanted(MacSound::Way::Input).id.isEmpty(); })
              && within(12000, [] { return !MacSound::wanted(MacSound::Way::Input).id.isEmpty(); }), "it is tried again by itself, later");
        MacSound::watchInput({});
        mic->silence();
    }
    MacSound::choose(MacSound::Way::Input, QString());
    AudioHardwareDestroyAggregateDevice(device);
}

static void testInput()
{
    const SoundList before = MacSound::list(MacSound::Way::Input);
    show("mics", before);
    if (before.devices.isEmpty() || MacMedia::access(MacMedia::Device::Mic) != MacMedia::Access::Granted) {
        SDL_Log("Sound: mic not tested, %s", before.devices.isEmpty() ? "there is none" : "macOS does not allow it here");
        return;
    }
    const AudioObjectID device = addDevice(before.devices.first().id);
    check(device != kAudioObjectUnknown && within(3000, [] { return lists(MacSound::Way::Input, true); }), "a new mic shows up by itself");

    std::atomic<int> bytes {0}, changes {0};
    MacSound::watchInput([&](MacSound::Change) { changes++; });
    MacMic mic([&](const QByteArray& samples) { bytes += samples.size(); });
    auto hears = [&] {
        bytes = 0;
        return within(3000, [&] { return bytes > 20000; });
    };
    check(mic.start() && hears() && !isInUse(device), "without a choice, the mic of macOS is heard");
    changes = 0;
    MacSound::choose(MacSound::Way::Input, TEST_ID);
    check(changes > 0 && mic.isOutdated(false), "a choice is noticed");
    mic.stop();
    check(mic.start() && hears() && isInUse(device), "the chosen mic is heard");
    SDL_Delay(300);
    check(!mic.isOutdated(false) && !mic.isOutdated(true), "it is not restarted for nothing");
    AudioHardwareDestroyAggregateDevice(device);
    check(!mic.isOutdated(false), "a mic that has just left still counts");
    check(within(8000, [&] { return mic.isOutdated(false); }), "unplugging it is noticed");
    mic.stop();
    check(mic.start() && hears(), "the mic of macOS takes over");
    mic.stop();
    MacSound::watchInput({});
    MacSound::choose(MacSound::Way::Input, QString());
}

// This machine may have no camera: at least the list and the choice
static void testCameras()
{
    std::atomic<int> changes {0};
    const QString before = MacCamera::chosen();
    MacCamera::watch([&] { changes++; });
    within(3000, [] { return !MacCamera::list().devices.isEmpty(); });
    MacCamera::choose(QString());
    show("cameras", MacCamera::list());
    const int known = MacCamera::list().devices.size();
    changes = 0;
    MacCamera::choose(TEST_ID);
    const SoundList missing = MacCamera::list();
    check(changes > 0 && MacCamera::chosen() == TEST_ID, "a camera choice is noticed");
    check(missing.devices.size() == known + 1 && !missing.devices.last().present, "a camera that is not there stays in the list");
    MacCamera::choose(QString());
    check(MacCamera::list().devices.size() == known, "no longer chosen, it leaves the list");
    if (known > 0) {
        const SoundDevice first = MacCamera::list().devices.first();
        MacCamera::choose(first.id);
        check(MacCamera::list().chosen == first.id && MacCamera::list().devices.size() == known, "a camera that is there can be chosen");
    }
    MacCamera::watch({});
    MacCamera::choose(before);
}

int runSoundDemo()
{
    @autoreleasepool {
        const QString output = MacSound::list(MacSound::Way::Output).chosen, input = MacSound::list(MacSound::Way::Input).chosen;
        MacSound::choose(MacSound::Way::Output, QString());
        MacSound::choose(MacSound::Way::Input, QString());
        testOutput();
        testInput();
        testHeadset();
        testCameras();
        MacSound::choose(MacSound::Way::Output, output);
        MacSound::choose(MacSound::Way::Input, input);
    }
    SDL_Log("Sound: %d failure(s)", s_Failures);
    return s_Failures;
}
