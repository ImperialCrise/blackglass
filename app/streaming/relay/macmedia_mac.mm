#include "macmedia.h"
#include "maccamera.h"
#include "macsound.h"
#include "settings/phrases.h"

#include "SDL_compat.h"
#include <SDL_syswm.h>

#include <QDateTime>
#include <QDir>
#include <QFile>

#include <atomic>
#include <sys/xattr.h>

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
    AudioQueueRef mic = nullptr;
    QString micId; // empty: the one of macOS
    BlackglassCamera* camera = nil;
};

static void soundReady(void* events, AudioQueueRef queue, AudioQueueBufferRef buffer, const AudioTimeStamp*, UInt32, const AudioStreamPacketDescription*)
{
    if (buffer->mAudioDataByteSize > 0) {
        ((MacMedia::Events*)events)->sound(QByteArray((const char*)buffer->mAudioData, buffer->mAudioDataByteSize));
    }
    AudioQueueEnqueueBuffer(queue, buffer, 0, nullptr);
}

MacMedia::MacMedia(const Events& events) : d(new Private)
{
    d->events = events;
    d->camera = [[BlackglassCamera alloc] initWithCallback:events.video];
    MacSound::watchInput(events.micChanged);
    MacCamera::watch([camera = d->camera] { [camera follow]; });
}

MacMedia::~MacMedia()
{
    MacSound::watchInput({});
    MacCamera::watch({});
    stopMic();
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

bool MacMedia::startMic()
{
    if (d->mic != nullptr) {
        return true;
    }
    if (access(Device::Mic) != Access::Granted) {
        return false;
    }

    AudioStreamBasicDescription format = {};
    format.mSampleRate = 48000;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
    format.mChannelsPerFrame = 1;
    format.mBitsPerChannel = 16;
    format.mBytesPerFrame = format.mBytesPerPacket = 2;
    format.mFramesPerPacket = 1;

    // With no device imposed, macOS takes the default input. It converts by itself either way.
    OSStatus status = AudioQueueNewInput(&format, soundReady, &d->events, nullptr, nullptr, 0, &d->mic);
    d->micId = MacSound::wanted(MacSound::Way::Input).id;
    if (status == noErr && !d->micId.isEmpty()) {
        CFStringRef id = d->micId.toCFString();
        const OSStatus imposed = AudioQueueSetProperty(d->mic, kAudioQueueProperty_CurrentDevice, &id, sizeof(id));
        CFRelease(id);
        if (imposed != noErr) {
            NSLog(@"Chosen microphone refused: %d", (int)imposed);
        }
    }
    for (int i = 0; status == noErr && i < 6; i++) {
        AudioQueueBufferRef buffer;
        status = AudioQueueAllocateBuffer(d->mic, SOUND_BYTES, &buffer);
        if (status == noErr) {
            status = AudioQueueEnqueueBuffer(d->mic, buffer, 0, nullptr);
        }
    }
    if (status == noErr) {
        status = AudioQueueStart(d->mic, nullptr);
    }
    if (status != noErr) {
        NSLog(@"Microphone unavailable: %d", (int)status);
        stopMic();
        return false;
    }
    return true;
}

void MacMedia::stopMic()
{
    if (d->mic != nullptr) {
        AudioQueueDispose(d->mic, true);
        d->mic = nullptr;
    }
}

bool MacMedia::isMicOutdated(bool standardChanged) const
{
    const QString wanted = MacSound::wanted(MacSound::Way::Input).id;
    return d->mic == nullptr || wanted != d->micId || (standardChanged && wanted.isEmpty());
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
