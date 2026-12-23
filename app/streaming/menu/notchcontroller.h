#pragma once

#include "notchlayer.h"
#include "notchmenu.h"

#include "SDL_compat.h"

#include <QSet>

// What the menu asks of the current session
class NotchHost
{
public:
    virtual ~NotchHost() = default;

    // Gives the mouse and keyboard back to the Mac, then takes them again as before
    virtual void menuOpened() = 0;
    virtual void menuClosed() = 0;

    virtual NotchMenu::Status menuStatus() = 0;
    virtual int menuLatency() = 0; // in ms, -1 if unknown
    virtual bool isDesktopMode() = 0;
    virtual void menuAction(NotchMenu::Action action) = 0;
    // Restarts the picture with these settings; NotchController::workDone() when it is back
    virtual void applyTuning(const NotchMenu::Tuning& tuning) = 0;
    // PickInput, PickOutput or PickCamera, among those of the status; empty: the one of macOS
    virtual void deviceChosen(NotchMenu::Action list, const QString& device) = 0;
    virtual int advisedBitrate(const NotchMenu::Tuning& tuning) = 0; // in Mbps
    // The page about the PC is on screen: its figures are worth measuring
    virtual void healthWatched(bool watched) = 0;
    virtual void cardClicked(const NotchCard& card) = 0;
    virtual void questionAnswered(bool allowed) = 0;
    // The picture slides below the notch: the mouse must follow
    virtual void pictureMoved(int points, bool settled) = 0;
};

// Connects SDL events to the menu. Use from the main thread.
class NotchController
{
public:
    NotchController(SDL_Window* window, NotchHost* host);
    ~NotchController();

    // Returns true when the event is for the menu and must not go to the PC
    bool handleEvent(const SDL_Event& event);
    void tick();
    // Brief message under the notch. While a mode is being explained, it waits for its turn.
    void announce(const QString& text, Uint32 durationMs = 2600);
    // News of the PC, one after the other
    void showCard(const NotchCard& card);
    void setMusic(const PcMusic& music) { m_Menu.setMusic(music); }
    // The picture is in a corner of the Mac: only short messages are left
    void setMini(bool mini);
    // Call on each round: stays on screen until answered, or until an empty question withdraws it
    void ask(const NotchMenu::Question& question);
    // The PC shows something useful behind the notch. Call on each round.
    void setRoomWanted(bool wanted);
    // The picture is back with the new settings
    void showWork(const QString& title, const QString& detail);
    void workDone();
    // See NotchLayer
    void freezePicture() { m_Layer.freezePicture(); }
    void holdPicture() { m_Layer.holdPicture(); }
    void releasePicture() { m_Layer.releasePicture(); }
    double pictureOffset() const { return m_Offset; }
    // Call when the displayed state may have changed
    void refresh();
    int waitTimeout(int idleTimeout) const;

    const NotchMenu& menu() const { return m_Menu; }

    // For the demo and tests: acts as if the screen had a notch
    void pretendNotch(double width, double height);

    // For the demo and tests: where a button is in the window
    QPointF positionOf(NotchMenu::Action action, int slot = 0) const;

private:
    bool handleKey(const SDL_KeyboardEvent& event);
    bool handleButton(const SDL_MouseButtonEvent& event);
    bool handleMotion(const SDL_MouseMotionEvent& event);
    void openMenu();
    void closeMenu(bool immediately = false);
    void run(NotchMenu::Action action);
    void watchEdge(int x, int y, bool buttonDown);
    void watchEdgeFromScreen();
    void stopPeeking();
    void showQuestion();
    void showNextCard(Uint32 ticks);
    void keepCardUnderCursor(Uint32 ticks);
    bool isOnCard(int x, int y) const;
    bool handleWheel(const SDL_MouseWheelEvent& event);
    void setRoomByHand(bool wanted);
    void movePicture(double seconds, Uint32 ticks);
    void tuckIsland(const QPointF& point);
    void enterQuestion(bool inside);
    void refreshNotch();
    bool isWindowed() const;
    void refreshIsland(Uint32 ticks);
    void refreshBattery(Uint32 ticks);
    void closeWhenLeft(Uint32 ticks);
    bool isHoverable() const;
    void updateCursor(bool overItem);
    void followMode(Uint32 ticks);
    QRectF canvasRect() const;
    QPointF toCanvas(int x, int y) const;

    SDL_Window* m_Window;
    NotchHost* m_Host;
    NotchLayer m_Layer;
    NotchMenu m_Menu;

    Uint64 m_LastTick;
    Uint32 m_PeekStart;
    Uint32 m_LastLatency;
    Uint32 m_LastBattery = 0;
    Uint32 m_NoticeEnd;
    Uint32 m_LastIsland;
    Uint32 m_LeftSince;
    double m_PretendWidth;
    double m_PretendHeight;
    bool m_OpenedByPointer;
    bool m_Greeted;
    bool m_LowPowerKnown;
    bool m_WasWindowed;
    bool m_EdgeIgnored; // clicked at the top of the screen: it is for Windows
    bool m_Shown;
    int m_Mode; // mouse mode already told: -1 before the first look, then 0 or 1
    QString m_NextNotice;
    Uint32 m_NextNoticeMs;
    struct WaitingCard {
        NotchCard card;
        Uint32 since;
    };
    QVector<WaitingCard> m_Cards;
    bool m_HealthWatched = false;
    bool m_Mini = false;
    NotchMenu::Question m_Question;
    // The picture slides down when Windows shows something behind the notch, or when asked by hand
    bool m_RoomWanted;
    bool m_RoomRefused; // put back up by hand: not again for this time
    bool m_RoomByHand;
    Uint32 m_RoomUntil;
    double m_Offset;
    double m_OffsetSpeed;
    double m_WheelSum;
    Uint32 m_WheelLast;
    bool m_WheelDone;
    bool m_InQuestion; // the cursor is on it: the Mac keeps the mouse

    // Cmd + Control pressed then released with nothing else
    QSet<int> m_HeldKeys;
    bool m_ShortcutArmed;
    Uint32 m_ShortcutStart;

    // What was pressed for the menu must not be released on the PC
    QSet<int> m_SwallowedKeys;
    QSet<int> m_SwallowedButtons;

    SDL_Cursor* m_ArrowCursor;
    SDL_Cursor* m_HandCursor;
};
