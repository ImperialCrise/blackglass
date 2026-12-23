#include "macsound.h"

#include <QMutex>
#include <QSettings>

#include <CoreAudio/CoreAudio.h>
#include <Foundation/Foundation.h>

#include <atomic>

namespace {

struct Choice {
    const char* key;
    const char* nameKey;
    AudioObjectPropertyScope scope;
    AudioObjectPropertySelector standard;
    bool read = false;
    QString id, name;
    std::atomic<bool> fresh {false}; // the list below is up to date
    QVector<SoundDevice> devices;
    QString standardName;
};

QMutex s_Lock;
Choice s_Input {"relay/micDevice", "relay/micDeviceName", kAudioObjectPropertyScopeInput, kAudioHardwarePropertyDefaultInputDevice};
Choice s_Output {"soundDevice", "soundDeviceName", kAudioObjectPropertyScopeOutput, kAudioHardwarePropertyDefaultOutputDevice};
std::atomic<bool> s_OutputChanged {false};
QMutex s_WatcherLock;
std::function<void(bool)> s_Watcher;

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

OSStatus changed(AudioObjectID, UInt32 count, const AudioObjectPropertyAddress* addresses, void*)
{
    bool standard = false;
    for (UInt32 i = 0; i < count; i++) {
        standard = standard || addresses[i].mSelector == kAudioHardwarePropertyDefaultInputDevice;
    }
    // Without s_Lock: whoever holds it may be waiting for macOS
    s_Input.fresh = false;
    s_Output.fresh = false;
    s_OutputChanged = true;
    QMutexLocker locker(&s_WatcherLock);
    if (s_Watcher) {
        s_Watcher(standard);
    }
    return noErr;
}

void refresh(Choice& choice)
{
    static const bool listening = [] {
        for (AudioObjectPropertySelector selector : {kAudioHardwarePropertyDevices, kAudioHardwarePropertyDefaultInputDevice, kAudioHardwarePropertyDefaultOutputDevice}) {
            const AudioObjectPropertyAddress address = at(selector);
            AudioObjectAddPropertyListener(kAudioObjectSystemObject, &address, changed, nullptr);
        }
        return true;
    }();
    Q_UNUSED(listening);

    if (!choice.read) {
        QSettings settings;
        choice.id = settings.value(choice.key).toString();
        choice.name = settings.value(choice.nameKey).toString();
        choice.read = true;
    }
    if (choice.fresh.exchange(true)) {
        return;
    }
    choice.devices.clear();

    @autoreleasepool {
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
                choice.devices.append(device);
            }
        }
        const AudioObjectID standard = number(kAudioObjectSystemObject, choice.standard);
        choice.standardName = standard != kAudioObjectUnknown ? text(standard, kAudioObjectPropertyName) : QString();
    }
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
    QMutexLocker locker(&s_Lock);
    Choice& choice = of(way);
    refresh(choice);
    SoundList list {choice.devices, choice.id, choice.standardName};
    if (!choice.id.isEmpty() && find(choice).id.isEmpty()) {
        list.devices.append(SoundDevice {choice.id, choice.name, SoundDevice::Kind::Other, false});
    }
    return list;
}

void MacSound::choose(Way way, const QString& id)
{
    {
        QMutexLocker locker(&s_Lock);
        Choice& choice = of(way);
        refresh(choice);
        if (id == choice.id) {
            return;
        }
        choice.id = id;
        choice.name = find(choice).name;
        QSettings settings;
        settings.setValue(choice.key, choice.id);
        settings.setValue(choice.nameKey, choice.name);
    }
    if (way == Way::Output) {
        s_OutputChanged = true;
        return;
    }
    QMutexLocker locker(&s_WatcherLock);
    if (s_Watcher) {
        s_Watcher(false);
    }
}

SoundDevice MacSound::wanted(Way way)
{
    QMutexLocker locker(&s_Lock);
    Choice& choice = of(way);
    refresh(choice);
    return find(choice);
}

bool MacSound::takeOutputChange()
{
    return s_OutputChanged.exchange(false);
}

void MacSound::watchInput(const std::function<void(bool)>& changed)
{
    {
        QMutexLocker locker(&s_Lock);
        refresh(s_Input);
    }
    QMutexLocker locker(&s_WatcherLock);
    s_Watcher = changed;
}
