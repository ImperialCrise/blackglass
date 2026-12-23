#pragma once

#include <atomic>

#include <QElapsedTimer>
#include <QMap>
#include <QSemaphore>
#include <QSize>
#include <QThread>
#include <QQuickWindow>

#include <Limelight.h>
#include <opus_multistream.h>
#include "backend/networkpath.h"
#include "backend/nvcomputer.h"
#include "settings/streamingpreferences.h"
#include "input/input.h"
#include "menu/notchmenu.h"
#include "displaymode.h"
#include "screenfollower.h"
#include "video/decoder.h"
#include "audio/renderers/renderer.h"
#include "video/overlaymanager.h"

class SupportedVideoFormatList : public QList<int>
{
public:
    operator int() const
    {
        int value = 0;

        for (const int v : *this) {
            value |= v;
        }

        return value;
    }

    void
    removeByMask(int mask)
    {
        int i = 0;
        while (i < this->length()) {
            if (this->value(i) & mask) {
                this->removeAt(i);
            }
            else {
                i++;
            }
        }
    }

    void
    deprioritizeByMask(int mask)
    {
        QList<int> deprioritizedList;

        int i = 0;
        while (i < this->length()) {
            if (this->value(i) & mask) {
                deprioritizedList.append(this->takeAt(i));
            }
            else {
                i++;
            }
        }

        this->append(std::move(deprioritizedList));
    }

    int maskByServerCodecModes(int serverCodecModes)
    {
        int mask = 0;

        const QMap<int, int> mapping = {
            {SCM_H264, VIDEO_FORMAT_H264},
            {SCM_H264_HIGH8_444, VIDEO_FORMAT_H264_HIGH8_444},
            {SCM_HEVC, VIDEO_FORMAT_H265},
            {SCM_HEVC_MAIN10, VIDEO_FORMAT_H265_MAIN10},
            {SCM_HEVC_REXT8_444, VIDEO_FORMAT_H265_REXT8_444},
            {SCM_HEVC_REXT10_444, VIDEO_FORMAT_H265_REXT10_444},
            {SCM_AV1_MAIN8, VIDEO_FORMAT_AV1_MAIN8},
            {SCM_AV1_MAIN10, VIDEO_FORMAT_AV1_MAIN10},
            {SCM_AV1_HIGH8_444, VIDEO_FORMAT_AV1_HIGH8_444},
            {SCM_AV1_HIGH10_444, VIDEO_FORMAT_AV1_HIGH10_444},
        };

        for (QMap<int, int>::const_iterator it = mapping.cbegin(); it != mapping.cend(); ++it) {
            if (serverCodecModes & it.key()) {
                mask |= it.value();
                serverCodecModes &= ~it.key();
            }
        }

        // Make sure nobody forgets to update this for new SCM values
        SDL_assert(serverCodecModes == 0);

        int val = *this;
        return val & mask;
    }
};

class NotchController;
class MacBridge;
class SessionMenuHost;

class Session : public QObject
{
    Q_OBJECT

    friend class SdlInputHandler;
    friend class DeferredSessionCleanupTask;
    friend class AsyncConnectionStartThread;
    friend class SessionMenuHost;
    friend class RestartThread;

public:
    explicit Session(QSharedPointer<NvComputer> computer, NvApp& app, StreamingPreferences *preferences = nullptr);
    virtual ~Session();

    Q_INVOKABLE bool initialize(QQuickWindow* qtWindow);
    Q_INVOKABLE void start();
    Q_INVOKABLE void interrupt();
    Q_PROPERTY(QStringList launchWarnings MEMBER m_LaunchWarnings NOTIFY launchWarningsChanged);

    // True if the network dropped: the same session can be reopened
    Q_PROPERTY(bool connectionLost READ isConnectionLost)
    bool isConnectionLost() const { return m_ConnectionLost; }

    // It ended to come back with other settings
    Q_PROPERTY(bool settingsChanged READ areSettingsChanged)
    bool areSettingsChanged() const { return m_SettingsChanged; }

    // Identical session, which treats a startup failure as a new outage
    Session* createSuccessor();

    QSharedPointer<NvComputer> computer() const { return m_Computer; }

