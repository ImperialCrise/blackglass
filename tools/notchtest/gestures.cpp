// Checks the menu gestures with a fake SDL: the clock and mouse are driven by the test.
#include "../../app/streaming/menu/notchcontroller.h"

#include <QGuiApplication>
#include <cstdio>

static Uint32 s_Now = 1000;
static int s_MouseX, s_MouseY;
static Uint32 s_Buttons;
static Uint32 s_WindowFlags = SDL_WINDOW_FULLSCREEN_DESKTOP;
static SDL_bool s_Relative = SDL_FALSE;

extern "C" {
Uint32 SDL_GetTicks(void) { return s_Now; }
Uint64 SDL_GetPerformanceCounter(void) { return s_Now; }
Uint64 SDL_GetPerformanceFrequency(void) { return 1000; }
void SDL_GetWindowSize(SDL_Window*, int* w, int* h) { if (w) *w = 1280; if (h) *h = 800; }
void SDL_GetWindowPosition(SDL_Window*, int* x, int* y) { *x = 0; *y = 32; }
Uint32 SDL_GetWindowFlags(SDL_Window*) { return s_WindowFlags; }
Uint32 SDL_GetGlobalMouseState(int* x, int* y) { if (x) *x = s_MouseX; if (y) *y = s_MouseY + 32; return s_Buttons; }
static SDL_PowerState s_Power = SDL_POWERSTATE_ON_BATTERY;
static int s_PowerReads = 0;
SDL_PowerState SDL_GetPowerInfo(int*, int* level) { s_PowerReads++; if (level) *level = s_Power == SDL_POWERSTATE_NO_BATTERY ? -1 : 74; return s_Power; }
SDL_bool SDL_GetRelativeMouseMode(void) { return s_Relative; }
SDL_Cursor* SDL_CreateSystemCursor(SDL_SystemCursor) { return nullptr; }
SDL_Cursor* SDL_GetCursor(void) { return nullptr; }
void SDL_SetCursor(SDL_Cursor*) {}
void SDL_FreeCursor(SDL_Cursor*) {}
}

struct Host : NotchHost {
    int opened = 0, closed = 0;
    QVector<NotchMenu::Action> actions;
    void menuOpened() override { opened++; }
    void menuClosed() override { closed++; }
    NotchMenu::Status status;
    NotchMenu::Status menuStatus() override { return status; }
    int menuLatency() override { return 5; }
    bool isDesktopMode() override { return status.desktopMouse; }
    void menuAction(NotchMenu::Action action) override
    {
        actions.append(action);
        if (action == NotchMenu::Action::MouseDesktop || action == NotchMenu::Action::MouseGame) {
            status.desktopMouse = action == NotchMenu::Action::MouseDesktop;
        }
    }
    int watched = 0;
    QStringList clicked;
    void healthWatched(bool on) override { watched += on ? 1 : -1; }
    void cardClicked(const NotchCard& card) override { clicked.append(card.path); }
    QVector<bool> answers;
    void questionAnswered(bool allowed) override { answers.append(allowed); }
    QVector<NotchMenu::Tuning> applied;
    void applyTuning(const NotchMenu::Tuning& tuning) override { applied.append(tuning); }
    int advisedBitrate(const NotchMenu::Tuning& tuning) override { return tuning.fps == 30 ? 40 : tuning.fps == 60 ? 60 : 85; }
    QStringList chosen;
    void deviceChosen(NotchMenu::Action list, const QString& device) override
    {
        const bool input = list == NotchMenu::Action::PickInput, output = list == NotchMenu::Action::PickOutput;
        chosen.append((input ? "in " : output ? "out " : "cam ") + device);
        (input ? status.inputs : output ? status.outputs : status.cameras).chosen = device;
    }
    int picture = 0, settled = 0;
    void pictureMoved(int points, bool done) override { picture = points; settled += done; }
};

struct Bench {
    Host host;
    NotchController controller {nullptr, &host};

    void wait(int ms) { for (int i = 0; i < ms; i += 8) { s_Now += 8; controller.tick(); } }
    bool move(int x, int y)
    {
        s_MouseX = x; s_MouseY = y;
        SDL_Event e = {};
        e.type = SDL_MOUSEMOTION; e.motion.x = x; e.motion.y = y; e.motion.state = s_Buttons;
        return controller.handleEvent(e);
    }
    bool button(bool down, int which = SDL_BUTTON_LEFT)
    {
        s_Buttons = down ? SDL_BUTTON(which) : 0;
        SDL_Event e = {};
        e.type = down ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
        e.button.button = which; e.button.state = down ? SDL_PRESSED : SDL_RELEASED;
        e.button.x = s_MouseX; e.button.y = s_MouseY;
        return controller.handleEvent(e);
    }
    bool key(SDL_Scancode code, bool down, Uint16 mod = 0)
    {
        SDL_Event e = {};
        e.type = down ? SDL_KEYDOWN : SDL_KEYUP;
        e.key.timestamp = s_Now; e.key.state = down ? SDL_PRESSED : SDL_RELEASED;
        e.key.keysym.scancode = code; e.key.keysym.mod = mod;
        return controller.handleEvent(e);
    }
    bool window(int type)
    {
        SDL_Event e = {};
        e.type = SDL_WINDOWEVENT; e.window.event = type;
        return controller.handleEvent(e);
    }
    void shortcut(int ms = 100)
    {
        key(SDL_SCANCODE_LGUI, true); key(SDL_SCANCODE_LCTRL, true); wait(ms);
        key(SDL_SCANCODE_LCTRL, false); key(SDL_SCANCODE_LGUI, false);
    }
    bool isOpen() const { return controller.menu().isOpen(); }
    void settings() { clickOn(NotchMenu::Action::OpenSettings); move(640, 85); wait(900); }
    void more() { clickOn(NotchMenu::Action::More); move(640, 60); wait(700); }
    bool wheel(float y)
    {
        SDL_Event e = {};
        e.type = SDL_MOUSEWHEEL; e.wheel.timestamp = s_Now; e.wheel.preciseY = y;
        return controller.handleEvent(e);
    }
    void clickOn(NotchMenu::Action action, int slot = 0)
    {
        QPointF p = controller.positionOf(action, slot);
        move(p.x(), p.y()); button(true); button(false);
    }
};

static int s_Failures = 0;
#define CHECK(condition) do { if (!(condition)) { s_Failures++; std::printf("FAILED line %d: %s\n", __LINE__, #condition); } } while (0)

