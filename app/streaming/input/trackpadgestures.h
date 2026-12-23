#pragma once

#include <QHash>
#include <QPointF>

#include <algorithm>
#include <cmath>
#include <functional>

struct SDL_Window;

// Recognizes three fingers sliding together on the trackpad. Knows nothing of macOS, so it can be tested anywhere.
class SwipeReader
{
public:
    enum class Swipe { None, Up, Down, Left, Right };

    // Where the fingers are, from (0, 0) at the bottom left to (1, 1). Answers once per gesture.
    Swipe touched(const QHash<quintptr, QPointF>& fingers)
    {
        if (fingers.size() < 2) {
            m_Start.clear();
            m_Over = false;
            return Swipe::None;
        }
        if (fingers.size() > 3) {
            m_Over = true; // four fingers belong to macOS
        }
        if (m_Over || fingers.size() != 3) {
            return Swipe::None;
        }
        if (m_Start.size() != 3 || !holds(fingers)) {
            m_Start = fingers;
            return Swipe::None;
        }
        // Every finger has to go the same way: a palm resting there does not move
        double x = 0, y = 0, slowest = 1;
        for (auto it = fingers.begin(); it != fingers.end(); ++it) {
            const QPointF move = it.value() - m_Start.value(it.key());
            x += move.x() * WIDER / 3;
            y += move.y() / 3;
            slowest = std::min(slowest, std::hypot(move.x() * WIDER, move.y()));
        }
        const double along = std::max(std::abs(x), std::abs(y)), across = std::min(std::abs(x), std::abs(y));
        if (along < DISTANCE || along < across * 1.7 || slowest < DISTANCE * 0.5) {
            return Swipe::None;
        }
        m_Over = true;
        return std::abs(x) > std::abs(y) ? (x > 0 ? Swipe::Right : Swipe::Left) : (y > 0 ? Swipe::Up : Swipe::Down);
    }

private:
    static constexpr double WIDER = 1.6; // a trackpad is wider than it is high
    static constexpr double DISTANCE = 0.13;

    bool holds(const QHash<quintptr, QPointF>& fingers) const
    {
        for (auto it = fingers.begin(); it != fingers.end(); ++it) {
            if (!m_Start.contains(it.key())) {
                return false;
            }
        }
        return true;
    }

    QHash<quintptr, QPointF> m_Start;
    bool m_Over = false;
};

// Turns a pinch into notches of the wheel, as Windows zooms with Ctrl + wheel
class PinchReader
{
public:
    int pinched(double magnification)
    {
        m_Sum += magnification;
        const int steps = int(m_Sum / STEP);
        m_Sum -= steps * STEP;
        return steps;
    }
    void ended() { m_Sum = 0; }

private:
    static constexpr double STEP = 0.09;
    double m_Sum = 0;
};

// Gestures of the Mac's trackpad while connected. Only while this object lives.
class TrackpadGestures
{
public:
    struct Events {
        std::function<bool()> wanted; // the PC has the keyboard and the mouse
        std::function<void(SwipeReader::Swipe)> swipe;
        std::function<void(int steps)> zoom; // positive: closer
    };

    TrackpadGestures(SDL_Window* window, const Events& events);
    ~TrackpadGestures();
    TrackpadGestures(const TrackpadGestures&) = delete;
    TrackpadGestures& operator=(const TrackpadGestures&) = delete;

    // macOS keeps the gestures of three fingers for itself, as it does at first
    static bool areTakenByMac();

private:
    struct Private;
    Private* d;
};
