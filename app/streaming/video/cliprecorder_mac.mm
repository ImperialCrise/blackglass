#include "cliprecorder.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QStandardPaths>

#include <algorithm>
#include <atomic>
#include <deque>
#include <vector>

#import <AVFoundation/AVFoundation.h>
#import <QuartzCore/QuartzCore.h>
#import <VideoToolbox/VideoToolbox.h>

static const int LARGEST_WIDTH = 2560;
static const int FPS = 60;
static const int SOUND_RATE = 48000;
static const int MOST_WAITING = 4; // pictures held at once: the decoder needs them back
static const double KEEP_AFTER_GAME = 60;
static const double SHORTEST = 2;
static const double LONGEST_WAIT = 10; // the writer no longer takes anything

namespace {

struct Sound
{
    double time;
    std::vector<int16_t> samples; // stereo
};

bool isKeyframe(CMSampleBufferRef sample)
{
    CFArrayRef all = CMSampleBufferGetSampleAttachmentsArray(sample, false);
    if (all == nullptr || CFArrayGetCount(all) == 0) {
        return true;
    }
    CFBooleanRef depends = nullptr;
    return !CFDictionaryGetValueIfPresent((CFDictionaryRef)CFArrayGetValueAtIndex(all, 0), kCMSampleAttachmentKey_NotSync, (const void**)&depends) ||
           !CFBooleanGetValue(depends);
}

double timeOf(CMSampleBufferRef sample)
{
    return CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(sample));
}

int16_t toSample(float value)
{
    return int16_t(std::clamp(value, -1.0f, 1.0f) * 32767);
}

}

struct ClipRecorder::Private
{
    dispatch_queue_t queue = dispatch_queue_create("blackglass.clip", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    dispatch_group_t writing = dispatch_group_create();

    // Only in the queue
    VTCompressionSessionRef encoder = nullptr;
    int width = 0, height = 0;
    std::deque<CMSampleBufferRef> pictures;
    std::deque<Sound> sounds;

    std::atomic<int> waiting {0};
    std::atomic<double> kept {0};

    // Only in their own thread
    double lastPicture = 0, credit = 0;
    double soundTime = 0;

    // Only in the main thread
    double stoppedAt = 0;

    void encode(CVPixelBufferRef picture, double time);
    bool prepareEncoder(int pictureWidth, int pictureHeight);
    void closeEncoder();
    void keep(CMSampleBufferRef sample);
    void forget();
};

static QMutex s_Lock;
static ClipRecorder* s_Running = nullptr;

static void pictureEncoded(void* recorder, void*, OSStatus status, VTEncodeInfoFlags, CMSampleBufferRef sample)
{
    auto d = (ClipRecorder::Private*)recorder;
    d->waiting--;
    if (status == noErr && sample != nullptr) {
        CFRetain(sample);
        dispatch_async(d->queue, ^{ d->keep(sample); });
    }
}

bool ClipRecorder::Private::prepareEncoder(int pictureWidth, int pictureHeight)
{
    const double scale = std::min(1.0, double(LARGEST_WIDTH) / pictureWidth);
    const int wantedWidth = int(pictureWidth * scale) / 2 * 2, wantedHeight = int(pictureHeight * scale) / 2 * 2;
    if (encoder != nullptr && wantedWidth == width && wantedHeight == height) {
        return true;
    }
    closeEncoder();
    // A film has a single size
    for (CMSampleBufferRef sample : pictures) {
        CFRelease(sample);
    }
    pictures.clear();
    width = wantedWidth;
    height = wantedHeight;
    // H.264: plays everywhere, right after being sent to someone
    if (VTCompressionSessionCreate(nullptr, width, height, kCMVideoCodecType_H264, nullptr, nullptr, nullptr, pictureEncoded, this, &encoder) != noErr) {
        encoder = nullptr;
        return false;
    }
    const int bitrate = std::clamp(int(double(width) * height * FPS * 0.11), 8000000, 30000000);
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_RealTime, kCFBooleanTrue);
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_AllowFrameReordering, kCFBooleanFalse);
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_ProfileLevel, kVTProfileLevel_H264_High_AutoLevel);
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_AverageBitRate, (CFNumberRef)@(bitrate));
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_ExpectedFrameRate, (CFNumberRef)@(FPS));
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_MaxKeyFrameIntervalDuration, (CFNumberRef)@1);
    // Same colors whatever the PC sends, HDR included
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_ColorPrimaries, kCVImageBufferColorPrimaries_ITU_R_709_2);
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_TransferFunction, kCVImageBufferTransferFunction_ITU_R_709_2);
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_YCbCrMatrix, kCVImageBufferYCbCrMatrix_ITU_R_709_2);
    VTSessionSetProperty(encoder, kVTCompressionPropertyKey_PixelTransferProperties, (CFDictionaryRef)@{
        (id)kVTPixelTransferPropertyKey_DestinationColorPrimaries: (id)kCVImageBufferColorPrimaries_ITU_R_709_2,
        (id)kVTPixelTransferPropertyKey_DestinationTransferFunction: (id)kCVImageBufferTransferFunction_ITU_R_709_2,
        (id)kVTPixelTransferPropertyKey_DestinationYCbCrMatrix: (id)kCVImageBufferYCbCrMatrix_ITU_R_709_2,
    });
    return true;
}

