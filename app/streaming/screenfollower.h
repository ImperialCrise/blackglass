#pragma once

#include <QSize>

#include <cstdint>

// Full screen on another screen: decides when the picture has to take its size.
class ScreenFollower
{
public:
    enum class Step {
        None,
        Refit,      // macOS moved the window by itself: enter full screen again, for this screen
        NewPicture, // ask the PC for the size of this screen
    };

    // Full screen was entered on a screen of this size, in pixels
    void fitted(const QSize& screen)
    {
        m_Fitted = screen;
        m_Seen = QSize();
    }

    // To call while in full screen, with the screen under the window and the picture sent by the PC
    Step look(const QSize& screen, const QSize& picture, uint32_t now)
    {
        if (screen.isEmpty() || screen == picture) {
            m_Seen = m_Asked = QSize();
            return Step::None;
        }
        if (screen != m_Seen) {
            m_Seen = screen;
            m_Since = now;
        }
        if (now - m_Since < SETTLE_MS || screen == m_Asked) {
            return Step::None;
        }
        if (screen != m_Fitted) {
            m_Since = now;
            m_Fitted = screen; // once is enough, even if the screen refuses
            return Step::Refit;
        }
        m_Asked = screen;
        return Step::NewPicture;
    }

    // Something is about to change: look again soon
    bool isWaiting() const { return !m_Seen.isEmpty() && m_Seen != m_Asked; }

    // Screens come and go for a moment when a cable is plugged in
    static const uint32_t SETTLE_MS = 700;

private:
    QSize m_Fitted, m_Seen, m_Asked;
    uint32_t m_Since = 0;
};
