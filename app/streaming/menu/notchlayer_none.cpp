#include "notchlayer.h"

// The menu is only displayed on Mac for now.
NotchLayer::NotchLayer(SDL_Window* window) : m_Window(window), m_View(nullptr) {}
NotchLayer::~NotchLayer() {}
bool NotchLayer::isSupported() { return false; }
bool NotchLayer::prefersReducedMotion() { return false; }
bool NotchLayer::isLowPowerMode() { return false; }
double NotchLayer::scale() const { return 1; }
double NotchLayer::topInset() const { return 0; }
double NotchLayer::notchWidth() const { return 184; }
void NotchLayer::present(const QImage&, const QRectF&) {}
QString NotchLayer::cursorZone(SDL_Window*, bool* limited) { *limited = false; return {}; }
void NotchLayer::showSparks(const QPolygonF&, const QColor&) {}
void NotchLayer::showBars(const QVector<QRectF>&, const QColor&) {}
void NotchLayer::hide() {}
void NotchLayer::movePicture(double) {}
void NotchLayer::freezePicture() {}
void NotchLayer::holdPicture() {}
void NotchLayer::releasePicture() {}