void ClipRecorder::Private::closeEncoder()
{
    if (encoder != nullptr) {
        VTCompressionSessionCompleteFrames(encoder, kCMTimeInvalid);
        VTCompressionSessionInvalidate(encoder);
        CFRelease(encoder);
        encoder = nullptr;
    }
}

void ClipRecorder::Private::encode(CVPixelBufferRef picture, double time)
{
    if (!prepareEncoder((int)CVPixelBufferGetWidth(picture), (int)CVPixelBufferGetHeight(picture)) ||
            VTCompressionSessionEncodeFrame(encoder, picture, CMTimeMakeWithSeconds(time, 90000), kCMTimeInvalid, nullptr, nullptr, nullptr) != noErr) {
        waiting--;
    }
}

void ClipRecorder::Private::keep(CMSampleBufferRef sample)
{
    const double now = timeOf(sample);
    if (!pictures.empty() && now - timeOf(pictures.back()) > SHORTEST) {
        forget(); // back in a game after a while on the desktop
    }
    if (pictures.empty() && !isKeyframe(sample)) {
        CFRelease(sample);
        return;
    }
    pictures.push_back(sample);

    // The film has to start with a complete picture
    for (;;) {
        size_t next = 1;
        while (next < pictures.size() && !isKeyframe(pictures[next])) {
            next++;
        }
        if (next >= pictures.size() || now - timeOf(pictures[next]) < SECONDS) {
            break;
        }
        for (; next > 0; next--) {
            CFRelease(pictures.front());
            pictures.pop_front();
        }
    }
    while (!sounds.empty() && sounds.front().time < timeOf(pictures.front()) - 1) {
        sounds.pop_front();
    }
    kept = now - timeOf(pictures.front());
}

void ClipRecorder::Private::forget()
{
    for (CMSampleBufferRef sample : pictures) {
        CFRelease(sample);
    }
    pictures.clear();
    sounds.clear();
    kept = 0;
}

ClipRecorder::ClipRecorder()
    : d(new Private)
{
}

ClipRecorder::~ClipRecorder()
{
    {
        QMutexLocker locker(&s_Lock);
        s_Running = s_Running == this ? nullptr : s_Running;
    }
    dispatch_sync(d->queue, ^{ d->closeEncoder(); });
    dispatch_sync(d->queue, ^{ d->forget(); }); // the encoder gave its last pictures in between
    dispatch_group_wait(d->writing, DISPATCH_TIME_FOREVER);
    dispatch_release(d->writing);
    dispatch_release(d->queue);
    delete d;
}

