#include "input.h"

#include <Limelight.h>
#include "SDL_compat.h"
#include "streaming/streamutils.h"
#include "streaming/relay/relaylink.h"

void SdlInputHandler::notifyMouseLeave()
{
    if (m_NeedsManualCaptureOnLeave) {
        // SDL on Windows doesn't send the mouse button up until the mouse re-enters the window
        // after leaving it. This breaks some of the Aero snap gestures, so we'll capture it to
        // allow us to receive the mouse button up events later.
        //
        // On macOS and X11, capturing the mouse allows us to receive mouse motion outside the
        // window (button up already worked without capture).
        if (m_AbsoluteMouseMode && isCaptureActive()) {
            // NB: Not using SDL_GetGlobalMouseState() because we want our state not the system's
            Uint32 mouseState = SDL_GetMouseState(nullptr, nullptr);
            for (Uint32 button = SDL_BUTTON_LEFT; button <= SDL_BUTTON_X2; button++) {
                if (mouseState & SDL_BUTTON(button)) {
                    SDL_CaptureMouse(SDL_TRUE);
                    break;
                }
            }
        }
    }
}

void SdlInputHandler::releasePendingMouseCapture()
{
    if (m_NeedsManualCaptureOnLeave && (SDL_GetWindowFlags(m_Window) & SDL_WINDOW_MOUSE_CAPTURE)) {
        // Stop capturing the mouse now
        SDL_CaptureMouse(SDL_FALSE);
    }
    m_PendingMouseButtonsAllUpOnVideoRegionLeave = false;
}

void SdlInputHandler::setLocalCursor(int shape)
{
    if (shape == m_LocalCursor) {
        return;
    }
    m_LocalCursor = shape;
    m_MouseCursorCapturedVisibilityState = shape >= RelayLink::CursorArrow ? SDL_ENABLE : SDL_DISABLE;
    if (m_FakeMouseCaptureActive && m_AbsoluteMouseMode) {
        applyLocalCursor();
        if (m_MouseWasInVideoRegion) {
            SDL_ShowCursor(m_MouseCursorCapturedVisibilityState);
        }
    }
}

void SdlInputHandler::setPictureOffset(int points, bool settled)
{
    m_PictureOffset = points;
    if (!settled || !isCaptureActive() || !m_AbsoluteMouseMode) {
        return;
    }

    // The cursor did not move but Windows did, under it
    int x, y, windowX, windowY;
    SDL_GetGlobalMouseState(&x, &y);
    SDL_GetWindowPosition(m_Window, &windowX, &windowY);
    if (isMouseInVideoRegion(x - windowX, y - windowY)) {
        SDL_MouseMotionEvent motion = {};
        motion.type = SDL_MOUSEMOTION;
        motion.timestamp = SDL_GetTicks();
        motion.windowID = SDL_GetWindowID(m_Window);
        motion.x = x - windowX;
        motion.y = y - windowY;
        handleMouseMotionEvent(&motion);
    }
}

void SdlInputHandler::applyLocalCursor()
{
    SDL_SystemCursor kind;
    switch (m_LocalCursor) {
    case RelayLink::CursorArrow: kind = SDL_SYSTEM_CURSOR_ARROW; break;
    case RelayLink::CursorText: kind = SDL_SYSTEM_CURSOR_IBEAM; break;
    case RelayLink::CursorWait: kind = SDL_SYSTEM_CURSOR_WAIT; break;
    case RelayLink::CursorCross: kind = SDL_SYSTEM_CURSOR_CROSSHAIR; break;
    case RelayLink::CursorSizeNwse: kind = SDL_SYSTEM_CURSOR_SIZENWSE; break;
    case RelayLink::CursorSizeNesw: kind = SDL_SYSTEM_CURSOR_SIZENESW; break;
    case RelayLink::CursorSizeWe: kind = SDL_SYSTEM_CURSOR_SIZEWE; break;
    case RelayLink::CursorSizeNs: kind = SDL_SYSTEM_CURSOR_SIZENS; break;
    case RelayLink::CursorSizeAll: kind = SDL_SYSTEM_CURSOR_SIZEALL; break;
    case RelayLink::CursorNo: kind = SDL_SYSTEM_CURSOR_NO; break;
    case RelayLink::CursorHand: kind = SDL_SYSTEM_CURSOR_HAND; break;
    default: return;
    }

    if (m_LocalCursors[kind] == nullptr) {
        m_LocalCursors[kind] = SDL_CreateSystemCursor(kind);
    }
    if (m_LocalCursors[kind] != nullptr) {
        SDL_SetCursor(m_LocalCursors[kind]);
    }
}

