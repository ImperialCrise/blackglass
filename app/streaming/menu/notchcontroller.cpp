#include "notchcontroller.h"
#include "settings/phrases.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

static const Uint32 PEEK_DELAY_MS = 110;
static const Uint32 PEEK_DURATION_MS = 450;
static const Uint32 SHORTCUT_MAX_MS = 700;
static const Uint32 LATENCY_INTERVAL_MS = 500;
static const Uint32 BATTERY_INTERVAL_MS = 2000;
static const Uint32 LOW_POWER_NOTICE_MS = 6000;
static const Uint32 HINT_NOTICE_MS = 5000;
static const Uint32 MODE_NOTICE_MS = 3200;
static const Uint32 WORK_DONE_MS = 2000;
static const Uint32 CARD_MS = 5000, MUSIC_CARD_MS = 3500;
static const Uint32 ADVICE_CARD_MS = 10000; // one has to think about it
static const Uint32 CARD_KEEP_MS = 900; // once the cursor leaves it
static const Uint32 CARD_STALE_MS = 20000, MUSIC_STALE_MS = 4000;
static const int MOST_CARDS = 5;
static const Uint32 ISLAND_PEEK_MS = 280;
static const Uint32 ISLAND_INTERVAL_MS = 500;
static const Uint32 LEAVE_MS = 450;
static const double LEAVE_MARGIN = 28;
static const int FRAME_MS = 8;
// In a window, the cursor often crosses the bar on its way to the title bar
static const Uint32 HANDLE_DELAY_MS = 60;
static const Uint32 HANDLE_PEEK_MS = 300;
// Our own capture button: the picture goes down at once, before the PC says anything
static const Uint32 SNIP_ROOM_MS = 1500;
static const double WHEEL_STEP = 1.0;
static const Uint32 WHEEL_PAUSE_MS = 250;
// Next to the island, the cursor is after something behind it
static const double TUCK_REACH = 70;
static const double TUCK_KEEP_REACH = 150;
static const double TUCK_KEEP_HEIGHT = 56;
static const double NEAR_HALF_WIDTH = 180;
static const double NEAR_HEIGHT = 80;

// Notch area where the cursor is pushed, then area where it can stay without cancelling
static const int EDGE_HALF_WIDTH = 100;
static const int EDGE_HEIGHT = 1;
static const int EDGE_KEEP_HEIGHT = 18;

NotchController::NotchController(SDL_Window* window, NotchHost* host)
    : m_Window(window),
      m_Host(host),
      m_Layer(window),
      m_LastTick(SDL_GetPerformanceCounter()),
      m_PeekStart(0),
      m_LastLatency(0),
      m_NoticeEnd(0),
      m_LastIsland(0),
      m_LeftSince(0),
      m_PretendWidth(0),
      m_PretendHeight(0),
      m_OpenedByPointer(false),
      m_Greeted(false),
      m_LowPowerKnown(false),
      m_WasWindowed(false),
      m_EdgeIgnored(false),
      m_Shown(false),
      m_Mode(-1),
      m_NextNoticeMs(0),
      m_RoomWanted(false),
      m_RoomRefused(false),
      m_RoomByHand(false),
      m_RoomUntil(0),
      m_Offset(0),
      m_OffsetSpeed(0),
      m_WheelSum(0),
      m_WheelLast(0),
      m_WheelDone(false),
      m_InQuestion(false),
      m_ShortcutArmed(false),
      m_ShortcutStart(0),
      m_ArrowCursor(SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW)),
      m_HandCursor(SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND))
{
    m_Menu.setReducedMotion(NotchLayer::prefersReducedMotion());
    m_Menu.setAdvice([host](const NotchMenu::Tuning& tuning) { return host->advisedBitrate(tuning); });
}

NotchController::~NotchController()
{
    m_InQuestion = false;
    if (m_Offset != 0) {
        m_Layer.movePicture(0);
        m_Host->pictureMoved(0, false);
    }
    updateCursor(false);
    SDL_FreeCursor(m_HandCursor);
    SDL_FreeCursor(m_ArrowCursor);
}

QRectF NotchController::canvasRect() const
{
    int width, height;
    SDL_GetWindowSize(m_Window, &width, &height);
    double scale = std::min({1.0, width / double(NotchMenu::CANVAS_WIDTH), height / double(NotchMenu::CANVAS_HEIGHT)});
    double canvasWidth = NotchMenu::CANVAS_WIDTH * scale;
    return QRectF((width - canvasWidth) / 2, 0, canvasWidth, NotchMenu::CANVAS_HEIGHT * scale);
}

QPointF NotchController::toCanvas(int x, int y) const
{
    QRectF rect = canvasRect();
    double scale = NotchMenu::CANVAS_WIDTH / rect.width();
    return QPointF((x - rect.x()) * scale, y * scale);
}

QPointF NotchController::positionOf(NotchMenu::Action action, int slot) const
{
    QRectF rect = canvasRect();
    return rect.topLeft() + m_Menu.centerOf(action, slot) * (rect.width() / NotchMenu::CANVAS_WIDTH);
}

