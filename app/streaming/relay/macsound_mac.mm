#include "macsound.h"

#include <QElapsedTimer>
#include <QMutex>
#include <QSettings>

#include <CoreAudio/CoreAudio.h>
#include <Foundation/Foundation.h>

#include <atomic>

// How long a missing device still counts
static const int LEAVING_MS = 4000;
// Each try cuts the sound for seconds: few of them, then never again
static const int REFUSAL_PAUSES_MS[] = {15000, 60000};

namespace {

struct Choice {
    const char* key;
    const char* nameKey;
    AudioObjectPropertyScope scope;
    AudioObjectPropertySelector standard;
    QString id, name;
    QVector<SoundDevice> devices;
    QString standardName;
    QElapsedTimer missing; // invalid while the chosen one is there
    int refusals = 0;
    bool refused = false;
};

QMutex s_Lock;
Choice s_Input {"relay/micDevice", "relay/micDeviceName", kAudioObjectPropertyScopeInput, kAudioHardwarePropertyDefaultInputDevice};
Choice s_Output {"soundDevice", "soundDeviceName", kAudioObjectPropertyScopeOutput, kAudioHardwarePropertyDefaultOutputDevice};
std::atomic<MacSound::Change> s_OutputChange {MacSound::Change::None};
std::atomic<bool> s_StandardInputMoved {false}, s_ScanPlanned {false};
QMutex s_WatcherLock;
std::function<void(MacSound::Change)> s_Watcher;
QString s_RefusedName;

Choice& of(MacSound::Way way)
{
    return way == MacSound::Way::Input ? s_Input : s_Output;
}

AudioObjectPropertyAddress at(AudioObjectPropertySelector selector, AudioObjectPropertyScope scope = kAudioObjectPropertyScopeGlobal)
{
    return {selector, scope, kAudioObjectPropertyElementMain};
}

UInt32 number(AudioObjectID object, AudioObjectPropertySelector selector)
{
    const AudioObjectPropertyAddress address = at(selector);
    UInt32 value = 0, size = sizeof(value);
    return AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, &value) == noErr ? value : 0;
}

QString text(AudioObjectID object, AudioObjectPropertySelector selector)
{
    const AudioObjectPropertyAddress address = at(selector);
    CFStringRef value = nullptr;
    UInt32 size = sizeof(value);
    if (AudioObjectGetPropertyData(object, &address, 0, nullptr, &size, &value) != noErr || value == nullptr) {
        return QString();
    }
    const QString result = QString::fromCFString(value).trimmed();
    CFRelease(value);
    return result;
}

bool goes(AudioObjectID device, AudioObjectPropertyScope scope)
{
    const AudioObjectPropertyAddress address = at(kAudioDevicePropertyStreams, scope);
    UInt32 size = 0;
    return AudioObjectGetPropertyDataSize(device, &address, 0, nullptr, &size) == noErr && size > 0;
}

// macOS builds some for its own use each time an app records
bool isInternal(AudioObjectID device, UInt32 transport)
{
    if (number(device, kAudioDevicePropertyIsHidden) != 0) {
        return true;
    }
    if (transport != kAudioDeviceTransportTypeAggregate) {
        return false;
    }
    const AudioObjectPropertyAddress address = at(kAudioAggregateDevicePropertyComposition);
    CFDictionaryRef made = nullptr;
    UInt32 size = sizeof(made);
    if (AudioObjectGetPropertyData(device, &address, 0, nullptr, &size, &made) != noErr || made == nullptr) {
        return true;
    }
    const bool internal = [[(NSDictionary*)made objectForKey:@kAudioAggregateDeviceIsPrivateKey] boolValue];
    CFRelease(made);
    return internal || text(device, kAudioObjectPropertyName).startsWith("CADefaultDevice");
}

SoundDevice::Kind kindOf(const QString& id, UInt32 transport)
{
    switch (transport) {
    case kAudioDeviceTransportTypeBuiltIn:
        return id.contains("Headphone") ? SoundDevice::Kind::Headphones : SoundDevice::Kind::BuiltIn;
    case kAudioDeviceTransportTypeBluetooth:
    case kAudioDeviceTransportTypeBluetoothLE:
        return SoundDevice::Kind::Bluetooth;
    case kAudioDeviceTransportTypeHDMI:
    case kAudioDeviceTransportTypeDisplayPort:
        return SoundDevice::Kind::Screen;
    default:
        return SoundDevice::Kind::Other;
    }
}

