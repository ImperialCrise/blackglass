#include "videodemo.h"

#include "cliprecorder.h"
#include "ffmpeg-renderers/renderer.h"
#include "ffmpeg-renderers/vt.h"
#include "streaming/menu/notchlayer.h"
#include "streaming/streamutils.h"

#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QProcess>
#include <QRegularExpression>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>
#include <vector>

#include <CoreVideo/CoreVideo.h>

namespace {

const int FPS = 60;
const int FRAMES = 3 * FPS;

// Says which check failed: the result alone does not
bool check(bool good, const char* what)
{
    if (!good) {
        printf("FAILED: %s\n", what);
        fflush(stdout);
    }
    return good;
}

AVFrame* makeFrame(int width, int height, int index)
{
    AVFrame* frame = av_frame_alloc();
    frame->format = AV_PIX_FMT_YUV444P;
    frame->width = width;
    frame->height = height;
    frame->color_range = AVCOL_RANGE_JPEG;
    frame->colorspace = AVCOL_SPC_SMPTE170M;
    if (av_frame_get_buffer(frame, 0) < 0) {
        av_frame_free(&frame);
        return nullptr;
    }

    // A light bar crossing a plain background
    const int bar = index * 16 % (width - 80);
    for (int y = 0; y < height; y++) {
        uint8_t* line = frame->data[0] + y * frame->linesize[0];
        memset(line, 60, width);
        memset(line + bar, 220, 80);
    }
    memset(frame->data[1], 140, (size_t)frame->linesize[1] * height);
    memset(frame->data[2], 110, (size_t)frame->linesize[2] * height);
    return frame;
}

// How bright the middle of the screen is, 0 when it cannot be seen
int brightness(const char* name, Uint32 afterMs)
{
    for (const Uint32 end = SDL_GetTicks() + afterMs; !SDL_TICKS_PASSED(SDL_GetTicks(), end);) {
        SDL_Event event;
        SDL_WaitEventTimeout(&event, 10);
    }
    const QString path = QString("build/video-%1.png").arg(name);
    QProcess::execute("screencapture", {"-x", path});
    const QImage image(path);
    if (image.isNull()) {
        return 0;
    }
    // A plain area average: the light bar may be anywhere
    const QImage point = image.copy(image.width() / 4, image.height() / 4, image.width() / 2, image.height() / 2)
                             .scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    return qGray(point.pixel(0, 0));
}

struct Phase
{
    const char* name;
    int width;
    int height;
    Uint32 mainThreadPauseMs;
    int jitterMs;
    bool changing = false;
};

// Returns the number of frames displayed, or -1 if the engine asks to be restarted
int play(IFFmpegRenderer* renderer, const Phase& phase, NotchLayer* island = nullptr)
{
    std::atomic<bool> done {false};
    uint32_t sent = 0, replaced = 0;
    uint64_t heldUs = 0, callUs = 0;
    const Uint32 start = SDL_GetTicks();

    std::thread feeder([&] {
        const Uint64 frequency = SDL_GetPerformanceFrequency();
        Uint64 next = SDL_GetPerformanceCounter();
        for (int i = 0; i < FRAMES; i++) {
            // Another size and other colors every half second
            const bool other = phase.changing && i / (FPS / 2) % 2 != 0;
            AVFrame* frame = other ? makeFrame(phase.width / 2, phase.height / 2, i) : makeFrame(phase.width, phase.height, i);
            if (other && frame != nullptr) {
                frame->colorspace = frame->colorspace == AVCOL_SPC_BT709 ? AVCOL_SPC_SMPTE170M : AVCOL_SPC_BT709;
            }
            // Irregular delay, as on Wi-Fi
            const Uint64 late = phase.jitterMs != 0 ? frequency * (i * 7 % (phase.jitterMs + 1)) / 1000 : 0;
            while (SDL_GetPerformanceCounter() < next + late) {
                SDL_Delay(1);
            }
            next += frequency / FPS;
            if (frame != nullptr) {
                const uint64_t before = LiGetMicroseconds();
                renderer->renderFrame(frame);
                callUs += LiGetMicroseconds() - before;
                sent++;
                av_frame_free(&frame);
            }

            uint32_t newlyReplaced;
            uint64_t newlyHeldUs;
            renderer->takeHeldFrameStats(newlyReplaced, newlyHeldUs);
            replaced += newlyReplaced;
            heldUs += newlyHeldUs;
        }
        done = true;
    });

    bool healthy = true;
    Uint32 lastIsland = 0;
    while (!done) {
        if (island != nullptr && SDL_GetTicks() - lastIsland >= 500) {
            // Like the notch island, redrawn twice a second
            lastIsland = SDL_GetTicks();
            QImage image(720, 80, QImage::Format_ARGB32_Premultiplied);
            image.fill(QColor(0, 0, 0, 200 + lastIsland / 500 % 2 * 55));
            island->present(image, QRectF(332, 0, 360, 40));
        }
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_RENDER_DEVICE_RESET) {
                healthy = false;
            }
        }
        SDL_Delay(phase.mainThreadPauseMs);
    }
    feeder.join();

    const uint32_t shown = sent - replaced;
    const double seconds = (SDL_GetTicks() - start) / 1000.0;
    // Logs are redirected to a file: also write directly
    printf("%s: %u sent, %u displayed in %.2f s (%.1f per second), wait %.1f ms, call %.1f ms%s\n",
           phase.name, sent, shown, seconds, shown / seconds, shown != 0 ? heldUs / 1000.0 / shown : 0.0,
           sent != 0 ? callUs / 1000.0 / sent : 0.0, healthy ? "" : ", engine error");
    fflush(stdout);
    return healthy && sent == (uint32_t)FRAMES ? (int)shown : -1;
}

}