    // The connection held long enough not to be a false start
    bool ranWell() const { return m_StreamingTime.isValid() && m_StreamingTime.elapsed() > 30000; }

    static
    void getDecoderInfo(SDL_Window* window,
                        bool& isHardwareAccelerated, bool& isFullScreenOnly,
                        bool& isHdrSupported, QSize& maxResolution);

    static Session* get()
    {
        return s_ActiveSession;
    }

    Overlay::OverlayManager& getOverlayManager()
    {
        return m_OverlayManager;
    }

    void flushWindowEvents();

    void setShouldExit(bool quitHostApp = false);

signals:
    void stageStarting(QString stage);

    void stageFailed(QString stage, int errorCode, QString failingPorts);

    void connectionStarted();

    void displayLaunchError(QString text);

    void quitStarting();

    void sessionFinished(int portTestResult);

    void launchWarningsChanged();

private:
    void exec();

    void handleConnectionTerminated(int errorCode);

    void dispatchDeferredCleanup();

    bool startConnectionAsync();

    // Picture settings changed from the notch. In most cases the same window stays, on its last image.
    NotchMenu::Tuning currentTuning() const;
    QSize sizeOf(const NotchMenu::Tuning& tuning) const;
    int advisedBitrate(const NotchMenu::Tuning& tuning) const; // in Mbps
    // False when only a whole new session can apply them
    void findOtherFormat(SDL_Window* testWindow);
    bool beginRestart(const NotchMenu::Tuning& tuning, NotchController* menu);
    void restartConnection(); // on its own thread
    void endRestart(NotchController* menu);
    void waitForRestart();
    void forgetTuning();
    void watchStream(MacBridge* bridge); // the picture never came back: return to the previous settings

    bool validateLaunch(SDL_Window* testWindow);

    void emitLaunchWarning(QString text);

    bool populateDecoderProperties(SDL_Window* window);

    IAudioRenderer* createAudioRenderer(const POPUS_MULTISTREAM_CONFIGURATION opusConfig);

    bool initializeAudioRenderer();

    bool testAudio(int audioConfiguration);

    int getAudioRendererCapabilities(int audioConfiguration);

    void getWindowDimensions(int desiredWidth, int desiredHeight, bool onlyPixelPerfect,
                             int& x, int& y,
                             int& width, int& height);

    void toggleFullscreen();
    void fitScreen(); // to call right before full screen
    void measureScreen();
    bool followScreen(NotchController* menu); // like beginRestart()
    void bringMainWindowHere();

    void notifyMouseEmulationMode(bool enabled);

    void updateOptimalWindowDisplayMode();

    enum class DecoderAvailability {
        None,
        Software,
        Hardware
    };

    static
    DecoderAvailability getDecoderAvailability(SDL_Window* window,
                                               StreamingPreferences::VideoDecoderSelection vds,
                                               int videoFormat, int width, int height, int frameRate);

    static
    bool chooseDecoder(StreamingPreferences::VideoDecoderSelection vds,
                       StreamingPreferences::RendererSelection renderer,
                       SDL_Window* window, int videoFormat, int width, int height,
                       int frameRate, bool enableVsync, bool enableFramePacing,
                       bool testOnly,
                       IVideoDecoder*& chosenDecoder);

    static
    void clStageStarting(int stage);

    static
    void clStageFailed(int stage, int errorCode);

    static
    void clConnectionTerminated(int errorCode);

    static
    void clRumble(unsigned short controllerNumber, unsigned short lowFreqMotor, unsigned short highFreqMotor);

    static
    void clConnectionStatusUpdate(int connectionStatus);

    static
    void clSetHdrMode(bool enabled);

    static
    void clRumbleTriggers(uint16_t controllerNumber, uint16_t leftTrigger, uint16_t rightTrigger);

    static
    void clSetMotionEventState(uint16_t controllerNumber, uint8_t motionType, uint16_t reportRateHz);

    static
    void clSetControllerLED(uint16_t controllerNumber, uint8_t r, uint8_t g, uint8_t b);

    static
    void clSetAdaptiveTriggers(uint16_t controllerNumber, uint8_t eventFlags, uint8_t typeLeft, uint8_t typeRight, uint8_t *left, uint8_t *right);

