#include "macmedia.h"
#include "maccamera.h"
#include "macsound.h"
#include "settings/phrases.h"

#include "SDL_compat.h"
#include <SDL_syswm.h>

#include <QDateTime>
#include <QDir>
#include <QFile>

#include <QMutex>

#include <atomic>
#include <sys/xattr.h>
#include <time.h>

#import <AVFoundation/AVFoundation.h>
#import <AudioToolbox/AudioToolbox.h>
#import <Cocoa/Cocoa.h>
#import <CoreAudio/CoreAudio.h>
#import <CoreWLAN/CoreWLAN.h>
#import <UserNotifications/UserNotifications.h>
#import <VideoToolbox/VideoToolbox.h>

static const int CAMERA_WIDTH = 1280, CAMERA_HEIGHT = 720, CAMERA_FPS = 30;
static const UInt32 SOUND_BYTES = 48000 / 100 * 2; // 10 ms

using VideoCallback = std::function<void(const QByteArray&, bool)>;

@interface BlackglassCamera : NSObject <AVCaptureVideoDataOutputSampleBufferDelegate>
- (instancetype)initWithCallback:(VideoCallback)callback;
- (void)start;
- (void)stop;
- (void)stopAndWait;
- (void)follow;
- (void)requestKeyframe;
- (void)encoded:(CMSampleBufferRef)sample;
@end

static void videoEncoded(void* camera, void*, OSStatus status, VTEncodeInfoFlags, CMSampleBufferRef sample)
{
    if (status == noErr && sample != nullptr) {
        [(BlackglassCamera*)camera encoded:sample];
    }
}

@implementation BlackglassCamera {
    VideoCallback _callback;
    dispatch_queue_t _queue;  // turns on and off
    dispatch_queue_t _frames; // receives the frames
    AVCaptureSession* _session;
    VTCompressionSessionRef _encoder;
    std::atomic<bool> _keyframe;
    bool _on;
    QString _id; // the camera that is open
}

- (instancetype)initWithCallback:(VideoCallback)callback {
    if ((self = [super init])) {
        _callback = callback;
        _queue = dispatch_queue_create("blackglass.camera", DISPATCH_QUEUE_SERIAL);
        _frames = dispatch_queue_create("blackglass.camera.images", DISPATCH_QUEUE_SERIAL);
    }
    return self;
}

- (void)dealloc {
    dispatch_release(_queue);
    dispatch_release(_frames);
    [super dealloc];
}

- (void)start {
    dispatch_async(_queue, ^{ @autoreleasepool { _on = true; [self open]; } });
}

// Another camera was chosen, plugged or unplugged
- (void)follow {
    dispatch_async(_queue, ^{ @autoreleasepool {
        AVCaptureDevice* device = _on ? [self wanted] : nil;
        if (device != nil && (_session == nil || QString::fromNSString(device.uniqueID) != _id)) {
            [self close];
            [self open];
        }
    } });
}

- (AVCaptureDevice*)wanted {
    const QString chosen = MacCamera::chosen();
    AVCaptureDevice* device = chosen.isEmpty() ? nil : [AVCaptureDevice deviceWithUniqueID:chosen.toNSString()];
    if (device == nil || !device.connected) {
        device = [AVCaptureDevice systemPreferredCamera];
    }
    return device != nil ? device : [AVCaptureDevice defaultDeviceWithMediaType:AVMediaTypeVideo];
}

- (void)stop {
    dispatch_async(_queue, ^{ @autoreleasepool { _on = false; [self close]; } });
}

- (void)stopAndWait {
    dispatch_sync(_queue, ^{ @autoreleasepool { _on = false; [self close]; } });
}

- (void)requestKeyframe {
    _keyframe = true;
}