// A few seconds of an invented game, through the same recorder, then read back
static bool testClip()
{
    std::atomic<bool> saved {false};
    QString film;
    QImage picture;
    Uint32 asked = 0, savedIn = 0, slowest = 0;
    {
        ClipRecorder clips;
        clips.setRunning(true);
        const Uint32 start = SDL_GetTicks();
        std::vector<int16_t> sound(240 * 2);
        for (int i = 0; SDL_GetTicks() - start < 5000; i++) {
            const Uint32 turn = SDL_GetTicks();
            AVFrame* frame = makeFrame(2560, 1600, i);
            CVPixelBufferRef pixels = nullptr;
            CVPixelBufferCreate(nullptr, 2560, 1600, kCVPixelFormatType_420YpCbCr8BiPlanarFullRange, nullptr, &pixels);
            CVPixelBufferLockBaseAddress(pixels, 0);
            for (int y = 0; y < 1600; y++) {
                memcpy((uint8_t*)CVPixelBufferGetBaseAddressOfPlane(pixels, 0) + y * CVPixelBufferGetBytesPerRowOfPlane(pixels, 0),
                       frame->data[0] + y * frame->linesize[0], 2560);
            }
            memset(CVPixelBufferGetBaseAddressOfPlane(pixels, 1), 128, CVPixelBufferGetBytesPerRowOfPlane(pixels, 1) * 800);
            CVPixelBufferUnlockBaseAddress(pixels, 0);
            ClipRecorder::addPicture(pixels);
            CVPixelBufferRelease(pixels);
            av_frame_free(&frame);
            for (int packet = 0; packet < 3; packet++) {
                for (size_t s = 0; s < sound.size(); s++) {
                    sound[s] = int16_t((s / 2 % 100 < 50 ? 1 : -1) * 4000);
                }
                ClipRecorder::addSound(sound.data(), 240, 2, false);
            }
            SDL_Delay(12);
            slowest = std::max(slowest, SDL_GetTicks() - turn);
        }
        SDL_Delay(300);
        const bool ready = clips.hasClip();
        clips.setRunning(false);
        asked = SDL_GetTicks();
        clips.save([&](const QString& path, const QImage& shown) {
            film = path;
            picture = shown;
            savedIn = SDL_GetTicks() - asked;
            saved = true;
        });
        // The end of the recorder waits for the film
        printf("Clip: %s\n", ready ? "ready" : "nothing recorded");
    }
    // The film as another program sees it: its length, and both tracks
    QProcess about;
    about.setProcessChannelMode(QProcess::MergedChannels);
    about.start("/usr/bin/avmediainfo", {film});
    about.waitForFinished();
    const QByteArray tracks = about.readAll();
    printf("Clip: %s, %lld kB, saved in %u ms, picture %dx%d, middle %d\n%s\n", qPrintable(film), QFileInfo(film).size() / 1024, savedIn,
           picture.width(), picture.height(),
           picture.isNull() ? 0 : qGray(picture.pixel(picture.width() / 2, picture.height() / 2)), tracks.constData());
    // The invented sound has holes: it still has to last as long as the picture
    double longest = 0, shortest = 1e9;
    int lengths = 0;
    QRegularExpressionMatchIterator found = QRegularExpression("Duration: ([0-9.]+) seconds").globalMatch(QString::fromUtf8(tracks));
    while (found.hasNext()) {
        const double length = found.next().captured(1).toDouble();
        longest = std::max(longest, length);
        shortest = std::min(shortest, length);
        lengths++;
    }
    // The recorder lets the sound drift by 0.12 s, and nothing comes during a slow turn of this loop
    const double allowed = 0.2 + 2 * slowest / 1000.0;
    printf("Clip: %d lengths, from %.2f to %.2f s, %.2f s allowed\n", lengths, shortest, longest, allowed);
    QFile::copy(film, "build/clip.mp4");
    picture.save("build/clip.png");
    bool passed = check(saved && !film.isEmpty(), "the clip is saved");
    passed = check(QFileInfo(film).size() > 20000, "the clip is not empty") && passed;
    passed = check(!picture.isNull(), "the clip has a picture") && passed;
    passed = check(lengths == 3, "the clip has a picture and a sound") && passed;
    return check(longest - shortest < allowed, "the sound lasts as long as the picture") && passed;
}