void ClipRecorder::setRunning(bool running)
{
    const double now = CACurrentMediaTime();
    {
        QMutexLocker locker(&s_Lock);
        if (running == (s_Running == this)) {
            if (running || d->stoppedAt == 0 || now - d->stoppedAt < KEEP_AFTER_GAME) {
                return;
            }
            d->stoppedAt = 0;
        }
        else {
            s_Running = running ? this : nullptr;
            d->stoppedAt = running ? 0 : now;
            if (running) {
                return;
            }
            dispatch_async(d->queue, ^{ d->closeEncoder(); });
            return;
        }
    }
    dispatch_async(d->queue, ^{ d->forget(); });
}

bool ClipRecorder::hasClip() const
{
    return d->kept >= SHORTEST;
}

void ClipRecorder::addPicture(void* pixelBuffer)
{
    QMutexLocker locker(&s_Lock);
    if (s_Running == nullptr) {
        return;
    }
    Private* d = s_Running->d;
    const double now = CACurrentMediaTime();
    // At most 60 per second, without losing any when they come irregularly
    d->credit = std::min(d->credit + (now - d->lastPicture) * (FPS + 2), 3.0);
    d->lastPicture = now;
    if (d->credit < 1 || d->waiting >= MOST_WAITING) {
        return;
    }
    d->credit--;
    d->waiting++;
    CVPixelBufferRef picture = CVPixelBufferRetain((CVPixelBufferRef)pixelBuffer);
    dispatch_async(d->queue, ^{
        d->encode(picture, now);
        CVPixelBufferRelease(picture);
    });
}

void ClipRecorder::addSound(const void* samples, int frames, int channels, bool floats)
{
    QMutexLocker locker(&s_Lock);
    if (s_Running == nullptr || frames <= 0 || channels < 1) {
        return;
    }
    Private* d = s_Running->d;
    const auto at = [&](int frame, int channel) {
        const int i = frame * channels + channel;
        return floats ? ((const float*)samples)[i] : ((const int16_t*)samples)[i] / 32768.0f;
    };
    __block Sound sound;
    sound.samples.resize(size_t(frames) * 2);
    for (int i = 0; i < frames; i++) {
        // Left, right, center, bass, then the ones behind
        float left = at(i, 0), right = at(i, channels > 1 ? 1 : 0);
        if (channels >= 6) {
            left += 0.7f * (at(i, 2) + at(i, 4));
            right += 0.7f * (at(i, 2) + at(i, 5));
        }
        sound.samples[i * 2] = toSample(left);
        sound.samples[i * 2 + 1] = toSample(right);
    }
    // Packets come in bursts: count the samples, and only trust the clock after a real gap
    const double now = CACurrentMediaTime();
    if (std::abs(now - d->soundTime) > 0.12) {
        d->soundTime = now;
    }
    sound.time = d->soundTime;
    d->soundTime += double(frames) / SOUND_RATE;
    dispatch_async(d->queue, ^{ d->sounds.push_back(std::move(sound)); });
}

static CMSampleBufferRef makeSound(const Sound& sound, CMAudioFormatDescriptionRef format)
{
    const size_t bytes = sound.samples.size() * sizeof(int16_t);
    CMBlockBufferRef block = nullptr;
    CMSampleBufferRef sample = nullptr;
    if (CMBlockBufferCreateWithMemoryBlock(nullptr, nullptr, bytes, nullptr, nullptr, 0, bytes, kCMBlockBufferAssureMemoryNowFlag, &block) == noErr) {
        CMBlockBufferReplaceDataBytes(sound.samples.data(), block, 0, bytes);
        CMAudioSampleBufferCreateReadyWithPacketDescriptions(nullptr, block, format, sound.samples.size() / 2,
                                                             CMTimeMakeWithSeconds(sound.time, SOUND_RATE), nullptr, &sample);
        CFRelease(block);
    }
    return sample;
}