- (void)open {
    if (_session != nil) {
        return;
    }
    AVCaptureDevice* device = [self wanted];
    NSError* error = nil;
    AVCaptureDeviceInput* input = device != nil ? [AVCaptureDeviceInput deviceInputWithDevice:device error:&error] : nil;
    if (input == nil) {
        NSLog(@"Camera unavailable: %@", error);
        return;
    }

    VTCompressionSessionRef encoder = nullptr;
    if (VTCompressionSessionCreate(nullptr, CAMERA_WIDTH, CAMERA_HEIGHT, kCMVideoCodecType_H264, nullptr, nullptr, nullptr,
                                   videoEncoded, self, &encoder) != noErr) {
        NSLog(@"Camera encoder unavailable");
        return;
    }
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_RealTime, kCFBooleanTrue);
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse);
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_ProfileLevel, kVTProfileLevel_H264_Main_AutoLevel);
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_AverageBitRate, (CFNumberRef)@(5000000));
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_ExpectedFrameRate, (CFNumberRef)@(CAMERA_FPS));
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_MaxKeyFrameInterval, (CFNumberRef)@(CAMERA_FPS * 3));

    AVCaptureSession* session = [[AVCaptureSession alloc] init];
    AVCaptureVideoDataOutput* output = [[[AVCaptureVideoDataOutput alloc] init] autorelease];
    output.alwaysDiscardsLateVideoFrames = YES;
    output.videoSettings = @{
        (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange),
        (id)kCVPixelBufferWidthKey: @(CAMERA_WIDTH),
        (id)kCVPixelBufferHeightKey: @(CAMERA_HEIGHT),
    };
    [output setSampleBufferDelegate:self queue:_frames];

    [session beginConfiguration];
    if ([session canSetSessionPreset:AVCaptureSessionPreset1280x720]) {
        session.sessionPreset = AVCaptureSessionPreset1280x720;
    }
    BOOL usable = [session canAddInput:input] && [session canAddOutput:output];
    if (usable) {
        [session addInput:input];
        [session addOutput:output];
    }
    [session commitConfiguration];
    if (!usable) {
        NSLog(@"Camera denied by macOS");
        VTCompressionSessionInvalidate(encoder);
        CFRelease(encoder);
        [session release];
        return;
    }

    _encoder = encoder;
    _session = session;
    _id = QString::fromNSString(device.uniqueID);
    _keyframe = true;
    [session startRunning];
}

- (void)close {
    if (_session == nil) {
        return;
    }
    [_session stopRunning];
    [_session release];
    _session = nil;
    dispatch_sync(_frames, ^{
        VTCompressionSessionInvalidate(_encoder);
        CFRelease(_encoder);
        _encoder = nullptr;
    });
}

- (void)captureOutput:(AVCaptureOutput*)output didOutputSampleBuffer:(CMSampleBufferRef)sample fromConnection:(AVCaptureConnection*)connection {
    CVImageBufferRef image = CMSampleBufferGetImageBuffer(sample);
    if (_encoder == nullptr || image == nullptr) {
        return;
    }
    NSDictionary* options = _keyframe.exchange(false) ? @{(id)kVTEncodeFrameOptionKey_ForceKeyFrame: @YES} : nil;
    VTCompressionSessionEncodeFrame(_encoder, image, CMSampleBufferGetPresentationTimeStamp(sample), kCMTimeInvalid,
                                    (CFDictionaryRef)options, nullptr, nullptr);
}

// Converts from Apple's format (size before each block) to the standard format (marker before each block)
- (void)encoded:(CMSampleBufferRef)sample {
    static const char MARKER[] = {0, 0, 0, 1};
    CFArrayRef attachments = CMSampleBufferGetSampleAttachmentsArray(sample, false);
    bool keyframe = true;
    if (attachments != nullptr && CFArrayGetCount(attachments) > 0) {
        CFDictionaryRef first = (CFDictionaryRef)CFArrayGetValueAtIndex(attachments, 0);
        keyframe = !CFDictionaryContainsKey(first, kCMSampleAttachmentKey_NotSync) ||
                   CFDictionaryGetValue(first, kCMSampleAttachmentKey_NotSync) == kCFBooleanFalse;
    }

    QByteArray result;
    if (keyframe) {
        CMFormatDescriptionRef format = CMSampleBufferGetFormatDescription(sample);
        size_t count = 0;
        CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, 0, nullptr, nullptr, &count, nullptr);
        for (size_t i = 0; i < count; i++) {
            const uint8_t* set = nullptr;
            size_t size = 0;
            if (CMVideoFormatDescriptionGetH264ParameterSetAtIndex(format, i, &set, &size, nullptr, nullptr) == noErr) {
                result.append(MARKER, sizeof(MARKER)).append((const char*)set, size);
            }
        }
    }

    CMBlockBufferRef block = CMSampleBufferGetDataBuffer(sample);
    size_t length = block != nullptr ? CMBlockBufferGetDataLength(block) : 0;
    QByteArray data(length, Qt::Uninitialized);
    if (length == 0 || CMBlockBufferCopyDataBytes(block, 0, length, data.data()) != noErr) {
        return;
    }
    for (size_t at = 0; at + 4 <= length;) {
        uint32_t size;
        memcpy(&size, data.constData() + at, 4);
        size = CFSwapInt32BigToHost(size);
        at += 4;
        if (size > length - at) {
            return;
        }
        result.append(MARKER, sizeof(MARKER)).append(data.constData() + at, size);
        at += size;
    }
    _callback(result, keyframe);
}

