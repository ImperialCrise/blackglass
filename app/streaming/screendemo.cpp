#include "screendemo.h"

#include "SDL_compat.h"
#include "displaymode.h"
#include "streamutils.h"

#include <QList>
#include <QSize>

#include <cstdio>
#include <memory>

#include <ApplicationServices/ApplicationServices.h>

static void pump(Uint32 ms)
{
    SDL_Event event;
    for (const Uint32 end = SDL_GetTicks() + ms; !SDL_TICKS_PASSED(SDL_GetTicks(), end);) {
        SDL_WaitEventTimeout(&event, 10);
    }
}

// What the screen shows now, in points and in pixels
static QString modeOf(int index)
{
    CGDirectDisplayID displays[16];
    uint32_t count = 0;
    CGGetActiveDisplayList(16, displays, &count);
    CGDisplayModeRef mode = index < (int)count ? CGDisplayCopyDisplayMode(displays[index]) : nullptr;
    if (mode == nullptr) {
        return "none";
    }
    const QString text = QString("%1x%2 points, %3x%4 pixels").arg(CGDisplayModeGetWidth(mode)).arg(CGDisplayModeGetHeight(mode))
                                                              .arg(CGDisplayModeGetPixelWidth(mode)).arg(CGDisplayModeGetPixelHeight(mode));
    CGDisplayModeRelease(mode);
    return text;
}

int runScreenDemo()
{
    QStringList missing = qEnvironmentVariable("BLACKGLASS_SCREEN_DEMO").split(' ', Qt::SkipEmptyParts);
    SDL_SetHint(SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES, "0");
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
        printf("SDL_InitSubSystem() : %s\n", SDL_GetError());
        return 1;
    }

    bool good = true;
    for (int i = 0; i < SDL_GetNumVideoDisplays(); i++) {
        SDL_DisplayMode native;
        SDL_Rect safeArea;
        if (!StreamUtils::getNativeDesktopMode(i, &native, &safeArea)) {
            printf("Screen %d: no size\n", i);
            good = false;
            continue;
        }
        const QString size = QString("%1x%2").arg(native.w).arg(native.h);
        const bool asked = missing.removeOne(size);
        const QString before = modeOf(i);
        printf("Screen %d, %s: %s, now %s\n", i, SDL_GetDisplayName(i), qPrintable(size), qPrintable(before));

        SDL_Window* window = SDL_CreateWindow("Blackglass", SDL_WINDOWPOS_CENTERED_DISPLAY(i), SDL_WINDOWPOS_CENTERED_DISPLAY(i),
                                              640, 400, SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_METAL);
        pump(300);
        auto exact = std::make_unique<PixelPerfectDisplay>(window, native.w, native.h);
        SDL_SetWindowFullscreen(window, SDL_WINDOW_FULLSCREEN_DESKTOP);
        pump(1500);
        int width = 0, height = 0;
        SDL_GetWindowSizeInPixels(window, &width, &height);
        const bool filled = width == native.w && height == native.h && SDL_GetWindowDisplayIndex(window) == i;
        printf("  full screen on screen %d: %dx%d pixels, %s%s\n", SDL_GetWindowDisplayIndex(window), width, height,
               qPrintable(modeOf(i)), filled ? "" : "  <- not every pixel");
        SDL_SetWindowFullscreen(window, 0);
        exact.reset();
        pump(1000);
        const bool restored = modeOf(i) == before;
        printf("  afterwards: %s%s\n", qPrintable(modeOf(i)), restored ? "" : "  <- not as before");
        SDL_DestroyWindow(window);
        // The screen of a test machine without a monitor may not have a native mode at all
        good = good && (!asked || (filled && restored));
    }
    SDL_QuitSubSystem(SDL_INIT_VIDEO);

    if (!missing.isEmpty()) {
        printf("Not found: %s\n", qPrintable(missing.join(' ')));
    }
    return good && missing.isEmpty() ? 0 : 1;
}
