#include "miniwindow.h"

#include <QtGlobal>

#include <algorithm>

static const int MARGIN = 18;

SDL_Rect MiniWindow::place(const SDL_Rect& room, double ratio)
{
    int width = std::clamp(int(room.w * 0.32), 320, 640);
    int height = int(width / ratio + 0.5);
    if (height > room.h / 2) {
        height = room.h / 2;
        width = int(height * ratio + 0.5);
    }
    return {room.x + room.w - width - MARGIN, room.y + room.h - height - MARGIN, width, height};
}

void MiniWindow::enter(double ratio)
{
    SDL_GetWindowPosition(m_Window, &m_Before.x, &m_Before.y);
    SDL_GetWindowSize(m_Window, &m_Before.w, &m_Before.h);
    SDL_Rect room;
    if (SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(m_Window), &room) != 0) {
        room = m_Before;
    }
    const SDL_Rect mini = place(room, ratio);
    SDL_SetWindowBordered(m_Window, SDL_FALSE);
    SDL_SetWindowSize(m_Window, mini.w, mini.h);
    SDL_SetWindowPosition(m_Window, mini.x, mini.y);
    SDL_SetWindowAlwaysOnTop(m_Window, SDL_TRUE);
    dress(m_Window, true);
    m_Active = true;
    m_Dragging = false;
}

void MiniWindow::leave()
{
    m_Active = false;
    dress(m_Window, false);
    SDL_SetWindowAlwaysOnTop(m_Window, SDL_FALSE);
    SDL_SetWindowBordered(m_Window, SDL_TRUE);
    SDL_SetWindowSize(m_Window, m_Before.w, m_Before.h);
    SDL_SetWindowPosition(m_Window, m_Before.x, m_Before.y);
    SDL_RaiseWindow(m_Window);
}

MiniWindow::Answer MiniWindow::handleEvent(const SDL_Event& event)
{
    if (!m_Active) {
        return Answer::NotMine;
    }
    switch (event.type) {
    case SDL_MOUSEBUTTONDOWN:
        if (event.button.button == SDL_BUTTON_LEFT) {
            if (event.button.clicks >= 2) {
                m_Dragging = false;
                return Answer::Back;
            }
            int x, y;
            SDL_GetGlobalMouseState(&x, &y);
            int windowX, windowY;
            SDL_GetWindowPosition(m_Window, &windowX, &windowY);
            m_Grab = {x - windowX, y - windowY};
            m_Dragging = true;
        }
        return Answer::Taken;
    case SDL_MOUSEBUTTONUP:
        m_Dragging = false;
        return Answer::Taken;
    case SDL_MOUSEMOTION:
        if (m_Dragging) {
            // From the screen: the window itself moves under the cursor
            int x, y;
            if (SDL_GetGlobalMouseState(&x, &y) & SDL_BUTTON_LMASK) {
                SDL_SetWindowPosition(m_Window, x - m_Grab.x, y - m_Grab.y);
            }
            else {
                m_Dragging = false;
            }
        }
        return Answer::Taken;
    case SDL_KEYDOWN:
        return event.key.keysym.sym == SDLK_ESCAPE || event.key.keysym.sym == SDLK_RETURN ? Answer::Back : Answer::Taken;
    case SDL_KEYUP:
    case SDL_MOUSEWHEEL:
    case SDL_FINGERDOWN:
    case SDL_FINGERUP:
    case SDL_FINGERMOTION:
        return Answer::Taken;
    default:
        return Answer::NotMine;
    }
}

#ifndef Q_OS_DARWIN
void MiniWindow::dress(SDL_Window*, bool) {}
#endif