void NotchController::updateCursor(bool overItem)
{
    SDL_Cursor* cursor = overItem ? m_HandCursor : m_ArrowCursor;
    if (cursor != nullptr && SDL_GetCursor() != cursor) {
        SDL_SetCursor(cursor);
    }
}

void NotchController::pretendNotch(double width, double height)
{
    m_PretendWidth = width;
    m_PretendHeight = height;
}

bool NotchController::isWindowed() const
{
    return !(SDL_GetWindowFlags(m_Window) & SDL_WINDOW_FULLSCREEN);
}

void NotchController::refreshNotch()
{
    if (m_PretendHeight > 0) {
        m_Menu.setNotch(m_PretendWidth, m_PretendHeight);
    }
    else {
        // A window touching the top of the screen has no picture behind the notch
        m_Menu.setNotch(m_Layer.notchWidth(), isWindowed() ? 0 : m_Layer.topInset());
    }
}

void NotchController::refreshIsland(Uint32 ticks)
{
    m_LastIsland = std::max<Uint32>(ticks, 1);
    refreshNotch();

    const bool lowPower = NotchLayer::isLowPowerMode();
    if (!lowPower) {
        m_LowPowerKnown = false;
    }
    const bool windowed = isWindowed();
    const NotchMenu::Status status = m_Host->menuStatus();
    // In game mode the cursor cannot reach the bar: the shortcut is recalled once instead
    m_Menu.setHandle(windowed && status.desktopMouse && !m_Mini);
    if (windowed && !m_Mini && !m_WasWindowed && !status.desktopMouse) {
        announce(phrase("Cmd + Control opens the menu"), HINT_NOTICE_MS);
    }
    m_WasWindowed = windowed;
    if (m_Menu.hasHandle()) {
        // Drawn again regularly: the video engine may have put its view in front
        m_Menu.setStatus(status);
    }
    if (m_Menu.topInset() > 0) {
        m_Menu.setStatus(status);
        m_Menu.addLatency(m_Host->menuLatency());
        if (!m_Greeted) {
            m_Greeted = true;
            announce(phrase("Connected to %1").arg(status.title));
        }
    }
    if (lowPower && !m_LowPowerKnown && !m_Menu.isAnnouncing()) {
        m_LowPowerKnown = true;
        announce(phrase("Low Power Mode is on: the picture may stutter"), LOW_POWER_NOTICE_MS);
    }
}

void NotchController::refreshBattery(Uint32 ticks)
{
    m_LastBattery = ticks;
    int level = -1;
    const SDL_PowerState state = SDL_GetPowerInfo(nullptr, &level);
    const bool plugged = state == SDL_POWERSTATE_CHARGING || state == SDL_POWERSTATE_CHARGED;
    m_Menu.setBattery(plugged || state == SDL_POWERSTATE_ON_BATTERY ? level : -1, plugged);
}

bool NotchController::isHoverable() const
{
    // In game mode the mouse has no position: only the shortcut opens the menu
    if (SDL_GetRelativeMouseMode() || m_Mini) {
        return false;
    }
    // Another window may be in front of ours
    return !isWindowed() || (m_Menu.hasHandle() && (SDL_GetWindowFlags(m_Window) & SDL_WINDOW_INPUT_FOCUS));
}

// Opened by hovering the notch, the menu puts itself away when you leave
void NotchController::closeWhenLeft(Uint32 ticks)
{
    int x, y, windowX, windowY;
    const Uint32 buttons = SDL_GetGlobalMouseState(&x, &y);
    SDL_GetWindowPosition(m_Window, &windowX, &windowY);
    const QPointF point = toCanvas(x - windowX, y - windowY);
    const double middle = NotchMenu::CANVAS_WIDTH / 2.0;
    const QPointF closer(middle + std::copysign(std::max(0.0, std::abs(point.x() - middle) - LEAVE_MARGIN), point.x() - middle),
                         point.y() - LEAVE_MARGIN);
    // Above a window there is still something: its title bar, or another application
    const bool above = m_Menu.hasHandle() && point.y() < -LEAVE_MARGIN;
    if (buttons != 0 || (m_Menu.contains(closer) && !above)) {
        m_LeftSince = 0;
    }
    else if (m_LeftSince == 0) {
        m_LeftSince = std::max<Uint32>(ticks, 1);
    }
    else if (ticks - m_LeftSince >= LEAVE_MS) {
        closeMenu();
    }
}

void NotchController::ask(const NotchMenu::Question& question)
{
    if (question == m_Question) {
        return;
    }
    m_Question = question;
    if (!question.text.isEmpty()) {
        if (SDL_GetRelativeMouseMode()) {
            // In game the cursor cannot reach the buttons: the menu can
            announce(phrase("%1: Cmd + Control").arg(question.text), HINT_NOTICE_MS);
        }
    }
    else if (m_Menu.isAsking()) {
        enterQuestion(false);
        m_Menu.close();
    }
}