static QImage pictureOf(const QString& path)
{
    AVAssetImageGenerator* generator = [AVAssetImageGenerator assetImageGeneratorWithAsset:[AVURLAsset assetWithURL:[NSURL fileURLWithPath:path.toNSString()]]];
    generator.maximumSize = CGSizeMake(320, 320);
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    CGImageRef image = [generator copyCGImageAtTime:CMTimeMakeWithSeconds(1, 600) actualTime:nullptr error:nil];
#pragma clang diagnostic pop
    if (image == nullptr) {
        return {};
    }
    QImage result((int)CGImageGetWidth(image), (int)CGImageGetHeight(image), QImage::Format_ARGB32_Premultiplied);
    CGColorSpaceRef colors = CGColorSpaceCreateDeviceRGB();
    CGContextRef context = CGBitmapContextCreate(result.bits(), result.width(), result.height(), 8, result.bytesPerLine(), colors,
                                                 uint32_t(kCGImageAlphaPremultipliedFirst) | uint32_t(kCGBitmapByteOrder32Host));
    CGContextDrawImage(context, CGRectMake(0, 0, result.width(), result.height()), image);
    CGContextRelease(context);
    CGColorSpaceRelease(colors);
    CGImageRelease(image);
    return result;
}

static QString writeFilm(const std::deque<CMSampleBufferRef>& pictures, const std::deque<Sound>& sounds)
{
    const QDir folder(QStandardPaths::writableLocation(QStandardPaths::MoviesLocation) + "/Blackglass");
    if (pictures.empty() || !folder.mkpath(".")) {
        return {};
    }
    const QString base = "Blackglass " + QDateTime::currentDateTime().toString("yyyy-MM-dd HH.mm.ss");
    QString path = folder.filePath(base + ".mp4");
    for (int i = 2; QFile::exists(path); i++) {
        path = folder.filePath(QString("%1 %2.mp4").arg(base).arg(i));
    }

    AVAssetWriter* writer = [AVAssetWriter assetWriterWithURL:[NSURL fileURLWithPath:path.toNSString()] fileType:AVFileTypeMPEG4 error:nil];
    writer.shouldOptimizeForNetworkUse = YES;
    AVAssetWriterInput* film = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeVideo outputSettings:nil
                                                                sourceFormatHint:CMSampleBufferGetFormatDescription(pictures.front())];
    AVAssetWriterInput* voice = [AVAssetWriterInput assetWriterInputWithMediaType:AVMediaTypeAudio outputSettings:@{
        AVFormatIDKey: @(kAudioFormatMPEG4AAC), AVSampleRateKey: @(SOUND_RATE), AVNumberOfChannelsKey: @2, AVEncoderBitRateKey: @192000,
    }];
    if (writer == nil || ![writer canAddInput:film]) {
        return {};
    }
    [writer addInput:film];
    const double start = timeOf(pictures.front()), end = timeOf(pictures.back());
    auto sound = sounds.begin();
    while (sound != sounds.end() && sound->time < start) {
        ++sound;
    }
    const bool heard = sound != sounds.end() && [writer canAddInput:voice];
    if (heard) {
        [writer addInput:voice];
    }

    AudioStreamBasicDescription pcm = {};
    pcm.mSampleRate = SOUND_RATE;
    pcm.mFormatID = kAudioFormatLinearPCM;
    pcm.mFormatFlags = kAudioFormatFlagIsSignedInteger | kAudioFormatFlagIsPacked;
    pcm.mBitsPerChannel = 16;
    pcm.mChannelsPerFrame = 2;
    pcm.mFramesPerPacket = 1;
    pcm.mBytesPerFrame = pcm.mBytesPerPacket = 4;
    CMAudioFormatDescriptionRef format = nullptr;
    CMAudioFormatDescriptionCreate(nullptr, &pcm, 0, nullptr, 0, nullptr, nullptr, &format);

    bool good = [writer startWriting];
    if (good) {
        [writer startSessionAtSourceTime:CMSampleBufferGetPresentationTimeStamp(pictures.front())];
    }
    // Each track gets what it asks for, when it asks: the writer decides how to mix them.
    // Giving them in a fixed order can leave it waiting for the other one forever.
    size_t shown = 0;
    bool filmDone = false, voiceDone = !heard;
    double said = start, lastMove = CACurrentMediaTime(); // said: until when there is sound
    while (good && !(filmDone && voiceDone)) {
        bool moved = false;
        while (good && !filmDone && film.readyForMoreMediaData) {
            good = [film appendSampleBuffer:pictures[shown]];
            moved = true;
            if (++shown == pictures.size()) {
                [film markAsFinished];
                filmDone = true;
            }
        }
        while (good && !voiceDone && voice.readyForMoreMediaData) {
            moved = true;
            // Never twice the same moment, after the clock was set again
            while (sound != sounds.end() && sound->time < said - 0.001) {
                ++sound;
            }
            if (sound == sounds.end() || sound->time > end) {
                [voice markAsFinished];
                voiceDone = true;
                break;
            }
            // The encoder glues the sounds together whatever their time: a hole has to be filled, or the rest comes too early
            const int hole = int((sound->time - said) * SOUND_RATE);
            if (hole > 0) {
                const int silent = std::min(hole, SOUND_RATE / 2);
                Sound silence {said, std::vector<int16_t>(size_t(silent) * 2)};
                CMSampleBufferRef sample = makeSound(silence, format);
                good = sample != nullptr && [voice appendSampleBuffer:sample];
                if (sample != nullptr) {
                    CFRelease(sample);
                }
                said += double(silent) / SOUND_RATE;
                continue;
            }
            CMSampleBufferRef sample = makeSound(*sound, format);
            good = sample != nullptr && [voice appendSampleBuffer:sample];
            if (sample != nullptr) {
                CFRelease(sample);
            }
            said += double(sound->samples.size() / 2) / SOUND_RATE;
            ++sound;
        }
        if (moved) {
            lastMove = CACurrentMediaTime();
        }
        else if (writer.status != AVAssetWriterStatusWriting || CACurrentMediaTime() - lastMove > LONGEST_WAIT) {
            NSLog(@"Clip: stuck after %zu of %zu pictures, sound %.2f s of %.2f", shown, pictures.size(), said - start, end - start);
            good = false;
        }
        else {
            usleep(2000);
        }
    }
    if (format != nullptr) {
        CFRelease(format);
    }
    if (good) {
        dispatch_semaphore_t finished = dispatch_semaphore_create(0);
        [writer finishWritingWithCompletionHandler:^{ dispatch_semaphore_signal(finished); }];
        dispatch_semaphore_wait(finished, DISPATCH_TIME_FOREVER);
        dispatch_release(finished);
        good = writer.status == AVAssetWriterStatusCompleted;
    }
    if (!good) {
        NSLog(@"Clip: %@", writer.error.localizedDescription);
        if (writer.status == AVAssetWriterStatusWriting) {
            [writer cancelWriting]; // removes its unfinished file
        }
        return {};
    }
    return path;
}

void ClipRecorder::save(std::function<void(const QString& path, const QImage& picture)> done)
{
    dispatch_group_t writing = d->writing;
    dispatch_group_enter(writing);
    dispatch_async(d->queue, ^{
        __block std::deque<CMSampleBufferRef> pictures = d->pictures;
        __block std::deque<Sound> sounds = d->sounds;
        for (CMSampleBufferRef sample : pictures) {
            CFRetain(sample);
        }
        // Beside the queue: the game goes on being recorded
        dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ @autoreleasepool {
            const QString path = writeFilm(pictures, sounds);
            for (CMSampleBufferRef sample : pictures) {
                CFRelease(sample);
            }
            done(path, path.isEmpty() ? QImage() : pictureOf(path));
            dispatch_group_leave(writing);
        }});
    });
}
