#include "notchmenu.h"
#include "settings/phrases.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>

#include <algorithm>
#include <cmath>

// Same colors as Theme.qml
static const QColor TEXT(0xe8, 0xee, 0xed);
static const QColor MUTED(0x91, 0xa0, 0xa5);
static const QColor LIT(0xa9, 0xf2, 0xd8);
static const QColor LIT_DEEP(0x14, 0x30, 0x29);
static const QColor RAISED(0x16, 0x1e, 0x22);
static const QColor RAISED_HOVER(0x24, 0x30, 0x36);
static const QColor STANDBY(0xff, 0xb4, 0x54);
static const QColor DANGER(0xff, 0x7b, 0x6e);
static const QColor INK(0x0b, 0x10, 0x13);

static const double CENTER = NotchMenu::CANVAS_WIDTH / 2.0;
static const double WING_WIDTH = 96;
static const double WING_LIVE_WIDTH = 18;
static const double HANDLE_WIDTH = 48;
static const double HANDLE_NEAR_WIDTH = 72;
static const double HANDLE_TOP = 6;
// Larger than the bar itself, so there is no need to aim
static const double HANDLE_REACH_WIDTH = 96;
static const double HANDLE_REACH_HEIGHT = 16;
static const double PEEK_WIDTH = 214;
static const double PEEK_HEIGHT = 16;
static const double OPEN_WIDTH = 660;
static const double OPEN_HEIGHT = 388;
static const double COMPACT_HEIGHT = 172;
static const double NOTICE_HEIGHT = 46;
static const double QUESTION_HEIGHT = 124;
static const double MODE_HEIGHT = 88;
static const double MODE_MIN_WIDTH = 360;
// The new icon takes the place of the old one, then a light crosses the card once
static const double MODE_SWAP_S = 0.45;
static const double MODE_SHINE_S = 1.5;
static const double QUESTION_MIN_WIDTH = 380;
// Rings leave the icon to catch the eye, then everything rests
static const double QUESTION_WAVES = 3;
static const double QUESTION_WAVE_S = 1.1;
static const double LEFT = CENTER - OPEN_WIDTH / 2 + 26;
static const double RIGHT = CENTER + OPEN_WIDTH / 2 - 26;
static const int LATENCY_SAMPLES = 28;