void NotchController::setRoomWanted(bool wanted)
{
    if (wanted != m_RoomWanted) {
        m_RoomWanted = wanted;
        m_RoomRefused = false;
        m_RoomUntil = 0; // the PC knows better from now on
    }
}

void NotchController::setRoomByHand(bool wanted)
{
    m_RoomByHand = wanted;
    m_RoomRefused = !wanted;
    m_RoomUntil = 0;
}

void NotchController::movePicture(double seconds, Uint32 ticks)
{
    if (m_RoomUntil != 0 && SDL_TICKS_PASSED(ticks, m_RoomUntil)) {
        m_RoomUntil = 0;
    }
    const bool wanted = m_RoomByHand || (m_RoomWanted && !m_RoomRefused) || m_RoomUntil != 0;
    const double target = wanted ? m_Menu.topInset() : 0;
    if (m_Offset == target && m_OffsetSpeed == 0) {
        if (m_Offset != 0) {
            m_Layer.movePicture(m_Offset); // the video engine may have rebuilt its view
        }
        return;
    }
    if (m_OffsetSpeed == 0 && (m_Offset == 0 || m_Offset == m_Menu.topInset()) && SDL_GetGlobalMouseState(nullptr, nullptr) != 0) {
        return; // never under something being dragged
    }

    // No bounce: a screen that wobbles is unpleasant
    if (NotchLayer::prefersReducedMotion()) {
        m_Offset = target;
        m_OffsetSpeed = 0;
    }
    for (double left = std::min(seconds, 0.034); left > 0; left -= 1 / 480.0) {
        const double step = std::min(left, 1 / 480.0);
        m_OffsetSpeed += (420 * (target - m_Offset) - 41 * m_OffsetSpeed) * step;
        m_Offset += m_OffsetSpeed * step;
    }
    const bool settled = std::abs(target - m_Offset) < 0.25 && std::abs(m_OffsetSpeed) < 6;
    if (settled) {
        m_Offset = target;
        m_OffsetSpeed = 0;
    }
    m_Layer.movePicture(m_Offset);
    m_Host->pictureMoved(std::lround(m_Offset), settled);
}

// Two fingers on the notch pull the picture down or push it back up
bool NotchController::handleWheel(const SDL_MouseWheelEvent& event)
{
    int x, y, windowX, windowY;
    SDL_GetGlobalMouseState(&x, &y);
    SDL_GetWindowPosition(m_Window, &windowX, &windowY);
    const QPointF point = toCanvas(x - windowX, y - windowY);
    if (m_Menu.isInSound()) {
        m_Menu.wheel(point, event.preciseY);
        return true;
    }
    const bool inStrip = m_Offset > 0 && point.y() <= m_Menu.topInset();
    const bool mine = m_Menu.isOpen() || m_InQuestion || (isHoverable() && (m_Menu.isOnNotch(point) || inStrip));
    if (m_Menu.topInset() <= 0 || !(mine || (m_WheelDone && event.timestamp - m_WheelLast < WHEEL_PAUSE_MS))) {
        return m_Menu.isOpen() || m_InQuestion;
    }

    if (event.timestamp - m_WheelLast >= WHEEL_PAUSE_MS) {
        m_WheelSum = 0;
        m_WheelDone = false;
    }
    m_WheelLast = event.timestamp;
    m_WheelSum += event.preciseY;
    if (!m_WheelDone && std::abs(m_WheelSum) >= WHEEL_STEP) {
        // The rest of the same movement does nothing more, and does not reach Windows
        m_WheelDone = true;
        setRoomByHand(m_WheelSum > 0);
    }
    if (!m_Menu.isOpen() && !m_InQuestion) {
        m_EdgeIgnored = true;
        stopPeeking();
    }
    return true;
}

void NotchController::tuckIsland(const QPointF& point)
{
    if (!m_Menu.isIsland()) {
        return;
    }
    const double beside = std::abs(point.x() - NotchMenu::CANVAS_WIDTH / 2.0) - m_Menu.islandWidth() / 2;
    const double height = m_Menu.topInset();
    if (m_Offset > 0) {
        m_Menu.setTucked(false); // nothing is behind it any more
    }
    else if (m_Menu.isTucked()) {
        m_Menu.setTucked(point.y() <= height + TUCK_KEEP_HEIGHT && beside <= TUCK_KEEP_REACH);
    }
    else if (isHoverable() && beside > 0 && beside <= TUCK_REACH && point.y() <= height + 6) {
        m_Menu.setTucked(true);
    }
}

void NotchController::setMini(bool mini)
{
    if (mini == m_Mini) {
        return;
    }
    closeMenu(true);
    enterQuestion(false);
    stopPeeking();
    m_Mini = mini;
    m_Cards.clear();
    m_LastIsland = 0;
    if (mini) {
        m_Menu.setHandle(false);
        announce(phrase("Double-click to come back"), HINT_NOTICE_MS);
    }
    else if (m_Menu.isAnnouncing()) {
        m_Menu.close();
    }
}