@end

struct MacMedia::Private {
    Events events;
    BlackglassCamera* camera = nil;
};

MacMedia::MacMedia(const Events& events) : d(new Private)
{
    d->events = events;
    d->camera = [[BlackglassCamera alloc] initWithCallback:events.video];
    MacCamera::watch([camera = d->camera] { [camera follow]; });
}

MacMedia::~MacMedia()
{
    MacCamera::watch({});
    [d->camera stopAndWait];
    [d->camera release];
    delete d;
}

bool MacMedia::isSupported()
{
    return true;
}

static AVMediaType mediaType(MacMedia::Device device)
{
    return device == MacMedia::Device::Mic ? AVMediaTypeAudio : AVMediaTypeVideo;
}

MacMedia::Access MacMedia::access(Device device)
{
    switch ([AVCaptureDevice authorizationStatusForMediaType:mediaType(device)]) {
    case AVAuthorizationStatusAuthorized: return Access::Granted;
    case AVAuthorizationStatusNotDetermined: return Access::Unknown;
    default: return Access::Denied;
    }
}

void MacMedia::requestAccess(Device device, std::function<void(bool)> answered)
{
    [AVCaptureDevice requestAccessForMediaType:mediaType(device) completionHandler:^(BOOL granted) { answered(granted); }];
}

struct MacMic::Private {
    QMutex lock; // of sound, which may be cut from another thread
    std::function<void(const QByteArray&)> sound;
    std::atomic<qint64> heardAt {0};
    AudioQueueRef queue = nullptr;
    QString id; // empty: the one of macOS
    bool refused = false;
};

static qint64 now()
{
    return clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / NSEC_PER_MSEC;
}

MacMic::MacMic(std::function<void(const QByteArray&)> sound) : d(new Private)
{
    d->sound = std::move(sound);
}

MacMic::~MacMic()
{
    stop();
    delete d;
}

void MacMic::silence()
{
    QMutexLocker locker(&d->lock);
    d->sound = nullptr;
}

bool MacMic::start()
{
    if (d->queue != nullptr) {
        return true;
    }
    if (MacMedia::access(MacMedia::Device::Mic) != MacMedia::Access::Granted) {
        return false;
    }
    if (open(MacSound::wanted(MacSound::Way::Input).id)) {
        return true;
    }
    // Better the mic of macOS than none
    return d->refused && open(QString());
}

