#include "videodemo.h"

#include "ffmpeg-renderers/renderer.h"
#include "ffmpeg-renderers/vt.h"
#include "streaming/menu/notchlayer.h"
#include "streaming/streamutils.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <thread>

namespace {

const int FPS = 60;
const int FRAMES = 3 * FPS;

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
                passed = passed && shown >= FRAMES / 3 && shown >= first * 4 / 5;
            }
        }
        else {
            printf("The engine does not start\n");
            passed = false;
        }
    }

    // As when the decoder is recreated during a session
    {
        std::unique_ptr<IFFmpegRenderer> renderer(VTMetalRendererFactory::createRenderer(false));
        passed = renderer->initialize(&params) && play(renderer.get(), {"Restart", 1280, 800, 1, 0}) >= FRAMES / 3 && passed;
    }

    SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return passed ? 0 : 1;
}