void NotchController::showCard(const NotchCard& card)
{
    if (m_Mini) {
        return;
    }
    if (card.kind == NotchCard::Kind::Music) {
        const auto old = [](const WaitingCard& waiting) { return waiting.card.kind == NotchCard::Kind::Music; };
        m_Cards.erase(std::remove_if(m_Cards.begin(), m_Cards.end(), old), m_Cards.end());
        if (m_Menu.isShowingCard() && m_Menu.card().kind == NotchCard::Kind::Music) {
            // Skipping through the tracks: the card just changes
            m_Menu.showCard(card);
            m_NoticeEnd = SDL_GetTicks() + MUSIC_CARD_MS;
            return;
        }
    }
    m_Cards.append({card, SDL_GetTicks()});
    if (m_Cards.size() > MOST_CARDS) {
        m_Cards.removeFirst();
    }
}

void NotchController::showNextCard(Uint32 ticks)
{
    if (m_Cards.isEmpty()) {
        return;
    }
    const auto stale = [ticks](const WaitingCard& waiting) {
        return ticks - waiting.since > (waiting.card.kind == NotchCard::Kind::Music ? MUSIC_STALE_MS : CARD_STALE_MS);
    };
    m_Cards.erase(std::remove_if(m_Cards.begin(), m_Cards.end(), stale), m_Cards.end());
    if (m_Cards.isEmpty() || m_Menu.isOpen() || m_Menu.isAnnouncing() || m_Menu.isShowingMode() || m_Menu.isWorking() || m_Menu.isAsking() ||
            m_Menu.isShowingCard() || m_Menu.isPeeking()) {
        return;
    }
    const NotchCard card = m_Cards.takeFirst().card;
    refreshNotch();
    m_Menu.showCard(card);
    m_NoticeEnd = ticks + (card.kind == NotchCard::Kind::Music ? MUSIC_CARD_MS : card.kind == NotchCard::Kind::AirDrop ? ADVICE_CARD_MS : CARD_MS);
}

bool NotchController::isOnCard(int x, int y) const
{
    return m_Menu.isShowingCard() && isHoverable() && m_Menu.contains(toCanvas(x, y));
}

// One may be reading it
void NotchController::keepCardUnderCursor(Uint32 ticks)
{
    int x, y, windowX, windowY;
    SDL_GetGlobalMouseState(&x, &y);
    SDL_GetWindowPosition(m_Window, &windowX, &windowY);
    const bool on = y >= windowY && isOnCard(x - windowX, y - windowY);
    if (on && !SDL_TICKS_PASSED(m_NoticeEnd, ticks + CARD_KEEP_MS)) {
        m_NoticeEnd = ticks + CARD_KEEP_MS;
    }
}

void NotchController::showQuestion()
{
    if (m_Mini || m_Menu.isShowingCard()) {
        return;
    }
    if (m_Question.text.isEmpty() || m_Menu.isOpen() || m_Menu.isAnnouncing() || m_Menu.isShowingMode() || m_Menu.isWorking() || SDL_GetRelativeMouseMode()) {
        return;
    }
    stopPeeking();
    refreshNotch();
    m_Menu.ask(m_Question);
}

// On the buttons, the mouse is for us; as soon as it leaves, Windows gets it back
void NotchController::enterQuestion(bool inside)
{
    if (inside == m_InQuestion) {
        return;
    }
    m_InQuestion = inside;
    if (inside) {
        m_Host->menuOpened();
    }
    else {
        updateCursor(false);
        m_Host->menuClosed();
    }
}

void NotchController::openMenu()
{
    if (m_Menu.isWorking()) {
        return; // the PC is not listening right now
    }
    m_NextNotice.clear();
    enterQuestion(false);
    m_PeekStart = 0;
    m_LeftSince = 0;
    m_OpenedByPointer = false;
    m_Host->menuOpened();
    refreshNotch();
    m_Menu.setStatus(m_Host->menuStatus());
    m_LastLatency = 0;
    refreshBattery(SDL_GetTicks());
    m_Menu.open();
}

void NotchController::closeMenu(bool immediately)
{
    if (!m_Menu.isOpen()) {
        return;
    }
    if (immediately) {
        m_Menu.hideNow();
        m_Layer.hide();
        m_Shown = false;
    }
    else {
        m_Menu.close();
    }
    updateCursor(false);
    m_Host->menuClosed();
    m_LastIsland = 0; // the mouse mode may have changed
}

void NotchController::announce(const QString& text, Uint32 durationMs)
{
    if (m_Menu.isShowingMode() || m_Menu.isWorking() || m_Menu.isShowingCard()) {
        m_NextNotice = text;
        m_NextNoticeMs = durationMs;
    }
    else if (!m_Menu.isOpen()) {
        enterQuestion(false);
        refreshNotch();
        m_Menu.announce(text);
        m_NoticeEnd = SDL_GetTicks() + durationMs;
    }
}

