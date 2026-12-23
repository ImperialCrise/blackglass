#include "notchdemo.h"
#include "notchcontroller.h"
#include "notchlayer.h"
#include "notchmenu.h"
#include "settings/streamingpreferences.h"
#include "streaming/input/input.h"

#include <QImage>
#include <QPainter>

#include <QVector>
#include <QtGlobal>

namespace {

class DemoHost : public NotchHost
{
public:
    void menuOpened() override { SDL_Log("Menu opened"); opened++; }
    void menuClosed() override { SDL_Log("Menu closed"); }
    NotchMenu::Status menuStatus() override
    {
        status.fps = 57 + samples % 4;
        status.micLive = samples > 4;
        return status;
    }
    int menuLatency() override { return 4 + (samples++ * 7) % 5; }

    bool isDesktopMode() override { return status.desktopMouse; }

    void menuAction(NotchMenu::Action action) override
    {
        SDL_Log("Action %d", (int)action);
        actions.append(action);
        switch (action) {
        case NotchMenu::Action::MouseDesktop: status.desktopMouse = true; break;
        case NotchMenu::Action::MouseGame: status.desktopMouse = false; break;
        case NotchMenu::Action::ToggleKeyboard: status.windowsKeyboard = !status.windowsKeyboard; break;
        case NotchMenu::Action::ToggleStats: status.stats = !status.stats; break;
        case NotchMenu::Action::ToggleIsland: status.island = !status.island; break;
        case NotchMenu::Action::Quit: quit = true; break;
        default: break;
        }
    }

    void pictureMoved(int, bool) override {}
    void questionAnswered(bool allowed) override { SDL_Log("Answer %d", allowed); }

    NotchMenu::Status status {"Gaming PC", QString::fromUtf8("2560 × 1664, 60 fps")};
    QVector<NotchMenu::Action> actions;
    int opened = 0;
    int samples = 0;
    bool quit = false;
};

void paintDesktop(SDL_Window* window)
{
    SDL_Surface* surface = SDL_GetWindowSurface(window);
    if (surface == nullptr) {
        SDL_Log("SDL_GetWindowSurface() : %s", SDL_GetError());
        return;
    }
    for (int y = 0; y < surface->h; y += 4) {
        double t = y / double(surface->h);
        SDL_Rect band = {0, y, surface->w, 4};
        SDL_FillRect(surface, &band, SDL_MapRGB(surface->format, 50 + 130 * t, 100 + 80 * t, 180 - 20 * t));
    }
    SDL_UpdateWindowSurface(window);
}

void pushClick(SDL_Window* window, int x, int y)
{
    for (Uint32 type : {SDL_MOUSEBUTTONDOWN, SDL_MOUSEBUTTONUP}) {
        SDL_Event event = {};
        event.type = type;
        event.button.windowID = SDL_GetWindowID(window);
        event.button.button = SDL_BUTTON_LEFT;
        event.button.state = type == SDL_MOUSEBUTTONDOWN ? SDL_PRESSED : SDL_RELEASED;
        event.button.x = x;
        event.button.y = y;
        SDL_PushEvent(&event);
    }
}

}

// The notch as it looks on a MacBook, for the guide: same drawing code, without the rest of the screen
static int savePictures(const QString& folder)
{
    NotchMenu menu;
    NotchMenu::Status status {"Gaming PC", QString::fromUtf8("2560 × 1664, 60 fps"), true, false, false, true, true, true, true, true};
    status.fps = 60;
    menu.setStatus(status);
    menu.setNotch(162, 32);
    for (int value : {4, 5, 4, 4, 6, 5, 4, 9, 5, 4, 4, 5, 4, 7, 4, 4, 5, 4, 11, 6, 4, 4, 5, 4, 4, 5, 4, 4}) {
        menu.addLatency(value);
    }
    auto save = [&](const char* name, int height) {
        for (int i = 0; i < 150; i++) {
            menu.advance(1 / 60.0);
        }
        const int width = 860;
        QImage image(width * 2, height * 2, QImage::Format_ARGB32_Premultiplied);
        QPainter painter(&image);
        QLinearGradient sky(0, 0, width * 2, height * 2);
        sky.setColorAt(0, QColor(0x12, 0x2a, 0x33));
        sky.setColorAt(0.6, QColor(0x2f, 0x6d, 0x6a));
        sky.setColorAt(1, QColor(0xa9, 0xc9, 0xa4));
        painter.fillRect(image.rect(), sky);
        const QRectF area = menu.visibleArea();
        painter.drawImage(QPointF(width - NotchMenu::CANVAS_WIDTH, 0) + area.topLeft() * 2, menu.render(2, area));
        painter.end();
        return image.save(folder + "/" + name);
    };
    const bool island = save("notch-island.png", 110);
    menu.open();
    const bool small = save("notch-menu.png", 240);
    menu.toggleMore();
    return island && small && save("notch-menu-more.png", 440) ? 0 : 1;
}