static void reset() { s_Buttons = 0; s_Relative = SDL_FALSE; s_WindowFlags = SDL_WINDOW_FULLSCREEN_DESKTOP; s_MouseX = s_MouseY = 400; }

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);

    { reset(); Bench b; // push the cursor to the top middle
      CHECK(!b.move(640, 0)); b.wait(80); CHECK(!b.controller.menu().isPeeking());
      b.wait(150); CHECK(b.controller.menu().isPeeking());
      b.wait(400); CHECK(b.isOpen() && b.host.opened == 1); }
    { reset(); Bench b; // the camera, in a list that drops down
      using A = NotchMenu::Action;
      auto tap = [&](int code) { b.key(SDL_Scancode(code), true); b.key(SDL_Scancode(code), false); b.wait(200); };
      b.host.status.relay = true;
      b.host.status.cameras = {{{"f", "Mac", SoundDevice::Kind::BuiltIn}, {"p", "Phone", SoundDevice::Kind::Phone}}, "", "Mac"};
      b.host.status.outputs = {{{"s", "Speaker", SoundDevice::Kind::BuiltIn}}, "", "Speaker"};
      b.shortcut(); b.wait(900); b.clickOn(A::OpenSound); b.wait(900);
      CHECK(b.controller.menu().isInSound());
      b.clickOn(A::PickCamera, 1); b.wait(300); CHECK(!b.host.chosen.contains("cam f")); // closed: no click
      b.host.chosen.clear(); b.host.actions.clear();
      b.clickOn(A::ToggleCamera); CHECK(b.host.actions == QVector<A> {A::ToggleCamera});
      b.clickOn(A::OpenCameras); b.wait(400);
      b.clickOn(A::PickCamera, 2); b.wait(400); CHECK(b.host.chosen == QStringList {"cam p"} && b.isOpen());
      b.clickOn(A::PickCamera, 1); b.wait(300); CHECK(!b.host.chosen.contains("cam f")); // it closed by itself
      b.host.chosen.clear(); b.host.actions.clear();
      b.clickOn(A::OpenCameras); b.wait(400); b.clickOn(A::ToggleSound); b.wait(400); // a click elsewhere only closes the list
      CHECK(b.host.actions.isEmpty() && b.host.chosen.isEmpty() && b.controller.menu().isInSound());
      b.clickOn(A::ToggleSound); CHECK(b.host.actions == QVector<A> {A::ToggleSound});
      b.clickOn(A::OpenCameras); b.wait(400); tap(SDL_SCANCODE_ESCAPE); CHECK(b.controller.menu().isInSound()); // the list first
      b.clickOn(A::OpenCameras); b.wait(400); // from the keyboard: the camera in use, the one above, choose it
      b.move(640, 60); tap(SDL_SCANCODE_DOWN); tap(SDL_SCANCODE_UP); tap(SDL_SCANCODE_RETURN); CHECK(b.host.chosen == QStringList {"cam f"});
      // Back on the button; up and down again stay in the same column
      tap(SDL_SCANCODE_UP); tap(SDL_SCANCODE_RETURN); CHECK(b.host.chosen.last() == "out s");
      tap(SDL_SCANCODE_DOWN); tap(SDL_SCANCODE_RETURN); tap(SDL_SCANCODE_DOWN); tap(SDL_SCANCODE_UP); tap(SDL_SCANCODE_RETURN); CHECK(b.host.chosen.last() == "cam ");
      // Unplugged while the list is open
      b.clickOn(A::OpenCameras); b.host.status.cameras.devices.removeLast(); b.controller.refresh(); b.wait(400);
      b.clickOn(A::PickCamera, 1); CHECK(b.host.chosen.last() == "cam f");
      tap(SDL_SCANCODE_ESCAPE); tap(SDL_SCANCODE_ESCAPE); CHECK(!b.isOpen()); }
    { reset(); Bench b; // the mic and the output
      using A = NotchMenu::Action;
      b.shortcut(); b.wait(900); b.clickOn(A::OpenSound); b.wait(500);
      CHECK(b.isOpen() && !b.controller.menu().isInPage()); // nothing to choose from
      b.key(SDL_SCANCODE_ESCAPE, true); b.key(SDL_SCANCODE_ESCAPE, false); b.wait(600);
      SoundDevice mac {"m", "Mac", SoundDevice::Kind::BuiltIn}, pods {"p", "Pods", SoundDevice::Kind::Bluetooth};
      b.host.status.inputs = {{mac, pods}, "", "Pods"};
      for (int i = 0; i < 9; i++) b.host.status.outputs.devices.append({QString::number(i), "Speaker", SoundDevice::Kind::Other});
      b.host.status.outputs.chosen = "8";
      b.shortcut(); b.wait(900); b.clickOn(A::OpenSound); b.wait(900);
      CHECK(b.controller.menu().isInSound());
      b.clickOn(A::PickInput, 1); b.wait(300); CHECK(b.host.chosen == QStringList {"in m"} && b.isOpen());
      b.clickOn(A::PickInput, 0); b.wait(300); CHECK(b.host.chosen.last() == "in ");
      CHECK(b.host.actions.isEmpty());
      // The chosen one is in sight although it was the ninth
      b.clickOn(A::PickOutput, 7); b.wait(300); CHECK(b.host.chosen.last() == "out 8" && b.host.chosen.size() == 3);
      b.clickOn(A::PickOutput, 0); CHECK(b.host.chosen.size() == 3); // out of sight: no click
      for (int i = 0; i < 4; i++) b.wheel(1);
      b.wait(600);
      b.clickOn(A::PickOutput, 0); b.wait(300); CHECK(b.host.chosen.last() == "out ");
      CHECK(b.isOpen() && b.host.picture == 0); // the wheel did not move the picture
      b.host.status.relay = false; b.controller.refresh(); b.clickOn(A::ToggleMic); CHECK(b.host.actions.isEmpty());
      b.host.status.relay = true; b.controller.refresh(); b.wait(200); b.clickOn(A::ToggleMic); b.clickOn(A::ToggleSound);
      CHECK(b.host.actions == (QVector<A> {A::ToggleMic, A::ToggleSound}));
      // Unplugged while the page is open
      b.host.status.inputs.devices.removeLast(); b.controller.refresh(); b.wait(300);
      b.clickOn(A::PickInput, 1); CHECK(b.host.chosen.last() == "in m");
      // With the keyboard: down the list, across, and back
      auto tap = [&](int code) { b.key(SDL_Scancode(code), true); b.key(SDL_Scancode(code), false); b.wait(60); };
      b.move(640, 60); b.wait(100);
      tap(SDL_SCANCODE_DOWN); for (int i = 0; i < 8; i++) tap(SDL_SCANCODE_DOWN);
      tap(SDL_SCANCODE_RETURN); CHECK(b.host.chosen.last() == "out 6");
      tap(SDL_SCANCODE_LEFT); tap(SDL_SCANCODE_RETURN); CHECK(b.host.chosen.last() == "in m");
      tap(SDL_SCANCODE_ESCAPE); b.wait(500); CHECK(b.isOpen() && !b.controller.menu().isInPage()); }
    { reset(); Bench b; // the battery is only read while the menu is open, and now and then
      s_PowerReads = 0; b.wait(5000); CHECK(s_PowerReads == 0);
      b.move(640, 0); b.wait(600); CHECK(b.isOpen() && s_PowerReads == 1); b.wait(6000); CHECK(s_PowerReads >= 3 && s_PowerReads <= 4);
      s_Power = SDL_POWERSTATE_NO_BATTERY; b.wait(3000); CHECK(!b.controller.menu().isAnimating()); s_Power = SDL_POWERSTATE_ON_BATTERY; }
    { reset(); Bench b; // crossing the top, or stopping in a corner, opens nothing
      b.move(640, 0); b.wait(200); b.move(640, 90); b.wait(800); CHECK(!b.isOpen() && !b.controller.menu().isVisible());
      b.move(3, 0); b.wait(800); CHECK(!b.isOpen()); }
    { reset(); Bench b; // dragging a window to the top opens nothing
      b.button(true); b.move(640, 0); b.wait(800); CHECK(!b.isOpen()); }
    { reset(); Bench b; // a click at the very top goes to Windows, and the menu does not open behind it
      b.move(640, 0); b.wait(200); CHECK(!b.button(true)); CHECK(!b.button(false));
      b.wait(900); CHECK(!b.isOpen()); b.move(640, 0); b.wait(900); CHECK(!b.isOpen());
      b.move(640, 200); b.move(640, 0); b.wait(600); CHECK(b.isOpen()); }
    { reset(); Bench b; // cursor above the window, level with the notch
      s_MouseX = 640; s_MouseY = -20; b.window(SDL_WINDOWEVENT_LEAVE); b.wait(600); CHECK(b.isOpen()); }
    // In a window: a small bar always there at the top of the picture
    auto windowed = [] { reset(); s_WindowFlags = SDL_WINDOW_INPUT_FOCUS; };
    { windowed(); Bench b; b.wait(600); // hovering opens it, leaving puts it back
      CHECK(b.controller.menu().isHandle() && b.controller.menu().isVisible()); CHECK(b.controller.waitTimeout(1000) >= 100);
      b.move(660, 9); b.wait(200); CHECK(b.controller.menu().isPeeking()); b.wait(250); CHECK(b.isOpen() && b.host.opened == 1);
      b.move(640, 200); b.wait(1500); CHECK(b.isOpen());
      b.move(100, 700); b.wait(1500); CHECK(!b.isOpen() && b.host.closed == 1 && b.controller.menu().isHandle()); }
    { windowed(); Bench b; b.wait(600); // crossing it towards the title bar, or passing beside it, opens nothing
      b.move(640, 10); b.wait(60); s_MouseY = -12; b.window(SDL_WINDOWEVENT_LEAVE); b.wait(900); CHECK(!b.isOpen());
      b.move(400, 5); b.wait(900); CHECK(!b.isOpen()); CHECK(!b.button(true)); CHECK(!b.button(false));
      b.move(640, 40); b.wait(900); CHECK(!b.isOpen()); CHECK(!b.button(true)); CHECK(!b.button(false)); }
    { windowed(); Bench b; b.wait(600); // gone above the window: the menu goes away too
      b.move(640, 8); b.wait(500); CHECK(b.isOpen()); s_MouseY = -60; b.window(SDL_WINDOWEVENT_LEAVE); b.wait(900); CHECK(!b.isOpen()); }
    { windowed(); Bench b; b.wait(600); // a click on it opens it at once, then full screen
      b.move(640, 8); CHECK(b.button(true)); CHECK(b.isOpen()); CHECK(b.button(false)); b.wait(600);
      b.clickOn(NotchMenu::Action::ToggleFullScreen); CHECK(!b.isOpen());
      CHECK(b.host.actions == QVector<NotchMenu::Action>{NotchMenu::Action::ToggleFullScreen});
      s_WindowFlags = SDL_WINDOW_FULLSCREEN_DESKTOP | SDL_WINDOW_INPUT_FOCUS; b.window(SDL_WINDOWEVENT_SIZE_CHANGED); b.wait(400);
      CHECK(!b.controller.menu().isVisible()); }
    { windowed(); Bench b; b.wait(600); // a window dragged onto it does not open it
      b.move(640, 300); b.button(true); b.move(640, 8); b.wait(800); CHECK(!b.isOpen()); b.button(false); }
    { windowed(); s_WindowFlags = 0; Bench b; b.wait(600); // another application is in use: it stays asleep
      b.move(640, 8); b.wait(900); CHECK(!b.isOpen() && b.controller.menu().isHandle()); b.shortcut(); CHECK(b.isOpen()); }
    { windowed(); s_Relative = SDL_TRUE; Bench b; b.host.status.desktopMouse = false; b.wait(600); // in game: a reminder of the shortcut, then nothing
      CHECK(b.controller.menu().isAnnouncing()); b.wait(6000); CHECK(!b.controller.menu().isVisible());
      b.shortcut(); CHECK(b.isOpen()); b.host.status.desktopMouse = true; b.shortcut(); b.wait(1500); CHECK(b.controller.menu().isShowingMode()); b.wait(3500); CHECK(b.controller.menu().isHandle()); }
    { windowed(); Bench b; b.controller.announce("One"); b.wait(700); CHECK(b.controller.menu().isAnnouncing()); // a message, then the bar again
      b.wait(3500); CHECK(b.controller.menu().isHandle()); }
    { reset(); s_Relative = SDL_TRUE; Bench b; // in game too
      b.move(640, 0); b.wait(800); CHECK(!b.isOpen()); b.shortcut(); CHECK(b.isOpen()); }

    // With a real notch: the island is always there
    auto withNotch = [](Bench& b) { b.controller.pretendNotch(162, 32); b.wait(4500); };
    { reset(); Bench b; b.controller.pretendNotch(162, 32); // it says hello, then rests
      b.wait(600); CHECK(b.controller.menu().isAnnouncing()); b.wait(3500);
      CHECK(b.controller.menu().isIsland() && b.controller.menu().isVisible()); CHECK(b.controller.waitTimeout(1000) >= 100); }
    { reset(); Bench b; withNotch(b); // hovering opens it, leaving closes it
      b.move(560, 15); b.wait(120); CHECK(b.controller.menu().isPeeking()); b.wait(300); CHECK(b.isOpen() && b.host.opened == 1);
      b.move(640, 200); b.wait(1500); CHECK(b.isOpen());
      b.move(640, 700); b.wait(200); CHECK(b.isOpen()); b.move(640, 200); b.wait(800); CHECK(b.isOpen());
      b.move(100, 700); b.wait(1200); CHECK(!b.isOpen() && b.host.closed == 1 && b.controller.menu().isIsland()); }
    { reset(); Bench b; withNotch(b); // crossing it quickly does not open it, and beside it Windows keeps everything
      b.move(640, 10); b.wait(100); b.move(640, 300); b.wait(800); CHECK(!b.isOpen() && b.controller.menu().isIsland());
      b.move(300, 5); b.wait(800); CHECK(!b.isOpen()); CHECK(!b.button(true)); CHECK(!b.button(false)); }
    { reset(); Bench b; withNotch(b); // a click on it opens it at once, sending nothing to Windows
      b.move(640, 10); CHECK(b.button(true)); CHECK(b.isOpen()); CHECK(b.button(false)); CHECK(b.isOpen() && b.host.actions.isEmpty()); }
    { reset(); Bench b; withNotch(b); // a window dropped on it does not open it
      b.move(640, 300); b.button(true); b.move(640, 5); b.wait(500); CHECK(!b.isOpen()); b.button(false);
      b.move(642, 5); b.wait(800); CHECK(!b.isOpen()); b.move(640, 300); b.move(640, 5); b.wait(500); CHECK(b.isOpen()); }
    { reset(); Bench b; withNotch(b); // opened from the keyboard, it does not close by itself
      b.move(100, 700); b.shortcut(); b.wait(2500); CHECK(b.isOpen()); }
    { reset(); Bench b; withNotch(b); // in game it stays shown but ignores the mouse
      s_Relative = SDL_TRUE; b.move(640, 10); b.wait(800); CHECK(!b.isOpen() && b.controller.menu().isIsland());
      CHECK(!b.button(true)); CHECK(!b.button(false)); }
    { reset(); Bench b; withNotch(b); // info hidden: nothing left on screen, but the notch still opens
      b.shortcut(); b.wait(600); b.settings(); b.clickOn(NotchMenu::Action::ToggleIsland);
      CHECK(b.host.actions == QVector<NotchMenu::Action>{NotchMenu::Action::ToggleIsland});
      b.host.status.island = false; b.shortcut(); b.wait(1500); CHECK(!b.isOpen() && !b.controller.menu().isVisible());
      b.move(640, 300); b.move(500, 10); b.wait(800); CHECK(!b.isOpen()); b.move(640, 10); b.wait(500); CHECK(b.isOpen()); }
    { reset(); Bench b; withNotch(b); // switching applications leaves it at rest
      b.shortcut(); b.window(SDL_WINDOWEVENT_FOCUS_LOST); b.wait(100); CHECK(!b.isOpen() && b.controller.menu().isIsland()); }
    { reset(); Bench b; b.shortcut(); b.wait(600); b.settings(); // without a notch, the setting does not exist
      b.clickOn(NotchMenu::Action::ToggleIsland); CHECK(b.host.actions.isEmpty()); }

    { reset(); Bench b; // Cmd + Control opens then closes
      CHECK(!b.key(SDL_SCANCODE_LGUI, true)); CHECK(!b.key(SDL_SCANCODE_RCTRL, true)); b.wait(80);
      CHECK(b.key(SDL_SCANCODE_LGUI, false)); CHECK(b.isOpen()); CHECK(b.key(SDL_SCANCODE_RCTRL, false));
      b.wait(500); b.shortcut(); CHECK(!b.isOpen() && b.host.closed == 1);
      CHECK(!b.key(SDL_SCANCODE_A, true)); CHECK(!b.key(SDL_SCANCODE_A, false)); }
    { reset(); Bench b; // Cmd + Control + F, long press or click: not the menu
      b.key(SDL_SCANCODE_LGUI, true); b.key(SDL_SCANCODE_LCTRL, true); b.key(SDL_SCANCODE_F, true); b.key(SDL_SCANCODE_F, false);
      b.key(SDL_SCANCODE_LCTRL, false); b.key(SDL_SCANCODE_LGUI, false); CHECK(!b.isOpen());
      b.shortcut(900); CHECK(!b.isOpen());
      b.key(SDL_SCANCODE_LGUI, true); b.key(SDL_SCANCODE_LCTRL, true); b.button(true); b.button(false);
      b.key(SDL_SCANCODE_LCTRL, false); b.key(SDL_SCANCODE_LGUI, false); CHECK(!b.isOpen());
      b.shortcut(); CHECK(b.isOpen()); }

    { reset(); Bench b; // settings leave the menu open, shortcuts close it before acting
      b.shortcut(); b.wait(600); b.settings(); b.clickOn(NotchMenu::Action::ToggleStats); CHECK(b.isOpen());
      b.clickOn(NotchMenu::Action::ClosePage); b.wait(600); b.more();
      b.clickOn(NotchMenu::Action::TaskView); CHECK(!b.isOpen() && b.host.closed == 1);
      CHECK((b.host.actions == QVector<NotchMenu::Action>{NotchMenu::Action::ToggleStats, NotchMenu::Action::TaskView})); }
    { reset(); Bench b; // click outside: closes, and nothing reaches Windows
      b.shortcut(); b.wait(600); b.move(100, 700); CHECK(b.button(true)); CHECK(!b.isOpen()); CHECK(b.button(false));
      CHECK(!b.button(true)); CHECK(!b.button(false)); CHECK(b.host.actions.isEmpty()); }
    { reset(); Bench b; // pressing a button then releasing elsewhere cancels
      b.shortcut(); b.wait(600); QPointF p = b.controller.positionOf(NotchMenu::Action::Quit);
      b.move(p.x(), p.y()); b.button(true); b.move(640, 20); b.button(false); CHECK(b.host.actions.isEmpty() && b.isOpen()); }
    { reset(); Bench b; // from the keyboard
      b.shortcut(); b.wait(600); b.more(); CHECK(b.key(SDL_SCANCODE_RIGHT, true)); CHECK(b.key(SDL_SCANCODE_RIGHT, false));
      b.key(SDL_SCANCODE_RIGHT, true); b.key(SDL_SCANCODE_RIGHT, false);
      CHECK(b.key(SDL_SCANCODE_RETURN, true)); CHECK(!b.isOpen()); CHECK(b.key(SDL_SCANCODE_RETURN, false));
      CHECK(b.host.actions == QVector<NotchMenu::Action>{NotchMenu::Action::ShowDesktop});
      b.shortcut(); CHECK(b.isOpen()); CHECK(b.key(SDL_SCANCODE_ESCAPE, true)); CHECK(!b.isOpen()); CHECK(b.key(SDL_SCANCODE_ESCAPE, false)); }
    { reset(); Bench b; // the original shortcuts still get through
      b.shortcut(); CHECK(!b.key(SDL_SCANCODE_Q, true, KMOD_LCTRL | KMOD_LALT | KMOD_LSHIFT)); CHECK(!b.isOpen()); }
    { reset(); Bench b; // switching applications closes everything
      b.shortcut(); b.window(SDL_WINDOWEVENT_FOCUS_LOST); CHECK(!b.isOpen() && !b.controller.menu().isVisible());
      CHECK(b.host.closed == 1); CHECK(b.controller.waitTimeout(1000) == 1000); }
    { reset(); Bench b; // once the animation is over, the menu stops working
      CHECK(b.controller.waitTimeout(1000) == 1000); b.shortcut(); CHECK(b.controller.waitTimeout(1000) == 8);
      b.wait(1500); CHECK(b.controller.waitTimeout(1000) == 100);
      b.shortcut(); b.wait(1500); CHECK(b.controller.waitTimeout(1000) == 1000); }

    { reset(); Bench b; // without a relay on the PC, mic, camera and files do not respond
      b.shortcut(); b.wait(600); b.more(); b.clickOn(NotchMenu::Action::ToggleMic); b.clickOn(NotchMenu::Action::SendFile);
      CHECK(b.isOpen() && b.host.actions.isEmpty());
      b.host.status.relay = true; b.wait(600); // the state is reread by itself
      b.clickOn(NotchMenu::Action::ToggleMic); CHECK(b.isOpen()); b.clickOn(NotchMenu::Action::SendFile); CHECK(!b.isOpen());
      CHECK((b.host.actions == QVector<NotchMenu::Action>{NotchMenu::Action::ToggleMic, NotchMenu::Action::SendFile})); }
    { reset(); Bench b; // the keyboard skips the greyed-out row
      b.shortcut(); b.wait(600); b.more();
      for (auto code : {SDL_SCANCODE_RIGHT, SDL_SCANCODE_UP, SDL_SCANCODE_RETURN}) { b.key(code, true); b.key(code, false); }
      CHECK(b.host.actions == QVector<NotchMenu::Action>{NotchMenu::Action::MouseDesktop}); }
    { reset(); Bench b; b.wait(1000); CHECK(!b.controller.menu().isShowingMode()); // nothing to say at first
      b.shortcut(); b.wait(600); b.clickOn(NotchMenu::Action::MouseGame); b.wait(500); // the menu makes way for the explanation
      CHECK(!b.isOpen() && b.controller.menu().isShowingMode() && b.host.closed == 1);
      b.controller.announce("One"); b.wait(500); CHECK(b.controller.menu().isShowingMode()); // the next message waits for its turn
      b.wait(3000); CHECK(b.controller.menu().isAnnouncing()); b.wait(4000); CHECK(!b.controller.menu().isVisible());
      b.host.status.desktopMouse = true; b.wait(300); CHECK(b.controller.menu().isShowingMode()); // a game that ends says it too
      b.shortcut(); CHECK(b.isOpen()); b.wait(600); b.clickOn(NotchMenu::Action::MouseDesktop); CHECK(b.isOpen()); // already there
      b.shortcut(); b.wait(4000); CHECK(!b.controller.menu().isVisible() && b.controller.waitTimeout(1000) == 1000); }
    { reset(); Bench b; // a message shows, takes no click, then goes away
      b.controller.announce("Screenshot ready to paste in Windows"); b.wait(700); CHECK(b.controller.menu().isVisible() && !b.isOpen());
      b.move(640, 20); CHECK(!b.button(true)); CHECK(!b.button(false)); b.move(640, 300);
      CHECK(b.controller.menu().isAnnouncing()); b.wait(3000); CHECK(!b.controller.menu().isVisible());
      CHECK(b.controller.waitTimeout(1000) == 1000);
      b.controller.announce("One"); b.shortcut(); CHECK(b.isOpen()); b.wait(4000); CHECK(b.isOpen()); }

    // A PC application wants the mic
    const NotchMenu::Question mic {"Discord wants your mic", true, false};
    auto notched = [&](Bench& b) { reset(); withNotch(b); };
    { Bench b; notched(b); b.controller.ask(mic); b.wait(800); // allowed: nothing reaches Windows, and the mouse goes back to it
      CHECK(b.controller.menu().isAsking() && b.host.opened == 0); CHECK(!b.move(640, 500)); CHECK(!b.button(true)); CHECK(!b.button(false));
      CHECK(b.move(640, 90)); CHECK(b.host.opened == 1); b.clickOn(NotchMenu::Action::Allow);
      CHECK(b.host.answers == QVector<bool>{true} && b.host.closed == 1); b.wait(1000); CHECK(b.controller.menu().isIsland()); }
    { windowed(); Bench b; b.wait(600); b.controller.ask(mic); b.wait(800); // refused, in a window
      b.clickOn(NotchMenu::Action::NotNow); CHECK(b.host.answers == QVector<bool>{false}); b.wait(1000); CHECK(b.controller.menu().isHandle()); }
    { Bench b; notched(b); b.controller.ask(mic); b.wait(5000); CHECK(b.controller.waitTimeout(1000) == 100); // it rests once shown
      b.move(640, 90); b.move(640, 500); CHECK(b.host.opened == 1 && b.host.closed == 1); // passing over it
      b.controller.ask({}); b.wait(1000); CHECK(b.controller.menu().isIsland() && b.host.answers.isEmpty()); } // the call is over
    { Bench b; notched(b); b.controller.ask(mic); b.wait(800); // pressed then released elsewhere, or a window dragged over it: no answer
      QPointF p = b.controller.positionOf(NotchMenu::Action::Allow); b.move(p.x(), p.y()); b.button(true); b.move(640, 600); CHECK(b.button(false));
      CHECK(b.host.answers.isEmpty()); b.move(640, 600); CHECK(!b.button(true)); CHECK(!b.move(p.x(), p.y())); CHECK(!b.button(false));
      CHECK(b.host.answers.isEmpty() && b.host.opened == b.host.closed); }
    { Bench b; notched(b); b.controller.ask(mic); b.wait(800); b.move(640, 90); // the menu goes first, then the question comes back
      b.shortcut(); CHECK(b.isOpen() && b.host.opened == 2 && b.host.closed == 1); b.wait(800); CHECK(b.isOpen());
      b.shortcut(); b.wait(300); CHECK(b.controller.menu().isAsking()); b.controller.announce("One"); b.wait(300); CHECK(b.controller.menu().isAnnouncing());
      b.wait(3500); CHECK(b.controller.menu().isAsking() && b.host.opened == b.host.closed); }
    { Bench b; notched(b); s_Relative = SDL_TRUE; b.controller.ask(mic); b.wait(300); // in game: a message, then the question once out of it
      CHECK(b.controller.menu().isAnnouncing()); b.wait(6000); CHECK(b.controller.menu().isIsland());
      s_Relative = SDL_FALSE; b.wait(300); CHECK(b.controller.menu().isAsking()); s_Relative = SDL_TRUE; b.wait(1000); CHECK(b.controller.menu().isIsland()); }

    { reset(); Bench b; // the menu opens small, and what is hidden cannot be clicked by accident
      b.shortcut(); b.wait(800); CHECK(!b.controller.menu().isExpanded());
      b.clickOn(NotchMenu::Action::TaskView); CHECK(b.host.actions.isEmpty() && !b.isOpen()); // below the small menu: that is outside
      b.shortcut(); b.wait(800); b.more(); CHECK(b.controller.menu().isExpanded() && b.isOpen()); b.more(); CHECK(!b.controller.menu().isExpanded());
      b.key(SDL_SCANCODE_RIGHT, true); b.key(SDL_SCANCODE_RETURN, true);
      CHECK(b.host.actions == QVector<NotchMenu::Action>{NotchMenu::Action::Snip}); }

    // The settings page
    auto inSettings = [&](Bench& b) { notched(b); b.shortcut(); b.wait(800); b.settings(); CHECK(b.controller.menu().isInPage()); };
    using A = NotchMenu::Action;
    { Bench b; inSettings(b); const NotchMenu& menu = b.controller.menu(); // nothing changed: nothing to apply
      b.clickOn(A::ApplySettings); CHECK(b.isOpen() && b.host.applied.isEmpty() && !menu.hasDraft());
      QPointF p = b.controller.positionOf(A::Bitrate); b.move(p.x(), p.y() + 20); b.button(true); b.move(1200, 700); b.wait(100); // held, the slider follows from afar
      CHECK(menu.draft().bitrate == 150 && menu.hasDraft()); b.move(100, 700); CHECK(menu.draft().bitrate == 5); b.move(640, 700); CHECK(b.button(false)); b.wait(300);
      CHECK(menu.draft().bitrate % 5 == 0 && menu.draft().bitrate > 60 && b.isOpen()); b.move(300, 300); CHECK(menu.draft().bitrate > 60);
      b.clickOn(A::Fps120); CHECK(menu.draft().fps == 120 && b.host.applied.isEmpty()); b.wait(400);
      const NotchMenu::Tuning wanted = menu.draft(); b.clickOn(A::ApplySettings);
      CHECK(b.host.applied == QVector<NotchMenu::Tuning>{wanted} && !b.isOpen() && b.host.closed == 1 && menu.isWorking());
      b.wait(6000); CHECK(menu.isWorking() && !menu.isWorkDone()); b.shortcut(); b.move(640, 10); b.wait(900); CHECK(!b.isOpen() && menu.isWorking()); // busy: it does not open
      b.controller.announce("One"); b.move(640, 500); b.host.status.tuning = wanted; b.controller.workDone(); CHECK(menu.isWorkDone()); b.wait(1500); CHECK(menu.isWorkDone());
      b.wait(1000); CHECK(menu.isAnnouncing()); b.wait(4000); CHECK(menu.isIsland()); b.shortcut(); CHECK(b.isOpen() && !menu.isInPage()); }
    { Bench b; inSettings(b); const NotchMenu& menu = b.controller.menu(); // undo, back, and the way out
      b.clickOn(A::Size1080); b.clickOn(A::Fps30); b.wait(400); CHECK(menu.draft().size == 1080 && menu.draft().bitrate == 60); b.clickOn(A::UndoSettings); CHECK(!menu.hasDraft());
      b.clickOn(A::Fps30); b.key(SDL_SCANCODE_ESCAPE, true); b.key(SDL_SCANCODE_ESCAPE, false); CHECK(b.isOpen() && !menu.isInPage()); b.wait(800);
      b.settings(); CHECK(!menu.hasDraft()); b.clickOn(A::ClosePage); b.wait(800); CHECK(!menu.isInPage());
      b.key(SDL_SCANCODE_ESCAPE, true); CHECK(!b.isOpen() && b.host.applied.isEmpty()); }
    { Bench b; inSettings(b); const NotchMenu& menu = b.controller.menu(); // live settings act at once
      b.clickOn(A::ToggleSound); b.clickOn(A::ToggleScroll); b.clickOn(A::ToggleSharpText); CHECK(b.isOpen() && !menu.hasDraft()); // this PC has no sharp text
      CHECK((b.host.actions == QVector<A>{A::ToggleSound, A::ToggleScroll}));
      b.host.status.canSharpText = true; b.wait(600); b.clickOn(A::ToggleSharpText); CHECK(menu.draft().sharpText); }
    { Bench b; notched(b); b.host.status.autoBitrate = true; b.shortcut(); b.wait(800); b.settings(); const NotchMenu& menu = b.controller.menu(); // the bitrate follows, until a hand touches it
      b.clickOn(A::Fps120); CHECK(menu.draft().bitrate == 85); b.clickOn(A::Fps60); CHECK(!menu.hasDraft());
      for (auto code : {SDL_SCANCODE_UP, SDL_SCANCODE_LEFT, SDL_SCANCODE_LEFT}) { b.key(code, true); b.key(code, false); }
      CHECK(menu.draft().bitrate == 50); b.clickOn(A::Fps120); CHECK(menu.draft().bitrate == 50); }
    { Bench b; notched(b); b.move(640, 10); b.wait(1200); b.settings(); CHECK(b.isOpen()); b.clickOn(A::Fps120); // opened by the pointer: changes keep it open
      b.move(100, 700); b.wait(2000); CHECK(b.isOpen()); b.clickOn(A::UndoSettings); b.move(100, 700); b.wait(1500); CHECK(!b.isOpen()); }
    { Bench b; inSettings(b); for (auto code : {SDL_SCANCODE_RIGHT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_RETURN}) { b.key(code, true); b.key(code, false); } // from the keyboard alone
      b.wait(100); CHECK(b.host.applied.size() == 1 && b.host.applied.value(0).bitrate == 65); }

    // Something useful is hidden by the notch: the picture slides down
    { Bench b; notched(b); b.controller.setRoomWanted(true); b.wait(40); CHECK(b.host.picture > 0 && b.host.picture < 32 && b.controller.waitTimeout(1000) == 8);
      b.wait(600); CHECK(b.host.picture == 32 && b.host.settled == 1 && b.controller.pictureOffset() == 32 && b.controller.waitTimeout(1000) >= 100);
      b.controller.setRoomWanted(false); b.wait(700); CHECK(b.host.picture == 0 && b.host.settled == 2); }
    { Bench b; notched(b); b.move(640, 400); b.button(true); b.controller.setRoomWanted(true); b.wait(600); CHECK(b.host.picture == 0); // never during a drag
      b.button(false); b.wait(600); CHECK(b.host.picture == 32); }
    { Bench b; notched(b); b.move(640, 10); CHECK(b.wheel(0.6f)); CHECK(b.wheel(0.6f)); b.wait(700); // two fingers on the notch
      CHECK(b.host.picture == 32 && !b.isOpen()); b.move(200, 12); CHECK(b.wheel(-1.5f)); b.wait(700); CHECK(b.host.picture == 0);
      b.move(640, 400); b.wait(300); CHECK(!b.wheel(3)); b.wait(600); CHECK(b.host.picture == 0); }
    { Bench b; notched(b); b.move(640, 10); b.wheel(2); b.wait(100); CHECK(b.wheel(-0.5f)); CHECK(b.wheel(-5)); b.wait(700); CHECK(b.host.picture == 32); } // one movement, one change
    { Bench b; notched(b); b.controller.setRoomWanted(true); b.wait(600); // put back up by hand: until the next time
      b.key(SDL_SCANCODE_LGUI, true); b.key(SDL_SCANCODE_LCTRL, true); CHECK(b.key(SDL_SCANCODE_UP, true)); CHECK(b.key(SDL_SCANCODE_UP, false));
      b.key(SDL_SCANCODE_LCTRL, false); b.key(SDL_SCANCODE_LGUI, false); b.wait(700); CHECK(b.host.picture == 0 && !b.isOpen());
      b.controller.setRoomWanted(false); b.wait(100); b.controller.setRoomWanted(true); b.wait(700); CHECK(b.host.picture == 32); }
    { Bench b; notched(b); b.shortcut(); b.wait(800); b.clickOn(NotchMenu::Action::Snip); b.wait(500); CHECK(b.host.picture == 32); // at once, then the PC decides
      b.controller.setRoomWanted(true); b.wait(4000); CHECK(b.host.picture == 32); b.controller.setRoomWanted(false); b.wait(700); CHECK(b.host.picture == 0); }
    { Bench b; notched(b); b.shortcut(); b.wait(800); b.clickOn(NotchMenu::Action::Snip); b.wait(3000); CHECK(b.host.picture == 0); } // an old companion: back up by itself
    { windowed(); Bench b; b.wait(600); b.controller.setRoomWanted(true); b.wait(700); CHECK(b.host.picture == 0); } // no notch, nothing to clear

    // Beside the island, its sides fold away; the real notch still opens the menu
    { Bench b; notched(b); const int edge = 640 + b.controller.menu().islandWidth() / 2;
      b.move(edge + 30, 12); b.wait(600); CHECK(b.controller.menu().isTucked()); b.move(edge - 20, 12); CHECK(!b.button(true)); CHECK(!b.button(false));
      b.wait(800); CHECK(!b.isOpen()); b.move(640, 300); b.wait(600); CHECK(!b.controller.menu().isTucked() && b.controller.menu().isIsland());
      b.move(edge - 20, 12); b.wait(500); CHECK(b.isOpen()); }
    { Bench b; notched(b); const int edge = 640 + b.controller.menu().islandWidth() / 2;
      b.move(edge + 30, 12); b.wait(600); b.move(640, 12); b.wait(500); CHECK(b.isOpen()); }

    // News of the PC come one after the other, and wait while something else is shown
    const NotchCard song {NotchCard::Kind::Music, "Player", "One", "Band", {}, {}}, other {NotchCard::Kind::Music, "Player", "Two", "Band", {}, {}};
    const NotchCard mail {NotchCard::Kind::Notification, "Mail", "Hello", "", {}, {}}, file {NotchCard::Kind::File, "", "a.pdf", "", {}, "/tmp/a.pdf"};
    { Bench b; notched(b); b.wait(4000); const NotchMenu& menu = b.controller.menu();
      b.controller.showCard(mail); b.controller.showCard(file); b.wait(600); CHECK(menu.isShowingCard() && menu.card().title == "Hello");
      b.wait(5500); CHECK(menu.isShowingCard() && menu.card().title == "a.pdf"); b.wait(6000); CHECK(menu.isIsland()); }
    { Bench b; notched(b); b.wait(4000); const NotchMenu& menu = b.controller.menu(); // skipping tracks changes the card at once, an old one is forgotten
      b.controller.showCard(song); b.wait(600); b.controller.showCard(other); b.wait(40); CHECK(menu.isShowingCard() && menu.card().title == "Two"); b.wait(5000); CHECK(menu.isIsland());
      b.shortcut(); b.controller.showCard(song); b.controller.showCard(mail); b.wait(6000); CHECK(b.isOpen()); b.shortcut(); b.wait(600); CHECK(menu.isShowingCard() && menu.card().title == "Hello"); }
    { Bench b; notched(b); b.wait(4000); const NotchMenu& menu = b.controller.menu(); // under the cursor it stays and the menu does not open; a click shows the file
      b.controller.showCard(file); b.wait(400); b.move(640, 60); b.wait(9000); CHECK(menu.isShowingCard() && !b.isOpen());
      CHECK(b.button(true)); CHECK(b.button(false)); CHECK(b.host.clicked == QStringList("/tmp/a.pdf") && !b.isOpen()); b.move(640, 400); b.wait(800); CHECK(menu.isIsland()); }
    { Bench b; notched(b); b.wait(4000); b.controller.showCard(file); b.wait(400); b.move(640, 400); CHECK(!b.button(true)); CHECK(!b.button(false)); } // beside it, Windows gets the click
    { Bench b; notched(b); b.wait(4000); s_Relative = SDL_TRUE; b.controller.showCard(file); b.wait(400); CHECK(!b.button(true)); CHECK(!b.button(false)); reset(); } // nor in game
    { Bench b; notched(b); b.wait(4000); b.controller.ask({"Discord wants your mic", true, false}); b.wait(600); b.controller.showCard(mail); b.wait(600);
      CHECK(b.controller.menu().isAsking()); b.clickOn(NotchMenu::Action::Allow); b.move(640, 400); b.wait(900); CHECK(b.controller.menu().isShowingCard()); }

    // The music has its buttons in the menu, only while there is some
    PcMusic playing; playing.app = "Player"; playing.title = "One"; playing.playing = playing.next = true; playing.duration = 100;
    { Bench b; notched(b); b.shortcut(); b.wait(800); const int before = b.host.actions.size(); b.clickOn(NotchMenu::Action::PlayPause); CHECK(b.host.actions.size() == before);
      b.controller.setMusic(playing); b.wait(700); b.clickOn(NotchMenu::Action::PlayPause); b.clickOn(NotchMenu::Action::PreviousTrack); b.clickOn(NotchMenu::Action::NextTrack);
      CHECK(b.isOpen() && b.host.actions.size() == before + 2 && b.host.actions.value(before) == NotchMenu::Action::PlayPause && b.host.actions.value(before + 1) == NotchMenu::Action::NextTrack);
      b.more(); b.clickOn(NotchMenu::Action::StartMenu); CHECK(b.host.actions.last() == NotchMenu::Action::StartMenu); } // the rest moved down with it
    { Bench b; notched(b); b.controller.setMusic(playing); b.wait(900); CHECK(b.controller.menu().bars().bars.size() == 4); playing.playing = false; b.controller.setMusic(playing); b.wait(900); CHECK(b.controller.menu().bars().bars.isEmpty()); }

    // The page about the PC: measured only while it is seen, and it leads to the settings
    { Bench b; notched(b); b.host.status.tuning.bitrate = 80; b.host.status.verdict = {Verdict::Place::Network, "Slow", "", Verdict::Fix::LowerBitrate, true};
      b.shortcut(); b.wait(800); const NotchMenu& menu = b.controller.menu(); CHECK(b.host.watched == 0); b.clickOn(NotchMenu::Action::OpenHealth); b.wait(900);
      CHECK(menu.isInHealth() && b.host.watched == 1); b.clickOn(NotchMenu::Action::FixIt); b.wait(900); CHECK(menu.isInPage() && !menu.isInHealth() && b.host.watched == 0);
      CHECK(menu.draft().bitrate == 40 && b.host.applied.isEmpty()); b.clickOn(NotchMenu::Action::ApplySettings); CHECK(b.host.applied.size() == 1); }
    { Bench b; notched(b); b.shortcut(); b.wait(800); b.clickOn(NotchMenu::Action::OpenHealth); b.wait(900); b.key(SDL_SCANCODE_ESCAPE, true); b.key(SDL_SCANCODE_ESCAPE, false);
      CHECK(b.isOpen() && !b.controller.menu().isInPage()); b.wait(900); b.clickOn(NotchMenu::Action::OpenHealth); b.wait(900); b.shortcut(); b.wait(600); CHECK(!b.isOpen() && b.host.watched == 0); }

    // In game, the last seconds can be kept, from the menu or without leaving the game
    { Bench b; notched(b); b.host.status.canClip = true; b.host.status.desktopMouse = false; b.shortcut(); b.wait(800); b.clickOn(NotchMenu::Action::SaveClip);
      CHECK(b.host.actions.value(b.host.actions.size() - 1) == NotchMenu::Action::SaveClip && !b.isOpen()); }
    for (const bool possible : {true, false}) {
      Bench b; notched(b); b.host.status.canClip = possible; b.key(SDL_SCANCODE_LGUI, true); b.key(SDL_SCANCODE_LCTRL, true);
      SDL_Event e = {}; e.type = SDL_KEYDOWN; e.key.timestamp = s_Now; e.key.state = SDL_PRESSED; e.key.keysym.scancode = SDL_SCANCODE_C; e.key.keysym.sym = SDLK_c;
      CHECK(b.controller.handleEvent(e) == possible); b.key(SDL_SCANCODE_LCTRL, false); b.key(SDL_SCANCODE_LGUI, false); b.wait(300);
      CHECK(!b.isOpen() && b.host.actions.size() == (possible ? 1 : 0)); }

    // In a corner of the Mac: a word about how to come back, then nothing
    { windowed(); Bench b; b.wait(600); b.controller.setMini(true); b.wait(300); CHECK(b.controller.menu().isAnnouncing()); b.wait(6000); CHECK(!b.controller.menu().isVisible());
      b.controller.showCard(mail); b.controller.ask({"Discord wants your mic", true, false}); b.move(640, 4); b.wait(2000); CHECK(!b.controller.menu().isVisible() && !b.isOpen());
      b.controller.setMini(false); b.wait(900); CHECK(b.controller.menu().isHandle() || b.controller.menu().isAsking()); }

    std::printf(s_Failures ? "%d failure(s)\n" : "Gestures: all good\n", s_Failures);
    return s_Failures != 0;
}