// Whoever changed it (the menu, a shortcut, a game that starts), say what is different
void NotchController::followMode(Uint32 ticks)
{
    const int mode = m_Host->isDesktopMode() ? 1 : 0;
    if (mode == m_Mode || m_Menu.isOpen() || m_Menu.isWorking() || m_Mini) {
        return;
    }
    if (std::exchange(m_Mode, mode) >= 0) {
        enterQuestion(false);
        refreshNotch();
        m_Menu.setStatus(m_Host->menuStatus());
        m_Menu.announceMode();
        m_NextNotice.clear();
        m_NoticeEnd = ticks + MODE_NOTICE_MS;
    }
}

static QString tuningText(const NotchMenu::Tuning& tuning)
{
    return phrase("%1 Mbps").arg(tuning.bitrate) + ", " + phrase("%1 fps").arg(tuning.fps);
}

void NotchController::showWork(const QString& title, const QString& detail)
{
    if (m_Menu.isOpen()) {
        closeMenu();
    }
    enterQuestion(false);
    refreshNotch();
    m_Menu.showWork(title, detail);
}

void NotchController::workDone()
{
    if (m_Menu.isWorking()) {
        const NotchMenu::Status status = m_Host->menuStatus();
        m_Menu.setStatus(status);
        m_Menu.finishWork(phrase("All set"), tuningText(status.tuning));
        m_NoticeEnd = SDL_GetTicks() + WORK_DONE_MS;
    }
}

void NotchController::refresh()
{
    if (m_Menu.isOpen() || m_Menu.topInset() > 0) {
        m_Menu.setStatus(m_Host->menuStatus());
    }
}

void NotchController::stopPeeking()
{
    m_PeekStart = 0;
    if (m_Menu.isPeeking()) {
        m_Menu.close();
    }
}

void NotchController::run(NotchMenu::Action action)
{
    if (m_Menu.tune(action)) {
        return;
    }
    switch (action) {
    case NotchMenu::Action::None:
        break;
    case NotchMenu::Action::ApplySettings: {
        const NotchMenu::Tuning tuning = m_Menu.draft();
        closeMenu();
        m_Menu.showWork(phrase("Applying…"), tuningText(tuning));
        m_Host->applyTuning(tuning);
        break;
    }
    case NotchMenu::Action::More:
        m_Menu.toggleMore();
        break;
    case NotchMenu::Action::FixIt:
        if (m_Menu.verdict().opensMacSettings()) {
            closeMenu();
            m_Host->menuAction(action);
        }
        else {
            m_Menu.proposeFix(m_Menu.verdict().fix);
        }
        break;
    case NotchMenu::Action::PreviousTrack:
    case NotchMenu::Action::PlayPause:
    case NotchMenu::Action::NextTrack:
        m_Host->menuAction(action); // the PC says what it does of it
        break;
    case NotchMenu::Action::Allow:
    case NotchMenu::Action::NotNow:
        ask({});
        m_Host->questionAnswered(action == NotchMenu::Action::Allow);
        break;
    case NotchMenu::Action::MouseDesktop:
    case NotchMenu::Action::MouseGame:
        // The menu makes way for the explanation, shown by followMode()
        if ((action == NotchMenu::Action::MouseDesktop) != m_Host->isDesktopMode()) {
            closeMenu();
        }
        m_Host->menuAction(action);
        break;
    case NotchMenu::Action::PickInput:
    case NotchMenu::Action::PickOutput:
    case NotchMenu::Action::PickCamera:
        m_Host->deviceChosen(action, m_Menu.pickedDevice());
        m_Menu.setStatus(m_Host->menuStatus());
        break;
    case NotchMenu::Action::ToggleKeyboard:
    case NotchMenu::Action::ToggleStats:
    case NotchMenu::Action::ToggleMic:
    case NotchMenu::Action::ToggleCamera:
    case NotchMenu::Action::ToggleScreenshots:
    case NotchMenu::Action::ToggleIsland:
    case NotchMenu::Action::ToggleSound:
    case NotchMenu::Action::ToggleScroll:
        // Settings: the menu stays open so the change can be seen
        m_Host->menuAction(action);
        m_Menu.setStatus(m_Host->menuStatus());
        break;
    case NotchMenu::Action::ToggleFullScreen:
    case NotchMenu::Action::MiniWindow:
    case NotchMenu::Action::SendFile:
    case NotchMenu::Action::Quit:
        // The window is about to change: no animation on top
        closeMenu(true);
        m_Host->menuAction(action);
        break;
    default:
        closeMenu();
        if (action == NotchMenu::Action::Snip && m_Menu.topInset() > 0) {
            m_RoomUntil = std::max<Uint32>(SDL_GetTicks() + SNIP_ROOM_MS, 1);
            m_RoomRefused = false;
        }
        m_Host->menuAction(action);
        break;
    }
}