void SdlInputHandler::setUsbMouse(const UsbMouse& send)
{
    releaseUsbButtons();
    m_UsbMouse = send;
}

void SdlInputHandler::releaseUsbButtons()
{
    if (m_UsbButtons != 0) {
        m_UsbButtons = 0;
        m_UsbMouse(0, 0, 0, 0, 0);
    }
}

void SdlInputHandler::sendButton(int button, bool pressed)
{
    // Same order as the USB mouse: left, right, middle, back, forward
    const quint8 bit = button == BUTTON_LEFT ? 1 : button == BUTTON_RIGHT ? 2 : button == BUTTON_MIDDLE ? 4 : button == BUTTON_X1 ? 8 : 16;

    // A button is always released where it was pressed
    if (pressed ? usesUsbMouse() : (m_UsbButtons & bit) != 0) {
        m_UsbButtons = pressed ? m_UsbButtons | bit : m_UsbButtons & ~bit;
        m_UsbMouse(m_UsbButtons, 0, 0, 0, 0);
    }
    else {
        LiSendMouseButtonEvent(pressed ? BUTTON_ACTION_PRESS : BUTTON_ACTION_RELEASE, button);
    }
}

void SdlInputHandler::sendWheel(int amount, bool horizontal)
{
    if (usesUsbMouse()) {
        m_UsbMouse(m_UsbButtons, 0, 0, horizontal ? 0 : amount, horizontal ? amount : 0);
    }
    else if (horizontal) {
        LiSendHighResHScrollEvent((short)amount);
    }
    else {
        LiSendHighResScrollEvent((short)amount);
    }
}

void SdlInputHandler::handleMouseButtonEvent(SDL_MouseButtonEvent* event)
{
    int button;

    if (event->which == SDL_TOUCH_MOUSEID) {
        // Ignore synthetic mouse events
        return;
    }
    else if (!isCaptureActive()) {
        if (event->button == SDL_BUTTON_LEFT && event->state == SDL_RELEASED &&
                isMouseInVideoRegion(event->x, event->y)) {
            // Capture the mouse again if clicked when unbound.
            // We start capture on left button released instead of
            // pressed to avoid sending an errant mouse button released
            // event to the host when clicking into our window (since
            // the pressed event was consumed by this code).
            setCaptureActive(true);
        }

        // Not capturing
        return;
    }
    else if (m_AbsoluteMouseMode && !isMouseInVideoRegion(event->x, event->y) && event->state == SDL_PRESSED) {
        // Ignore button presses outside the video region, but allow button releases
        return;
    }

    switch (event->button)
    {
        case SDL_BUTTON_LEFT:
            button = BUTTON_LEFT;
            break;
        case SDL_BUTTON_MIDDLE:
            button = BUTTON_MIDDLE;
            break;
        case SDL_BUTTON_RIGHT:
            button = BUTTON_RIGHT;
            break;
        case SDL_BUTTON_X1:
            button = BUTTON_X1;
            break;
        case SDL_BUTTON_X2:
            button = BUTTON_X2;
            break;
        default:
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Unhandled button event: %d",
                        event->button);
            return;
    }

    if (m_SwapMouseButtons) {
        if (button == BUTTON_RIGHT)
            button = BUTTON_LEFT;
        else if (button == BUTTON_LEFT)
            button = BUTTON_RIGHT;
    }

    sendButton(button, event->state == SDL_PRESSED);

    if (event->state == SDL_RELEASED && SDL_GetMouseState(nullptr, nullptr) == 0) {
        releasePendingMouseCapture();
    }
}

