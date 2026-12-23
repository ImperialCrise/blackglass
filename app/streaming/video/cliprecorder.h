#pragma once

#include <QImage>
#include <QString>

#include <functional>

// Keeps the last seconds of a game in memory, already compressed, and writes them to a film on demand.
// Nothing touches the disk before that.
class ClipRecorder
{
public:
    static constexpr double SECONDS = 30;

    ClipRecorder();
    ~ClipRecorder(); // waits for the film being written
    ClipRecorder(const ClipRecorder&) = delete;
    ClipRecorder& operator=(const ClipRecorder&) = delete;

    // Call on each round. What was kept stays a minute after the game, in case one saves it from the desktop.
    void setRunning(bool running);
    bool hasClip() const;
    // done is called from another thread. The path is empty if it failed.
    void save(std::function<void(const QString& path, const QImage& picture)> done);

    // From the picture and sound threads: nothing happens without a running recorder
    static void addPicture(void* pixelBuffer);
    static void addSound(const void* samples, int frames, int channels, bool floats);

    struct Private;

private:
    Private* d;
};