bool NotchController::handleKey(const SDL_KeyboardEvent& event)
{
    const int code = event.keysym.scancode;
    const bool isGui = code == SDL_SCANCODE_LGUI || code == SDL_SCANCODE_RGUI;
    const bool isCtrl = code == SDL_SCANCODE_LCTRL || code == SDL_SCANCODE_RCTRL;
    bool toggle = false;

    if (event.state == SDL_PRESSED) {
        if (!event.repeat) {
            m_HeldKeys.insert(code);
            bool gui = m_HeldKeys.contains(SDL_SCANCODE_LGUI) || m_HeldKeys.contains(SDL_SCANCODE_RGUI);
            bool ctrl = m_HeldKeys.contains(SDL_SCANCODE_LCTRL) || m_HeldKeys.contains(SDL_SCANCODE_RCTRL);
            m_ShortcutArmed = (isGui || isCtrl) && gui && ctrl && m_HeldKeys.size() == 2;
            m_ShortcutStart = event.timestamp;

            // Cmd + Control + arrow: the picture goes below the notch, or back up
            if (gui && ctrl && (code == SDL_SCANCODE_DOWN || code == SDL_SCANCODE_UP) && m_Menu.topInset() > 0) {
                setRoomByHand(code == SDL_SCANCODE_DOWN);
                m_SwallowedKeys.insert(code);
                return true;
            }
            // Cmd + Control + C: the last seconds of the game, without leaving it
            if (gui && ctrl && event.keysym.sym == SDLK_c && m_Host->menuStatus().canClip) {
                m_SwallowedKeys.insert(code);
                m_Host->menuAction(NotchMenu::Action::SaveClip);
                return true;
            }
        }
    }
    else {
        // macOS does not always send the release of a key typed with Cmd
        if (isGui) {
            m_HeldKeys.clear();
        }
        else {
            m_HeldKeys.remove(code);
        }
        toggle = m_ShortcutArmed && (isGui || isCtrl) && event.timestamp - m_ShortcutStart <= SHORTCUT_MAX_MS;
        m_ShortcutArmed = false;
    }

    if (event.state == SDL_RELEASED && m_SwallowedKeys.remove(code)) {
        if (toggle) {
            m_Menu.isOpen() ? closeMenu() : openMenu();
        }
        return true;
    }

    if (toggle) {
        if (m_Menu.isOpen()) {
            closeMenu();
        }
        else {
            // menuOpened() already releases all keys on the PC
            openMenu();
        }
        return true;
    }

    if (!m_Menu.isOpen()) {
        return false;
    }

    // Moonlight's shortcuts remain usable
    const Uint16 mod = event.keysym.mod;
    if (event.state == SDL_PRESSED && (mod & KMOD_CTRL) && (mod & KMOD_ALT) && (mod & KMOD_SHIFT) &&
            code != SDL_SCANCODE_LSHIFT && code != SDL_SCANCODE_RSHIFT && !isCtrl &&
            code != SDL_SCANCODE_LALT && code != SDL_SCANCODE_RALT) {
        closeMenu(true);
        return false;
    }

    if (event.state == SDL_PRESSED) {
        m_OpenedByPointer = false;
        m_SwallowedKeys.insert(code);
        switch (code) {
        case SDL_SCANCODE_ESCAPE: m_Menu.isInPage() ? m_Menu.closePage() : closeMenu(); break;
        case SDL_SCANCODE_LEFT: m_Menu.keyPressed(NotchMenu::Key::Left); break;
        case SDL_SCANCODE_RIGHT: m_Menu.keyPressed(NotchMenu::Key::Right); break;
        case SDL_SCANCODE_UP: m_Menu.keyPressed(NotchMenu::Key::Up); break;
        case SDL_SCANCODE_DOWN: m_Menu.keyPressed(NotchMenu::Key::Down); break;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
        case SDL_SCANCODE_SPACE:
            if (!event.repeat) {
                run(m_Menu.keyPressed(NotchMenu::Key::Activate));
            }
            break;
        default: break;
        }
    }
    return true;
}

bool NotchController::handleButton(const SDL_MouseButtonEvent& event)
{
    if (event.which == SDL_TOUCH_MOUSEID) {
        return m_Menu.isOpen();
    }

    if (m_InQuestion && event.state == SDL_PRESSED) {
        m_ShortcutArmed = false;
        m_SwallowedButtons.insert(event.button);
        if (event.button == SDL_BUTTON_LEFT) {
            m_Menu.pointerPressed(toCanvas(event.x, event.y));
        }
        return true;
    }

    if (event.state == SDL_PRESSED && event.button == SDL_BUTTON_LEFT && isOnCard(event.x, event.y)) {
        m_ShortcutArmed = false;
        m_SwallowedButtons.insert(event.button);
        const NotchCard card = m_Menu.card();
        m_Menu.close();
        if (!card.path.isEmpty() || card.kind == NotchCard::Kind::AirDrop) {
            m_Host->cardClicked(card);
        }
        return true;
    }

    if (event.state == SDL_PRESSED && !m_Menu.isOpen() && !m_Menu.isAsking() && event.button == SDL_BUTTON_LEFT &&
            isHoverable() && (m_Menu.isOnNotch(toCanvas(event.x, event.y)) || m_Menu.isOnHandle(toCanvas(event.x, event.y)))) {
        // Our notch or our bar covers Windows here: the click is for us
        m_ShortcutArmed = false;
        m_SwallowedButtons.insert(event.button);
        openMenu();
        m_OpenedByPointer = true;
        return true;
    }

    if (event.state == SDL_PRESSED) {
        m_ShortcutArmed = false;
        if (m_PeekStart != 0) {
            // A tab or button at the very top of Windows must stay clickable
            m_EdgeIgnored = true;
            stopPeeking();
        }
    }

    if (event.state == SDL_RELEASED && m_SwallowedButtons.remove(event.button)) {
        if ((m_Menu.isOpen() || m_Menu.isAsking()) && event.button == SDL_BUTTON_LEFT) {
            run(m_Menu.pointerReleased(toCanvas(event.x, event.y)));
        }
        return true;
    }

    if (!m_Menu.isOpen()) {
        return false;
    }

    if (event.state == SDL_PRESSED) {
        m_SwallowedButtons.insert(event.button);
        QPointF point = toCanvas(event.x, event.y);
        if (!m_Menu.contains(point)) {
            closeMenu();
        }
        else if (event.button == SDL_BUTTON_LEFT) {
            m_Menu.pointerPressed(point);
        }
    }
    return true;
}

