#pragma once

#include "SDL_compat.h"

// The PC in a small window over the Mac's own, in the bottom right corner.
// The keyboard and the mouse stay on the Mac: dragging moves it, a double-click brings it back.
class MiniWindow
{
public:
    enum class Answer { NotMine, Taken, Back };

    explicit MiniWindow(SDL_Window* window) : m_Window(window) {}

    bool isActive() const { return m_Active; }
    // The window must have left full screen
    void enter(double ratio);
    void leave();
    Answer handleEvent(const SDL_Event& event);

    static SDL_Rect place(const SDL_Rect& room, double ratio);

private:
    static void dress(SDL_Window* window, bool mini);

    SDL_Window* m_Window;
    bool m_Active = false;
    bool m_Dragging = false;
    SDL_Rect m_Before {};
    SDL_Point m_Grab {};
};