// Empty: the one of macOS, which converts by itself either way
bool MacMic::open(const QString& id)
{
    AudioStreamBasicDescription format = {};
    format.mSampleRate = 48000;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
    format.mChannelsPerFrame = 1;
    format.mBitsPerChannel = 16;
    format.mBytesPerFrame = format.mBytesPerPacket = 2;
    format.mFramesPerPacket = 1;

    static const AudioQueueInputCallback ready = [](void* mic, AudioQueueRef queue, AudioQueueBufferRef buffer, const AudioTimeStamp*, UInt32, const AudioStreamPacketDescription*) {
        Private* d = (Private*)mic;
        if (buffer->mAudioDataByteSize > 0) {
            d->heardAt = now();
            QMutexLocker locker(&d->lock);
            if (d->sound) {
                d->sound(QByteArray((const char*)buffer->mAudioData, buffer->mAudioDataByteSize));
            }
        }
        AudioQueueEnqueueBuffer(queue, buffer, 0, nullptr);
    };

    const qint64 before = now();
    d->heardAt = before;
    d->id.clear();
    d->refused = false;
    OSStatus status = AudioQueueNewInput(&format, ready, d, nullptr, nullptr, 0, &d->queue);
    if (status == noErr && !id.isEmpty()) {
        CFStringRef device = id.toCFString();
        status = AudioQueueSetProperty(d->queue, kAudioQueueProperty_CurrentDevice, &device, sizeof(device));
        CFRelease(device);
        d->id = id;
    }
    for (int i = 0; status == noErr && i < 6; i++) {
        AudioQueueBufferRef buffer;
        status = AudioQueueAllocateBuffer(d->queue, SOUND_BYTES, &buffer);
        if (status == noErr) {
            status = AudioQueueEnqueueBuffer(d->queue, buffer, 0, nullptr);
        }
    }
    if (status == noErr) {
        status = AudioQueueStart(d->queue, nullptr);
    }
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Mic: %s (%d) in %d ms, %s", status == noErr ? "on" : "unavailable", (int)status, int(now() - before),
                d->id.isEmpty() ? "the one of macOS" : "the chosen one");
    if (status != noErr) {
        stop();
        if (!id.isEmpty()) {
            d->id.clear();
            d->refused = true;
            MacSound::refuse(MacSound::Way::Input);
        }
        return false;
    }
    return true;
}

void MacMic::stop()
{
    if (d->queue != nullptr) {
        const qint64 before = now();
        AudioQueueDispose(d->queue, true);
        d->queue = nullptr;
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Mic: off in %d ms", int(now() - before));
    }
}

bool MacMic::isOutdated(bool standardChanged) const
{
    const QString wanted = MacSound::wanted(MacSound::Way::Input).id;
    return d->queue == nullptr || wanted != d->id || (standardChanged && wanted.isEmpty());
}

int MacMic::quietFor() const
{
    return int(now() - d->heardAt);
}

void MacMedia::startCamera()
{
    if (access(Device::Camera) == Access::Granted) {
        [d->camera start];
    }
}

void MacMedia::stopCamera()
{
    [d->camera stop];
}

void MacMedia::requestKeyframe()
{
    [d->camera requestKeyframe];
}

qint64 MacMedia::clipboardNumber()
{
    @autoreleasepool {
        return NSPasteboard.generalPasteboard.changeCount;
    }
}

MacMedia::Copied MacMedia::readClipboard()
{
    @autoreleasepool {
        NSPasteboard* board = NSPasteboard.generalPasteboard;
        // Markers set by password managers (nspasteboard.org)
        NSArray* hidden = @[@"org.nspasteboard.ConcealedType", @"org.nspasteboard.TransientType", NSPasteboardTypeFileURL];
        Copied copied;
        if ([board availableTypeFromArray:hidden] != nil) {
            return copied;
        }
        if (NSString* text = [board stringForType:NSPasteboardTypeString]) {
            copied.text = QString::fromNSString(text).toUtf8();
        }
        else if (NSString* type = [board availableTypeFromArray:@[NSPasteboardTypePNG, NSPasteboardTypeTIFF]]) {
            copied.picture = QByteArray::fromNSData([board dataForType:type]);
        }
        return copied;
    }
}

qint64 MacMedia::writeClipboard(const Copied& copied)
{
    @autoreleasepool {
        NSPasteboard* board = NSPasteboard.generalPasteboard;
        [board clearContents];
        if (!copied.picture.isEmpty()) {
            [board setData:copied.picture.toNSData() forType:NSPasteboardTypePNG];
        }
        else {
            [board setString:QString::fromUtf8(copied.text).toNSString() forType:NSPasteboardTypeString];
        }
        return board.changeCount;
    }
}

QByteArray MacMedia::toPng(const QByteArray& picture)
{
    if (picture.startsWith("\x89PNG\r\n\x1a\n")) {
        return picture;
    }
    @autoreleasepool {
        NSBitmapImageRep* image = [NSBitmapImageRep imageRepWithData:picture.toNSData()];
        return image == nil ? QByteArray()
                            : QByteArray::fromNSData([image representationUsingType:NSBitmapImageFileTypePNG properties:@{}]);
    }
}