bool NotchController::handleMotion(const SDL_MouseMotionEvent& event)
{
    if (m_Menu.isOpen()) {
        m_Menu.pointerMoved(toCanvas(event.x, event.y));
        updateCursor(m_Menu.isOverItem());
        return true;
    }
    if (m_Menu.isAsking()) {
        // Something dragged across it goes on its way
        const QPointF point = toCanvas(event.x, event.y);
        if (event.state == 0 || !m_SwallowedButtons.isEmpty()) {
            enterQuestion(m_Menu.contains(point) || !m_SwallowedButtons.isEmpty());
        }
        m_Menu.pointerMoved(m_InQuestion ? point : QPointF(-1, -1));
        if (m_InQuestion) {
            updateCursor(m_Menu.isOverItem());
        }
        return m_InQuestion;
    }

    watchEdge(event.x, event.y, event.state != 0);
    return false;
}

void NotchController::watchEdge(int x, int y, bool buttonDown)
{
    const QPointF point = toCanvas(x, y);
    m_Menu.setNear(isHoverable() && m_Menu.hasHandle() && point.y() >= 0 && point.y() <= NEAR_HEIGHT &&
                   std::abs(point.x() - NotchMenu::CANVAS_WIDTH / 2.0) <= NEAR_HALF_WIDTH);
    tuckIsland(point);
    if (!isHoverable() || m_Menu.isWorking() || m_Menu.isShowingCard()) {
        stopPeeking();
        return;
    }

    const bool notch = m_Menu.topInset() > 0, handle = m_Menu.hasHandle();
    int width;
    SDL_GetWindowSize(m_Window, &width, nullptr);
    bool inside = notch ? m_Menu.isOnNotch(point)
                : handle ? m_Menu.isOnHandle(point)
                         : std::abs(x - width / 2) <= EDGE_HALF_WIDTH &&
                           y <= (m_PeekStart != 0 ? EDGE_KEEP_HEIGHT : EDGE_HEIGHT);
    if (!inside) {
        m_EdgeIgnored = false;
        stopPeeking();
    }
    else if (buttonDown) {
        // A window dropped on the island or the bar must not open it
        m_EdgeIgnored = m_EdgeIgnored || notch || handle;
        stopPeeking();
    }
    else if (m_PeekStart == 0 && !m_EdgeIgnored) {
        m_PeekStart = std::max<Uint32>(SDL_GetTicks(), 1);
    }
}

// Above the window, at notch height, SDL no longer reports movements
void NotchController::watchEdgeFromScreen()
{
    int x, y, windowX, windowY;
    Uint32 buttons = SDL_GetGlobalMouseState(&x, &y);
    SDL_GetWindowPosition(m_Window, &windowX, &windowY);
    watchEdge(x - windowX, y - windowY, buttons != 0);
}

bool NotchController::handleEvent(const SDL_Event& event)
{
    switch (event.type) {
    case SDL_KEYDOWN:
    case SDL_KEYUP:
        return handleKey(event.key);
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
        return handleButton(event.button);
    case SDL_MOUSEMOTION:
        return handleMotion(event.motion);
    case SDL_MOUSEWHEEL:
        return handleWheel(event.wheel);
    case SDL_WINDOWEVENT:
        if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
            m_HeldKeys.clear();
            m_SwallowedKeys.clear();
            m_SwallowedButtons.clear();
            m_ShortcutArmed = false;
            stopPeeking();
            enterQuestion(false);
            closeMenu(true);
        }
        else if (event.window.event == SDL_WINDOWEVENT_LEAVE && m_Menu.isAsking()) {
            enterQuestion(false);
            m_Menu.pointerMoved(QPointF(-1, -1));
        }
        else if (event.window.event == SDL_WINDOWEVENT_LEAVE && !m_Menu.isOpen()) {
            watchEdgeFromScreen();
        }
        else if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
            m_LastIsland = 0; // full screen may have just changed
            m_RoomByHand = false;
        }
        return false;
    default:
        return false;
    }
}