void tell(MacSound::Change input)
{
    if (s_OutputChange != MacSound::Change::Chosen) {
        s_OutputChange = MacSound::Change::Devices;
    }
    QMutexLocker locker(&s_WatcherLock);
    if (s_Watcher) {
        s_Watcher(input);
    }
}

struct Found {
    QVector<SoundDevice> devices;
    QString standardName;
};

Found scan(const Choice& choice)
{
    Found found;
    const AudioObjectPropertyAddress all = at(kAudioHardwarePropertyDevices);
    UInt32 size = 0;
    QVector<AudioObjectID> objects;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &all, 0, nullptr, &size) == noErr) {
        objects.resize(size / sizeof(AudioObjectID));
        if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &all, 0, nullptr, &size, objects.data()) != noErr) {
            size = 0;
        }
        objects.resize(size / sizeof(AudioObjectID));
    }
    for (AudioObjectID object : objects) {
        const UInt32 transport = number(object, kAudioDevicePropertyTransportType);
        if (!goes(object, choice.scope) || isInternal(object, transport)) {
            continue;
        }
        SoundDevice device;
        device.id = text(object, kAudioDevicePropertyDeviceUID);
        device.name = text(object, kAudioObjectPropertyName);
        device.kind = kindOf(device.id, transport);
        if (!device.id.isEmpty() && !device.name.isEmpty()) {
            found.devices.append(device);
        }
    }
    const AudioObjectID standard = number(kAudioObjectSystemObject, choice.standard);
    found.standardName = standard != kAudioObjectUnknown ? text(standard, kAudioObjectPropertyName) : QString();
    return found;
}

// macOS may take seconds to answer while a headset changes mode: never from the thread of the picture, and never with s_Lock
dispatch_queue_t scanner()
{
    static const dispatch_queue_t queue = dispatch_queue_create("blackglass.sounddevices", DISPATCH_QUEUE_SERIAL);
    return queue;
}

bool isThere(const Choice& choice)
{
    for (const SoundDevice& device : choice.devices) {
        if (device.id == choice.id) {
            return true;
        }
    }
    return false;
}

// Someone must hear about it once it no longer counts
void watchLeaving(Choice& choice)
{
    if (choice.id.isEmpty() || isThere(choice)) {
        choice.missing.invalidate();
    }
    else if (!choice.missing.isValid()) {
        choice.missing.start();
        Choice* const left = &choice;
        dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (LEAVING_MS + 100) * NSEC_PER_MSEC), scanner(), ^{
            {
                QMutexLocker locker(&s_Lock);
                if (left->missing.isValid() && left->missing.elapsed() >= LEAVING_MS) {
                    left->refused = false; // really gone: it starts afresh when it comes back
                    left->refusals = 0;
                }
            }
            tell(MacSound::Change::Devices);
        });
    }
}

void refresh()
{
    @autoreleasepool {
        for (Choice* choice : {&s_Input, &s_Output}) {
            const Found found = scan(*choice);
            QMutexLocker locker(&s_Lock);
            choice->devices = found.devices;
            choice->standardName = found.standardName;
            watchLeaving(*choice);
        }
    }
}

OSStatus changed(AudioObjectID, UInt32 count, const AudioObjectPropertyAddress* addresses, void*)
{
    for (UInt32 i = 0; i < count; i++) {
        if (addresses[i].mSelector == kAudioHardwarePropertyDefaultInputDevice) {
            s_StandardInputMoved = true;
        }
    }
    if (!s_ScanPlanned.exchange(true)) {
        dispatch_async(scanner(), ^{
            s_ScanPlanned = false;
            const bool standard = s_StandardInputMoved.exchange(false);
            refresh();
            tell(standard ? MacSound::Change::Standard : MacSound::Change::Devices);
        });
    }
    return noErr;
}

