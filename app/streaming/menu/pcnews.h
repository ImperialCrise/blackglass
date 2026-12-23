#pragma once

#include <QImage>
#include <QString>

// What the notch shows about the PC. Told by Blackglass Companion, or measured here.

struct PcMusic
{
    QString app, title, artist;
    QImage cover;
    bool playing = false, next = false, previous = false;
    double position = 0, duration = 0; // in seconds, when it was told
    bool isEmpty() const { return title.isEmpty(); }
    bool isSameTrack(const PcMusic& other) const { return app == other.app && title == other.title && artist == other.artist; }
};

// -1 when unknown
struct PcHealth
{
    int processor = -1, graphics = -1; // in %
    int degrees = -1; // of the graphics card
    double memory = -1, memoryTotal = 0; // in GB
    QString processorName, graphicsName;
    bool isEmpty() const { return processor < 0; }
};

// A few seconds under the notch
struct NotchCard
{
    enum class Kind { Music, Notification, Done, File, Clip, AirDrop };
    Kind kind = Kind::Notification;
    QString source; // small, above the title
    QString title, detail;
    QImage picture;
    QString path; // of a file on the Mac: a click shows it
};
