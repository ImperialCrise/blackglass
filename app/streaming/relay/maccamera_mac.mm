#include "maccamera.h"

#include <QMutex>
#include <QSettings>

#import <AVFoundation/AVFoundation.h>

static const char SETTING[] = "relay/cameraDevice", NAME_SETTING[] = "relay/cameraDeviceName";
static const CFTimeInterval LOOK_AGAIN_S = 3;

namespace {

QMutex s_Lock;
bool s_Read = false, s_Looking = false, s_Stale = true;
CFTimeInterval s_Looked = 0;
QString s_Id, s_Name, s_StandardId;
SoundList s_List;
QMutex s_WatcherLock;
std::function<void()> s_Watcher;

void tellWatcher()
{
    QMutexLocker locker(&s_WatcherLock);
    if (s_Watcher) {
        s_Watcher();
    }
}

void readChoice()
{
    if (!s_Read) {
        QSettings settings;
        s_Id = settings.value(SETTING).toString();
        s_Name = settings.value(NAME_SETTING).toString();
        s_Read = true;
    }
}

SoundDevice::Kind kindOf(AVCaptureDevice* device)
{
    if (device.isContinuityCamera) {
        return SoundDevice::Kind::Phone;
    }
    return [device.deviceType isEqualToString:AVCaptureDeviceTypeBuiltInWideAngleCamera] ? SoundDevice::Kind::BuiltIn : SoundDevice::Kind::Other;
}

void lookLater();

// Waking the cameras of the Mac up can take a while: never on the thread of the picture
void look()
{ @autoreleasepool {
    NSMutableArray<AVCaptureDeviceType>* types = [NSMutableArray arrayWithObject:AVCaptureDeviceTypeBuiltInWideAngleCamera];
    if (@available(macOS 14.0, *)) {
        [types addObject:AVCaptureDeviceTypeExternal];
        [types addObject:AVCaptureDeviceTypeContinuityCamera];
    }
    else {
        [types addObject:AVCaptureDeviceTypeExternalUnknown];
    }
    AVCaptureDeviceDiscoverySession* found = [AVCaptureDeviceDiscoverySession discoverySessionWithDeviceTypes:types mediaType:AVMediaTypeVideo
                                                                                                    position:AVCaptureDevicePositionUnspecified];
    QVector<SoundDevice> devices;
    for (AVCaptureDevice* device in found.devices) {
        if (!device.isSuspended) { // a closed lid
            devices.append({QString::fromNSString(device.uniqueID), QString::fromNSString(device.localizedName).trimmed(), kindOf(device)});
        }
    }
    AVCaptureDevice* standard = [AVCaptureDevice systemPreferredCamera];
    const QString standardId = standard != nil ? QString::fromNSString(standard.uniqueID) : QString();

    bool changed;
    {
        QMutexLocker locker(&s_Lock);
        changed = devices != s_List.devices || standardId != s_StandardId;
        s_List.devices = devices;
        s_List.standard = standard != nil ? QString::fromNSString(standard.localizedName).trimmed() : QString();
        s_StandardId = standardId;
        s_Looking = false;
        s_Looked = CACurrentMediaTime();
        if (s_Stale) {
            lookLater(); // one came or went in the meantime
        }
    }
    if (changed) {
        tellWatcher();
    }
}}

// s_Lock is held
void lookLater()
{
    static const bool listening = [] {
        for (NSNotificationName name in @[AVCaptureDeviceWasConnectedNotification, AVCaptureDeviceWasDisconnectedNotification]) {
            [[NSNotificationCenter defaultCenter] addObserverForName:name object:nil queue:nil usingBlock:^(NSNotification*) {
                QMutexLocker locker(&s_Lock);
                s_Stale = true;
                lookLater();
            }];
        }
        return true;
    }();
    Q_UNUSED(listening);
    if (s_Looking || (!s_Stale && CACurrentMediaTime() - s_Looked < LOOK_AGAIN_S)) {
        return;
    }
    s_Looking = true;
    s_Stale = false;
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ look(); });
}

}

SoundList MacCamera::list()
{
    QMutexLocker locker(&s_Lock);
    readChoice();
    lookLater();
    SoundList list = s_List;
    list.chosen = s_Id;
    bool plugged = s_Id.isEmpty();
    for (const SoundDevice& device : s_List.devices) {
        plugged = plugged || device.id == s_Id;
    }
    if (!plugged) {
        list.devices.append(SoundDevice {s_Id, s_Name, SoundDevice::Kind::Other, false});
    }
    return list;
}

void MacCamera::choose(const QString& id)
{
    {
        QMutexLocker locker(&s_Lock);
        readChoice();
        if (id == s_Id) {
            return;
        }
        s_Id = id;
        s_Name.clear();
        for (const SoundDevice& device : s_List.devices) {
            if (device.id == id) {
                s_Name = device.name;
            }
        }
        QSettings settings;
        settings.setValue(SETTING, s_Id);
        settings.setValue(NAME_SETTING, s_Name);
    }
    tellWatcher();
}

QString MacCamera::chosen()
{
    QMutexLocker locker(&s_Lock);
    readChoice();
    return s_Id;
}

void MacCamera::watch(const std::function<void()>& changed)
{
    {
        QMutexLocker locker(&s_Lock);
        readChoice();
        lookLater();
    }
    QMutexLocker locker(&s_WatcherLock);
    s_Watcher = changed;
}