int NotchController::waitTimeout(int idleTimeout) const
{
    if (m_Menu.isAnimating() || m_PeekStart != 0 || m_OffsetSpeed != 0) {
        return std::min(idleTimeout, FRAME_MS);
    }
    if (m_Menu.isIsland() || m_Menu.isHandle() || m_Offset != 0) {
        return std::min(idleTimeout, 250);
    }
    return m_Menu.isVisible() ? std::min(idleTimeout, 100) : idleTimeout;
}

void NotchController::tick()
{
    const Uint64 now = SDL_GetPerformanceCounter();
    const double elapsed = (now - m_LastTick) / double(SDL_GetPerformanceFrequency());
    if (elapsed * 1000 < FRAME_MS - 1) {
        return;
    }
    m_LastTick = now;

    const Uint32 ticks = SDL_GetTicks();
    movePicture(elapsed, ticks);
    if (m_PeekStart != 0) {
        watchEdgeFromScreen();
    }
    if (m_PeekStart != 0) {
        // The island reacts right away. Without it, crossing the top of the screen shows nothing.
        const bool island = m_Menu.topInset() > 0;
        const bool handle = m_Menu.hasHandle();
        const Uint32 delay = island ? 0 : handle ? HANDLE_DELAY_MS : PEEK_DELAY_MS;
        const Uint32 duration = island ? ISLAND_PEEK_MS : handle ? HANDLE_PEEK_MS : PEEK_DURATION_MS;
        const Uint32 held = ticks - m_PeekStart;
        if (held >= duration) {
            openMenu();
            m_OpenedByPointer = true;
        }
        else if (held >= delay) {
            m_Menu.peek((held - delay) / double(duration - delay));
        }
    }

    // Changes waiting to be applied are not thrown away because the cursor slipped out
    if (m_Menu.isOpen() && m_OpenedByPointer && !m_Menu.hasDraft()) {
        closeWhenLeft(ticks);
    }
    if (!m_Menu.isOpen() && (m_LastIsland == 0 || ticks - m_LastIsland >= ISLAND_INTERVAL_MS)) {
        refreshIsland(ticks);
    }

    followMode(ticks);
    if (m_Menu.isShowingCard()) {
        keepCardUnderCursor(ticks);
    }
    if ((m_Menu.isAnnouncing() || m_Menu.isShowingMode() || m_Menu.isWorkDone() || m_Menu.isShowingCard()) && SDL_TICKS_PASSED(ticks, m_NoticeEnd)) {
        m_Menu.close();
        if (!m_NextNotice.isEmpty()) {
            announce(std::exchange(m_NextNotice, QString()), m_NextNoticeMs);
        }
    }
    if (m_Menu.isAsking() && SDL_GetRelativeMouseMode()) {
        m_Menu.close();
    }
    showQuestion();
    showNextCard(ticks);
    if (m_Menu.isInHealth() != m_HealthWatched) {
        m_HealthWatched = !m_HealthWatched;
        m_Host->healthWatched(m_HealthWatched);
    }

    if (!m_Menu.isVisible()) {
        if (m_Shown) {
            m_Layer.hide();
            m_Shown = false;
        }
        return;
    }

    if (m_Menu.isOpen() && (m_LastLatency == 0 || ticks - m_LastLatency >= LATENCY_INTERVAL_MS)) {
        m_LastLatency = std::max<Uint32>(ticks, 1);
        m_Menu.addLatency(m_Host->menuLatency());
        m_Menu.setStatus(m_Host->menuStatus());
        if (ticks - m_LastBattery >= BATTERY_INTERVAL_MS) {
            refreshBattery(ticks);
        }
    }

    bool paint = m_Menu.needsPaint() || !m_Shown;
    m_Menu.advance(std::min(elapsed, 0.034));
    if (paint) {
        const bool barsMove = NotchLayer::isSupported() && !NotchLayer::isLowPowerMode() && !NotchLayer::prefersReducedMotion();
        m_Menu.setBarsElsewhere(barsMove);
        QRectF rect = canvasRect();
        const double scale = rect.width() / NotchMenu::CANVAS_WIDTH;
        const QRectF area = m_Menu.visibleArea();
        m_Layer.present(m_Menu.render(m_Layer.scale() * scale, area),
                        QRectF(rect.topLeft() + area.topLeft() * scale, area.size() * scale));

        // In Low Power Mode, the notch stays quiet
        NotchMenu::Track track = NotchLayer::isLowPowerMode() ? NotchMenu::Track {} : m_Menu.track();
        for (QPointF& point : track.line) {
            point = (point - area.topLeft()) * scale;
        }
        m_Layer.showSparks(track.line, track.color);
        NotchMenu::Bars dance = m_Menu.bars();
        if (!barsMove) {
            dance.bars.clear();
        }
        for (QRectF& bar : dance.bars) {
            bar = QRectF((bar.topLeft() - area.topLeft()) * scale, bar.size() * scale);
        }
        m_Layer.showBars(dance.bars, dance.color);
        m_Shown = true;
    }
}