    static
    int arInit(int audioConfiguration,
               const POPUS_MULTISTREAM_CONFIGURATION opusConfig,
               void* arContext, int arFlags);

    static
    void arCleanup();

    static
    void arDecodeAndPlaySample(char* sampleData, int sampleLength);

    static
    int drSetup(int videoFormat, int width, int height, int frameRate, void*, int);

    static
    void drCleanup();

    static
    int drSubmitDecodeUnit(PDECODE_UNIT du);

    StreamingPreferences* m_Preferences;
    bool m_IsFullScreen;
    SupportedVideoFormatList m_SupportedVideoFormats; // Sorted in order of descending priority
    STREAM_CONFIGURATION m_StreamConfig;
    DECODER_RENDERER_CALLBACKS m_VideoCallbacks;
    AUDIO_RENDERER_CALLBACKS m_AudioCallbacks;
    QSharedPointer<NvComputer> m_Computer;
    NvApp m_App;
    SDL_Window* m_Window;
    IVideoDecoder* m_VideoDecoder;
    SDL_mutex* m_DecoderLock;
    bool m_AudioMuted;
    Uint32 m_FullScreenFlag;
    QQuickWindow* m_QtWindow;
    bool m_UnexpectedTermination;
    int m_TerminationErrorCode;
    bool m_ConnectionLost;
    bool m_IsReconnection;
    bool m_SettingsChanged = false;
    std::atomic<bool> m_SoundOff {false};

    // What this session shows. Only written to the preferences once it is seen to work.
    StreamingPreferences::Picture m_Picture {};
    bool m_Away = false;
    NetworkPath m_Path;
    QSize m_ExactSize; // of the Mac screen, in pixels
    bool m_StartedExact = false;
    int m_OtherFormat = 0; // the same codec with sharp text if it is off, without it if it is on; 0: cannot switch live
    // One picture dot = one pixel, as long as the picture is in full screen
    std::unique_ptr<PixelPerfectDisplay> m_PixelPerfect;
    ScreenFollower m_ScreenFollower;
    static inline QSize s_RefusedScreen; // the PC could not show this size: do not ask again by ourselves
    Uint32 m_LastScreenLook = 0;
    bool m_TuningRequested = false;
    NotchMenu::Tuning m_RequestedTuning;
    std::atomic<bool> m_Restarting {false}; // no connection: nothing may be sent
    std::atomic<bool> m_RestartCancelled {false};
    bool m_AwaitingFrame = false;
    bool m_PictureOnTrial = false;
    bool m_MiniRequested = false;
    // For "why is it slow"
    StreamWatch m_Watch;
    int m_PausesSeen = 0;
    bool m_ToldAirDrop = false;
    Uint32 m_LastFacts = 0, m_LastWifi = 0;
    static inline std::atomic<int> s_WifiSignal {0};
    static inline std::atomic<bool> s_SlowWifi {false};
    QThread* m_RestartThread = nullptr;
    Uint32 m_RestartStart = 0;
    int m_RestartGamepads = 0;
    static inline std::atomic<int> s_ConnectionNumber {0};
    QElapsedTimer m_StreamingTime;
    SdlInputHandler* m_InputHandler;
    int m_MouseEmulationRefCount;
    int m_FlushingWindowEventsRef;
    QStringList m_LaunchWarnings;
    bool m_ShouldExit;

    bool m_AsyncConnectionSuccess;
    int m_PortTestResults;

    int m_ActiveVideoFormat;
    int m_ActiveVideoWidth;
    int m_ActiveVideoHeight;
    int m_ActiveVideoFrameRate;

    OpusMSDecoder* m_OpusDecoder;
    IAudioRenderer* m_AudioRenderer;
    OPUS_MULTISTREAM_CONFIGURATION m_ActiveAudioConfig;
    OPUS_MULTISTREAM_CONFIGURATION m_OriginalAudioConfig;
    int m_AudioSampleCount;
    Uint32 m_DropAudioEndTime;

    Overlay::OverlayManager m_OverlayManager;

    static CONNECTION_LISTENER_CALLBACKS k_ConnCallbacks;
    static Session* s_ActiveSession;
    static QSemaphore s_ActiveSessionSemaphore;
};
