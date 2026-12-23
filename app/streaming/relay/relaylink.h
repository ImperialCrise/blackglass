#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QSslCertificate>
#include <QSslKey>
#include <QString>
#include <QThread>

#include <atomic>
#include <functional>

class RelayWorker;

// Encrypted link with Blackglass Companion, installed on the PC: mic, camera, cursor and files.
// Lives in its own thread, because the main Qt loop is stopped while connected.
// All public functions can be called from any thread.
class RelayLink
{
public:
    // Cursor shapes announced by the PC
    enum Cursor {
        CursorHidden = 0,
        CursorInVideo = 1,
        CursorArrow = 2,
        CursorText,
        CursorWait,
        CursorCross,
        CursorSizeNwse,
        CursorSizeNesw,
        CursorSizeWe,
        CursorSizeNs,
        CursorSizeAll,
        CursorNo,
        CursorHand,
    };

    struct Identity {
        QSslCertificate pc; // Sunshine certificate, known since pairing
        QSslCertificate mac;
        QSslKey macKey;
    };

    // Called from the link thread
    struct Events {
        std::function<void(bool connected)> connection;
        std::function<void(bool mic, bool camera)> wanted; // repeated every second
        std::function<void(const QString& name)> micApp; // who listens to the mic, before wanted
        std::function<void()> keyframe;
        std::function<void(int cursor)> cursor;
        std::function<void(bool plugged)> usbMouse; // the PC has a USB mouse, held by this Mac
        std::function<void(const QString& name, bool screenshot, bool sent)> file;
        std::function<void(bool playing)> game; // a game occupies the PC screen, repeated every second
        std::function<void(bool wanted)> makeRoom; // something useful is hidden by the notch, repeated every second
        std::function<void(int kind, const QByteArray& content)> clip; // copied on the PC
        std::function<void(const QJsonObject& news)> news; // see pc/companion/src/news.rs
        std::function<void(const QString& path)> received; // a file of the PC, now on the Mac
    };

    static constexpr quint16 PORT = 48020;

    // Clipboard: UTF-8 text or PNG image
    enum Clip { ClipText = 0, ClipPicture = 1 };
    static constexpr int MAX_CLIP = 20 * 1024 * 1024;

    RelayLink(const QString& host, quint16 port, const Identity& identity, const Events& events);
    ~RelayLink();

    void start();
    // After this call, no more events arrive
    void stop();

    void sendSound(const QByteArray& samples);
    void sendVideo(const QByteArray& image, bool keyframe);
    void setCursorOnMac(bool onMac);
    // Off at start. The PC only plugs in the USB mouse if asked, and removes it otherwise.
    void setUsbMouseWanted(bool wanted);
    void sendFile(const QString& path, bool screenshot);
    // Off at start: nothing copied is transferred without being asked for
    void setClipboardShared(bool shared);
    // Before the connection, only the latest content is kept
    void sendClip(int kind, const QByteArray& content);
    // What the PC should tell: music, notifications, health, finished, files, lock. Nothing at start.
    void setWishes(const QJsonObject& wishes);
    // Something to do at once, such as {"music": "next"}. Lost when not connected.
    void order(const QJsonObject& order);
    // Where the files dropped on the PC for the Mac are saved. finish prepares each one before it gets its name.
    void setInbox(const QString& folder, std::function<void(const QString& path)> finish);
    // Tells the PC that the Mac leaves on purpose, before stop()
    void sayGoodbye();
    // Buttons in USB order: left, right, middle, back, forward. Wheel in 120ths of a notch.
    void sendMouse(quint8 buttons, int x, int y, int wheel, int pan);

    // Runs a function in the link thread
    void post(std::function<void()> work);

    // A name coming from the PC, made harmless
    static QString safeName(const QString& name);

    // True if this certificate was signed by this PC's Sunshine
    static bool isSignedBy(const QSslCertificate& certificate, const QSslCertificate& authority);

private:
    QThread m_Thread;
    RelayWorker* m_Worker;
};