static double smooth(double from, double to, double value)
{
    double t = std::clamp((value - from) / (to - from), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

static QColor mix(const QColor& a, const QColor& b, double t)
{
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t,
                            a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t,
                            a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

static QColor fade(QColor color, double alpha)
{
    color.setAlphaF(color.alphaF() * alpha);
    return color;
}

static QFont font(int pixels, QFont::Weight weight)
{
    QFont result;
    result.setPixelSize(pixels);
    result.setWeight(weight);
    return result;
}

// A word may be longer in another language: it shrinks a bit instead of overflowing
static void drawLabel(QPainter& painter, const QRectF& rect, int flags, const QString& text)
{
    const double width = QFontMetricsF(painter.font()).horizontalAdvance(text);
    if (width > rect.width()) {
        QFont smaller = painter.font();
        smaller.setPixelSize(std::max(10, int(smaller.pixelSize() * rect.width() / width)));
        painter.setFont(smaller);
    }
    painter.drawText(rect, flags, text);
}

void NotchMenu::Spring::step(double seconds, double stiffness, double damping)
{
    velocity += (stiffness * (target - value) - damping * velocity) * seconds;
    value += velocity * seconds;
}

bool NotchMenu::Spring::resting() const
{
    return std::abs(target - value) < 0.2 && std::abs(velocity) < 4;
}

void NotchMenu::Spring::settle()
{
    value = target;
    velocity = 0;
}

NotchMenu::NotchMenu()
{
    m_Width.value = m_Width.target = m_NotchWidth;

    const double row1 = 88, row2 = 148, row3 = 206, row4 = 308;
    m_Items = {
        // What is used every day
        {Action::MouseDesktop, Kind::Segment, 1, QRectF(LEFT, row1, 92, 44), phrase("Desktop"), 0, phrase("Free cursor, for work and browsing")},
        {Action::MouseGame, Kind::Segment, 1, QRectF(LEFT + 92, row1, 92, 44), phrase("Game"), 0, phrase("Mouse locked in the picture, for 3D games")},
        {Action::Snip, Kind::Plain, 1, QRectF(LEFT + 194, row1, 104, 44), phrase("Snip"), 0, phrase("Select a part of the PC screen to copy it")},
        {Action::ToggleFullScreen, Kind::Plain, 1, QRectF(LEFT + 308, row1, 112, 44), "", 0, ""},
        {Action::More, Kind::More, 1, QRectF(LEFT + 430, row1, 44, 44), "", 0, ""},
        {Action::Quit, Kind::Danger, 1, QRectF(LEFT + 484, row1, 124, 44), phrase("Disconnect"), 0, phrase("Back to the Mac, your PC apps stay open")},
        // The rest, behind "More"
        {Action::ToggleMic, Kind::Toggle, 2, QRectF(LEFT, row2, 120, 44), phrase("Mic"), 0, phrase("PC apps can use the mic of the Mac")},
        {Action::ToggleCamera, Kind::Toggle, 2, QRectF(LEFT + 130, row2, 136, 44), phrase("Camera"), 0, phrase("PC apps can use the camera of the Mac")},
        {Action::ToggleScreenshots, Kind::Toggle, 2, QRectF(LEFT + 276, row2, 188, 44), phrase("Mac screenshots"), 0, phrase("Screenshots taken on the Mac can be pasted on the PC")},
        {Action::SendFile, Kind::Plain, 2, QRectF(LEFT + 474, row2, 134, 44), phrase("Send a file"), 0, phrase("From the Mac to the desktop of the PC")},
    };

    const Action actions[] = {Action::StartMenu, Action::ShowDesktop, Action::TaskView,
                              Action::TaskManager, Action::PasteText};
    const QString labels[] = {phrase("Start"), phrase("Hide windows"), phrase("See all windows"), phrase("Task Manager"), phrase("Type my copy")};
    const QString hints[] = {phrase("Opens the Start menu"), phrase("Shows the desktop of the PC, again to bring all back"),
                             phrase("Every open window side by side"), phrase("See what is running, or close a frozen app"),
                             phrase("Types the text copied on the Mac, where pasting is refused")};
    const double gap = 10, width = (RIGHT - LEFT - 4 * gap) / 5;
    for (int i = 0; i < 5; i++) {
        m_Items.append({actions[i], Kind::Tile, 3, QRectF(LEFT + i * (width + gap), row3, width, 88),
                        labels[i], 0, hints[i]});
    }

    m_Items.append({Action::ToggleKeyboard, Kind::Toggle, 4, QRectF(LEFT, row4, 206, 40), phrase("Shortcuts to the PC"), 0, phrase("Cmd + Tab and the like act on the PC, not on the Mac")});
    m_Items.append({Action::ToggleStats, Kind::Toggle, 4, QRectF(LEFT + 216, row4, 180, 40), phrase("Statistics"), 0, phrase("Detailed figures over the picture")});
    m_Items.append({Action::ToggleIsland, Kind::Toggle, 4, QRectF(LEFT + 406, row4, 202, 40), phrase("Live notch"), 0, phrase("Delay and frame rate on each side of the notch")});
    // Only while they are really on: one click cuts them
    m_Items.append({Action::ToggleMic, Kind::Live, 0, QRectF(LEFT + 222, 26, 40, 40), "", 0, phrase("Cuts the mic")});
    m_Items.append({Action::ToggleCamera, Kind::Live, 0, QRectF(LEFT + 270, 26, 40, 40), "", 0, phrase("Cuts the camera")});
}

void NotchMenu::setStatus(const Status& status)
{
    m_Status = status;
    m_Dirty = true;
    if (isResting()) {
        rest();
    }
}

void NotchMenu::setNotch(double width, double inset)
{
    if (width == m_NotchWidth && inset == m_TopInset) {
        return;
    }
    m_NotchWidth = width;
    m_TopInset = inset;
    m_Dirty = true;
    if (isResting()) {
        rest();
    }
}

void NotchMenu::setHandle(bool handle)
{
    if (handle == m_HasHandle) {
        return;
    }
    m_HasHandle = handle;
    m_Dirty = true;
    if (isResting()) {
        rest();
    }
}

void NotchMenu::setTucked(bool tucked)
{
    if (tucked == m_Tucked) {
        return;
    }
    m_Tucked = tucked;
    m_Dirty = true;
    if (isResting()) {
        m_Closing = tucked;
        rest();
    }
}

void NotchMenu::toggleMore()
{
    if (!isOpen()) {
        return;
    }
    m_Expanded = !m_Expanded;
    m_Closing = !m_Expanded;
    m_Height.target = (m_Expanded ? OPEN_HEIGHT : COMPACT_HEIGHT) + m_TopInset;
    m_Focused = -1;
    m_Dirty = true;
}

void NotchMenu::setNear(bool near)
{
    m_IsNear = near;
}

double NotchMenu::islandWidth() const
{
    const bool live = m_Status.micLive || m_Status.cameraLive;
    return m_NotchWidth + 2 * (WING_WIDTH + (live ? WING_LIVE_WIDTH : 0));
}

// What remains when nothing is open: the island, the small bar of a window, or nothing at all
void NotchMenu::rest()
{
    if (hasHandle()) {
        if (!isVisible()) {
            m_Width.value = HANDLE_NEAR_WIDTH;
            m_Height.value = 0;
        }
        m_State = State::Handle;
        m_Width.target = HANDLE_NEAR_WIDTH;
        m_Height.target = 0;
        return;
    }
    if (!hasIsland()) {
        m_State = State::Hidden;
        m_Width.target = m_NotchWidth;
        m_Height.target = 0;
        return;
    }
    if (!isVisible()) {
        // The wings come out from behind the notch
        m_Width.value = m_NotchWidth;
        m_Height.value = m_TopInset;
    }
    m_State = State::Island;
    m_Width.target = m_Tucked ? m_NotchWidth : islandWidth();
    m_Height.target = m_TopInset;
}

void NotchMenu::addLatency(int milliseconds)
{
    m_Latency.append(milliseconds);
    if (m_Latency.size() > LATENCY_SAMPLES) {
        m_Latency.removeFirst();
    }
    m_Dirty = true;
}

void NotchMenu::peek(double progress)
{
    if (m_State == State::Open) {
        return;
    }
    m_State = State::Peek;
    m_PeekProgress = std::clamp(progress, 0.0, 1.0);
    m_Closing = false;
    m_Width.target = hasIsland() ? islandWidth() + 20 : std::max(PEEK_WIDTH, m_NotchWidth + 30);
    m_Height.target = PEEK_HEIGHT + m_TopInset;
    m_Dirty = true;
}

void NotchMenu::announce(const QString& text)
{
    if (m_State == State::Open) {
        return;
    }
    QFontMetricsF metrics(font(14, QFont::DemiBold));
    m_State = State::Notice;
    m_Notice = text;
    m_Closing = false;
    m_Width.target = std::clamp(metrics.horizontalAdvance(text) + 56, hasIsland() ? islandWidth() : m_NotchWidth + 40, OPEN_WIDTH);
    m_Height.target = NOTICE_HEIGHT + m_TopInset;
    m_Dirty = true;
}

QString NotchMenu::modeTitle() const
{
    return m_Status.desktopMouse ? phrase("Desktop mode") : phrase("Game mode");
}

QString NotchMenu::modeDetail() const
{
    return m_Status.desktopMouse ? phrase("The cursor is free, as on your Mac") : phrase("Mouse locked in the picture. Cmd + Control opens the menu");
}

void NotchMenu::announceMode()
{
    if (m_State == State::Open) {
        return;
    }
    m_State = State::Mode;
    m_ModeTime = 0;
    m_ModeContent = 0;
    m_Closing = false;
    const double text = std::max(QFontMetricsF(font(18, QFont::DemiBold)).horizontalAdvance(modeTitle()),
                                 QFontMetricsF(font(13, QFont::Normal)).horizontalAdvance(modeDetail()));
    m_Width.target = std::clamp(text + 24 + 52 + 16 + 30, std::max(MODE_MIN_WIDTH, hasIsland() ? islandWidth() : 0.0), OPEN_WIDTH);
    m_Height.target = MODE_HEIGHT + m_TopInset;
    m_Dirty = true;
}

double NotchMenu::questionTextWidth() const
{
    return std::max(QFontMetricsF(font(16, QFont::DemiBold)).horizontalAdvance(m_Question.text),
                    QFontMetricsF(font(12, QFont::Normal)).horizontalAdvance(phrase("Only while the app is using it")));
}

void NotchMenu::ask(const Question& question)
{
    if (m_State == State::Open) {
        return;
    }
    if (m_State != State::Question) {
        m_QuestionTime = 0;
        m_AnswerHovered = m_AnswerPressed = Action::None;
    }
    m_State = State::Question;
    m_Question = question;
    m_Closing = false;
    const double icons = question.mic && question.camera ? 72 : 44;
    m_Width.target = std::clamp(questionTextWidth() + icons + 64, std::max(QUESTION_MIN_WIDTH, hasIsland() ? islandWidth() : 0.0), OPEN_WIDTH);
    m_Height.target = QUESTION_HEIGHT + m_TopInset;
    m_Dirty = true;
}

QRectF NotchMenu::answerRect(Action action) const
{
    const double half = (m_Width.target - 48 - 10) / 2;
    const double left = CENTER - m_Width.target / 2 + 24;
    return QRectF(action == Action::Allow ? left + half + 10 : left, m_TopInset + 64, half, 38);
}

void NotchMenu::open()
{
    m_State = State::Open;
    m_Closing = false;
    m_PeekProgress = 0;
    m_Tucked = false;
    m_Expanded = false;
    m_MoreContent = 0;
    m_Width.target = OPEN_WIDTH;
    m_Height.target = COMPACT_HEIGHT + m_TopInset;
    m_Hovered = m_Pressed = m_Focused = -1;
    m_HintContent = 0;
    m_Dirty = true;
}

void NotchMenu::close()
{
    m_PeekProgress = 0;
    m_Closing = true;
    rest();
    m_Hovered = m_Pressed = m_Focused = -1;
    m_AnswerHovered = m_AnswerPressed = Action::None;
    m_Dirty = true;
}

void NotchMenu::hideNow()
{
    close();
    m_Width.settle();
    m_Height.settle();
    m_Content = m_QuestionContent = m_MoreContent = m_ModeContent = m_HintContent = 0;
    m_Near = 0;
    m_IsNear = false;
}

bool NotchMenu::isVisible() const
{
    return m_State != State::Hidden || m_Height.value > 0.5;
}

bool NotchMenu::isAnimating() const
{
    if (!isVisible()) {
        return false;
    }
    if (m_State == State::Peek || !m_Width.resting() || !m_Height.resting()) {
        return true;
    }
    if ((m_State == State::Open && (m_Content < 1 || m_MoreContent != (m_Expanded ? 1 : 0))) || (m_State == State::Notice && m_NoticeContent < 1)) {
        return true;
    }
    if (hasHandle() && m_Near != (m_IsNear ? 1 : 0)) {
        return true;
    }
    if (m_State == State::Mode) {
        return m_ModeContent < 1 || (!m_ReducedMotion && m_ModeTime < MODE_SHINE_S);
    }
    if (m_State == State::Open && m_HintContent != (hintAt(m_Hovered >= 0 ? m_Hovered : m_Focused).isEmpty() ? 0 : 1)) {
        return true;
    }
    if (m_State == State::Question) {
        return m_QuestionContent < 1 || (!m_ReducedMotion && m_QuestionTime < QUESTION_WAVES * QUESTION_WAVE_S) ||
               m_AllowGlow != (m_AnswerHovered == Action::Allow ? 1 : 0) || m_NotNowGlow != (m_AnswerHovered == Action::NotNow ? 1 : 0);
    }
    if (m_State != State::Notice && m_IslandContent != (hasIsland() && !m_Tucked && m_State != State::Open ? 1 : 0)) {
        return true;
    }
    for (int i = 0; i < m_Items.size(); i++) {
        double target = (i == m_Hovered || i == m_Focused) ? 1 : 0;
        if (m_Items[i].glow != target) {
            return true;
        }
    }
    return false;
}

void NotchMenu::advance(double seconds)
{
    if (m_ReducedMotion) {
        m_Width.settle();
        m_Height.settle();
    }

    // Opening with a slight bounce, crisp closing
    const bool opening = !m_Closing;
    const double stiffness = opening ? 300 : 520;
    const double damping = opening ? 25 : 44;
    for (double left = seconds; left > 0; left -= 1 / 480.0) {
        double step = std::min(left, 1 / 480.0);
        m_Width.step(step, stiffness, damping);
        m_Height.step(step, stiffness, damping);
    }
    m_Height.value = std::max(m_Height.value, 0.0);
    if (m_Width.resting()) m_Width.settle();
    if (m_Height.resting()) m_Height.settle();

    m_Near = m_IsNear ? std::min(1.0, m_Near + seconds / 0.16) : std::max(0.0, m_Near - seconds / 0.3);

    if (m_State == State::Open) {
        if (m_Height.value > COMPACT_HEIGHT * 0.5) {
            m_Content = std::min(1.0, m_Content + seconds / 0.38);
        }
    }
    else {
        m_Content = std::max(0.0, m_Content - seconds / 0.09);
    }

    if (m_State == State::Open && m_Expanded) {
        if (m_Height.value > m_TopInset + (COMPACT_HEIGHT + OPEN_HEIGHT) / 2) {
            m_MoreContent = std::min(1.0, m_MoreContent + seconds / 0.32);
        }
    }
    else {
        m_MoreContent = std::max(0.0, m_MoreContent - seconds / 0.09);
    }

    if (m_State == State::Notice) {
        m_NoticeContent = m_Height.value > m_Height.target * 0.6 ? std::min(1.0, m_NoticeContent + seconds / 0.2) : m_NoticeContent;
    }
    else {
        m_NoticeContent = std::max(0.0, m_NoticeContent - seconds / 0.09);
    }

    if (m_State == State::Mode) {
        m_ModeTime += seconds;
        if (m_Height.value > m_Height.target * 0.6) {
            m_ModeContent = std::min(1.0, m_ModeContent + seconds / 0.3);
        }
    }
    else {
        m_ModeContent = std::max(0.0, m_ModeContent - seconds / 0.09);
    }

    const QString hint = hintAt(m_Hovered >= 0 ? m_Hovered : m_Focused);
    if (!hint.isEmpty()) {
        m_Hint = hint;
    }
    m_HintContent = !hint.isEmpty() ? std::min(1.0, m_HintContent + seconds / 0.16) : std::max(0.0, m_HintContent - seconds / 0.16);

    if (m_State == State::Question) {
        m_QuestionTime += seconds;
        if (m_Height.value > m_Height.target * 0.6) {
            m_QuestionContent = std::min(1.0, m_QuestionContent + seconds / 0.34);
        }
    }
    else {
        m_QuestionContent = std::max(0.0, m_QuestionContent - seconds / 0.09);
    }
    auto follow = [seconds](double& glow, bool on) {
        glow = on ? std::min(1.0, glow + seconds / 0.12) : std::max(0.0, glow - seconds / 0.12);
    };
    follow(m_AllowGlow, m_AnswerHovered == Action::Allow);
    follow(m_NotNowGlow, m_AnswerHovered == Action::NotNow);

    if (!hasIsland() || m_Tucked || m_State == State::Open) {
        m_IslandContent = std::max(0.0, m_IslandContent - seconds / 0.09);
    }
    else if (m_Height.value < m_TopInset * 2 && m_Width.value > m_NotchWidth + WING_WIDTH * 1.5) {
        m_IslandContent = std::min(1.0, m_IslandContent + seconds / 0.25);
    }

    for (int i = 0; i < m_Items.size(); i++) {
        double target = (i == m_Hovered || i == m_Focused) ? 1 : 0;
        double delta = seconds / 0.12;
        double& glow = m_Items[i].glow;
        glow = target > glow ? std::min(target, glow + delta) : std::max(target, glow - delta);
    }
}

bool NotchMenu::contains(const QPointF& point) const
{
    return point.y() <= m_Height.value && std::abs(point.x() - CENTER) <= m_Width.value / 2;
}

bool NotchMenu::isOnNotch(const QPointF& point) const
{
    const double width = std::max(m_NotchWidth, isVisible() ? m_Width.value : 0.0);
    return m_TopInset > 0 && std::abs(point.x() - CENTER) <= width / 2 &&
           point.y() <= std::max(m_TopInset, isVisible() ? m_Height.value : 0.0);
}

bool NotchMenu::isOnHandle(const QPointF& point) const
{
    const bool swollen = m_State == State::Peek;
    return hasHandle() && std::abs(point.x() - CENTER) <= std::max(HANDLE_REACH_WIDTH, swollen ? m_Width.value : 0.0) / 2 &&
           point.y() >= 0 && point.y() <= std::max(HANDLE_REACH_HEIGHT, swollen ? m_Height.value : 0.0);
}

int NotchMenu::itemAt(const QPointF& point) const
{
    for (int i = 0; i < m_Items.size(); i++) {
        if (isShown(m_Items[i]) && m_Items[i].rect.contains(point - QPointF(0, m_TopInset))) {
            return isEnabled(m_Items[i]) ? i : -1;
        }
    }
    return -1;
}

void NotchMenu::pointerMoved(const QPointF& point)
{
    Action answer = Action::None;
    if (isAsking()) {
        for (Action action : {Action::NotNow, Action::Allow}) {
            if (answerRect(action).contains(point)) {
                answer = action;
            }
        }
    }
    if (answer != m_AnswerHovered) {
        m_AnswerHovered = answer;
        m_Dirty = true;
    }
    int hovered = isOpen() ? itemAt(point) : -1;
    if (hovered != m_Hovered) {
        m_Hovered = hovered;
        m_Focused = -1;
        m_Dirty = true;
    }
}

void NotchMenu::pointerPressed(const QPointF& point)
{
    pointerMoved(point);
    m_Pressed = m_Hovered;
    m_AnswerPressed = m_AnswerHovered;
    m_Dirty = true;
}

NotchMenu::Action NotchMenu::pointerReleased(const QPointF& point)
{
    pointerMoved(point);
    const Action answer = m_AnswerPressed;
    m_AnswerPressed = Action::None;
    if (answer != Action::None) {
        m_Dirty = true;
        return answer == m_AnswerHovered ? answer : Action::None;
    }
    int pressed = m_Pressed;
    m_Pressed = -1;
    m_Dirty = true;
    return pressed >= 0 && pressed == m_Hovered ? m_Items[pressed].action : Action::None;
}

NotchMenu::Action NotchMenu::keyPressed(Key key)
{
    if (!isOpen()) {
        return Action::None;
    }

    m_Dirty = true;
    int current = m_Focused >= 0 ? m_Focused : m_Hovered;
    if (key == Key::Activate) {
        return current >= 0 ? m_Items[current].action : Action::None;
    }

    if (current < 0) {
        // First press: start with what is done most often
        for (int i = 0; i < m_Items.size(); i++) {
            if (m_Items[i].action == (m_Expanded ? Action::StartMenu : Action::Snip)) m_Focused = i;
        }
    }
    else if (key == Key::Left || key == Key::Right) {
        int count = m_Items.size();
        m_Focused = current;
        do {
            m_Focused = (m_Focused + (key == Key::Right ? 1 : count - 1)) % count;
        } while (!isEnabled(m_Items[m_Focused]));
    }
    else {
        const int step = key == Key::Down ? 1 : -1;
        int row = m_Items[current].row + step;
        auto usable = [&] {
            return std::any_of(m_Items.begin(), m_Items.end(), [&](const Item& item) { return item.row == row && isEnabled(item); });
        };
        while (row >= 1 && row <= 4 && !usable()) {
            row += step;
        }
        double x = m_Items[current].rect.center().x();
        double best = 1e9;
        m_Focused = current;
        for (int i = 0; i < m_Items.size(); i++) {
            double distance = std::abs(m_Items[i].rect.center().x() - x);
            if (m_Items[i].row == row && isEnabled(m_Items[i]) && distance < best) {
                best = distance;
                m_Focused = i;
            }
        }
    }
    m_Hovered = -1;
    return Action::None;
}

QPointF NotchMenu::centerOf(Action action) const
{
    if (action == Action::Allow || action == Action::NotNow) {
        return answerRect(action).center();
    }
    for (const Item& item : m_Items) {
        if (item.action == action) {
            return item.rect.center() + QPointF(0, m_TopInset);
        }
    }
    return QPointF();
}

bool NotchMenu::isChecked(const Item& item) const
{
    switch (item.action) {
    case Action::MouseDesktop: return m_Status.desktopMouse;
    case Action::MouseGame: return !m_Status.desktopMouse;
    case Action::ToggleKeyboard: return m_Status.windowsKeyboard;
    case Action::ToggleStats: return m_Status.stats;
    case Action::ToggleIsland: return m_Status.island;
    case Action::ToggleMic: return m_Status.mic;
    case Action::ToggleCamera: return m_Status.camera;
    case Action::ToggleScreenshots: return m_Status.screenshots;
    default: return false;
    }
}

bool NotchMenu::isShown(const Item& item) const
{
    if (item.kind == Kind::Live) {
        return isLive(item);
    }
    return item.row <= 1 || (m_Expanded && m_MoreContent > 0.3);
}

bool NotchMenu::isEnabled(const Item& item) const
{
    if (item.row > 1 && !m_Expanded) {
        return false;
    }
    if (item.kind == Kind::Live) {
        return isLive(item);
    }
    if (item.action == Action::ToggleIsland) {
        return m_TopInset > 0;
    }
    return item.row != 2 || m_Status.relay;
}

bool NotchMenu::isLive(const Item& item) const
{
    return (item.action == Action::ToggleMic && m_Status.micLive) || (item.action == Action::ToggleCamera && m_Status.cameraLive);
}

// A growing notch: top corners flared towards the screen edge, bottom corners rounded
QPainterPath NotchMenu::outline(double width, double height) const
{
    const double ear = std::min(12.0, height / 2);
    const double corner = std::min(34.0, height / 2);
    const double left = CENTER - width / 2, right = CENTER + width / 2;

    QPainterPath path;
    path.moveTo(left - ear, -2);
    path.lineTo(left - ear, 0);
    path.quadTo(left, 0, left, ear);
    path.lineTo(left, height - corner);
    path.cubicTo(left, height - corner * 0.35, left + corner * 0.35, height, left + corner, height);
    path.lineTo(right - corner, height);
    path.cubicTo(right - corner * 0.35, height, right, height - corner * 0.35, right, height - corner);
    path.lineTo(right, ear);
    path.quadTo(right, 0, right + ear, 0);
    path.lineTo(right + ear, -2);
    path.closeSubpath();
    return path;
}

void NotchMenu::paintDevice(QPainter& painter, bool camera, const QPointF& c, const QColor& color) const
{
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (camera) {
        painter.drawRoundedRect(QRectF(c.x() - 9.5, c.y() - 6, 13, 12), 3, 3);
        QPainterPath lens;
        lens.moveTo(c.x() + 6, c.y() - 1.5);
        lens.lineTo(c.x() + 10, c.y() - 4.5);
        lens.lineTo(c.x() + 10, c.y() + 4.5);
        lens.lineTo(c.x() + 6, c.y() + 1.5);
        painter.drawPath(lens);
        return;
    }
    painter.drawRoundedRect(QRectF(c.x() - 3.2, c.y() - 9.5, 6.4, 11.5), 3.2, 3.2);
    painter.drawArc(QRectF(c.x() - 6.5, c.y() - 7.5, 13, 13), 180 * 16, 180 * 16);
    painter.drawLine(QPointF(c.x(), c.y() + 5.5), QPointF(c.x(), c.y() + 9));
}

void NotchMenu::paintQuestion(QPainter& painter) const
{
    const double shown = smooth(0, 0.7, m_QuestionContent), buttons = smooth(0.3, 1, m_QuestionContent);
    const double top = m_TopInset + (1 - shown) * -8;
    const bool both = m_Question.mic && m_Question.camera;
    const double left = CENTER - m_Width.target / 2 + 24, middle = top + 34;

    painter.setOpacity(shown);
    for (int i = both ? 1 : 0; i >= 0; i--) {
        const QPointF center(left + 18 + i * 28, middle);
        const bool camera = both ? i == 1 : m_Question.camera;
        if (i == 0 && !m_ReducedMotion && m_QuestionTime < QUESTION_WAVES * QUESTION_WAVE_S) {
            const double wave = std::fmod(m_QuestionTime, QUESTION_WAVE_S) / QUESTION_WAVE_S;
            painter.setPen(QPen(fade(LIT, (1 - wave) * 0.55), 1.6));
            painter.setBrush(Qt::NoBrush);
            painter.drawEllipse(center, 18 + 13 * wave, 18 + 13 * wave);
        }
        painter.setPen(QPen(Qt::black, both ? 3 : 0));
        painter.setBrush(LIT_DEEP);
        painter.drawEllipse(center, 18, 18);
        paintDevice(painter, camera, center, LIT);
    }

    const double text = left + (both ? 64 : 36) + 12, room = CENTER + m_Width.target / 2 - 20 - text;
    painter.setPen(TEXT);
    painter.setFont(font(16, QFont::DemiBold));
    drawLabel(painter, QRectF(text, middle - 20, room, 22), Qt::AlignLeft | Qt::AlignVCenter, m_Question.text);
    painter.setPen(MUTED);
    painter.setFont(font(12, QFont::Normal));
    drawLabel(painter, QRectF(text, middle + 2, room, 17), Qt::AlignLeft | Qt::AlignVCenter, phrase("Only while the app is using it"));

    painter.setOpacity(buttons);
    for (Action action : {Action::NotNow, Action::Allow}) {
        const bool allow = action == Action::Allow;
        QRectF rect = answerRect(action).translated(0, (1 - buttons) * -8);
        if (action == m_AnswerPressed) {
            rect.adjust(1.5, 1.5, -1.5, -1.5);
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(allow ? mix(LIT, Qt::white, m_AllowGlow * 0.35) : mix(RAISED, RAISED_HOVER, m_NotNowGlow));
        painter.drawRoundedRect(rect, rect.height() / 2, rect.height() / 2);
        painter.setPen(allow ? INK : TEXT);
        painter.setFont(font(14, allow ? QFont::DemiBold : QFont::Medium));
        drawLabel(painter, rect.adjusted(12, 0, -12, 0), Qt::AlignCenter, allow ? phrase("Allow") : phrase("Not now"));
    }
    painter.setOpacity(1);
}

QString NotchMenu::hintAt(int index) const
{
    if (index < 0) {
        return QString();
    }
    const Item& item = m_Items[index];
    if (item.action == Action::More) {
        return m_Expanded ? phrase("Fewer buttons") : phrase("Mic, camera, files, Windows shortcuts");
    }
    if (item.action == Action::ToggleFullScreen) {
        return m_Status.fullScreen ? phrase("The PC in a window, next to your Mac apps") : phrase("The PC takes the whole screen of the Mac");
    }
    return item.hint;
}

// A cursor or a gamepad
void NotchMenu::paintModeIcon(QPainter& painter, bool desktop, const QPointF& c, const QColor& color) const
{
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(color, 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    if (desktop) {
        QPainterPath arrow;
        arrow.moveTo(c + QPointF(-7, -10));
        arrow.lineTo(c + QPointF(-7, 9));
        arrow.lineTo(c + QPointF(-2, 4.5));
        arrow.lineTo(c + QPointF(1.5, 11.5));
        arrow.lineTo(c + QPointF(5, 9.8));
        arrow.lineTo(c + QPointF(1.8, 3.2));
        arrow.lineTo(c + QPointF(8.5, 3));
        arrow.closeSubpath();
        painter.drawPath(arrow);
        return;
    }
    QPainterPath pad;
    pad.moveTo(c + QPointF(-6, -7));
    pad.lineTo(c + QPointF(6, -7));
    pad.cubicTo(c + QPointF(12, -7), c + QPointF(14, 2), c + QPointF(13.5, 7));
    pad.cubicTo(c + QPointF(13, 11), c + QPointF(9, 10.5), c + QPointF(5.5, 4.5));
    pad.lineTo(c + QPointF(-5.5, 4.5));
    pad.cubicTo(c + QPointF(-9, 10.5), c + QPointF(-13, 11), c + QPointF(-13.5, 7));
    pad.cubicTo(c + QPointF(-14, 2), c + QPointF(-12, -7), c + QPointF(-6, -7));
    painter.drawPath(pad);
    painter.drawLine(c + QPointF(-8.4, -1.6), c + QPointF(-3.4, -1.6));
    painter.drawLine(c + QPointF(-5.9, -4.1), c + QPointF(-5.9, 0.9));
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawEllipse(c + QPointF(4.4, -0.2), 1.5, 1.5);
    painter.drawEllipse(c + QPointF(7.8, -3), 1.5, 1.5);
}

void NotchMenu::paintMode(QPainter& painter) const
{
    const bool desktop = m_Status.desktopMouse;
    const double shown = smooth(0, 0.8, m_ModeContent);
    const double left = CENTER - m_Width.target / 2 + 24, middle = m_TopInset + 40;
    const double swap = m_ReducedMotion ? 1 : smooth(0.12, 0.12 + MODE_SWAP_S, m_ModeTime);
    const QPointF icon(left + 26, middle);

    // A light that crosses the card once
    const double shine = (m_ModeTime - 0.35) / (MODE_SHINE_S - 0.35);
    if (!m_ReducedMotion && shine > 0 && shine < 1) {
        const double eased = shine * shine * (3 - 2 * shine);
        const double x = CENTER - m_Width.value / 2 - 120 + (m_Width.value + 240) * eased;
        QLinearGradient light(x - 110, 0, x + 110, 46);
        light.setColorAt(0, fade(LIT, 0));
        light.setColorAt(0.5, fade(LIT, 0.2 * std::sin(shine * M_PI)));
        light.setColorAt(1, fade(LIT, 0));
        painter.fillRect(QRectF(CENTER - m_Width.value / 2, 0, m_Width.value, m_Height.value), light);
    }

    painter.setOpacity(shown);
    if (!m_ReducedMotion && m_ModeTime < 1.1) {
        const double wave = smooth(0.2, 1.1, m_ModeTime);
        painter.setPen(QPen(fade(LIT, (1 - wave) * 0.6), 1.6));
        painter.setBrush(Qt::NoBrush);
        painter.drawEllipse(icon, 26 + 14 * wave, 26 + 14 * wave);
    }
    painter.save();
    QPainterPath disc;
    disc.addEllipse(icon, 26, 26);
    painter.setPen(Qt::NoPen);
    painter.setBrush(LIT_DEEP);
    painter.drawPath(disc);
    painter.setClipPath(disc, Qt::IntersectClip);
    if (swap < 1) {
        paintModeIcon(painter, !desktop, icon - QPointF(0, 50 * swap), fade(LIT, 1 - swap));
    }
    paintModeIcon(painter, desktop, icon + QPointF(0, 50 * (1 - swap)), LIT);
    painter.restore();

    const double text = icon.x() + 26 + 16 + (1 - shown) * 14, room = CENTER + m_Width.target / 2 - 24 - text;
    painter.setPen(TEXT);
    painter.setFont(font(18, QFont::DemiBold));
    drawLabel(painter, QRectF(text, middle - 23, room, 25), Qt::AlignLeft | Qt::AlignVCenter, modeTitle());
    painter.setPen(MUTED);
    painter.setFont(font(13, QFont::Normal));
    drawLabel(painter, QRectF(text, middle + 3, room, 19), Qt::AlignLeft | Qt::AlignVCenter, modeDetail());
    painter.setOpacity(1);
}

// Visible on a white page as on a dark game: white, with a soft dark edge
void NotchMenu::paintHandle(QPainter& painter) const
{
    // The home screen light takes over as the menu comes out
    const double shown = 1 - smooth(8, 15, m_Height.value);
    if (!hasHandle() || shown <= 0) {
        return;
    }
    const double near = smooth(0, 1, m_Near);
    const double width = HANDLE_WIDTH + (HANDLE_NEAR_WIDTH - HANDLE_WIDTH) * near;
    const QRectF bar(CENTER - width / 2, HANDLE_TOP, width, 4);
    painter.setPen(Qt::NoPen);
    for (int i = 5; i > 0; i--) {
        painter.setBrush(QColor(0, 0, 0, int(15 * shown)));
        painter.drawRoundedRect(bar.adjusted(-i, -i, i, i), 2 + i, 2 + i);
    }
    painter.setBrush(fade(Qt::white, shown * (0.72 + 0.28 * near)));
    painter.drawRoundedRect(bar, 2, 2);
}

// Gradients rather than a real blur: the menu must redraw on every frame
void NotchMenu::paintShadow(QPainter& painter, double strength) const
{
    const double corner = 34, reach = 20;
    const double left = CENTER - m_Width.value / 2, right = CENTER + m_Width.value / 2;
    const double bottom = m_Height.value, bend = bottom - corner;
    const double outer = corner + reach;

    auto fill = [&](QGradient& gradient, double from, const QRectF& rect) {
        for (int i = 0; i <= 4; i++) {
            double t = i / 4.0;
            gradient.setColorAt(from + (1 - from) * t, QColor(0, 0, 0, int(110 * strength * (1 - t) * (1 - t))));
        }
        painter.fillRect(rect, gradient);
    };

    QLinearGradient toLeft(left, 0, left - reach, 0), toRight(right, 0, right + reach, 0), toBottom(0, bottom, 0, bottom + reach);
    fill(toLeft, 0, QRectF(left - reach, 0, reach, bend));
    fill(toRight, 0, QRectF(right, 0, reach, bend));
    fill(toBottom, 0, QRectF(left + corner, bottom, right - left - 2 * corner, reach));

    QRadialGradient leftCorner(left + corner, bend, outer), rightCorner(right - corner, bend, outer);
    fill(leftCorner, corner / outer, QRectF(left - reach, bend, outer, outer));
    fill(rightCorner, corner / outer, QRectF(right - corner, bend, outer, outer));
}

// Rows arrive one after the other
double NotchMenu::rowProgress(int row) const
{
    if (row > 1) {
        return m_Expanded && m_State == State::Open ? smooth((row - 2) * 0.2, (row - 2) * 0.2 + 0.6, m_MoreContent) : m_MoreContent * m_Content;
    }
    return m_State == State::Open ? smooth(row * 0.12, row * 0.12 + 0.5, m_Content) : m_Content;
}

QRectF NotchMenu::visibleArea() const
{
    // The shadow and flared corners stick out a little
    const QRectF shape(CENTER - m_Width.value / 2 - 24, 0, m_Width.value + 48, m_Height.value + 24);
    return QRectF(shape.toAlignedRect()) & QRectF(0, 0, CANVAS_WIDTH, CANVAS_HEIGHT);
}

QImage NotchMenu::render(double scale, const QRectF& area)
{
    QImage image(std::ceil(area.width() * scale), std::ceil(area.height() * scale), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    m_Dirty = false;
    if (!isVisible()) {
        return image;
    }

    QPainter painter(&image);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    painter.scale(scale, scale);
    painter.translate(-area.topLeft());

    QPainterPath shape = outline(m_Width.value, m_Height.value);

    // Soft shadow, only when the menu is really out
    double lift = smooth(m_TopInset + 30, m_TopInset + COMPACT_HEIGHT, m_Height.value);
    if (lift > 0) {
        paintShadow(painter, lift);
    }

    painter.setPen(Qt::NoPen);
    painter.setBrush(Qt::black);
    painter.drawPath(shape);

    paintHandle(painter);

    // The home screen light, which fills up while the cursor is pushed
    double lamp = m_State == State::Peek ? 22 + 74 * m_PeekProgress : 22;
    double lampY = m_Height.value - (m_State == State::Peek ? 6 : 11);
    // Pointing at a button: what it does takes the place of the light
    const double told = m_State == State::Open ? smooth(0, 1, m_HintContent) * m_Content : 0;
    painter.setBrush(fade(LIT, smooth(m_TopInset + 8, m_TopInset + 15, m_Height.value) * (1 - told)));
    painter.drawRoundedRect(QRectF(CENTER - lamp / 2, lampY, lamp, 3), 1.5, 1.5);

    if (m_IslandContent > 0) {
        painter.save();
        painter.setClipPath(shape);
        painter.setOpacity(m_IslandContent);
        paintIsland(painter);
        painter.restore();
    }

    if (m_NoticeContent > 0) {
        painter.setClipPath(shape);
        painter.setPen(fade(TEXT, m_NoticeContent));
        painter.setFont(font(14, QFont::DemiBold));
        painter.drawText(QRectF(CENTER - m_Width.value / 2, m_TopInset + 7, m_Width.value, 24), Qt::AlignCenter, m_Notice);
    }

    if (m_ModeContent > 0) {
        painter.save();
        painter.setClipPath(shape);
        paintMode(painter);
        painter.restore();
    }

    if (m_QuestionContent > 0) {
        painter.save();
        painter.setClipPath(shape);
        paintQuestion(painter);
        painter.restore();
    }

    if (told > 0) {
        painter.setClipPath(shape);
        painter.setPen(fade(LIT, told));
        painter.setFont(font(13, QFont::Medium));
        drawLabel(painter, QRectF(LEFT, m_Height.value - 29 + 4 * (1 - told), RIGHT - LEFT, 20), Qt::AlignCenter, m_Hint);
    }

    if (m_Content > 0) {
        painter.setClipPath(shape);
        painter.translate(0, m_TopInset);
        painter.save();
        painter.setOpacity(rowProgress(0));
        painter.translate(0, (1 - rowProgress(0)) * -10);
        paintHeader(painter);
        painter.restore();

        for (int i = 0; i < m_Items.size(); i++) {
            const Item& item = m_Items[i];
            double progress = rowProgress(item.row);
            if (progress <= 0 || (item.kind == Kind::Live && !isLive(item)) || (item.action == Action::ToggleIsland && m_TopInset <= 0)) {
                continue; // nothing to show, or this screen has no notch
            }
            painter.save();
            painter.setOpacity(progress * (item.row == 2 && !m_Status.relay ? 0.35 : 1));
            painter.translate(0, (1 - progress) * -10);
            paintItem(painter, i);
            painter.restore();
        }
    }
    return image;
}

int NotchMenu::latestLatency() const
{
    for (int i = m_Latency.size() - 1; i >= 0; i--) {
        if (m_Latency[i] >= 0) return m_Latency[i];
    }
    return -1;
}

static QColor latencyTone(int latency)
{
    return latency < 0 ? MUTED : latency <= 12 ? LIT : latency <= 35 ? STANDBY : DANGER;
}

static QString delayText(int latency)
{
    return latency < 0 ? QStringLiteral("…") : QString("%1 ms").arg(latency);
}

NotchMenu::Pulse NotchMenu::islandPulse() const
{
    const double left = CENTER - m_Width.value / 2 + 15, notchLeft = CENTER - m_NotchWidth / 2 - 9;
    const double delayWidth = QFontMetricsF(font(12, QFont::DemiBold)).horizontalAdvance(delayText(latestLatency()));
    const double room = notchLeft - delayWidth - 9 - left;
    return room >= 14 ? Pulse {QRectF(left, m_TopInset / 2 - 6, room, 12), std::max(6, int(room / 3))} : Pulse {QRectF(), 0};
}

NotchMenu::Pulse NotchMenu::headerPulse() const
{
    return {QRectF(RIGHT - 290, 26, 150, 40), LATENCY_SAMPLES};
}

NotchMenu::Track NotchMenu::track() const
{
    const bool answers = !m_Latency.isEmpty() && m_Latency.last() >= 0 && m_Status.fps != 0;
    if (m_ReducedMotion || !answers || !m_Width.resting() || !m_Height.resting()) {
        return {};
    }
    QPainterPath line;
    if (m_State == State::Open && m_Content >= 1) {
        line = pulseLine(headerPulse()).translated(0, m_TopInset);
    }
    else if (m_State == State::Island && m_IslandContent >= 1 && islandPulse().samples > 0) {
        line = pulseLine(islandPulse());
    }
    // Finely cut, so that the light follows the curve and not its chords
    static const double DETAIL = 8;
    const QList<QPolygonF> parts = line.toSubpathPolygons(QTransform::fromScale(DETAIL, DETAIL));
    if (parts.isEmpty() || line.boundingRect().width() < 10) {
        return {};
    }
    return {QTransform::fromScale(1 / DETAIL, 1 / DETAIL).map(parts.first()), latencyTone(latestLatency())};
}

// Network to the left of the notch, picture to the right
void NotchMenu::paintIsland(QPainter& painter) const
{
    const double middle = m_TopInset / 2;
    const double right = CENTER + m_Width.value / 2 - 15;
    const double notchLeft = CENTER - m_NotchWidth / 2 - 9, notchRight = CENTER + m_NotchWidth / 2 + 9;
    const int latency = latestLatency();
    const QFont strong = font(12, QFont::DemiBold);
    const QFontMetricsF metrics(strong);
    painter.setFont(strong);

    const QString delay = delayText(latency);
    const double delayWidth = metrics.horizontalAdvance(delay);
    painter.setPen(TEXT);
    painter.drawText(QRectF(notchLeft - delayWidth - 1, 0, delayWidth + 2, m_TopInset), Qt::AlignRight | Qt::AlignVCenter, delay);
    const Pulse pulse = islandPulse();
    if (pulse.samples > 0) {
        paintPulse(painter, pulse, 1.6, latencyTone(latency));
    }

    const QString shown = m_Status.fps < 0 ? QStringLiteral("…") : QString::number(m_Status.fps);
    const double shownWidth = metrics.horizontalAdvance(shown);
    painter.setPen(TEXT);
    painter.drawText(QRectF(notchRight, 0, shownWidth + 2, m_TopInset), Qt::AlignLeft | Qt::AlignVCenter, shown);
    painter.setPen(MUTED);
    painter.setFont(font(11, QFont::Medium));
    painter.drawText(QRectF(notchRight + shownWidth + 3, 0, 26, m_TopInset), Qt::AlignLeft | Qt::AlignVCenter, phrase("fps"));

    // Ring: share of the wanted frames that reach the screen; its color tells whether some are lost
    const QColor quality = m_Status.lost > 10 ? DANGER : m_Status.lost > 3 ? STANDBY : LIT;
    const QRectF ring(right - 12, middle - 6, 12, 12);
    const double share = m_Status.fps < 0 ? 0 : std::clamp(m_Status.fps / double(std::max(1, m_Status.targetFps)), 0.0, 1.0);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(0x2a, 0x36, 0x3c), 2.4));
    painter.drawEllipse(ring);
    painter.setPen(QPen(quality, 2.4, Qt::SolidLine, Qt::RoundCap));
    painter.drawArc(ring, 90 * 16, -int(share * 360 * 16));

    // Same code as macOS: orange for the mic, green for the camera
    painter.setPen(Qt::NoPen);
    double dot = ring.left() - 10;
    if (m_Status.cameraLive) {
        painter.setBrush(LIT);
        painter.drawEllipse(QPointF(dot, middle), 3, 3);
        dot -= 9;
    }
    if (m_Status.micLive) {
        painter.setBrush(STANDBY);
        painter.drawEllipse(QPointF(dot, middle), 3, 3);
    }
}

void NotchMenu::paintHeader(QPainter& painter) const
{
    painter.setPen(TEXT);
    painter.setFont(font(23, QFont::DemiBold));
    drawLabel(painter, QRectF(LEFT, 20, m_Status.micLive || m_Status.cameraLive ? 212 : 310, 30), Qt::AlignLeft | Qt::AlignVCenter, m_Status.title);
    painter.setPen(MUTED);
    painter.setFont(font(13, QFont::Normal));
    painter.drawText(QRectF(LEFT, 50, 320, 20), Qt::AlignLeft | Qt::AlignVCenter, m_Status.detail);

    const int latest = latestLatency();
    const QColor tone = latencyTone(latest);
    QString mood = latest < 0 ? phrase("Measuring") : latest <= 12 ? phrase("Smooth network")
                                                                : latest <= 35 ? phrase("Fair network")
                                                                               : phrase("Slow network");

    painter.setPen(tone);
    painter.setFont(font(23, QFont::DemiBold));
    painter.drawText(QRectF(RIGHT - 120, 20, 120, 30), Qt::AlignRight | Qt::AlignVCenter,
                     latest < 0 ? QStringLiteral("…") : QString("%1 ms").arg(latest));
    painter.setPen(MUTED);
    painter.setFont(font(13, QFont::Normal));
    drawLabel(painter, QRectF(RIGHT - 120, 50, 120, 20), Qt::AlignRight | Qt::AlignVCenter, mood);

    // Network pulse over the last seconds
    paintPulse(painter, headerPulse(), 2, tone);
}

QPainterPath NotchMenu::pulseLine(const Pulse& pulse) const
{
    const QRectF& graph = pulse.graph;
    const int samples = pulse.samples;
    const int first = std::max(0, int(m_Latency.size()) - samples);
    int peak = 16;
    for (int i = first; i < m_Latency.size(); i++) {
        peak = std::max(peak, m_Latency[i]);
    }
    QPainterPath line;
    QPointF last;
    bool started = false;
    for (int i = first; i < m_Latency.size(); i++) {
        if (m_Latency[i] < 0) continue;
        double x = graph.right() - (m_Latency.size() - 1 - i) * graph.width() / (samples - 1);
        QPointF point(x, graph.bottom() - graph.height() * m_Latency[i] / double(peak) * 0.9);
        if (!started) {
            line.moveTo(point);
            started = true;
        }
        else {
            double middle = (last.x() + point.x()) / 2;
            line.cubicTo(QPointF(middle, last.y()), QPointF(middle, point.y()), point);
        }
        last = point;
    }
    return line;
}

void NotchMenu::paintPulse(QPainter& painter, const Pulse& pulse, double thickness, const QColor& tone) const
{
    const QRectF& graph = pulse.graph;
    const QPainterPath line = pulseLine(pulse);
    const QPointF last = line.currentPosition();
    if (line.elementCount() > 0) {
        QLinearGradient trail(graph.topLeft(), graph.topRight());
        trail.setColorAt(0, fade(tone, 0));
        trail.setColorAt(0.5, fade(tone, 0.7));
        trail.setColorAt(1, tone);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QBrush(trail), thickness, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPath(line);
        painter.setPen(Qt::NoPen);
        painter.setBrush(fade(tone, 0.25));
        painter.drawEllipse(last, thickness * 3, thickness * 3);
        painter.setBrush(tone);
        painter.drawEllipse(last, thickness * 1.5, thickness * 1.5);
    }
}

void NotchMenu::paintItem(QPainter& painter, int index) const
{
    const Item& item = m_Items[index];
    const bool checked = isChecked(item);
    const bool pressed = index == m_Pressed;
    QRectF rect = item.rect;

    if (pressed) {
        rect.adjust(1.5, 1.5, -1.5, -1.5);
    }
    painter.setPen(Qt::NoPen);

    switch (item.kind) {
    case Kind::Segment: {
        // The shared background is drawn only once, with the first segment
        if (item.action == Action::MouseDesktop) {
            painter.setBrush(RAISED);
            painter.drawRoundedRect(QRectF(item.rect.x(), item.rect.y(), item.rect.width() * 2, item.rect.height()), 22, 22);
        }
        QRectF thumb = rect.adjusted(4, 4, -4, -4);
        painter.setBrush(checked ? LIT : fade(RAISED_HOVER, item.glow));
        painter.drawRoundedRect(thumb, thumb.height() / 2, thumb.height() / 2);
        painter.setPen(checked ? INK : mix(MUTED, TEXT, item.glow));
        painter.setFont(font(14, QFont::DemiBold));
        drawLabel(painter, rect.adjusted(10, 0, -10, 0), Qt::AlignCenter, item.label);
        if (item.action == Action::MouseGame && m_Status.usbMouse) {
            // A USB mouse is plugged into the PC for this mode
            painter.setPen(Qt::NoPen);
            painter.setBrush(checked ? INK : LIT);
            painter.drawEllipse(QPointF(rect.center().x() + QFontMetricsF(painter.font()).horizontalAdvance(item.label) / 2 + 8, rect.center().y()), 3, 3);
        }
        break;
    }
    case Kind::Toggle: {
        painter.setBrush(mix(RAISED, RAISED_HOVER, item.glow));
        painter.drawRoundedRect(rect, 22, 22);
        painter.setPen(TEXT);
        painter.setFont(font(14, QFont::Medium));
        drawLabel(painter, rect.adjusted(18, 0, -60, 0), Qt::AlignLeft | Qt::AlignVCenter, item.label);

        if (isLive(item)) {
            // Same code as macOS: orange for the mic, green for the camera
            QFontMetricsF metrics(painter.font());
            painter.setPen(Qt::NoPen);
            painter.setBrush(item.action == Action::ToggleMic ? STANDBY : LIT);
            painter.drawEllipse(QPointF(rect.left() + 18 + metrics.horizontalAdvance(item.label) + 9, rect.center().y()), 3, 3);
        }

        QRectF track(rect.right() - 52, rect.center().y() - 11, 38, 22);
        painter.setPen(Qt::NoPen);
        painter.setBrush(checked ? LIT : QColor(0x3a, 0x48, 0x4f));
        painter.drawRoundedRect(track, 11, 11);
        painter.setBrush(checked ? INK : MUTED);
        painter.drawEllipse(QPointF(checked ? track.right() - 11 : track.left() + 11, track.center().y()), 8, 8);
        break;
    }
    case Kind::Tile: {
        painter.setBrush(mix(RAISED, LIT_DEEP, item.glow));
        painter.drawRoundedRect(rect, 18, 18);
        QColor color = mix(TEXT, LIT, item.glow);
        paintIcon(painter, item.action, QPointF(rect.center().x(), rect.top() + 34 - 2 * item.glow), color);
        painter.setPen(mix(MUTED, TEXT, item.glow));
        painter.setFont(font(13, QFont::Medium));
        drawLabel(painter, QRectF(rect.left() + 4, rect.bottom() - 32, rect.width() - 8, 20), Qt::AlignCenter, item.label);
        break;
    }
    case Kind::Plain: {
        // In a window, going back to full screen is what one looks for
        const bool lit = item.action == Action::ToggleFullScreen && !m_Status.fullScreen;
        painter.setBrush(lit ? mix(LIT, Qt::white, item.glow * 0.35) : mix(RAISED, RAISED_HOVER, item.glow));
        painter.drawRoundedRect(rect, rect.height() / 2, rect.height() / 2);
        painter.setPen(lit ? INK : TEXT);
        painter.setFont(font(14, QFont::Medium));
        drawLabel(painter, rect.adjusted(12, 0, -12, 0), Qt::AlignCenter, !item.label.isEmpty() ? item.label : m_Status.fullScreen ? phrase("In a window") : phrase("Full screen"));
        break;
    }
    case Kind::More: {
        painter.setBrush(mix(RAISED, RAISED_HOVER, item.glow));
        painter.drawEllipse(rect);
        // An arrow that turns over as the menu grows
        const double turn = smooth(COMPACT_HEIGHT, OPEN_HEIGHT, m_Height.value - m_TopInset);
        const double tip = 3.5 - 7 * turn;
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(TEXT, 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const QPointF c = rect.center();
        painter.drawPolyline(QPolygonF({c + QPointF(-6, -tip), c + QPointF(0, tip), c + QPointF(6, -tip)}));
        break;
    }
    case Kind::Live: {
        const bool camera = item.action == Action::ToggleCamera;
        const QColor tone = camera ? LIT : STANDBY;
        painter.setBrush(mix(fade(tone, 0.18), fade(tone, 0.34), item.glow));
        painter.drawEllipse(rect);
        paintDevice(painter, camera, rect.center(), tone);
        break;
    }
    case Kind::Danger:
        painter.setBrush(mix(fade(DANGER, 0.16), DANGER, item.glow));
        painter.drawRoundedRect(rect, 20, 20);
        painter.setPen(mix(DANGER, INK, item.glow));
        painter.setFont(font(14, QFont::DemiBold));
        drawLabel(painter, rect.adjusted(12, 0, -12, 0), Qt::AlignCenter, item.label);
        break;
    }

    if (index == m_Focused) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(LIT, 2));
        double radius = item.kind == Kind::Tile ? 18 : rect.height() / 2;
        painter.setOpacity(1);
        painter.drawRoundedRect(rect.adjusted(1, 1, -1, -1), radius, radius);
    }
}

void NotchMenu::paintIcon(QPainter& painter, Action action, const QPointF& c, const QColor& color) const
{
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(color, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));

    switch (action) {
    case Action::StartMenu:
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        for (int i = 0; i < 4; i++) {
            painter.drawRoundedRect(QRectF(c.x() + (i % 2 ? 1.2 : -11.2), c.y() + (i / 2 ? 1.2 : -11.2), 10, 10), 2, 2);
        }
        break;
    case Action::ShowDesktop:
        painter.drawRoundedRect(QRectF(c.x() - 13, c.y() - 11, 26, 17), 3, 3);
        painter.drawLine(QPointF(c.x(), c.y() + 6), QPointF(c.x(), c.y() + 11));
        painter.drawLine(QPointF(c.x() - 6, c.y() + 11), QPointF(c.x() + 6, c.y() + 11));
        break;
    case Action::TaskView: {
        painter.drawRoundedRect(QRectF(c.x() - 13, c.y() - 4, 18, 14), 3, 3);
        QPainterPath back;
        back.moveTo(c.x() - 5, c.y() - 8);
        back.quadTo(c.x() - 5, c.y() - 11, c.x() - 2, c.y() - 11);
        back.lineTo(c.x() + 10, c.y() - 11);
        back.quadTo(c.x() + 13, c.y() - 11, c.x() + 13, c.y() - 8);
        back.lineTo(c.x() + 13, c.y());
        back.quadTo(c.x() + 13, c.y() + 3, c.x() + 10, c.y() + 3);
        painter.drawPath(back);
        break;
    }
    case Action::TaskManager: {
        QPainterPath pulse;
        pulse.moveTo(c.x() - 13, c.y() + 1);
        pulse.lineTo(c.x() - 7, c.y() + 1);
        pulse.lineTo(c.x() - 3, c.y() - 10);
        pulse.lineTo(c.x() + 3, c.y() + 10);
        pulse.lineTo(c.x() + 7, c.y() + 1);
        pulse.lineTo(c.x() + 13, c.y() + 1);
        painter.drawPath(pulse);
        break;
    }
    case Action::Snip:
        for (int i = 0; i < 4; i++) {
            double sx = i % 2 ? 1 : -1, sy = i / 2 ? 1 : -1;
            QPainterPath corner;
            corner.moveTo(c.x() + sx * 12, c.y() + sy * 5);
            corner.lineTo(c.x() + sx * 12, c.y() + sy * 8);
            corner.quadTo(c.x() + sx * 12, c.y() + sy * 11, c.x() + sx * 9, c.y() + sy * 11);
            corner.lineTo(c.x() + sx * 5, c.y() + sy * 11);
            painter.drawPath(corner);
        }
        painter.drawLine(QPointF(c.x() - 4, c.y()), QPointF(c.x() + 4, c.y()));
        painter.drawLine(QPointF(c.x(), c.y() - 4), QPointF(c.x(), c.y() + 4));
        break;
    case Action::PasteText:
        painter.drawRoundedRect(QRectF(c.x() - 9.5, c.y() - 9, 19, 21), 3, 3);
        painter.setPen(Qt::NoPen);
        painter.setBrush(color);
        painter.drawRoundedRect(QRectF(c.x() - 5, c.y() - 12, 10, 6), 2, 2);
        painter.setPen(QPen(color, 1.9, Qt::SolidLine, Qt::RoundCap));
        painter.drawLine(QPointF(c.x() - 4.5, c.y() + 1), QPointF(c.x() + 4.5, c.y() + 1));
        painter.drawLine(QPointF(c.x() - 4.5, c.y() + 6), QPointF(c.x() + 1.5, c.y() + 6));
        break;
    default:
        break;
    }
}
