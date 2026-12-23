#pragma once

#include <QColor>
#include <QImage>
#include <QPolygonF>
#include <QRectF>
#include <QString>
#include <QVector>

struct SDL_Window;

// Places an image over the video, whichever engine displays it.
class NotchLayer
{
public:
    explicit NotchLayer(SDL_Window* window);
    ~NotchLayer();

    NotchLayer(const NotchLayer&) = delete;
    NotchLayer& operator=(const NotchLayer&) = delete;

    static bool isSupported();
    static bool prefersReducedMotion();
    // macOS then throttles full screen, often to 30 frames per second
    static bool isLowPowerMode();

    // For the tests: where the window is, and the zone macOS leaves to the cursor
    static QString cursorZone(SDL_Window* window, bool* limited);

    // Pixels per point on the current screen
    double scale() const;

    // Points hidden by the notch at the top of the window, 0 if it starts below
    double topInset() const;
    // Notch width in points
    double notchWidth() const;

    // rect is in points, from the top left corner of the window
    void present(const QImage& image, const QRectF& rect);
    // A small glow running along a line, one at a time, in points from the image corner. Empty: none.
    // macOS animates them by itself: nothing is redrawn here between two measurements.
    void showSparks(const QPolygonF& line, const QColor& color);
    // Little bars that dance with the music, in points from the image corner. Empty: none. Also animated by macOS.
    void showBars(const QVector<QRectF>& bars, const QColor& color);
    void hide();
    // Slides everything below the notch down, by this many points
    void movePicture(double points);

    // While the video engine restarts, its last image stays on screen, a little darker. In order:
    // freeze before the engine goes, hold after it is gone and again after the new one is there, release once it draws.
    void freezePicture();
    void holdPicture();
    void releasePicture();

private:
    SDL_Window* m_Window;
    void* m_View;
    void* m_Sparks = nullptr;
    void* m_Bars = nullptr;
    QVector<QRectF> m_BarRects;
    QColor m_BarColor;
    void* m_Frozen = nullptr;
};