// Full screen, window, full screen again: nothing must keep the cursor away from the edges
static int testCursorZone()
{
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
        SDL_Log("SDL_InitSubSystem() : %s", SDL_GetError());
        return 1;
    }
    SDL_Window* window = SDL_CreateWindow("Blackglass", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 900, 585,
                                          SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE | SDL_WINDOW_FULLSCREEN_DESKTOP);
    if (window == nullptr) {
        SDL_Log("SDL_CreateWindow() : %s", SDL_GetError());
        return 1;
    }
    auto wait = [] {
        for (const Uint32 end = SDL_GetTicks() + 1500; !SDL_TICKS_PASSED(SDL_GetTicks(), end);) {
            SDL_Event event;
            SDL_WaitEventTimeout(&event, 50);
        }
    };

    int failures = 0;
    {
        StreamingPreferences* preferences = StreamingPreferences::get();
        preferences->absoluteMouseMode = true;
        SdlInputHandler input(*preferences, 2560, 1664);
        input.setWindow(window);
        wait();
        input.setCaptureActive(true);
        for (const bool fullScreen : {true, false, true}) {
            SDL_SetWindowFullscreen(window, fullScreen ? SDL_WINDOW_FULLSCREEN_DESKTOP : 0);
            input.updatePointerRegionLock();
            wait();
            int width, height;
            bool limited;
            SDL_GetWindowSize(window, &width, &height);
            const QString now = NotchLayer::cursorZone(window, &limited);
            SDL_Log("Full screen %d, focus %d, %dx%d: %s", fullScreen, (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0,
                    width, height, qPrintable(now));
            failures += limited;

            // What a limit on the whole window would give, for comparison
            const SDL_Rect whole = {0, 0, width, height};
            bool unused;
            SDL_SetWindowMouseRect(window, &whole);
            SDL_Log("  with a limit: %s", qPrintable(NotchLayer::cursorZone(window, &unused)));
            input.updatePointerRegionLock();
        }
        input.setCaptureActive(false);
    }
    SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return failures;
}

int runNotchDemo()
{
    if (qgetenv("BLACKGLASS_MENU_DEMO") == "cursor") {
        return testCursorZone();
    }
    const QString pictures = qEnvironmentVariable("BLACKGLASS_MENU_PICTURES");
    if (!pictures.isEmpty()) {
        return savePictures(pictures);
    }
    const bool automatic = qgetenv("BLACKGLASS_MENU_DEMO") == "auto";
    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
        SDL_Log("SDL_InitSubSystem() : %s", SDL_GetError());
        return 1;
    }
    SDL_Window* window = SDL_CreateWindow("Blackglass", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 800,
                                          SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_FULLSCREEN_DESKTOP);
    if (window == nullptr) {
        SDL_Log("SDL_CreateWindow() : %s", SDL_GetError());
        return 1;
    }

    DemoHost host;
    {
        NotchController controller(window, &host);
        if (automatic) {
            // The test machine has no notch
            controller.pretendNotch(162, 32);
        }
        auto moveTo = [&](QPointF point) { SDL_WarpMouseInWindow(window, (int)point.x(), (int)point.y()); };
        int step = 0;
        const Uint32 start = SDL_GetTicks();

        while (!host.quit) {
            controller.tick();

            const Uint32 now = SDL_GetTicks() - start;
            if (automatic) {
                int width;
                SDL_GetWindowSize(window, &width, nullptr);
                if (step == 0 && now > 5000) {
                    moveTo(QPointF(width / 2, 0));
                    step++;
                }
                else if (step == 1 && now > 6500) {
                    const QPointF point = controller.positionOf(NotchMenu::Action::More);
                    moveTo(point);
                    pushClick(window, (int)point.x(), (int)point.y());
                    step++;
                }
                else if (step == 2 && now > 9000) {
                    QPointF point = controller.positionOf(NotchMenu::Action::ToggleStats);
                    moveTo(point);
                    pushClick(window, (int)point.x(), (int)point.y());
                    step++;
                }
                else if (step == 3 && now > 10000) {
                    moveTo(controller.positionOf(NotchMenu::Action::Quit));
                    step++;
                }
                else if (step == 4 && now > 14000) {
                    QPointF point = controller.positionOf(NotchMenu::Action::Quit);
                    pushClick(window, (int)point.x(), (int)point.y());
                    step++;
                }
                else if (now > 16000) {
                    break;
                }
            }

            SDL_Event event;
            if (!SDL_WaitEventTimeout(&event, controller.waitTimeout(100)) || controller.handleEvent(event)) {
                continue;
            }
            if (event.type == SDL_QUIT || (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE)) {
                break;
            }
            if (event.type == SDL_WINDOWEVENT &&
                    (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED || event.window.event == SDL_WINDOWEVENT_EXPOSED)) {
                paintDesktop(window);
            }
        }
    }

    SDL_DestroyWindow(window);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);

    const QVector<NotchMenu::Action> expected = {NotchMenu::Action::ToggleStats, NotchMenu::Action::Quit};
    return !automatic || (host.opened == 1 && host.actions == expected) ? 0 : 1;
}
