#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <functional>

struct SDL_Window;

// The Mac's mic, camera and files. Nothing turns on without the permission given to macOS.
class MacMedia
{
public:
    enum class Device { Mic, Camera };
    enum class Access { Unknown, Granted, Denied };

    // Called from the macOS capture threads
    struct Events {
        std::function<void(const QByteArray&, bool keyframe)> video; // H.264
    };

    explicit MacMedia(const Events& events);
    ~MacMedia();
    MacMedia(const MacMedia&) = delete;
    MacMedia& operator=(const MacMedia&) = delete;

    static bool isSupported();
    static Access access(Device device);
    // The answer arrives later, on a macOS thread
    static void requestAccess(Device device, std::function<void(bool granted)> answered);

    void startCamera();
    void stopCamera();
    void requestKeyframe();

    // Mac clipboard. The number changes on each copy, and reading it shows nothing of the content.
    struct Copied {
        QByteArray text; // UTF-8
        QByteArray picture; // PNG, or TIFF to be passed through toPng
    };
    static qint64 clipboardNumber();
    static Copied readClipboard(); // empty for a password or a file
    static qint64 writeClipboard(const Copied& copied); // returns the new number
    static QByteArray toPng(const QByteArray& picture); // slow: off the main thread

    static QString screenshotFolder();
    static bool isScreenshot(const QString& path);
    // In dBm, 0 when this interface is not the Wi-Fi. slow: on the crowded 2.4 GHz band.
    static int wifiSignal(const QString& interface, bool vpn, bool* slow);
    // As a browser does for what it downloads, so that macOS checks it before opening
    static void markDownloaded(const QString& path);
    static void showInFinder(const QString& path);
    enum class SettingsPane { Battery, Trackpad, AirDrop };
    static void openSettings(SettingsPane pane);
    // In the corner of the Mac, when one is not looking at the PC. macOS asks for the permission the first time.
    static void notify(const QString& title, const QString& text);
    static void chooseFiles(SDL_Window* window, std::function<void(const QStringList&)> chosen);

private:
    struct Private;
    Private* d;
};

// The mic chosen in the notch, otherwise the one of macOS. All but silence() from a single thread, which macOS may block for seconds.
class MacMic
{
public:
    explicit MacMic(std::function<void(const QByteArray&)> sound); // mono, 48 kHz, 16 bits; from a macOS thread
    ~MacMic();
    MacMic(const MacMic&) = delete;
    MacMic& operator=(const MacMic&) = delete;

    void silence(); // nothing is passed on any more, even if the mic is still on
    bool start();
    void stop();
    bool isOutdated(bool standardChanged) const; // false if the right mic is already on
    int quietFor() const; // milliseconds since the last sound

private:
    bool open(const QString& id);

    struct Private;
    Private* d;
};