void SdlInputHandler::handleMouseMotionEvent(SDL_MouseMotionEvent* event)
{
    if (!isCaptureActive()) {
        // Not capturing
        return;
    }
    else if (event->which == SDL_TOUCH_MOUSEID) {
        // Ignore synthetic mouse events
        return;
    }

    // Batch only consecutive mouse motion events so motion isn't reordered past clicks
    Sint32 x = event->x, y = event->y, xrel = event->xrel, yrel = event->yrel;
    SDL_Event nextEvent;
    while (SDL_PeepEvents(&nextEvent, 1, SDL_PEEKEVENT, SDL_FIRSTEVENT, SDL_LASTEVENT) > 0 &&
           nextEvent.type == SDL_MOUSEMOTION) {
        SDL_PeepEvents(&nextEvent, 1, SDL_GETEVENT, SDL_FIRSTEVENT, SDL_LASTEVENT);
        event = &nextEvent.motion;

        // Ignore synthetic mouse events
        if (event->which != SDL_TOUCH_MOUSEID) {
            x = event->x;
            y = event->y;
            xrel += event->xrel;
            yrel += event->yrel;
        }
    }

    // We should not reference the original event anymore
    event = nullptr;

    if (m_AbsoluteMouseMode) {
        int windowWidth, windowHeight;
        SDL_GetWindowSize(m_Window, &windowWidth, &windowHeight);

        SDL_Rect src, dst;
        bool mouseInVideoRegion;

        src.x = src.y = 0;
        src.w = m_StreamWidth;
        src.h = m_StreamHeight;

        dst.x = dst.y = 0;
        dst.w = windowWidth;
        dst.h = windowHeight;

        // Use the stream and window sizes to determine the video region
        StreamUtils::scaleSourceToDestinationSurface(&src, &dst);
        dst.y += m_PictureOffset;

        mouseInVideoRegion = isMouseInVideoRegion(x, y, windowWidth, windowHeight);

        // Clamp motion to the video region. The last point of the screen counts as the very edge:
        // without it, Windows never sees its last pixels, where a hidden taskbar waits.
        x = x - dst.x >= dst.w - 1 ? dst.w : qMax(x - dst.x, 0);
        y = y - dst.y >= dst.h - 1 ? dst.h : qMax(y - dst.y, 0);

        // Send the mouse position update if one of the following is true:
        // a) it is in the video region now
        // b) it just left the video region (to ensure the mouse is clamped to the video boundary)
        // c) a mouse button is still down from before the cursor left the video region (to allow smooth dragging)
        Uint32 buttonState = SDL_GetMouseState(nullptr, nullptr);
        if (buttonState == 0) {
            releasePendingMouseCapture();
        }
        if (mouseInVideoRegion || m_MouseWasInVideoRegion || m_PendingMouseButtonsAllUpOnVideoRegionLeave) {
            LiSendMousePositionEvent((short)x, (short)y, dst.w, dst.h);
        }

        // Adjust the cursor visibility if applicable
        if (mouseInVideoRegion ^ m_MouseWasInVideoRegion) {
            SDL_ShowCursor((mouseInVideoRegion && m_MouseCursorCapturedVisibilityState == SDL_DISABLE) ? SDL_DISABLE : SDL_ENABLE);
            if (!mouseInVideoRegion && buttonState != 0) {
                // If we still have a button pressed on leave, wait for that to come up
                // before we stop sending mouse position events.
                m_PendingMouseButtonsAllUpOnVideoRegionLeave = true;
            }
        }

        m_MouseWasInVideoRegion = mouseInVideoRegion;
    }
    else if (usesUsbMouse()) {
        m_UsbMouse(m_UsbButtons, xrel, yrel, 0, 0);
    }
    else {
        LiSendMouseMoveEvent(xrel, yrel);
    }
}

void SdlInputHandler::handleMouseWheelEvent(SDL_MouseWheelEvent* event)
{
    if (!isCaptureActive()) {
        // Not capturing
        return;
    }
    else if (event->which == SDL_TOUCH_MOUSEID) {
        // Ignore synthetic mouse events
        return;
    }

    if (m_AbsoluteMouseMode) {
        int mouseX, mouseY;
        SDL_GetMouseState(&mouseX, &mouseY);
        if (!isMouseInVideoRegion(mouseX, mouseY)) {
            // Ignore scroll events outside the video region
            return;
        }
    }

#if SDL_VERSION_ATLEAST(2, 0, 18)
    if (event->preciseY != 0.0f) {
        // Invert the scroll direction if needed
        if (m_ReverseScrollDirection) {
            event->preciseY = -event->preciseY;
        }

#ifdef Q_OS_DARWIN
        // HACK: Clamp the scroll values on macOS to prevent OS scroll acceleration
        // from generating wild scroll deltas when scrolling quickly.
        event->preciseY = SDL_clamp(event->preciseY, -1.0f, 1.0f);
#endif

        sendWheel((int)(event->preciseY * 120), false); // WHEEL_DELTA
    }

    if (event->preciseX != 0.0f) {
        // Invert the scroll direction if needed
        if (m_ReverseScrollDirection) {
            event->preciseX = -event->preciseX;
        }

#ifdef Q_OS_DARWIN
        // HACK: Clamp the scroll values on macOS to prevent OS scroll acceleration
        // from generating wild scroll deltas when scrolling quickly.
        event->preciseX = SDL_clamp(event->preciseX, -1.0f, 1.0f);
#endif

        sendWheel((int)(event->preciseX * 120), true); // WHEEL_DELTA
    }
#else
    if (event->y != 0) {
        // Invert the scroll direction if needed
        if (m_ReverseScrollDirection) {
            event->y = -event->y;
        }

#ifdef Q_OS_DARWIN
        // See comment above
        event->y = SDL_clamp(event->y, -1, 1);
#endif

        LiSendScrollEvent((signed char)event->y);
    }

    if (event->x != 0) {
        // Invert the scroll direction if needed
        if (m_ReverseScrollDirection) {
            event->x = -event->x;
        }

#ifdef Q_OS_DARWIN
        // See comment above
        event->x = SDL_clamp(event->x, -1, 1);
#endif

        LiSendHScrollEvent((signed char)event->x);
    }
#endif
}

