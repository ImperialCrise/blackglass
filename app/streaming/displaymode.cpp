#include "displaymode.h"

#include "SDL_compat.h"
#include "streaming/streamutils.h"

#ifdef Q_OS_DARWIN
#include <ApplicationServices/ApplicationServices.h>

#include <cstdlib>

static bool apply(CGDirectDisplayID display, CGDisplayModeRef mode)
{
    CGDisplayConfigRef config;
    if (CGBeginDisplayConfiguration(&config) != kCGErrorSuccess) {
        return false;
    }
    if (CGConfigureDisplayWithDisplayMode(config, display, mode, nullptr) != kCGErrorSuccess) {
        CGCancelDisplayConfiguration(config);
        return false;
    }
    return CGCompleteDisplayConfiguration(config, kCGConfigureForAppOnly) == kCGErrorSuccess;
}

PixelPerfectDisplay::PixelPerfectDisplay(SDL_Window* window, int streamWidth, int streamHeight)
{
    const int index = SDL_GetWindowDisplayIndex(window);
    SDL_DisplayMode native;
    SDL_Rect safeArea;
    if (index < 0 || !StreamUtils::getNativeDesktopMode(index, &native, &safeArea) || streamWidth != native.w ||
            (streamHeight != native.h && streamHeight != safeArea.h)) {
        return; // the picture will have to be scaled up or down anyway
    }

    CGDirectDisplayID displays[16];
    uint32_t count = 0;
    CGGetActiveDisplayList(16, displays, &count);
    CGDisplayModeRef current = index < (int)count ? CGDisplayCopyDisplayMode(displays[index]) : nullptr;
    if (current == nullptr) {
        return;
    }

    const void* key = kCGDisplayShowDuplicateLowResolutionModes;
    const void* value = kCFBooleanTrue;
    CFDictionaryRef options = CFDictionaryCreate(nullptr, &key, &value, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayRef modes = CGDisplayCopyAllDisplayModes(displays[index], options);
    CFRelease(options);

    // Every pixel of the panel. On the Mac's own screen, only the Retina mode: two pixels per point.
    // External screens may also show one pixel per point, and usually do so already.
    const bool builtIn = CGDisplayIsBuiltin(displays[index]);
    auto exact = [&](CGDisplayModeRef mode) {
        return (int)CGDisplayModeGetPixelWidth(mode) == native.w && (int)CGDisplayModeGetPixelHeight(mode) == native.h &&
               (!builtIn || (int)CGDisplayModeGetWidth(mode) * 2 == native.w);
    };
    // The closest to the size the user chose for this screen, then the smoothest
    auto distance = [&](CGDisplayModeRef mode) { return std::abs((int)CGDisplayModeGetWidth(mode) - (int)CGDisplayModeGetWidth(current)); };
    CGDisplayModeRef best = nullptr;
    for (CFIndex i = 0; modes != nullptr && !exact(current) && i < CFArrayGetCount(modes); i++) {
        auto mode = (CGDisplayModeRef)CFArrayGetValueAtIndex(modes, i);
        if (exact(mode) && CGDisplayModeIsUsableForDesktopGUI(mode) &&
                (best == nullptr || distance(mode) < distance(best) ||
                 (distance(mode) == distance(best) && CGDisplayModeGetRefreshRate(mode) > CGDisplayModeGetRefreshRate(best)))) {
            best = mode;
        }
    }

    if (best != nullptr && apply(displays[index], best)) {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Pixel-perfect display mode: %dx%d points",
                    (int)CGDisplayModeGetWidth(best), (int)CGDisplayModeGetHeight(best));
        m_Display = displays[index];
        m_Previous = current;
    }
    else {
        CGDisplayModeRelease(current);
    }
    if (modes != nullptr) {
        CFRelease(modes);
    }
}

PixelPerfectDisplay::~PixelPerfectDisplay()
{
    if (m_Previous != nullptr) {
        apply(m_Display, (CGDisplayModeRef)m_Previous);
        CGDisplayModeRelease((CGDisplayModeRef)m_Previous);
    }
}

#else

PixelPerfectDisplay::PixelPerfectDisplay(SDL_Window*, int, int) {}
PixelPerfectDisplay::~PixelPerfectDisplay() {}

#endif