QString MacMedia::screenshotFolder()
{
    CFPropertyListRef chosen = CFPreferencesCopyAppValue(CFSTR("location"), CFSTR("com.apple.screencapture"));
    QString folder;
    if (chosen != nullptr) {
        if (CFGetTypeID(chosen) == CFStringGetTypeID()) {
            folder = QString::fromNSString([(NSString*)chosen stringByExpandingTildeInPath]);
        }
        CFRelease(chosen);
    }
    return folder.isEmpty() || !QDir(folder).exists() ? QDir::homePath() + "/Desktop" : folder;
}

bool MacMedia::isScreenshot(const QString& path)
{
    return getxattr(QFile::encodeName(path).constData(), "com.apple.metadata:kMDItemIsScreenCapture", nullptr, 0, 0, 0) > 0;
}

void MacMedia::chooseFiles(SDL_Window* window, std::function<void(const QStringList&)> chosen)
{
    SDL_SysWMinfo info;
    SDL_VERSION(&info.version);
    if (!SDL_GetWindowWMInfo(window, &info)) {
        chosen({});
        return;
    }
    NSOpenPanel* panel = [NSOpenPanel openPanel];
    panel.allowsMultipleSelection = YES;
    panel.canChooseDirectories = NO;
    panel.prompt = phrase("Send").toNSString();
    panel.message = phrase("Files arrive in a folder on the PC desktop.").toNSString();
    // Attached to the window: it goes in front of the picture, even in full screen
    [panel beginSheetModalForWindow:info.info.cocoa.window completionHandler:^(NSModalResponse response) {
        QStringList paths;
        if (response == NSModalResponseOK) {
            for (NSURL* url in panel.URLs) {
                paths.append(QString::fromNSString(url.path));
            }
        }
        chosen(paths);
    }];
}

int MacMedia::wifiSignal(const QString& interface, bool vpn, bool* slow)
{ @autoreleasepool {
    *slow = false;
    CWInterface* wifi = CWWiFiClient.sharedWiFiClient.interface;
    if (wifi == nil || !wifi.powerOn || (!vpn && QString::fromNSString(wifi.interfaceName) != interface)) {
        return 0;
    }
    *slow = wifi.wlanChannel.channelBand == kCWChannelBand2GHz;
    return int(wifi.rssiValue);
}}

void MacMedia::markDownloaded(const QString& path)
{
    const QByteArray value = QString("0083;%1;Blackglass;").arg(QDateTime::currentSecsSinceEpoch(), 8, 16, QChar('0')).toUtf8();
    setxattr(path.toUtf8().constData(), "com.apple.quarantine", value.constData(), value.size(), 0, 0);
}

void MacMedia::showInFinder(const QString& path)
{ @autoreleasepool {
    [NSWorkspace.sharedWorkspace activateFileViewerSelectingURLs:@[[NSURL fileURLWithPath:path.toNSString()]]];
}}

void MacMedia::openSettings(SettingsPane pane)
{ @autoreleasepool {
    NSString* name = pane == SettingsPane::Battery ? @"com.apple.Battery-Settings.extension"
                   : pane == SettingsPane::AirDrop ? @"com.apple.AirDrop-Handoff-Settings.extension"
                                                   : @"com.apple.Trackpad-Settings.extension";
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:[@"x-apple.systempreferences:" stringByAppendingString:name]]];
}}

void MacMedia::notify(const QString& title, const QString& text)
{ @autoreleasepool {
    if (NSBundle.mainBundle.bundleIdentifier == nil) {
        return; // macOS only accepts notifications from an application
    }
    UNMutableNotificationContent* content = [[[UNMutableNotificationContent alloc] init] autorelease];
    content.title = title.toNSString();
    content.body = text.toNSString();
    UNUserNotificationCenter* center = UNUserNotificationCenter.currentNotificationCenter;
    [center requestAuthorizationWithOptions:UNAuthorizationOptionAlert completionHandler:^(BOOL granted, NSError*) {
        if (granted) {
            [center addNotificationRequest:[UNNotificationRequest requestWithIdentifier:NSUUID.UUID.UUIDString content:content trigger:nil] withCompletionHandler:nil];
        }
    }];
}}