bool SdlInputHandler::isMouseInVideoRegion(int mouseX, int mouseY, int windowWidth, int windowHeight)
{
    SDL_Rect src, dst;

    if (windowWidth < 0 || windowHeight < 0) {
        SDL_GetWindowSize(m_Window, &windowWidth, &windowHeight);
    }

    src.x = src.y = 0;
    src.w = m_StreamWidth;
    src.h = m_StreamHeight;

    dst.x = dst.y = 0;
    dst.w = windowWidth;
    dst.h = windowHeight;

    // Use the stream and window sizes to determine the video region
    StreamUtils::scaleSourceToDestinationSurface(&src, &dst);
    dst.y += m_PictureOffset;

    return (mouseX >= dst.x && mouseX <= dst.x + dst.w) &&
           (mouseY >= dst.y && mouseY <= dst.y + dst.h);
}

void SdlInputHandler::updatePointerRegionLock()
{
    // Pointer region lock is irrelevant in relative mouse mode
    if (SDL_GetRelativeMouseMode()) {
        return;
    }

    // Our pointer lock behavior tracks with the fullscreen mode unless the user has
    // toggled it themselves using the keyboard shortcut. If that's the case, they
    // have full control over it and we don't touch it anymore.
    if (!m_PointerRegionLockToggledByUser) {
        // Lock the pointer in true full-screen mode or in any fullscreen mode when only a single monitor is present
        Uint32 fullscreenFlags = SDL_GetWindowFlags(m_Window) & SDL_WINDOW_FULLSCREEN_DESKTOP;
        m_PointerRegionLockActive = (fullscreenFlags == SDL_WINDOW_FULLSCREEN) ||
                                    (fullscreenFlags != 0 && SDL_GetNumVideoDisplays() == 1);
    }

    bool lock = isCaptureActive() && m_PointerRegionLockActive;
#ifdef Q_OS_DARWIN
    // The cursor cannot leave a full screen picture when there is no other screen. Limiting it anyway
    // is harmful on macOS: after a trip through a window, it stops short of the bottom.
    if ((SDL_GetWindowFlags(m_Window) & SDL_WINDOW_FULLSCREEN) && SDL_GetNumVideoDisplays() == 1) {
        lock = false;
    }
#endif

    // If region lock is enabled, grab the cursor so it can't accidentally leave our window.
    if (lock) {
#if SDL_VERSION_ATLEAST(2, 0, 18)
        SDL_Rect src, dst;

        src.x = src.y = 0;
        src.w = m_StreamWidth;
        src.h = m_StreamHeight;

        dst.x = dst.y = 0;
        SDL_GetWindowSize(m_Window, &dst.w, &dst.h);

        // Use the stream and window sizes to determine the video region
        StreamUtils::scaleSourceToDestinationSurface(&src, &dst);

        // SDL 2.0.18 lets us lock the cursor to a specific region
        SDL_SetWindowMouseRect(m_Window, &dst);
#elif SDL_VERSION_ATLEAST(2, 0, 15)
        // SDL 2.0.15 only lets us lock the cursor to the whole window
        SDL_SetWindowMouseGrab(m_Window, SDL_TRUE);
#else
        SDL_SetWindowGrab(m_Window, SDL_TRUE);
#endif
    }
    else {
        // Allow the cursor to leave the bounds of our video region or window
#if SDL_VERSION_ATLEAST(2, 0, 18)
        SDL_SetWindowMouseRect(m_Window, nullptr);
#elif SDL_VERSION_ATLEAST(2, 0, 15)
        SDL_SetWindowMouseGrab(m_Window, SDL_FALSE);
#else
        SDL_SetWindowGrab(m_Window, SDL_FALSE);
#endif
    }
}
