#pragma once

struct SDL_Window;

// While connecting in full screen, sets the Mac screen to the mode where one picture dot
// lands exactly on one pixel. macOS restores the previous mode by itself if the app stops.
class PixelPerfectDisplay
{
public:
    PixelPerfectDisplay(SDL_Window* window, int streamWidth, int streamHeight);
    ~PixelPerfectDisplay();
    PixelPerfectDisplay(const PixelPerfectDisplay&) = delete;
    PixelPerfectDisplay& operator=(const PixelPerfectDisplay&) = delete;

private:
    unsigned int m_Display = 0;
    void* m_Previous = nullptr;
};