// The first list is waited for, the next ones arrive by themselves
void prepare()
{
    static const bool ready = [] {
        {
            QMutexLocker locker(&s_Lock);
            QSettings settings;
            for (Choice* choice : {&s_Input, &s_Output}) {
                choice->id = settings.value(choice->key).toString();
                choice->name = settings.value(choice->nameKey).toString();
            }
        }
        for (AudioObjectPropertySelector selector : {kAudioHardwarePropertyDevices, kAudioHardwarePropertyDefaultInputDevice, kAudioHardwarePropertyDefaultOutputDevice}) {
            const AudioObjectPropertyAddress address = at(selector);
            AudioObjectAddPropertyListener(kAudioObjectSystemObject, &address, changed, nullptr);
        }
        dispatch_sync(scanner(), ^{ refresh(); });
        return true;
    }();
    Q_UNUSED(ready);
}

SoundDevice find(const Choice& choice)
{
    for (const SoundDevice& device : choice.devices) {
        if (!choice.id.isEmpty() && device.id == choice.id) {
            return device;
        }
    }
    return SoundDevice();
}

}

SoundList MacSound::list(Way way)
{
    prepare();
    QMutexLocker locker(&s_Lock);
    const Choice& choice = of(way);
    SoundList list {choice.devices, choice.id, choice.standardName};
    if (!choice.id.isEmpty() && find(choice).id.isEmpty()) {
        list.devices.append(SoundDevice {choice.id, choice.name, SoundDevice::Kind::Other, false});
    }
    return list;
}

void MacSound::choose(Way way, const QString& id)
{
    prepare();
    {
        QMutexLocker locker(&s_Lock);
        Choice& choice = of(way);
        if (id == choice.id && !choice.refused) {
            return;
        }
        choice.refused = false;
        choice.refusals = 0;
        choice.id = id;
        choice.name = find(choice).name;
        choice.missing.invalidate();
        watchLeaving(choice);
        QSettings settings;
        settings.setValue(choice.key, choice.id);
        settings.setValue(choice.nameKey, choice.name);
    }
    if (way == Way::Output) {
        s_OutputChange = Change::Chosen;
        return;
    }
    QMutexLocker locker(&s_WatcherLock);
    if (s_Watcher) {
        s_Watcher(Change::Chosen);
    }
}

SoundDevice MacSound::wanted(Way way)
{
    prepare();
    QMutexLocker locker(&s_Lock);
    const Choice& choice = of(way);
    if (choice.refused) {
        return SoundDevice();
    }
    if (choice.missing.isValid() && !choice.name.isEmpty() && choice.missing.elapsed() < LEAVING_MS) {
        SoundDevice leaving;
        leaving.id = choice.id;
        leaving.name = choice.name;
        leaving.present = false;
        return leaving;
    }
    return find(choice);
}

void MacSound::refuse(Way way)
{
    static const int TRIES = sizeof(REFUSAL_PAUSES_MS) / sizeof(REFUSAL_PAUSES_MS[0]);
    bool first;
    {
        QMutexLocker locker(&s_Lock);
        Choice* const choice = &of(way);
        if (choice->id.isEmpty() || choice->refused) {
            return;
        }
        choice->refused = true;
        first = choice->refusals == 0;
        s_RefusedName = choice->name;
        if (choice->refusals < TRIES) {
            const QString id = choice->id;
            const int refusal = ++choice->refusals;
            dispatch_after(dispatch_time(DISPATCH_TIME_NOW, REFUSAL_PAUSES_MS[refusal - 1] * NSEC_PER_MSEC), scanner(), ^{
                {
                    QMutexLocker locker(&s_Lock);
                    if (!choice->refused || choice->id != id || choice->refusals != refusal) {
                        return;
                    }
                    choice->refused = false;
                }
                tell(MacSound::Change::Devices);
            });
        }
    }
    QMutexLocker locker(&s_WatcherLock);
    if (first && s_Watcher) {
        s_Watcher(Change::Refused);
    }
}

QString MacSound::refusedName()
{
    QMutexLocker locker(&s_Lock);
    return s_RefusedName;
}

MacSound::Change MacSound::takeOutputChange()
{
    return s_OutputChange.exchange(Change::None);
}

void MacSound::watchInput(const std::function<void(Change)>& changed)
{
    prepare();
    QMutexLocker locker(&s_WatcherLock);
    s_Watcher = changed;
}