int runVideoDemo()
{
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
        SDL_Log("SDL_InitSubSystem() : %s", SDL_GetError());
        return 1;
    }
    SDL_Window* window = SDL_CreateWindow("Blackglass", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 800,
                                          SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_FULLSCREEN_DESKTOP |
                                              StreamUtils::getPlatformWindowFlags());
    if (window == nullptr) {
        SDL_Log("SDL_CreateWindow() : %s", SDL_GetError());
        return 1;
    }

    DECODER_PARAMETERS params = {};
    params.window = window;
    params.vds = StreamingPreferences::VDS_FORCE_SOFTWARE;
    params.renderer = StreamingPreferences::RS_METAL;
    params.videoFormat = VIDEO_FORMAT_H265_REXT8_444;
    params.width = 2560;
    params.height = 1600;
    params.frameRate = FPS;
    params.enableVsync = true;

    SDL_DisplayMode mode = {};
    SDL_GetCurrentDisplayMode(0, &mode);
    printf("Metal, screen %dx%d at %d Hz\n", mode.w, mode.h, mode.refresh_rate);

    // Let the window finish going full screen
    for (const Uint32 start = SDL_GetTicks(); SDL_GetTicks() - start < 4000;) {
        SDL_Event event;
        SDL_WaitEventTimeout(&event, 10);
    }

    bool passed = true;
    {
        std::unique_ptr<IFFmpegRenderer> renderer(VTMetalRendererFactory::createRenderer(false));
        if (renderer->initialize(&params)) {
            const Phase phases[] = {
                {"Normal", 1280, 800, 1, 0},
                {"Irregular arrival", 1280, 800, 1, 12},
                {"Busy mouse and menu", 1280, 800, 40, 0},
                {"Other size", 1920, 1200, 1, 0},
                {"Changing size and colors", 1920, 1200, 1, 0, true},
                {"With the notch island", 1920, 1200, 1, 0},
            };
            NotchLayer island(window);
            play(renderer.get(), {"Warm-up", 1280, 800, 1, 0});
            int first = 0;
            for (const Phase& phase : phases) {
                const int shown = play(renderer.get(), phase, &phase == std::end(phases) - 1 ? &island : nullptr);
                if (&phase == phases) {
                    first = shown;
                }
                // A virtual machine may be slow, but not slower when the mouse moves
                passed = check(shown >= FRAMES / 3 && shown >= first * 4 / 5, phase.name) && passed;
            }
        }
        else {
            printf("The engine does not start\n");
            passed = false;
        }
    }

    // As when the settings change during a session: the last image stays until the new engine draws
    {
        NotchLayer layer(window);
        std::unique_ptr<IFFmpegRenderer> renderer(VTMetalRendererFactory::createRenderer(false));
        passed = check(renderer->initialize(&params) && play(renderer.get(), {"Before new settings", 1280, 800, 1, 0}) >= FRAMES / 3, "before new settings") && passed;
        const int live = brightness("live", 100);
        layer.freezePicture();
        renderer.reset();
        layer.holdPicture();
        const int frozen = brightness("frozen", 1200);
        renderer.reset(VTMetalRendererFactory::createRenderer(false));
        const bool started = renderer->initialize(&params);
        layer.holdPicture();
        const int held = brightness("held", 300);
        layer.releasePicture();
        passed = check(started && play(renderer.get(), {"Restart", 1280, 800, 1, 0}) >= FRAMES / 3, "restart") && passed;
        const int back = brightness("back", 100);
        printf("Brightness: live %d, frozen %d, new engine %d, back %d\n", live, frozen, held, back);
        if (live > 0) { // 0: this machine does not let us look at the screen
            passed = check(frozen > live / 4 && frozen < live && held > live / 4 && back > live * 3 / 4, "the last image stays") && passed;
        }
    }

    // As when the PC refuses the new settings: everything closes while the last image is still held
    {
        SDL_Window* refused = SDL_CreateWindow("Refused", 100, 100, 1280, 800, SDL_WINDOW_ALLOW_HIGHDPI | StreamUtils::getPlatformWindowFlags());
        DECODER_PARAMETERS its = params;
        its.window = refused;
        {
            NotchLayer layer(refused);
            std::unique_ptr<IFFmpegRenderer> renderer(VTMetalRendererFactory::createRenderer(false));
            passed = check(renderer->initialize(&its), "the refused engine starts") && passed;
            layer.freezePicture();
            renderer.reset();
            layer.holdPicture();
        }
        SDL_DestroyWindow(refused);
        SDL_PumpEvents();
        printf("Closed while the image was held\n");
    }

    passed = testClip() && passed;

    SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);

    // As when a lost connection comes back: everything closes and opens again in the same process, with another format
    for (const int format : {VIDEO_FORMAT_H265_REXT8_444, VIDEO_FORMAT_H265, VIDEO_FORMAT_H265_REXT8_444}) {
        passed = check(SDL_InitSubSystem(SDL_INIT_VIDEO) == 0, "the video starts again") && passed;
        DECODER_PARAMETERS its = params;
        its.videoFormat = format;
        bool accelerated = false;
        if (SDL_Window* hidden = StreamUtils::createTestWindow()) {
            its.window = hidden;
            its.testOnly = true;
            its.vds = StreamingPreferences::VDS_FORCE_HARDWARE;
            std::unique_ptr<IFFmpegRenderer> probe(VTMetalRendererFactory::createRenderer(true));
            accelerated = probe->initialize(&its);
            probe.reset();
            SDL_DestroyWindow(hidden);
        }
        its = params;
        its.videoFormat = format;
        its.window = SDL_CreateWindow("Reopened", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 800,
                                      SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_FULLSCREEN_DESKTOP | StreamUtils::getPlatformWindowFlags());
        {
            NotchLayer layer(its.window);
            std::unique_ptr<IFFmpegRenderer> renderer(VTMetalRendererFactory::createRenderer(false));
            passed = check(renderer->initialize(&its) && play(renderer.get(), {"Reopened", 1280, 800, 1, 0}, &layer) >= FRAMES / 3, "reopened") && passed;
        }
        SDL_DestroyWindow(its.window);
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        printf("Closed and opened again with format 0x%x, hardware %s\n", format, accelerated ? "yes" : "no");
        fflush(stdout);
    }
    return passed ? 0 : 1;
}
