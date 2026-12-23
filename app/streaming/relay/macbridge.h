#pragma once

#include "macmedia.h"
#include "relaylink.h"
#include "screenshotwatcher.h"

#include <QElapsedTimer>
#include <QMutex>
#include <QStringList>
#include <QThreadPool>

#include <atomic>
#include <memory>

class SdlInputHandler;

// What the Mac lends the PC while connected: mic, camera, cursor, screenshots and files.
// Use from the main thread.
class MacBridge
{
public:
    // Chosen in the settings, valid until the end of the connection
    struct Options {
        bool usbMouse;
        bool clipboard; // copy on one side, paste on the other
        bool autoGame; // switch to Game mode when a game takes the whole screen
    };

    MacBridge(const QString& host, const RelayLink::Identity& identity, SdlInputHandler* input, const Options& options);
    ~MacBridge();

    // On each loop iteration; other threads wake it with an SDL event
    void tick();

    // Message to show under the notch, empty if there is none
    QString takeNotice();

    // A PC application needs something the Mac does not lend yet. Empty if there is nothing to ask.
    struct Question {
        bool mic = false;
        bool camera = false;
        QString text;
        bool operator==(const Question& other) const { return mic == other.mic && camera == other.camera && text == other.text; }
    };
    Question question() const { return m_Question; }
    void answer(bool allowed);

    bool isConnected() const { return m_Connected; }
    bool usesMic() const { return m_MicAllowed; }
    bool usesCamera() const { return m_CameraAllowed; }
    bool sendsScreenshots() const { return m_Screenshots != nullptr; }
    bool isMicLive() const { return m_MicLive; }
    bool isCameraLive() const { return m_CameraLive; }
    bool hasUsbMouse() const { return m_UsbMouse; }
    // Windows shows something useful where the notch is
    bool wantsRoom() const { return m_Connected && m_MakeRoom; }

    void setMic(bool allowed);
    void setCamera(bool allowed);
    void setScreenshots(bool wanted);
    void sendFile(const QString& path);

private:
    void apply(bool micWanted, bool cameraWanted);
    void reapply();
    void followGame();
    void shareClipboard();
    void askAccess(MacMedia::Device device);
    void applyAnswer(MacMedia::Device device);
    void watchNeed(MacMedia::Device device);
    void updateQuestion();
    void notice(const QString& text);

    // Shared with macOS, which may answer after the end of the connection
    enum class Answer { None, Granted, Refused };
    struct Answers {
        std::atomic<Answer> mic {Answer::None};
        std::atomic<Answer> camera {Answer::None};
        std::atomic<Answer>& of(MacMedia::Device device) { return device == MacMedia::Device::Mic ? mic : camera; }
    };
    const std::shared_ptr<Answers> m_Answers = std::make_shared<Answers>();

    // What a PC application wants to use right now
    struct Need {
        std::atomic<bool> wanted {false};
        QElapsedTimer since;
        QElapsedTimer gone;
        QElapsedTimer opened;
        bool open = false; // the question is on screen
        bool declined = false; // not asked again for this call
        bool accessAsked = false;
    };
    Need m_MicNeed;
    Need m_CameraNeed;
    Need& need(MacMedia::Device device) { return device == MacMedia::Device::Mic ? m_MicNeed : m_CameraNeed; }
    Question m_Question;
    QMutex m_MicAppLock;
    QString m_MicApp;

    SdlInputHandler* m_Input;
    std::atomic<bool> m_Connected {false};
    std::atomic<bool> m_MicAllowed;
    std::atomic<bool> m_CameraAllowed;
    std::atomic<bool> m_MicLive {false};
    std::atomic<bool> m_CameraLive {false};
    std::atomic<bool> m_UsbMouse {false};
    std::atomic<int> m_Cursor {-1};
    std::atomic<bool> m_Playing {false};
    std::atomic<bool> m_MakeRoom {false};
    bool m_CursorOnMac = false;
    bool m_UsbMouseUsed = false;
    bool m_UsbMouseTold = false;
    const Options m_Options;
    bool m_PlayingSeen = false;
    bool m_SwitchedToGame = false;
    qint64 m_ClipNumber = -1;
    QElapsedTimer m_ClipChecked;

    QMutex m_ClipLock;
    bool m_ClipArrived = false;
    MacMedia::Copied m_ClipFromPc;
    QThreadPool m_ClipWorker; // image conversion

    // Only from the link thread
    bool m_MicWanted = false;
    bool m_CameraWanted = false;

    QMutex m_NoticeLock;
    QStringList m_Notices;

    std::unique_ptr<RelayLink> m_Link;
    std::unique_ptr<MacMedia> m_Media;
    std::unique_ptr<ScreenshotWatcher> m_Screenshots;
};
