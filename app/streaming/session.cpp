#include "streaming/input/macfunctionkeys.h"
#include "session.h"
#include "settings/phrases.h"
#include "settings/streamingpreferences.h"
#include "streaming/streamutils.h"
#include "streaming/input/trackpadgestures.h"
#include "streaming/menu/miniwindow.h"
#include "streaming/menu/notchcontroller.h"
#include "streaming/relay/maccamera.h"
#include "streaming/relay/macsound.h"
#include "streaming/relay/macbridge.h"
#include "streaming/displaymode.h"
#include "streaming/video/cliprecorder.h"
#include "backend/identitymanager.h"
#include "backend/richpresencemanager.h"

#include <Limelight.h>
#include "SDL_compat.h"
#include "utils.h"

#ifdef HAVE_FFMPEG
#include "video/ffmpeg.h"
#endif

#ifdef HAVE_SLVIDEO
#include "video/slvid.h"
#endif

#ifdef Q_OS_WIN32
// Scaling the icon down on Win32 looks dreadful, so render at lower res
#define ICON_SIZE 32
#else
#define ICON_SIZE 64
#endif

#define SDL_CODE_FLUSH_WINDOW_EVENT_BARRIER 100
#define SDL_CODE_GAMECONTROLLER_RUMBLE 101
#define SDL_CODE_GAMECONTROLLER_RUMBLE_TRIGGERS 102
#define SDL_CODE_GAMECONTROLLER_SET_MOTION_EVENT_STATE 103
#define SDL_CODE_GAMECONTROLLER_SET_CONTROLLER_LED 104
#define SDL_CODE_GAMECONTROLLER_SET_ADAPTIVE_TRIGGERS 105
#define SDL_CODE_CONNECTION_TERMINATED 106
#define SDL_CODE_STREAM_RESTARTED 107

#define RESTART_TIMEOUT_MS 20000
#define RESTART_REQUEST_TIMEOUT_MS 12000

#include <openssl/rand.h>

#include <QCoreApplication>
#include <QRunnable>
#include <QThread>
#include <QThreadPool>
#include <QSvgRenderer>
#include <QPainter>
#include <QImage>
#include <QGuiApplication>
#include <QCursor>
#include <QScreen>

#include <memory>
#include <math.h>
#include <stdarg.h>
#include <string.h>
#include <utility>

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QQuickOpenGLUtils>
#endif

#define CONN_TEST_SERVER "qt.conntest.moonlight-stream.org"

CONNECTION_LISTENER_CALLBACKS Session::k_ConnCallbacks = {
    Session::clStageStarting,
    nullptr,
    Session::clStageFailed,
    nullptr,
    Session::clConnectionTerminated,
    Session::clRumble,
    Session::clConnectionStatusUpdate,
    Session::clSetHdrMode,
    Session::clRumbleTriggers,
    Session::clSetMotionEventState,
    Session::clSetControllerLED,
    Session::clSetAdaptiveTriggers
};

Session* Session::s_ActiveSession;
QSemaphore Session::s_ActiveSessionSemaphore(1);

static void drainPendingSessionEvents()
{
    SDL_Event event;
    while (SDL_PeepEvents(&event, 1, SDL_GETEVENT, SDL_USEREVENT, SDL_USEREVENT) > 0) {
        if (event.user.code == SDL_CODE_GAMECONTROLLER_SET_ADAPTIVE_TRIGGERS) {
            SDL_free(event.user.data2);
        }
    }

    SDL_FlushEvent(SDL_QUIT);
    SDL_FlushEvent(SDL_RENDER_DEVICE_RESET);
}

void Session::clStageStarting(int stage)
{
    if (s_ActiveSession->m_Restarting) {
        return; // the notch says what is going on
    }

    // We know this is called on the same thread as LiStartConnection()
    // which happens to be the main thread, so it's cool to interact
    // with the GUI in these callbacks.
    emit s_ActiveSession->stageStarting(QString::fromLocal8Bit(LiGetStageName(stage)));
}

void Session::clStageFailed(int stage, int errorCode)
{
    if (s_ActiveSession->m_Restarting) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Restart failed: %s, error %d", LiGetStageName(stage), errorCode);
        return;
    }

    // Perform the port test now, while we're on the async connection thread and not blocking the UI.
    unsigned int portFlags = LiGetPortFlagsFromStage(stage);
    if (!s_ActiveSession->m_IsReconnection) {
        s_ActiveSession->m_PortTestResults = LiTestClientConnectivity(CONN_TEST_SERVER, 443, portFlags);
    }

    char failingPorts[128];
    LiStringifyPortFlags(portFlags, ", ", failingPorts, sizeof(failingPorts));
    emit s_ActiveSession->stageFailed(QString::fromLocal8Bit(LiGetStageName(stage)), errorCode, QString(failingPorts));
}

void Session::clConnectionTerminated(int errorCode)
{
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Connection terminated: %d",
                 errorCode);

    // Dispatch termination handling onto the main thread so it is serialized
    // with session teardown and never dereferences s_ActiveSession off-thread.
    SDL_Event event = {};
    event.type = SDL_USEREVENT;
    event.user.code = SDL_CODE_CONNECTION_TERMINATED;
    event.user.data1 = reinterpret_cast<void*>(static_cast<intptr_t>(errorCode));
    event.user.data2 = reinterpret_cast<void*>(static_cast<intptr_t>(s_ConnectionNumber.load()));
    SDL_PushEvent(&event);
}

void Session::handleConnectionTerminated(int errorCode)
{
    m_TerminationErrorCode = errorCode;

    // Display the termination dialog if this was not intended
    switch (errorCode) {
    case ML_ERROR_GRACEFUL_TERMINATION:
        break;

    case ML_ERROR_NO_VIDEO_TRAFFIC:
    {
        m_UnexpectedTermination = true;
        m_ConnectionLost = m_IsReconnection;

        unsigned int portFlags = LiGetPortFlagsFromTerminationErrorCode(errorCode);
        char ports[128];
        SDL_assert(portFlags != 0);
        LiStringifyPortFlags(portFlags, ", ", ports, sizeof(ports));
        emit displayLaunchError(tr("No video received from host.") + "\n\n" +
                                tr("Check your firewall and port forwarding rules for port(s): %1").arg(ports));
        break;
    }

    case ML_ERROR_NO_VIDEO_FRAME:
        m_UnexpectedTermination = true;
        m_ConnectionLost = m_IsReconnection;
        emit displayLaunchError(tr("Your network connection isn't performing well. Reduce your video bitrate setting or try a faster connection."));
        break;

    case ML_ERROR_PROTECTED_CONTENT:
    case ML_ERROR_UNEXPECTED_EARLY_TERMINATION:
        m_UnexpectedTermination = true;
        emit displayLaunchError(tr("Something went wrong on your host PC when starting the stream.") + "\n\n" +
                                tr("Make sure you don't have any DRM-protected content open on your host PC. You can also try restarting your host PC."));
        break;

    case ML_ERROR_FRAME_CONVERSION:
        m_UnexpectedTermination = true;
        emit displayLaunchError(tr("The host PC reported a fatal video encoding error.") + "\n\n" +
                                tr("Try disabling HDR mode, changing the streaming resolution, or changing your host PC's display resolution."));
        break;

    default:
        m_UnexpectedTermination = true;

        // We'll assume large errors are hex values
        bool hexError = errorCode < -1000 || errorCode > 1000;

        // Small codes come from the network, large ones from the PC itself
        m_ConnectionLost = !hexError;
        emit displayLaunchError(tr("Connection terminated") + "\n\n" +
                                tr("Error code: %1").arg(hexError ? QString::asprintf("%08x", (unsigned int)errorCode) :
                                                                    QString::number(errorCode)));
        break;
    }
}

void Session::clRumble(unsigned short controllerNumber, unsigned short lowFreqMotor, unsigned short highFreqMotor)
{
    // We push an event for the main thread to handle in order to properly synchronize
    // with the removal of game controllers that could result in our game controller
    // going away during this callback.
    SDL_Event rumbleEvent = {};
    rumbleEvent.type = SDL_USEREVENT;
    rumbleEvent.user.code = SDL_CODE_GAMECONTROLLER_RUMBLE;
    rumbleEvent.user.data1 = (void*)(uintptr_t)controllerNumber;
    rumbleEvent.user.data2 = (void*)(uintptr_t)((lowFreqMotor << 16) | highFreqMotor);
    SDL_PushEvent(&rumbleEvent);
}

void Session::clConnectionStatusUpdate(int connectionStatus)
{
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Connection status update: %d",
                connectionStatus);

    if (!s_ActiveSession->m_Preferences->connectionWarnings) {
        return;
    }

    if (s_ActiveSession->m_MouseEmulationRefCount > 0) {
        // Don't display the overlay if mouse emulation is already using it
        return;
    }

    switch (connectionStatus)
    {
    case CONN_STATUS_POOR:
        s_ActiveSession->m_OverlayManager.updateOverlayText(Overlay::OverlayStatusUpdate,
                                                            s_ActiveSession->m_StreamConfig.bitrate > 5000 ?
                                                                "Slow connection to PC\nReduce your bitrate" : "Poor connection to PC");
        s_ActiveSession->m_OverlayManager.setOverlayState(Overlay::OverlayStatusUpdate, true);
        break;
    case CONN_STATUS_OKAY:
        s_ActiveSession->m_OverlayManager.setOverlayState(Overlay::OverlayStatusUpdate, false);
        break;
    }
}

void Session::clSetHdrMode(bool enabled)
{
    // If we're in the process of recreating our decoder when we get
    // this callback, we'll drop it. The main thread will make the
    // callback when it finishes creating the new decoder.
    if (SDL_TryLockMutex(s_ActiveSession->m_DecoderLock) == 0) {
        IVideoDecoder* decoder = s_ActiveSession->m_VideoDecoder;
        if (decoder != nullptr) {
            decoder->setHdrMode(enabled);
        }
        SDL_UnlockMutex(s_ActiveSession->m_DecoderLock);
    }
}

void Session::clRumbleTriggers(uint16_t controllerNumber, uint16_t leftTrigger, uint16_t rightTrigger)
{
    // We push an event for the main thread to handle in order to properly synchronize
    // with the removal of game controllers that could result in our game controller
    // going away during this callback.
    SDL_Event rumbleEvent = {};
    rumbleEvent.type = SDL_USEREVENT;
    rumbleEvent.user.code = SDL_CODE_GAMECONTROLLER_RUMBLE_TRIGGERS;
    rumbleEvent.user.data1 = (void*)(uintptr_t)controllerNumber;
    rumbleEvent.user.data2 = (void*)(uintptr_t)((leftTrigger << 16) | rightTrigger);
    SDL_PushEvent(&rumbleEvent);
}

void Session::clSetMotionEventState(uint16_t controllerNumber, uint8_t motionType, uint16_t reportRateHz)
{
    // We push an event for the main thread to handle in order to properly synchronize
    // with the removal of game controllers that could result in our game controller
    // going away during this callback.
    SDL_Event setMotionEventStateEvent = {};
    setMotionEventStateEvent.type = SDL_USEREVENT;
    setMotionEventStateEvent.user.code = SDL_CODE_GAMECONTROLLER_SET_MOTION_EVENT_STATE;
    setMotionEventStateEvent.user.data1 = (void*)(uintptr_t)controllerNumber;
    setMotionEventStateEvent.user.data2 = (void*)(uintptr_t)((motionType << 16) | reportRateHz);
    SDL_PushEvent(&setMotionEventStateEvent);
}

void Session::clSetControllerLED(uint16_t controllerNumber, uint8_t r, uint8_t g, uint8_t b)
{
    // We push an event for the main thread to handle in order to properly synchronize
    // with the removal of game controllers that could result in our game controller
    // going away during this callback.
    SDL_Event setControllerLEDEvent = {};
    setControllerLEDEvent.type = SDL_USEREVENT;
    setControllerLEDEvent.user.code = SDL_CODE_GAMECONTROLLER_SET_CONTROLLER_LED;
    setControllerLEDEvent.user.data1 = (void*)(uintptr_t)controllerNumber;
    setControllerLEDEvent.user.data2 = (void*)(uintptr_t)(r << 16 | g << 8 | b);
    SDL_PushEvent(&setControllerLEDEvent);
}

void Session::clSetAdaptiveTriggers(uint16_t controllerNumber, uint8_t eventFlags, uint8_t typeLeft, uint8_t typeRight, uint8_t *left, uint8_t *right){
    // We push an event for the main thread to handle in order to properly synchronize
    // with the removal of game controllers that could result in our game controller
    // going away during this callback.
    SDL_Event setControllerLEDEvent = {};
    setControllerLEDEvent.type = SDL_USEREVENT;
    setControllerLEDEvent.user.code = SDL_CODE_GAMECONTROLLER_SET_ADAPTIVE_TRIGGERS;
    setControllerLEDEvent.user.data1 = (void*)(uintptr_t)controllerNumber;

    // Based on the following SDL code:
    // https://github.com/libsdl-org/SDL/blob/120c76c84bbce4c1bfed4e9eb74e10678bd83120/test/testgamecontroller.c#L286-L307
    DualSenseOutputReport *state = (DualSenseOutputReport *) SDL_malloc(sizeof(DualSenseOutputReport));
    if (state == nullptr) {
        return;
    }
    SDL_zero(*state);
    state->validFlag0 = (eventFlags & DS_EFFECT_RIGHT_TRIGGER) | (eventFlags & DS_EFFECT_LEFT_TRIGGER);
    state->rightTriggerEffectType = typeRight;
    SDL_memcpy(state->rightTriggerEffect, right, sizeof(state->rightTriggerEffect));
    state->leftTriggerEffectType = typeLeft;
    SDL_memcpy(state->leftTriggerEffect, left, sizeof(state->leftTriggerEffect));

    setControllerLEDEvent.user.data2 = (void *) state;
    if (SDL_PushEvent(&setControllerLEDEvent) <= 0) {
        SDL_free(state);
    }
}


bool Session::chooseDecoder(StreamingPreferences::VideoDecoderSelection vds,
                            StreamingPreferences::RendererSelection renderer,
                            SDL_Window* window, int videoFormat, int width, int height,
                            int frameRate, bool enableVsync, bool enableFramePacing, bool testOnly, IVideoDecoder*& chosenDecoder)
{
    DECODER_PARAMETERS params;

    // We should never have vsync enabled for test-mode.
    // It introduces unnecessary delay for renderers that may
    // block while waiting for a backbuffer swap.
    SDL_assert(!enableVsync || !testOnly);

    params.width = width;
    params.height = height;
    params.frameRate = frameRate;
    params.videoFormat = videoFormat;
    params.window = window;
    params.enableVsync = enableVsync;
    params.enableFramePacing = enableFramePacing;
    params.testOnly = testOnly;
    params.vds = vds;
    params.renderer = renderer;

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "V-sync %s",
                enableVsync ? "enabled" : "disabled");

#ifdef HAVE_SLVIDEO
    chosenDecoder = new SLVideoDecoder(testOnly);
    if (chosenDecoder->initialize(&params)) {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "SLVideo video decoder chosen");
        return true;
    }
    else {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "Unable to load SLVideo decoder");
        delete chosenDecoder;
        chosenDecoder = nullptr;
    }
#endif

#ifdef HAVE_FFMPEG
    chosenDecoder = new FFmpegVideoDecoder(testOnly);
    if (chosenDecoder->initialize(&params)) {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "FFmpeg-based video decoder chosen");
        return true;
    }
    else {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "Unable to load FFmpeg decoder");
        delete chosenDecoder;
        chosenDecoder = nullptr;
    }
#endif

#if !defined(HAVE_FFMPEG) && !defined(HAVE_SLVIDEO)
#error No video decoding libraries available!
#endif

    // If we reach this, we didn't initialize any decoders successfully
    return false;
}

int Session::drSetup(int videoFormat, int width, int height, int frameRate, void *, int)
{
    s_ActiveSession->m_ActiveVideoFormat = videoFormat;
    s_ActiveSession->m_ActiveVideoWidth = width;
    s_ActiveSession->m_ActiveVideoHeight = height;
    s_ActiveSession->m_ActiveVideoFrameRate = frameRate;

    // Defer decoder setup until we've started streaming so we
    // don't have to hide and show the SDL window (which seems to
    // cause pointer hiding to break on Windows).

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Video stream is %dx%dx%d (format 0x%x)",
                width, height, frameRate, videoFormat);

    return 0;
}

int Session::drSubmitDecodeUnit(PDECODE_UNIT du)
{
    // Use a lock since we'll be yanking this decoder out
    // from underneath the session when we initiate destruction.
    // We need to destroy the decoder on the main thread to satisfy
    // some API constraints (like DXVA2). If we can't acquire it,
    // that means the decoder is about to be destroyed, so we can
    // safely return DR_OK and wait for the IDR frame request by
    // the decoder reinitialization code.

    if (SDL_TryLockMutex(s_ActiveSession->m_DecoderLock) == 0) {
        IVideoDecoder* decoder = s_ActiveSession->m_VideoDecoder;
        if (decoder != nullptr) {
            int ret = decoder->submitDecodeUnit(du);
            SDL_UnlockMutex(s_ActiveSession->m_DecoderLock);
            return ret;
        }
        else {
            SDL_UnlockMutex(s_ActiveSession->m_DecoderLock);
            return DR_OK;
        }
    }
    else {
        // Decoder is going away. Ignore anything coming in until
        // the lock is released.
        return DR_OK;
    }
}

void Session::getDecoderInfo(SDL_Window* window,
                             bool& isHardwareAccelerated, bool& isFullScreenOnly,
                             bool& isHdrSupported, QSize& maxResolution)
{
    IVideoDecoder* decoder;

    // Since AV1 support on the host side is in its infancy, let's not consider
    // _only_ a working AV1 decoder to be acceptable and still show the warning
    // dialog indicating lack of hardware decoding support.

    // Try an HEVC Main10 decoder first to see if we have HDR support
    if (chooseDecoder(StreamingPreferences::VDS_FORCE_HARDWARE,
                      StreamingPreferences::RS_PROBE_ONLY,
                      window, VIDEO_FORMAT_H265_MAIN10, 1920, 1080, 60,
                      false, false, true, decoder)) {
        isHardwareAccelerated = decoder->isHardwareAccelerated();
        isFullScreenOnly = decoder->isAlwaysFullScreen();
        isHdrSupported = decoder->isHdrSupported();
        maxResolution = decoder->getDecoderMaxResolution();
        delete decoder;

        return;
    }

    // Try an AV1 Main10 decoder next to see if we have HDR support
    if (chooseDecoder(StreamingPreferences::VDS_FORCE_HARDWARE,
                      StreamingPreferences::RS_PROBE_ONLY,
                      window, VIDEO_FORMAT_AV1_MAIN10, 1920, 1080, 60,
                      false, false, true, decoder)) {
        // If we've got a working AV1 Main 10-bit decoder, we'll enable the HDR checkbox
        // but we will still continue probing to get other attributes for HEVC or H.264
        // decoders. See the AV1 comment at the top of the function for more info.
        isHdrSupported = decoder->isHdrSupported();
        delete decoder;
    }
    else {
        // If we found no hardware decoders with HDR, check for a renderer
        // that supports HDR rendering with software decoded frames.
        if (chooseDecoder(StreamingPreferences::VDS_FORCE_SOFTWARE,
                          StreamingPreferences::RS_PROBE_ONLY,
                          window, VIDEO_FORMAT_H265_MAIN10, 1920, 1080, 60,
                          false, false, true, decoder) ||
            chooseDecoder(StreamingPreferences::VDS_FORCE_SOFTWARE,
                          StreamingPreferences::RS_PROBE_ONLY,
                          window, VIDEO_FORMAT_AV1_MAIN10, 1920, 1080, 60,
                          false, false, true, decoder)) {
            isHdrSupported = decoder->isHdrSupported();
            delete decoder;
        }
        else {
            // We weren't compiled with an HDR-capable renderer or we don't
            // have the required GPU driver support for any HDR renderers.
            isHdrSupported = false;
        }
    }

    // Try a regular hardware accelerated HEVC decoder now
    if (chooseDecoder(StreamingPreferences::VDS_FORCE_HARDWARE,
                      StreamingPreferences::RS_PROBE_ONLY,
                      window, VIDEO_FORMAT_H265, 1920, 1080, 60,
                      false, false, true, decoder)) {
        isHardwareAccelerated = decoder->isHardwareAccelerated();
        isFullScreenOnly = decoder->isAlwaysFullScreen();
        maxResolution = decoder->getDecoderMaxResolution();
        delete decoder;

        return;
    }


#if 0 // See AV1 comment at the top of this function
    if (chooseDecoder(StreamingPreferences::VDS_FORCE_HARDWARE,
                      StreamingPreferences::RS_PROBE_ONLY,
                      window, VIDEO_FORMAT_AV1_MAIN8, 1920, 1080, 60,
                      false, false, true, decoder)) {
        isHardwareAccelerated = decoder->isHardwareAccelerated();
        isFullScreenOnly = decoder->isAlwaysFullScreen();
        maxResolution = decoder->getDecoderMaxResolution();
        delete decoder;

        return;
    }
#endif

    // If we still didn't find a hardware decoder, try H.264 now.
    // This will fall back to software decoding, so it should always work.
    if (chooseDecoder(StreamingPreferences::VDS_AUTO,
                      StreamingPreferences::RS_PROBE_ONLY,
                      window, VIDEO_FORMAT_H264, 1920, 1080, 60,
                      false, false, true, decoder)) {
        isHardwareAccelerated = decoder->isHardwareAccelerated();
        isFullScreenOnly = decoder->isAlwaysFullScreen();
        maxResolution = decoder->getDecoderMaxResolution();
        delete decoder;

        return;
    }

    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                 "Failed to find ANY working H.264 or HEVC decoder!");
}

Session::DecoderAvailability
Session::getDecoderAvailability(SDL_Window* window,
                                StreamingPreferences::VideoDecoderSelection vds,
                                int videoFormat, int width, int height, int frameRate)
{
    IVideoDecoder* decoder;

    if (!chooseDecoder(vds,
                       StreamingPreferences::RS_PROBE_ONLY,
                       window, videoFormat, width, height, frameRate,
                       false, false, true, decoder)) {
        return DecoderAvailability::None;
    }

    bool hw = decoder->isHardwareAccelerated();

    delete decoder;

    return hw ? DecoderAvailability::Hardware : DecoderAvailability::Software;
}

bool Session::populateDecoderProperties(SDL_Window* window)
{
    IVideoDecoder* decoder;

    // NB: We pass the real renderer selection rather than RS_PROBE_ONLY
    // here because this is operating on the real streaming window, and
    // instantiating Metal or AVSBDL renderers can interfere with MoltenVK's
    // attempt to change the window's colorspace, causing washed out colors.
    if (!chooseDecoder(m_Preferences->videoDecoderSelection,
                       m_Preferences->rendererSelection,
                       window,
                       m_SupportedVideoFormats.first(),
                       m_StreamConfig.width,
                       m_StreamConfig.height,
                       m_StreamConfig.fps,
                       false, false, true, decoder)) {
        return false;
    }

    m_VideoCallbacks.capabilities = decoder->getDecoderCapabilities();
    if (m_VideoCallbacks.capabilities & CAPABILITY_PULL_RENDERER) {
        // It is an error to pass a push callback when in pull mode
        m_VideoCallbacks.submitDecodeUnit = nullptr;
    }
    else {
        m_VideoCallbacks.submitDecodeUnit = drSubmitDecodeUnit;
    }

    if (Utils::getEnvironmentVariableOverride("COLOR_SPACE_OVERRIDE", &m_StreamConfig.colorSpace)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "Using colorspace override: %d",
                    m_StreamConfig.colorSpace);
    }
    else {
        m_StreamConfig.colorSpace = decoder->getDecoderColorspace();
    }

    if (Utils::getEnvironmentVariableOverride("COLOR_RANGE_OVERRIDE", &m_StreamConfig.colorRange)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "Using color range override: %d",
                    m_StreamConfig.colorRange);
    }
    else {
        m_StreamConfig.colorRange = decoder->getDecoderColorRange();
    }

    if (decoder->isAlwaysFullScreen()) {
        m_IsFullScreen = true;
    }

    delete decoder;

    return true;
}

Session::Session(QSharedPointer<NvComputer> computer, NvApp& app, StreamingPreferences *preferences)
    : m_Preferences(preferences ? preferences : StreamingPreferences::get()),
      m_IsFullScreen(m_Preferences->windowMode != StreamingPreferences::WM_WINDOWED || !WMUtils::isRunningDesktopEnvironment()),
      m_Computer(computer),
      m_App(app),
      m_Window(nullptr),
      m_VideoDecoder(nullptr),
      m_DecoderLock(SDL_CreateMutex()),
      m_AudioMuted(false),
      m_QtWindow(nullptr),
      m_UnexpectedTermination(true), // Failure prior to streaming is unexpected
      m_TerminationErrorCode(0),
      m_ConnectionLost(false),
      m_IsReconnection(false),
      m_InputHandler(nullptr),
      m_MouseEmulationRefCount(0),
      m_FlushingWindowEventsRef(0),
      m_ShouldExit(false),
      m_AsyncConnectionSuccess(false),
      m_PortTestResults(0),
      m_OpusDecoder(nullptr),
      m_AudioRenderer(nullptr),
      m_AudioSampleCount(0),
      m_DropAudioEndTime(0)
{
}

Session::~Session()
{
    // NB: This may not get destroyed for a long time! Don't put any non-trivial cleanup here.
    // Use Session::exec() or DeferredSessionCleanupTask instead.

    SDL_DestroyMutex(m_DecoderLock);
}

Session* Session::createSuccessor()
{
    Session* next = new Session(m_Computer, m_App, m_Preferences);
    next->m_IsFullScreen = m_IsFullScreen;
    next->m_IsReconnection = true;
    next->m_SoundOff = m_SoundOff.load();
    return next;
}

bool Session::initialize(QQuickWindow* qtWindow)
{
    m_QtWindow = qtWindow;

    // Wait for any previous session to finish tearing down connection/SDL state
    // before probing video decoders or SDL audio.
    s_ActiveSessionSemaphore.acquire();
    s_ActiveSessionSemaphore.release();

    m_Path = NetworkPath::to(m_Computer->activeAddress.address());
    m_Away = m_Path.away && m_Preferences->lighterAway;
    m_Picture = m_Preferences->picture(m_Away);
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Reached through %s, %s", qPrintable(m_Path.interface), m_Away ? "lighter picture" : "usual picture");

#ifdef Q_OS_DARWIN
    if (qEnvironmentVariableIntValue("I_WANT_BUGGY_FULLSCREEN") == 0) {
        // If we have a notch and the user specified one of the two native display modes
        // (notched or notchless), override the fullscreen mode to ensure it works as expected.
        // - SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES=0 will place the video underneath the notch
        // - SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES=1 will place the video below the notch
        bool shouldUseFullScreenSpaces = m_Preferences->windowMode != StreamingPreferences::WM_FULLSCREEN;
        SDL_DisplayMode desktopMode;
        SDL_Rect safeArea;
        for (int displayIndex = 0; StreamUtils::getNativeDesktopMode(displayIndex, &desktopMode, &safeArea); displayIndex++) {
            // Check if this display has a notch (safeArea != desktopMode)
            if (desktopMode.h != safeArea.h || desktopMode.w != safeArea.w) {
                // Check if we're trying to stream at the full native resolution (including notch)
                // or if the picture follows the screens, as it may come to this one later
                if (m_Picture.matchDisplay || (m_Picture.width == desktopMode.w && m_Picture.height == desktopMode.h)) {
                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                                "Overriding default fullscreen mode for native fullscreen resolution");
                    shouldUseFullScreenSpaces = false;
                    break;
                }
                else if (m_Picture.width == safeArea.w && m_Picture.height == safeArea.h) {
                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                                "Overriding default fullscreen mode for native safe area resolution");
                    shouldUseFullScreenSpaces = true;
                    break;
                }
            }
        }

        // Using modesetting on modern versions of macOS is extremely unreliable
        // and leads to hangs, deadlocks, and other nasty stuff. The only time
        // people seem to use it is to get the full screen on notched Macs,
        // which setting SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES=1 also accomplishes
        // with much less headache.
        //
        // https://github.com/moonlight-stream/moonlight-qt/issues/973
        // https://github.com/moonlight-stream/moonlight-qt/issues/999
        // https://github.com/moonlight-stream/moonlight-qt/issues/1211
        // https://github.com/moonlight-stream/moonlight-qt/issues/1218
        SDL_SetHint(SDL_HINT_VIDEO_MAC_FULLSCREEN_SPACES, shouldUseFullScreenSpaces ? "1" : "0");
    }
#endif

    if (SDL_InitSubSystem(SDL_INIT_VIDEO) != 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "SDL_InitSubSystem(SDL_INIT_VIDEO) failed: %s",
                     SDL_GetError());
        QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
        deleteLater();
        return false;
    }

    // Stop text input. SDL enables it by default
    // when we initialize the video subsystem, but this
    // causes an IME popup when certain keys are held down
    // on macOS.
    SDL_StopTextInput();

    LiInitializeStreamConfiguration(&m_StreamConfig);
    m_StreamConfig.width = m_Picture.width;
    m_StreamConfig.height = m_Picture.height;

    int x, y, width, height;
    getWindowDimensions(m_StreamConfig.width, m_StreamConfig.height, false, x, y, width, height);

    // Create a hidden window to use for decoder initialization tests
    SDL_Window* testWindow = StreamUtils::createTestWindow();
    if (!testWindow) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "Failed to create window for hardware decode test: %s",
                     SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
        deleteLater();
        return false;
    }

    qInfo() << "Server GPU:" << m_Computer->gpuModel;
    qInfo() << "Server GFE version:" << m_Computer->gfeVersion;

    LiInitializeVideoCallbacks(&m_VideoCallbacks);
    m_VideoCallbacks.setup = drSetup;

    m_StreamConfig.fps = m_Picture.fps;
    m_StreamConfig.bitrate = m_Picture.bitrateKbps;

#ifndef STEAM_LINK
    // Opt-in to all encryption features if we detect that the platform
    // has AES cryptography acceleration instructions and more than 2 cores.
    if (StreamUtils::hasFastAes() && SDL_GetCPUCount() > 2) {
        m_StreamConfig.encryptionFlags = ENCFLG_ALL;
    }
    else {
        // Enable audio encryption as long as we're not on Steam Link.
        // That hardware can hardly handle Opus decoding at all.
        m_StreamConfig.encryptionFlags = ENCFLG_AUDIO;
    }
#endif

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Video bitrate: %d kbps",
                m_StreamConfig.bitrate);

    RAND_bytes(reinterpret_cast<unsigned char*>(m_StreamConfig.remoteInputAesKey),
               sizeof(m_StreamConfig.remoteInputAesKey));

    // Only the first 4 bytes are populated in the RI key IV
    RAND_bytes(reinterpret_cast<unsigned char*>(m_StreamConfig.remoteInputAesIv), 4);

    switch (m_Preferences->audioConfig)
    {
    case StreamingPreferences::AC_STEREO:
        m_StreamConfig.audioConfiguration = AUDIO_CONFIGURATION_STEREO;
        break;
    case StreamingPreferences::AC_51_SURROUND:
        m_StreamConfig.audioConfiguration = AUDIO_CONFIGURATION_51_SURROUND;
        break;
    case StreamingPreferences::AC_71_SURROUND:
        m_StreamConfig.audioConfiguration = AUDIO_CONFIGURATION_71_SURROUND;
        break;
    }

    LiInitializeAudioCallbacks(&m_AudioCallbacks);
    m_AudioCallbacks.init = arInit;
    m_AudioCallbacks.cleanup = arCleanup;
    m_AudioCallbacks.decodeAndPlaySample = arDecodeAndPlaySample;
    m_AudioCallbacks.capabilities = getAudioRendererCapabilities(m_StreamConfig.audioConfiguration);

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Audio channel count: %d",
                CHANNEL_COUNT_FROM_AUDIO_CONFIGURATION(m_StreamConfig.audioConfiguration));
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Audio channel mask: %X",
                CHANNEL_MASK_FROM_AUDIO_CONFIGURATION(m_StreamConfig.audioConfiguration));

    // Start with all codecs and profiles in priority order
    m_SupportedVideoFormats.append(VIDEO_FORMAT_AV1_HIGH10_444);
    m_SupportedVideoFormats.append(VIDEO_FORMAT_AV1_MAIN10);
    m_SupportedVideoFormats.append(VIDEO_FORMAT_H265_REXT10_444);
    m_SupportedVideoFormats.append(VIDEO_FORMAT_H265_MAIN10);
    m_SupportedVideoFormats.append(VIDEO_FORMAT_AV1_HIGH8_444);
    m_SupportedVideoFormats.append(VIDEO_FORMAT_AV1_MAIN8);
    m_SupportedVideoFormats.append(VIDEO_FORMAT_H265_REXT8_444);
    m_SupportedVideoFormats.append(VIDEO_FORMAT_H265);
    m_SupportedVideoFormats.append(VIDEO_FORMAT_H264_HIGH8_444);
    m_SupportedVideoFormats.append(VIDEO_FORMAT_H264);

    switch (m_Preferences->videoCodecConfig)
    {
    case StreamingPreferences::VCC_AUTO:
    {
        // Codecs are checked in order of ascending decode complexity to ensure
        // the the deprioritized list prefers lighter codecs for software decoding

        // H.264 is already the lowest priority codec, so we don't need to do
        // any probing for deprioritization for it here.

        auto hevcDA = getDecoderAvailability(testWindow,
                                             m_Preferences->videoDecoderSelection,
                                             m_Picture.sharpText ?
                                                 (m_Preferences->enableHdr ? VIDEO_FORMAT_H265_REXT10_444 : VIDEO_FORMAT_H265_REXT8_444) :
                                                 (m_Preferences->enableHdr ? VIDEO_FORMAT_H265_MAIN10 : VIDEO_FORMAT_H265),
                                             m_StreamConfig.width,
                                             m_StreamConfig.height,
                                             m_StreamConfig.fps);
        if (hevcDA == DecoderAvailability::None && m_Preferences->enableHdr) {
            // Remove all 10-bit HEVC profiles
            m_SupportedVideoFormats.removeByMask(VIDEO_FORMAT_MASK_H265 & VIDEO_FORMAT_MASK_10BIT);

            // Check if we have 10-bit AV1 support
            auto av1DA = getDecoderAvailability(testWindow,
                                                m_Preferences->videoDecoderSelection,
                                                m_Picture.sharpText ? VIDEO_FORMAT_AV1_HIGH10_444 : VIDEO_FORMAT_AV1_MAIN10,
                                                m_StreamConfig.width,
                                                m_StreamConfig.height,
                                                m_StreamConfig.fps);
            if (av1DA == DecoderAvailability::None) {
                // Remove all 10-bit AV1 profiles
                m_SupportedVideoFormats.removeByMask(VIDEO_FORMAT_MASK_AV1 & VIDEO_FORMAT_MASK_10BIT);

                // There are no available 10-bit profiles, so reprobe for 8-bit HEVC
                // and we'll proceed as normal for an SDR streaming scenario.
                SDL_assert(!(m_SupportedVideoFormats & VIDEO_FORMAT_MASK_10BIT));
                hevcDA = getDecoderAvailability(testWindow,
                                                m_Preferences->videoDecoderSelection,
                                                m_Picture.sharpText ? VIDEO_FORMAT_H265_REXT8_444 : VIDEO_FORMAT_H265,
                                                m_StreamConfig.width,
                                                m_StreamConfig.height,
                                                m_StreamConfig.fps);
            }
        }

        if (hevcDA != DecoderAvailability::Hardware) {
            // Deprioritize HEVC unless the user forced software decoding and enabled HDR.
            // We need HEVC in that case because we cannot support 10-bit content with H.264,
            // which would ordinarily be prioritized for software decoding performance.
            if (m_Preferences->videoDecoderSelection != StreamingPreferences::VDS_FORCE_SOFTWARE || !m_Preferences->enableHdr) {
                m_SupportedVideoFormats.deprioritizeByMask(VIDEO_FORMAT_MASK_H265);
            }
        }

        // Deprioritize AV1 unless we can't hardware decode HEVC, and have HDR enabled
        // or we're on Windows or a non-x86 Linux/BSD.
        //
        // Normally, we'd assume hardware that can't decode HEVC definitely can't decode
        // AV1 either, and we wouldn't even bother probing for AV1 support. However, some
        // Windows business systems have HEVC support disabled in firmware from the factory,
        // yet they can still decode AV1 in hardware. To avoid falling back to H.264 on
        // these systems, we don't deprioritize AV1. This firmware-based HEVC licensing
        // behavior seems to be unique to Windows, and Linux on the same system is able
        // to decode HEVC in hardware normally using VAAPI.
        // https://www.reddit.com/r/GeForceNOW/comments/1omsckt/psa_be_wary_of_purchasing_dell_computers_with/
        //
        // Some embedded Linux platforms have incomplete V4L2 decoding support which can
        // lead to unusual cases where a system might support H.264 and AV1 but not HEVC,
        // even if the underlying hardware supports all three. RK3588 is an example of
        // such a SoC. To handle this situation, we will also probe for AV1 if we're on
        // a non-x86 non-macOS UNIX system.
        //
        // We want to keep AV1 at the top of the list for HDR with software decoding
        // because dav1d is higher performance than FFmpeg's HEVC software decoder.
        if (hevcDA == DecoderAvailability::Hardware
#if !defined(Q_OS_WIN32) && (!(defined(Q_OS_UNIX) && !defined(Q_OS_DARWIN)) || defined(Q_PROCESSOR_X86))
            || !m_Preferences->enableHdr
#endif
            ) {
            m_SupportedVideoFormats.deprioritizeByMask(VIDEO_FORMAT_MASK_AV1);
        }
        else if (!m_Preferences->enableHdr &&
                   getDecoderAvailability(testWindow,
                                          m_Preferences->videoDecoderSelection,
                                          m_Picture.sharpText ? VIDEO_FORMAT_AV1_HIGH8_444 : VIDEO_FORMAT_AV1_MAIN8,
                                          m_StreamConfig.width,
                                          m_StreamConfig.height,
                                          m_StreamConfig.fps) != DecoderAvailability::Hardware) {
            m_SupportedVideoFormats.deprioritizeByMask(VIDEO_FORMAT_MASK_AV1);
        }

#ifdef Q_OS_DARWIN
        {
            // Prior to GFE 3.11, GFE did not allow us to constrain
            // the number of reference frames, so we have to fixup the SPS
            // to allow decoding via VideoToolbox on macOS. Since we don't
            // have fixup code for HEVC, just avoid it if GFE is too old.
            QVector<int> gfeVersion = NvHTTP::parseQuad(m_Computer->gfeVersion);
            if (gfeVersion.value(0) < 3 ||
                (gfeVersion.value(0) == 3 && gfeVersion.value(1) < 11)) {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                            "Disabling HEVC on macOS due to old GFE version");
                m_SupportedVideoFormats.removeByMask(VIDEO_FORMAT_MASK_H265);
            }
        }
#endif
        break;
    }
    case StreamingPreferences::VCC_FORCE_H264:
        m_SupportedVideoFormats.removeByMask(~VIDEO_FORMAT_MASK_H264);
        break;
    case StreamingPreferences::VCC_FORCE_HEVC:
    case StreamingPreferences::VCC_FORCE_HEVC_HDR_DEPRECATED:
        m_SupportedVideoFormats.removeByMask(~VIDEO_FORMAT_MASK_H265);
        break;
    case StreamingPreferences::VCC_FORCE_AV1:
        // We'll try to fall back to HEVC first if AV1 fails. We'd rather not fall back
        // straight to H.264 if the user asked for AV1 and the host doesn't support it.
        m_SupportedVideoFormats.removeByMask(~(VIDEO_FORMAT_MASK_AV1 | VIDEO_FORMAT_MASK_H265));
        break;
    }

    // NB: Since deprioritization puts codecs in reverse order (at the bottom of the list),
    // we want to deprioritize for the most critical attributes last to ensure they are the
    // lowest priority codecs during server negotiation. Here we do that with YUV 4:4:4 and
    // HDR to ensure we never pick a codec profile that doesn't meet the user's requirement
    // if we can avoid it.

    // Mask off YUV 4:4:4 codecs if the option is not enabled
    if (!m_Picture.sharpText) {
        m_SupportedVideoFormats.removeByMask(VIDEO_FORMAT_MASK_YUV444);
    }
    else {
        // Deprioritize YUV 4:2:0 codecs if the user wants YUV 4:4:4
        //
        // NB: Since this happens first before deprioritizing HDR, we will
        // pick a YUV 4:4:4 profile instead of a 10-bit profile if they
        // aren't both available together for any codec.
        m_SupportedVideoFormats.deprioritizeByMask(~VIDEO_FORMAT_MASK_YUV444);
    }

    // Mask off 10-bit codecs if HDR is not enabled
    if (!m_Preferences->enableHdr) {
        m_SupportedVideoFormats.removeByMask(VIDEO_FORMAT_MASK_10BIT);
    }
    else {
        // Deprioritize 8-bit codecs if HDR is enabled
        m_SupportedVideoFormats.deprioritizeByMask(~VIDEO_FORMAT_MASK_10BIT);
    }

    switch (m_Preferences->windowMode)
    {
    default:
        // Normally we'd default to fullscreen desktop when starting in windowed
        // mode, but in the case of a slow GPU, we want to use real fullscreen
        // to allow the display to assist with the video scaling work.
        if (WMUtils::isGpuSlow()) {
            m_FullScreenFlag = SDL_WINDOW_FULLSCREEN;
            break;
        }
        // Fall-through
    case StreamingPreferences::WM_FULLSCREEN_DESKTOP:
        // Only use full-screen desktop mode if we're running a desktop environment
        if (WMUtils::isRunningDesktopEnvironment()) {
            m_FullScreenFlag = SDL_WINDOW_FULLSCREEN_DESKTOP;
            break;
        }
        // Fall-through
    case StreamingPreferences::WM_FULLSCREEN:
#ifdef Q_OS_DARWIN
        if (qEnvironmentVariableIntValue("I_WANT_BUGGY_FULLSCREEN") == 0) {
            // Don't use "real" fullscreen on macOS by default. See comments above.
            m_FullScreenFlag = SDL_WINDOW_FULLSCREEN_DESKTOP;
        }
        else {
            m_FullScreenFlag = SDL_WINDOW_FULLSCREEN;
        }
#else
        m_FullScreenFlag = SDL_WINDOW_FULLSCREEN;
#endif
        break;
    }

#if !SDL_VERSION_ATLEAST(2, 0, 11)
    // HACK: Using a full-screen window breaks mouse capture on the Pi's LXDE
    // GUI environment. Force the session to use windowed mode (which won't
    // really matter anyway because the MMAL renderer always draws full-screen).
    if (qgetenv("DESKTOP_SESSION") == "LXDE-pi") {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Forcing windowed mode on LXDE-Pi");
        m_FullScreenFlag = 0;
    }
#endif

    // Check for validation errors/warnings and emit
    // signals for them, if appropriate
    bool ret = validateLaunch(testWindow);

    if (ret) {
        // Video format is now locked in
        m_StreamConfig.supportedVideoFormats = m_SupportedVideoFormats.front();

        // Populate decoder-dependent properties.
        // Must be done after validateLaunch() since m_StreamConfig is finalized.
        ret = populateDecoderProperties(testWindow);
        if (!ret) {
            emit displayLaunchError(tr("Unable to initialize video decoder. Please check your streaming settings and try again."));
        }
        else {
            findOtherFormat(testWindow);
        }
    }

    SDL_DestroyWindow(testWindow);

    if (!ret) {
        SDL_QuitSubSystem(SDL_INIT_VIDEO);
        QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);
        deleteLater();
        return false;
    }

    return true;
}

// Known before the picture opens: turning sharp text on or off then only restarts the connection, like the bitrate
void Session::findOtherFormat(SDL_Window* testWindow)
{
    static const struct { int plain, sharp, plainMode, sharpMode; } PAIRS[] = {
        {VIDEO_FORMAT_H264, VIDEO_FORMAT_H264_HIGH8_444, SCM_H264, SCM_H264_HIGH8_444},
        {VIDEO_FORMAT_H265, VIDEO_FORMAT_H265_REXT8_444, SCM_HEVC, SCM_HEVC_REXT8_444},
        {VIDEO_FORMAT_H265_MAIN10, VIDEO_FORMAT_H265_REXT10_444, SCM_HEVC_MAIN10, SCM_HEVC_REXT10_444},
        {VIDEO_FORMAT_AV1_MAIN8, VIDEO_FORMAT_AV1_HIGH8_444, SCM_AV1_MAIN8, SCM_AV1_HIGH8_444},
        {VIDEO_FORMAT_AV1_MAIN10, VIDEO_FORMAT_AV1_HIGH10_444, SCM_AV1_MAIN10, SCM_AV1_HIGH10_444},
    };
    m_OtherFormat = 0;
    for (const auto& pair : PAIRS) {
        const bool sharp = m_StreamConfig.supportedVideoFormats == pair.sharp;
        if (!sharp && m_StreamConfig.supportedVideoFormats != pair.plain) {
            continue;
        }
        const int other = sharp ? pair.plain : pair.sharp;
        if ((m_Computer->serverCodecModeSupport & (sharp ? pair.plainMode : pair.sharpMode)) &&
                getDecoderAvailability(testWindow, m_Preferences->videoDecoderSelection, other,
                                       m_StreamConfig.width, m_StreamConfig.height, m_StreamConfig.fps) == DecoderAvailability::Hardware) {
            m_OtherFormat = other;
        }
    }
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Sharp text can change live: %s", m_OtherFormat != 0 ? "yes" : "no");
}

void Session::emitLaunchWarning(QString text)
{
    if (m_Preferences->configurationWarnings) {
        // Queue this launch warning to be displayed after validation
        m_LaunchWarnings.append(text);
        emit launchWarningsChanged();
    }
}

bool Session::validateLaunch(SDL_Window* testWindow)
{
    if (!m_Computer->isSupportedServerVersion) {
        emit displayLaunchError(tr("The version of GeForce Experience on %1 is not supported by this build of Moonlight. You must update Moonlight to stream from %1.").arg(m_Computer->name));
        return false;
    }

    if (m_Preferences->absoluteMouseMode && !m_App.isAppCollectorGame) {
        emitLaunchWarning(tr("Your selection to enable remote desktop mouse mode may cause problems in games."));
    }

    if (m_Preferences->videoDecoderSelection == StreamingPreferences::VDS_FORCE_SOFTWARE) {
        emitLaunchWarning(tr("Your settings selection to force software decoding may cause poor streaming performance."));
    }

    if (m_SupportedVideoFormats & VIDEO_FORMAT_MASK_AV1) {
        if (m_SupportedVideoFormats.maskByServerCodecModes(m_Computer->serverCodecModeSupport & SCM_MASK_AV1) == 0) {
            if (m_Preferences->videoCodecConfig == StreamingPreferences::VCC_FORCE_AV1) {
                emitLaunchWarning(tr("Your host software or GPU doesn't support encoding AV1."));
            }

            // Moonlight-common-c will handle this case already, but we want
            // to set this explicitly here so we can do our hardware acceleration
            // check below.
            m_SupportedVideoFormats.removeByMask(VIDEO_FORMAT_MASK_AV1);
        }
        else {
            if (!m_Preferences->enableHdr && // HDR is checked below
                 m_Preferences->videoDecoderSelection == StreamingPreferences::VDS_AUTO && // Force hardware decoding checked below
                 m_Preferences->videoCodecConfig != StreamingPreferences::VCC_AUTO && // Auto VCC is already checked in initialize()
                 getDecoderAvailability(testWindow,
                                        m_Preferences->videoDecoderSelection,
                                        VIDEO_FORMAT_AV1_MAIN8,
                                        m_StreamConfig.width,
                                        m_StreamConfig.height,
                                        m_StreamConfig.fps) != DecoderAvailability::Hardware) {
                emitLaunchWarning(tr("Using software decoding due to your selection to force AV1 without GPU support. This may cause poor streaming performance."));
            }

            if (m_Preferences->videoCodecConfig == StreamingPreferences::VCC_FORCE_AV1) {
                m_SupportedVideoFormats.removeByMask(~VIDEO_FORMAT_MASK_AV1);
            }
        }
    }

    if (m_SupportedVideoFormats & VIDEO_FORMAT_MASK_H265) {
        if (m_Computer->maxLumaPixelsHEVC == 0) {
            if (m_Preferences->videoCodecConfig == StreamingPreferences::VCC_FORCE_HEVC) {
                emitLaunchWarning(tr("Your host PC doesn't support encoding HEVC."));
            }

            // Moonlight-common-c will handle this case already, but we want
            // to set this explicitly here so we can do our hardware acceleration
            // check below.
            m_SupportedVideoFormats.removeByMask(VIDEO_FORMAT_MASK_H265);
        }
        else {
            if (!m_Preferences->enableHdr && // HDR is checked below
                 m_Preferences->videoDecoderSelection == StreamingPreferences::VDS_AUTO && // Force hardware decoding checked below
                 m_Preferences->videoCodecConfig != StreamingPreferences::VCC_AUTO && // Auto VCC is already checked in initialize()
                 getDecoderAvailability(testWindow,
                                        m_Preferences->videoDecoderSelection,
                                        VIDEO_FORMAT_H265,
                                        m_StreamConfig.width,
                                        m_StreamConfig.height,
                                        m_StreamConfig.fps) != DecoderAvailability::Hardware) {
                emitLaunchWarning(tr("Using software decoding due to your selection to force HEVC without GPU support. This may cause poor streaming performance."));
            }

            if (m_Preferences->videoCodecConfig == StreamingPreferences::VCC_FORCE_HEVC) {
                m_SupportedVideoFormats.removeByMask(~VIDEO_FORMAT_MASK_H265);
            }
        }
    }

    if (!(m_SupportedVideoFormats & ~VIDEO_FORMAT_MASK_H264) &&
            m_Preferences->videoDecoderSelection == StreamingPreferences::VDS_AUTO &&
            getDecoderAvailability(testWindow,
                                   m_Preferences->videoDecoderSelection,
                                   VIDEO_FORMAT_H264,
                                   m_StreamConfig.width,
                                   m_StreamConfig.height,
                                   m_StreamConfig.fps) != DecoderAvailability::Hardware) {

        if (m_Preferences->videoCodecConfig == StreamingPreferences::VCC_FORCE_H264) {
            emitLaunchWarning(tr("Using software decoding due to your selection to force H.264 without GPU support. This may cause poor streaming performance."));
        }
        else {
            if (m_Computer->maxLumaPixelsHEVC == 0 &&
                    getDecoderAvailability(testWindow,
                                           m_Preferences->videoDecoderSelection,
                                           VIDEO_FORMAT_H265,
                                           m_StreamConfig.width,
                                           m_StreamConfig.height,
                                           m_StreamConfig.fps) == DecoderAvailability::Hardware) {
                emitLaunchWarning(tr("Your host PC and client PC don't support the same video codecs. This may cause poor streaming performance."));
            }
            else {
                emitLaunchWarning(tr("Your client GPU doesn't support H.264 decoding. This may cause poor streaming performance."));
            }
        }
    }

    if (m_Preferences->enableHdr) {
        if (m_Preferences->videoCodecConfig == StreamingPreferences::VCC_FORCE_H264) {
            emitLaunchWarning(tr("HDR is not supported using the H.264 codec."));
            m_SupportedVideoFormats.removeByMask(VIDEO_FORMAT_MASK_10BIT);
        }
        else if (!(m_SupportedVideoFormats & VIDEO_FORMAT_MASK_10BIT)) {
            emitLaunchWarning(tr("This PC's GPU doesn't support 10-bit HEVC or AV1 decoding for HDR streaming."));
        }
        // Check that the server GPU supports HDR
        else if (m_SupportedVideoFormats.maskByServerCodecModes(m_Computer->serverCodecModeSupport & SCM_MASK_10BIT) == 0) {
            emitLaunchWarning(tr("Your host PC doesn't support HDR streaming."));
            m_SupportedVideoFormats.removeByMask(VIDEO_FORMAT_MASK_10BIT);
        }
        else if (m_Preferences->videoCodecConfig != StreamingPreferences::VCC_AUTO) { // Auto was already checked during init
            bool displayedHdrSoftwareDecodeWarning = false;

            // Check that the available HDR-capable codecs on the client and server are compatible
            if (m_SupportedVideoFormats.maskByServerCodecModes(m_Computer->serverCodecModeSupport & SCM_AV1_MAIN10)) {
                auto da = getDecoderAvailability(testWindow,
                                                 m_Preferences->videoDecoderSelection,
                                                 VIDEO_FORMAT_AV1_MAIN10,
                                                 m_StreamConfig.width,
                                                 m_StreamConfig.height,
                                                 m_StreamConfig.fps);
                if (da == DecoderAvailability::None) {
                    emitLaunchWarning(tr("This PC's GPU doesn't support AV1 Main10 decoding for HDR streaming."));
                    m_SupportedVideoFormats.removeByMask(VIDEO_FORMAT_AV1_MAIN10);
                }
                else if (da == DecoderAvailability::Software &&
                           m_Preferences->videoDecoderSelection != StreamingPreferences::VDS_FORCE_SOFTWARE &&
                           !displayedHdrSoftwareDecodeWarning) {
                    emitLaunchWarning(tr("Using software decoding due to your selection to force HDR without GPU support. This may cause poor streaming performance."));
                    displayedHdrSoftwareDecodeWarning = true;
                }
            }
            if (m_SupportedVideoFormats.maskByServerCodecModes(m_Computer->serverCodecModeSupport & SCM_HEVC_MAIN10)) {
                auto da = getDecoderAvailability(testWindow,
                                                 m_Preferences->videoDecoderSelection,
                                                 VIDEO_FORMAT_H265_MAIN10,
                                                 m_StreamConfig.width,
                                                 m_StreamConfig.height,
                                                 m_StreamConfig.fps);
                if (da == DecoderAvailability::None) {
                    emitLaunchWarning(tr("This PC's GPU doesn't support HEVC Main10 decoding for HDR streaming."));
                    m_SupportedVideoFormats.removeByMask(VIDEO_FORMAT_H265_MAIN10);
                }
                else if (da == DecoderAvailability::Software &&
                         m_Preferences->videoDecoderSelection != StreamingPreferences::VDS_FORCE_SOFTWARE &&
                         !displayedHdrSoftwareDecodeWarning) {
                    emitLaunchWarning(tr("Using software decoding due to your selection to force HDR without GPU support. This may cause poor streaming performance."));
                    displayedHdrSoftwareDecodeWarning = true;
                }
            }
        }

        // Check for compatibility between server and client codecs
        if ((m_SupportedVideoFormats & VIDEO_FORMAT_MASK_10BIT) && // Ignore this check if we already failed one above
            !(m_SupportedVideoFormats.maskByServerCodecModes(m_Computer->serverCodecModeSupport) & VIDEO_FORMAT_MASK_10BIT)) {
            emitLaunchWarning(tr("Your host PC and client PC don't support the same HDR video codecs."));
            m_SupportedVideoFormats.removeByMask(VIDEO_FORMAT_MASK_10BIT);
        }
    }

    if (m_Picture.sharpText) {
        if (!(m_Computer->serverCodecModeSupport & SCM_MASK_YUV444)) {
            emitLaunchWarning(tr("Your host PC doesn't support YUV 4:4:4 streaming."));
            m_SupportedVideoFormats.removeByMask(VIDEO_FORMAT_MASK_YUV444);
        }
        else {
            m_SupportedVideoFormats.removeByMask(~m_SupportedVideoFormats.maskByServerCodecModes(m_Computer->serverCodecModeSupport));

            if (!m_SupportedVideoFormats.isEmpty() &&
                !(m_SupportedVideoFormats.front() & VIDEO_FORMAT_MASK_YUV444)) {
                emitLaunchWarning(tr("Your host PC doesn't support YUV 4:4:4 streaming for selected video codec."));
            }
            else if (m_Preferences->videoDecoderSelection != StreamingPreferences::VDS_FORCE_SOFTWARE) {
                while (!m_SupportedVideoFormats.isEmpty() &&
                       (m_SupportedVideoFormats.front() & VIDEO_FORMAT_MASK_YUV444) &&
                       getDecoderAvailability(testWindow,
                                              m_Preferences->videoDecoderSelection,
                                              m_SupportedVideoFormats.front(),
                                              m_StreamConfig.width,
                                              m_StreamConfig.height,
                                              m_StreamConfig.fps) != DecoderAvailability::Hardware) {
                    if (m_Preferences->videoDecoderSelection == StreamingPreferences::VDS_FORCE_HARDWARE) {
                        m_SupportedVideoFormats.removeFirst();
                    }
                    else {
                        emitLaunchWarning(tr("Using software decoding due to your selection to force YUV 4:4:4 without GPU support. This may cause poor streaming performance."));
                        break;
                    }
                }
                if (!m_SupportedVideoFormats.isEmpty() &&
                    !(m_SupportedVideoFormats.front() & VIDEO_FORMAT_MASK_YUV444)) {
                    emitLaunchWarning(tr("This PC's GPU doesn't support YUV 4:4:4 decoding for selected video codec."));
                }
            }
        }
    }

    if (m_StreamConfig.width >= 3840) {
        // Only allow 4K on GFE 3.x+
        if (m_Computer->gfeVersion.isEmpty() || m_Computer->gfeVersion.startsWith("2.")) {
            emitLaunchWarning(tr("GeForce Experience 3.0 or higher is required for 4K streaming."));

            m_StreamConfig.width = 1920;
            m_StreamConfig.height = 1080;
        }
    }

    // Test if audio works at the specified audio configuration
    bool audioTestPassed = testAudio(m_StreamConfig.audioConfiguration);

    // Gracefully degrade to stereo if surround sound doesn't work
    if (!audioTestPassed && CHANNEL_COUNT_FROM_AUDIO_CONFIGURATION(m_StreamConfig.audioConfiguration) > 2) {
        audioTestPassed = testAudio(AUDIO_CONFIGURATION_STEREO);
        if (audioTestPassed) {
            m_StreamConfig.audioConfiguration = AUDIO_CONFIGURATION_STEREO;
            emitLaunchWarning(tr("Your selected surround sound setting is not supported by the current audio device."));
        }
    }

    // If nothing worked, warn the user that audio will not work
    if (!audioTestPassed) {
        emitLaunchWarning(tr("Failed to open audio device. Audio will be unavailable during this session."));
    }

    // Check for unmapped gamepads
    if (!SdlInputHandler::getUnmappedGamepads().isEmpty()) {
        emitLaunchWarning(tr("An attached gamepad has no mapping and won't be usable. Visit the Moonlight help to resolve this."));
    }

    // If we removed all codecs with the checks above, use H.264 as the codec of last resort.
    if (m_SupportedVideoFormats.empty()) {
        m_SupportedVideoFormats.append(VIDEO_FORMAT_H264);
    }

    // NVENC will fail to initialize when any dimension exceeds 4096 using:
    // - H.264 on all versions of NVENC
    // - HEVC prior to Pascal
    //
    // However, if we aren't using Nvidia hosting software, don't assume anything about
    // encoding capabilities by using HEVC Main 10 support. It will likely be wrong.
    if ((m_StreamConfig.width > 4096 || m_StreamConfig.height > 4096) && m_Computer->isNvidiaServerSoftware) {
        // Pascal added support for 8K HEVC encoding support. Maxwell 2 could encode HEVC but only up to 4K.
        // We can't directly identify Pascal, but we can look for HEVC Main10 which was added in the same generation.
        if (m_Computer->maxLumaPixelsHEVC == 0 || !(m_Computer->serverCodecModeSupport & SCM_HEVC_MAIN10)) {
            emit displayLaunchError(tr("Your host PC's GPU doesn't support streaming video resolutions over 4K."));
            return false;
        }
        else if ((m_SupportedVideoFormats & ~VIDEO_FORMAT_MASK_H264) == 0) {
            emit displayLaunchError(tr("Video resolutions over 4K are not supported by the H.264 codec."));
            return false;
        }
    }

    if (m_Preferences->videoDecoderSelection == StreamingPreferences::VDS_FORCE_HARDWARE &&
            !(m_SupportedVideoFormats & VIDEO_FORMAT_MASK_10BIT) && // HDR was already checked for hardware decode support above
            getDecoderAvailability(testWindow,
                                   m_Preferences->videoDecoderSelection,
                                   m_SupportedVideoFormats.front(),
                                   m_StreamConfig.width,
                                   m_StreamConfig.height,
                                   m_StreamConfig.fps) != DecoderAvailability::Hardware) {
        if (m_Preferences->videoCodecConfig == StreamingPreferences::VCC_AUTO) {
            emit displayLaunchError(tr("Your selection to force hardware decoding cannot be satisfied due to missing hardware decoding support on this PC's GPU."));
        }
        else {
            emit displayLaunchError(tr("Your codec selection and force hardware decoding setting are not compatible. This PC's GPU lacks support for decoding your chosen codec."));
        }

        // Fail the launch, because we won't manage to get a decoder for the actual stream
        return false;
    }

    return true;
}


class DeferredSessionCleanupTask : public QRunnable
{
public:
    DeferredSessionCleanupTask(Session* session) :
        m_Session(session) {}

private:
    virtual ~DeferredSessionCleanupTask() override
    {
        // Allow another session to start now that we're cleaned up
        Session::s_ActiveSession = nullptr;
        Session::s_ActiveSessionSemaphore.release();

        // Schedule deletion on the session's owning thread now that cleanup is done
        m_Session->deleteLater();
    }

    void run() override
    {
        // Only quit the running app if our session terminated gracefully
        bool shouldQuit =
                !m_Session->m_UnexpectedTermination &&
                m_Session->m_Preferences->quitAppAfter;

        // The video decoder must already be destroyed, since it could
        // try to interact with APIs that can only be called between
        // LiStartConnection() and LiStopConnection().
        SDL_assert(m_Session->m_VideoDecoder == nullptr);

        unsigned int portFlags = m_Session->m_TerminationErrorCode != 0 && !m_Session->m_ConnectionLost ?
                    LiGetPortFlagsFromTerminationErrorCode(m_Session->m_TerminationErrorCode) : 0;
        if (portFlags != 0) {
            // Finish cleanup of the connection state before running the port test
            // so audio playback and background stream threads do not continue while
            // connectivity checks wait for network timeouts.
            m_Session->waitForRestart();
            LiStopConnection();

            // Run the port test for unexpected terminations that have associated ports
            // before notifying the UI so sessionFinished() receives the result.
            m_Session->m_PortTestResults = LiTestClientConnectivity(CONN_TEST_SERVER, 443, portFlags);
        }

        // Notify the UI
        if (shouldQuit) {
            emit m_Session->quitStarting();
        }
        else {
            emit m_Session->sessionFinished(m_Session->m_PortTestResults);
        }

        // Finish cleanup of the connection state if we didn't already do so above
        if (portFlags == 0) {
            m_Session->waitForRestart();
            LiStopConnection();
        }

        // Perform a best-effort app quit
        if (shouldQuit) {
            NvHTTP http(m_Session->m_Computer.data());

            // Logging is already done inside NvHTTP
            try {
                http.quitApp();
            } catch (const GfeHttpResponseException&) {
            } catch (const QtNetworkReplyException&) {
            }

            // Session is finished now
            emit m_Session->sessionFinished(m_Session->m_PortTestResults);
        }

        // Exit the entire program if requested
        if (m_Session->m_ShouldExit) {
            if (QCoreApplication* app = QCoreApplication::instance()) {
                QMetaObject::invokeMethod(app, []() {
                    QCoreApplication::quit();
                }, Qt::QueuedConnection);
            }
        }
    }

    Session* m_Session;
};

void Session::getWindowDimensions(int desiredWidth, int desiredHeight, bool onlyPixelPerfect,
                                  int& x, int& y,
                                  int& width, int& height)
{
    int displayIndex = 0;

    if (m_Window != nullptr) {
        displayIndex = SDL_GetWindowDisplayIndex(m_Window);
        SDL_assert(displayIndex >= 0);
    }
    // Create our window on the same display that Qt's UI
    // was being displayed on.
    else {
        Q_ASSERT(m_QtWindow != nullptr);
        if (m_QtWindow != nullptr) {
            QScreen* screen = m_QtWindow->screen();
            if (screen != nullptr) {
                QRect displayRect = screen->geometry();

                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                            "Qt UI screen is at (%d,%d)",
                            displayRect.x(), displayRect.y());
                for (int i = 0; i < SDL_GetNumVideoDisplays(); i++) {
                    SDL_Rect displayBounds;

                    if (SDL_GetDisplayBounds(i, &displayBounds) == 0) {
                        if (displayBounds.x == displayRect.x() &&
                            displayBounds.y == displayRect.y()) {
                            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                                        "SDL found matching display %d",
                                        i);
                            displayIndex = i;
                            break;
                        }
                    }
                    else {
                        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                                    "SDL_GetDisplayBounds(%d) failed: %s",
                                    i, SDL_GetError());
                    }
                }
            }
            else {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                            "Qt window is not associated with a QScreen!");
            }
        }
    }

    // Get the usable display bounds
    SDL_Rect usableBounds;
    if (SDL_GetDisplayUsableBounds(displayIndex, &usableBounds) != 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "SDL_GetDisplayUsableBounds() failed: %s",
                     SDL_GetError());
        SDL_zero(usableBounds);
    }

    QString videoDriver(SDL_GetCurrentVideoDriver());
    if (videoDriver != "cocoa" && videoDriver != "wayland") {
        // The window size is in physical pixels, so we must adjust for DPI scaling ourselves
        float ddpi;
        if (SDL_GetDisplayDPI(displayIndex, &ddpi, nullptr, nullptr) == 0) {
            // Don't allow scaling below 50% to avoid bogus DPI EDID data
            float scale = SDL_max(ddpi, 48.0f) / 96.0f;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "DPI scaling factor: %.02f", scale);

            desiredWidth = (int)SDL_roundf(desiredWidth * scale) & ~0x1;    // even width
            desiredHeight = (int)SDL_roundf(desiredHeight * scale) & ~0x1;  // even height
        }
    }

    // Use the usable display bounds if they are valid
    if (usableBounds.w != 0 &&
            WMUtils::hasDisplayUsableBounds() &&
            desiredWidth <= ((int)(usableBounds.w * 0.95f)) &&
            desiredHeight <= ((int)(usableBounds.h * 0.95f))) {
        // We fit pixel-perfect in the usable area, so don't scale at all
        width = desiredWidth;
        height = desiredHeight;
    }
    else if (!onlyPixelPerfect && (usableBounds.w != 0 || SDL_GetDisplayBounds(displayIndex, &usableBounds) == 0)) {
        // Otherwise, use 80% of usable bounds and preserve aspect ratio
        SDL_Rect src, dst;
        src.x = src.y = dst.x = dst.y = 0;
        src.w = desiredWidth;
        src.h = desiredHeight;

        dst.w = ((int)(usableBounds.w * 0.80f)) & ~0x1;  // even width
        dst.h = ((int)(usableBounds.h * 0.80f)) & ~0x1;  // even height

        StreamUtils::scaleSourceToDestinationSurface(&src, &dst);

        // Only scale the size down, never up
        if (desiredWidth >= dst.w || desiredHeight >= dst.h) {
            width = dst.w;
            height = dst.h;
        }
        else {
            width = desiredWidth;
            height = desiredHeight;
        }
    }
    else {
        // Oh well, hope for the best
        width = desiredWidth;
        height = desiredHeight;
    }

    x = y = SDL_WINDOWPOS_CENTERED_DISPLAY(displayIndex);
}

void Session::updateOptimalWindowDisplayMode()
{
    SDL_DisplayMode desktopMode, bestMode, mode;
    int displayIndex = SDL_GetWindowDisplayIndex(m_Window);

    // Try the current display mode first. On macOS, this will be the normal
    // scaled desktop resolution setting.
    if (SDL_GetDesktopDisplayMode(displayIndex, &desktopMode) == 0) {
        // If this doesn't fit the selected resolution, use the native
        // resolution of the panel (unscaled).
        if (desktopMode.w < m_ActiveVideoWidth || desktopMode.h < m_ActiveVideoHeight) {
            SDL_Rect safeArea;
            if (!StreamUtils::getNativeDesktopMode(displayIndex, &desktopMode, &safeArea)) {
                return;
            }
        }
    }
    else {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "SDL_GetDesktopDisplayMode() failed: %s",
                    SDL_GetError());
        return;
    }

    // On devices with slow GPUs, we will try to match the display mode
    // to the video stream to offload the scaling work to the display.
    //
    // We also try to match the video resolution if we're using KMSDRM,
    // because scaling on the display is generally higher quality than
    // scaling performed by drmModeSetPlane().
    bool matchVideo;
    if (!Utils::getEnvironmentVariableOverride("MATCH_DISPLAY_MODE_TO_VIDEO", &matchVideo)) {
        matchVideo = WMUtils::isGpuSlow() || QString(SDL_GetCurrentVideoDriver()) == "KMSDRM";
    }

    bestMode = desktopMode;
    bestMode.refresh_rate = 0;
    if (!matchVideo) {
        // Start with the native desktop resolution and try to find
        // the highest refresh rate that our stream FPS evenly divides.
        int numDisplayModes = SDL_GetNumDisplayModes(displayIndex);
        for (int i = 0; i < numDisplayModes; i++) {
            if (SDL_GetDisplayMode(displayIndex, i, &mode) == 0) {
                if (mode.w == desktopMode.w && mode.h == desktopMode.h &&
                    mode.refresh_rate % m_StreamConfig.fps == 0) {
                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                                "Found display mode with desktop resolution: %dx%dx%d",
                                mode.w, mode.h, mode.refresh_rate);
                    if (mode.refresh_rate > bestMode.refresh_rate) {
                        bestMode = mode;
                    }
                }
            }
        }
    }

    // If we didn't find a mode that matched the current resolution and
    // had a high enough refresh rate, start looking for lower resolution
    // modes that can meet the required refresh rate and minimum video
    // resolution. We will also try to pick a display mode that matches
    // aspect ratio closest to the video stream.
    if (bestMode.refresh_rate == 0) {
        float bestModeAspectRatio = 0;
        float videoAspectRatio = (float)m_ActiveVideoWidth / (float)m_ActiveVideoHeight;
        int numDisplayModes = SDL_GetNumDisplayModes(displayIndex);
        for (int i = 0; i < numDisplayModes; i++) {
            if (SDL_GetDisplayMode(displayIndex, i, &mode) == 0) {
                float modeAspectRatio = (float)mode.w / (float)mode.h;
                if (mode.w >= m_ActiveVideoWidth && mode.h >= m_ActiveVideoHeight &&
                        mode.refresh_rate % m_StreamConfig.fps == 0) {
                    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                                "Found display mode with video resolution: %dx%dx%d",
                                mode.w, mode.h, mode.refresh_rate);
                    if (mode.refresh_rate >= bestMode.refresh_rate &&
                            (bestModeAspectRatio == 0 || fabs(videoAspectRatio - modeAspectRatio) <= fabs(videoAspectRatio - bestModeAspectRatio))) {
                        bestMode = mode;
                        bestModeAspectRatio = modeAspectRatio;
                    }
                }
            }
        }
    }

    if (bestMode.refresh_rate == 0) {
        // We may find no match if the user has moved a 120 FPS
        // stream onto a 60 Hz monitor (since no refresh rate can
        // divide our FPS setting). We'll stick to the default in
        // this case.
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "No matching display mode found; using desktop mode");
        bestMode = desktopMode;
    }

    if ((SDL_GetWindowFlags(m_Window) & SDL_WINDOW_FULLSCREEN_DESKTOP) == SDL_WINDOW_FULLSCREEN) {
        // Only print when the window is actually in full-screen exclusive mode,
        // otherwise we're not actually using the mode we've set here
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Chosen best display mode: %dx%dx%d",
                    bestMode.w, bestMode.h, bestMode.refresh_rate);
    }

    SDL_SetWindowDisplayMode(m_Window, &bestMode);
}

void Session::measureScreen()
{
    SDL_DisplayMode nativeMode;
    SDL_Rect safeArea;
    if (StreamUtils::getNativeDesktopMode(qMax(0, SDL_GetWindowDisplayIndex(m_Window)), &nativeMode, &safeArea) &&
            nativeMode.w <= 8192 && nativeMode.h <= 8192) {
        m_ExactSize = QSize(nativeMode.w, nativeMode.h);
    }
}

void Session::fitScreen()
{
    measureScreen();
    // The picture will soon have the size of this screen: see followScreen()
    const QSize size = m_Picture.matchDisplay && !m_ExactSize.isEmpty() ? m_ExactSize : QSize(m_ActiveVideoWidth, m_ActiveVideoHeight);
    m_PixelPerfect.reset();
    m_PixelPerfect = std::make_unique<PixelPerfectDisplay>(m_Window, size.width(), size.height());
    m_ScreenFollower.fitted(m_ExactSize);
}

bool Session::followScreen(NotchController* menu)
{
    const Uint32 now = SDL_GetTicks();
    if (m_LastScreenLook != 0 && !SDL_TICKS_PASSED(now, m_LastScreenLook + 250)) {
        return true;
    }
    m_LastScreenLook = now;
    measureScreen();
    // H.264 stops at 4096 pixels
    if (!m_Picture.matchDisplay || m_ExactSize == s_RefusedScreen || !(SDL_GetWindowFlags(m_Window) & m_FullScreenFlag) ||
            ((m_ActiveVideoFormat & VIDEO_FORMAT_MASK_H264) && qMax(m_ExactSize.width(), m_ExactSize.height()) > 4096)) {
        return true;
    }

    switch (m_ScreenFollower.look(m_ExactSize, QSize(m_ActiveVideoWidth, m_ActiveVideoHeight), now)) {
    case ScreenFollower::Step::None:
        return true;
    case ScreenFollower::Step::Refit:
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Moved to a screen of %dx%d", m_ExactSize.width(), m_ExactSize.height());
        toggleFullscreen();
        toggleFullscreen();
        return true;
    case ScreenFollower::Step::NewPicture:
        break;
    }

    NotchMenu::Tuning tuning = currentTuning();
    tuning.size = 0;
    if (m_Picture.autoBitrate) {
        tuning.bitrate = advisedBitrate(tuning);
    }
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "The picture follows this screen: %dx%d", m_ExactSize.width(), m_ExactSize.height());
    menu->showWork(phrase("Fitting this screen…"), QString::fromUtf8("%1 × %2").arg(m_ExactSize.width()).arg(m_ExactSize.height()));
    return beginRestart(tuning, menu);
}

// Blackglass comes back on the screen where the picture was, also to reconnect
void Session::bringMainWindowHere()
{
    SDL_Rect bounds;
    if (m_QtWindow == nullptr || m_Window == nullptr || m_QtWindow->visibility() == QWindow::FullScreen ||
            SDL_GetDisplayBounds(SDL_GetWindowDisplayIndex(m_Window), &bounds) != 0) {
        return;
    }
    QScreen* screen = QGuiApplication::screenAt(QPoint(bounds.x + bounds.w / 2, bounds.y + bounds.h / 2));
    if (screen != nullptr && screen != m_QtWindow->screen()) {
        const QRect room = screen->availableGeometry();
        m_QtWindow->setScreen(screen);
        m_QtWindow->setPosition(room.center() - QPoint(m_QtWindow->width() / 2, m_QtWindow->height() / 2));
    }
}

void Session::toggleFullscreen()
{
    bool fullScreen = !(SDL_GetWindowFlags(m_Window) & m_FullScreenFlag);

#if defined(Q_OS_WIN32) || defined(Q_OS_DARWIN)
    // Destroy the video decoder before toggling full-screen because D3D9 can try
    // to put the window back into full-screen before we've managed to destroy
    // the renderer. This leads to excessive flickering and can cause the window
    // decorations to get messed up as SDL and D3D9 fight over the window style.
    //
    // On Apple Silicon Macs, the AVSampleBufferDisplayLayer may cause WindowServer
    // to deadlock when transitioning out of fullscreen. Destroy the decoder before
    // exiting fullscreen as a workaround. See issue #973.
    SDL_LockMutex(m_DecoderLock);
    delete m_VideoDecoder;
    m_VideoDecoder = nullptr;
    SDL_UnlockMutex(m_DecoderLock);

    // Fake that the renderer died to ensure it's re-created even if the window
    // size doesn't change when entering or leaving full-screen mode.
    SDL_Event event;
    event.type = SDL_RENDER_DEVICE_RESET;
    SDL_PushEvent(&event);
#endif

    // Actually enter/leave fullscreen
    if (fullScreen) {
        fitScreen();
    }
    SDL_SetWindowFullscreen(m_Window, fullScreen ? m_FullScreenFlag : 0);
    if (!fullScreen) {
        m_PixelPerfect.reset(); // the Mac gets its own size back
    }

#ifdef Q_OS_DARWIN
    // SDL on macOS has a bug that causes the window size to be reset to crazy
    // large dimensions when exiting out of true fullscreen mode. We can work
    // around the issue by manually resetting the position and size here.
    if (!fullScreen && m_FullScreenFlag == SDL_WINDOW_FULLSCREEN) {
        int x, y, width, height;
        getWindowDimensions(m_StreamConfig.width, m_StreamConfig.height, false, x, y, width, height);
        SDL_SetWindowSize(m_Window, width, height);
        SDL_SetWindowPosition(m_Window, x, y);
    }
#endif

    // Input handler might need to start/stop keyboard grab after changing modes
    m_InputHandler->updateKeyboardGrabState();

    // Input handler might need stop/stop mouse grab after changing modes
    m_InputHandler->updatePointerRegionLock();
}

void Session::notifyMouseEmulationMode(bool enabled)
{
    m_MouseEmulationRefCount += enabled ? 1 : -1;
    SDL_assert(m_MouseEmulationRefCount >= 0);

    // We re-use the status update overlay for mouse mode notification
    if (m_MouseEmulationRefCount > 0) {
        m_OverlayManager.updateOverlayText(Overlay::OverlayStatusUpdate, "Gamepad mouse mode active\nLong press Start to deactivate");
        m_OverlayManager.setOverlayState(Overlay::OverlayStatusUpdate, true);
    }
    else {
        m_OverlayManager.setOverlayState(Overlay::OverlayStatusUpdate, false);
    }
}

// Applies to the session what is chosen in the notch menu
class SessionMenuHost : public NotchHost
{
public:
    SessionMenuHost(Session* session, MacBridge* bridge, ClipRecorder* clips) : m_Session(session), m_Bridge(bridge), m_Clips(clips) {}

    void menuOpened() override
    {
        SdlInputHandler* input = m_Session->m_InputHandler;
        if (input->isSystemKeyCaptureActive()) {
            // Neutral key, so that releasing the Windows key does not open Start
            input->tapKeys({0xE8});
        }
        input->raiseAllKeys();

        m_WasCaptured = input->isCaptureActive();
        bool hadNoCursor = SDL_GetRelativeMouseMode();
        input->setCaptureActive(false);
        if (hadNoCursor) {
            int width;
            SDL_GetWindowSize(m_Session->m_Window, &width, nullptr);
            SDL_WarpMouseInWindow(m_Session->m_Window, width / 2, NotchMenu::CANVAS_HEIGHT / 3);
        }
    }

    void menuClosed() override
    {
        if (m_WasCaptured) {
            m_Session->m_InputHandler->setCaptureActive(true);
        }
    }

    NotchMenu::Status menuStatus() override
    {
        NotchMenu::Status status;
        status.title = m_Session->m_Computer->name;
        status.detail = phrase("%1 × %2, %3 fps")
                            .arg(m_Session->m_ActiveVideoWidth)
                            .arg(m_Session->m_ActiveVideoHeight)
                            .arg(m_Session->m_ActiveVideoFrameRate);
        status.desktopMouse = m_Session->m_InputHandler->isAbsoluteMouseMode();
        status.windowsKeyboard = m_Session->m_InputHandler->wantsSystemKeys();
        status.stats = m_Session->m_OverlayManager.isOverlayEnabled(Overlay::OverlayDebug);
        status.fullScreen = SDL_GetWindowFlags(m_Session->m_Window) & m_Session->m_FullScreenFlag;
        status.island = m_Session->m_Preferences->notchIsland;
        status.fps = IVideoDecoder::s_ShownFps;
        status.targetFps = m_Session->m_ActiveVideoFrameRate;
        status.lost = IVideoDecoder::s_LostPercent;
        status.tuning = m_Session->currentTuning();
        status.canSharpText = m_Session->m_Computer->serverCodecModeSupport & SCM_MASK_YUV444;
        status.autoBitrate = m_Session->m_Picture.autoBitrate;
        status.sound = !m_Session->m_SoundOff;
        status.reverseScroll = m_Session->m_InputHandler->reversesScroll();
        status.inputs = MacSound::list(MacSound::Way::Input);
        status.outputs = MacSound::list(MacSound::Way::Output);
        status.cameras = MacCamera::list();
        if (m_Bridge != nullptr) {
            status.relay = m_Bridge->isConnected();
            status.mic = m_Bridge->usesMic();
            status.camera = m_Bridge->usesCamera();
            status.screenshots = m_Bridge->sendsScreenshots();
            status.micLive = m_Bridge->isMicLive();
            status.cameraLive = m_Bridge->isCameraLive();
            status.usbMouse = m_Bridge->hasUsbMouse();
            status.health = m_Bridge->health();
        }
        status.hostMs = IVideoDecoder::s_HostMs;
        status.decodeMs = IVideoDecoder::s_DecodeMs;
        status.verdict = diagnose(m_Session->m_Watch.recent());
        status.canClip = m_Clips != nullptr && m_Clips->hasClip();
        return status;
    }

    bool isDesktopMode() override
    {
        return m_Session->m_InputHandler->isAbsoluteMouseMode();
    }

    void pictureMoved(int points, bool settled) override
    {
        m_Session->m_InputHandler->setPictureOffset(points, settled);
    }

    void healthWatched(bool watched) override
    {
        if (m_Bridge != nullptr) {
            m_Bridge->watchHealth(watched);
        }
    }

    void cardClicked(const NotchCard& card) override
    {
        m_Session->m_InputHandler->raiseAllKeys();
        if (card.kind == NotchCard::Kind::AirDrop) {
            MacMedia::openSettings(MacMedia::SettingsPane::AirDrop);
        }
        else {
            MacMedia::showInFinder(card.path);
        }
    }

    // The same as on a Windows trackpad: up shows every window, down hides them, sideways changes desktop
    void swiped(SwipeReader::Swipe swipe)
    {
        using Swipe = SwipeReader::Swipe;
        const short win = 0x5B, ctrl = 0xA2, tab = 0x09, left = 0x25, right = 0x27;
        SdlInputHandler* input = m_Session->m_InputHandler;
        switch (swipe) {
        case Swipe::Up:
            if (m_Seen == Seen::Desktop) {
                input->tapKeys({win, 'D'}); // brings the windows back
                m_Seen = Seen::Windows;
            }
            else if (m_Seen == Seen::Windows) {
                input->tapKeys({win, tab});
                m_Seen = Seen::Overview;
            }
            break;
        case Swipe::Down:
            if (m_Seen == Seen::Overview) {
                input->tapKeys({win, tab});
                m_Seen = Seen::Windows;
            }
            else if (m_Seen == Seen::Windows) {
                input->tapKeys({win, 'D'});
                m_Seen = Seen::Desktop;
            }
            break;
        // The desktops follow the fingers
        case Swipe::Left: input->tapKeys({ctrl, win, right}); break;
        case Swipe::Right: input->tapKeys({ctrl, win, left}); break;
        case Swipe::None: break;
        }
    }

    // A click or a key may have chosen another window
    void usedOtherwise() { m_Seen = Seen::Windows; }

    void questionAnswered(bool allowed) override
    {
        if (m_Bridge != nullptr) {
            m_Bridge->answer(allowed);
        }
    }

    void applyTuning(const NotchMenu::Tuning& tuning) override
    {
        // Session::exec() takes it from there
        m_Session->m_RequestedTuning = tuning;
        m_Session->m_TuningRequested = true;
    }

    void deviceChosen(NotchMenu::Action list, const QString& device) override
    {
        if (list == NotchMenu::Action::PickCamera) {
            MacCamera::choose(device);
            return;
        }
        MacSound::choose(list == NotchMenu::Action::PickInput ? MacSound::Way::Input : MacSound::Way::Output, device);
    }

    int advisedBitrate(const NotchMenu::Tuning& tuning) override { return m_Session->advisedBitrate(tuning); }

    int menuLatency() override
    {
        if (m_Session->m_Restarting) {
            return -1;
        }
        uint32_t rtt, variance;
        return LiGetEstimatedRttInfo(&rtt, &variance) ? (int)rtt : -1;
    }

    void menuAction(NotchMenu::Action action) override
    {
        const short win = 0x5B, shift = 0xA0, ctrl = 0xA2, tab = 0x09, escape = 0x1B;
        SdlInputHandler* input = m_Session->m_InputHandler;

        switch (action) {
        case NotchMenu::Action::MouseDesktop: input->setAbsoluteMouseMode(true); break;
        case NotchMenu::Action::MouseGame: input->setAbsoluteMouseMode(false); break;
        case NotchMenu::Action::ToggleKeyboard: input->setWantsSystemKeys(!input->wantsSystemKeys()); break;
        case NotchMenu::Action::ToggleStats:
            m_Session->m_OverlayManager.setOverlayState(Overlay::OverlayDebug,
                                                        !m_Session->m_OverlayManager.isOverlayEnabled(Overlay::OverlayDebug));
            break;
        case NotchMenu::Action::StartMenu: input->tapKeys({win}); break;
        case NotchMenu::Action::ShowDesktop: input->tapKeys({win, 'D'}); break;
        case NotchMenu::Action::TaskView: input->tapKeys({win, tab}); break;
        case NotchMenu::Action::TaskManager: input->tapKeys({ctrl, shift, escape}); break;
        case NotchMenu::Action::Snip: input->tapKeys({win, shift, 'S'}); break;
        case NotchMenu::Action::PasteText: input->pasteClipboardText(); break;
        case NotchMenu::Action::ToggleFullScreen: m_Session->toggleFullscreen(); break;
        case NotchMenu::Action::ToggleIsland:
            m_Session->m_Preferences->notchIsland = !m_Session->m_Preferences->notchIsland;
            m_Session->m_Preferences->save();
            break;
        case NotchMenu::Action::ToggleSound: m_Session->m_SoundOff = !m_Session->m_SoundOff; break;
        case NotchMenu::Action::ToggleScroll:
            m_Session->m_Preferences->reverseScrollDirection = !input->reversesScroll();
            input->setReverseScroll(m_Session->m_Preferences->reverseScrollDirection);
            emit m_Session->m_Preferences->reverseScrollDirectionChanged();
            m_Session->m_Preferences->save();
            break;
        case NotchMenu::Action::Quit: {
            SDL_Event event = {};
            event.type = SDL_QUIT;
            event.quit.timestamp = SDL_GetTicks();
            SDL_PushEvent(&event);
            break;
        }
        case NotchMenu::Action::PreviousTrack: m_Bridge->orderMusic(MacBridge::Player::Previous); break;
        case NotchMenu::Action::PlayPause: m_Bridge->orderMusic(MacBridge::Player::Toggle); break;
        case NotchMenu::Action::NextTrack: m_Bridge->orderMusic(MacBridge::Player::Next); break;
        case NotchMenu::Action::FixIt:
            MacMedia::openSettings(diagnose(m_Session->m_Watch.recent()).fix == Verdict::Fix::AirDropSettings ? MacMedia::SettingsPane::AirDrop
                                                                                                             : MacMedia::SettingsPane::Battery);
            break;
        case NotchMenu::Action::MiniWindow: m_Session->m_MiniRequested = true; break;
        case NotchMenu::Action::SaveClip:
            m_Clips->save([bridge = m_Bridge](const QString& path, const QImage& picture) {
                if (path.isEmpty()) {
                    bridge->tell(phrase("The clip could not be saved"));
                }
                else {
                    bridge->showCard({NotchCard::Kind::Clip, {}, phrase("Clip saved"), phrase("In Movies, folder Blackglass. Click to show it"), picture, path});
                }
            });
            break;
        case NotchMenu::Action::ToggleMic: m_Bridge->setMic(!m_Bridge->usesMic()); break;
        case NotchMenu::Action::ToggleCamera: m_Bridge->setCamera(!m_Bridge->usesCamera()); break;
        case NotchMenu::Action::ToggleScreenshots: m_Bridge->setScreenshots(!m_Bridge->sendsScreenshots()); break;
        case NotchMenu::Action::SendFile: {
            bool captured = input->isCaptureActive();
            input->setCaptureActive(false);
            MacMedia::chooseFiles(m_Session->m_Window, [this, input, captured](const QStringList& paths) {
                for (const QString& path : paths) {
                    m_Bridge->sendFile(path);
                }
                if (captured) {
                    input->setCaptureActive(true);
                }
            });
            break;
        }
        default: break; // the menu does the others itself
        }
    }

private:
    Session* m_Session;
    MacBridge* m_Bridge;
    ClipRecorder* m_Clips;
    bool m_WasCaptured = false;
    enum class Seen { Windows, Overview, Desktop } m_Seen = Seen::Windows;
};

class AsyncConnectionStartThread : public QThread
{
public:
    AsyncConnectionStartThread(Session* session) :
        QThread(nullptr),
        m_Session(session)
    {
        setObjectName("Async Conn Start");
    }

    void run() override
    {
        m_Session->m_AsyncConnectionSuccess = m_Session->startConnectionAsync();
    }

    Session* m_Session;
};

// Called in a non-main thread
bool Session::startConnectionAsync()
{
    // The UI should have ensured the old game was already quit
    // if we decide to stream a different game.
    Q_ASSERT(m_Computer->currentGameId == 0 ||
             m_Computer->currentGameId == m_App.id);

    bool enableGameOptimizations;
    if (m_Computer->isNvidiaServerSoftware) {
        // GFE will set all settings to 720p60 if it doesn't recognize
        // the chosen resolution. Avoid that by disabling SOPS when it
        // is not streaming a supported resolution.
        enableGameOptimizations = false;
        for (const NvDisplayMode &mode : std::as_const(m_Computer->displayModes)) {
            if (mode.width == m_StreamConfig.width &&
                    mode.height == m_StreamConfig.height) {
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                            "Found host supported resolution: %dx%d",
                            mode.width, mode.height);
                enableGameOptimizations = m_Preferences->gameOptimizations;
                break;
            }
        }
    }
    else {
        // Always send SOPS to Sunshine because we may repurpose the
        // option to control whether the display mode is adjusted
        enableGameOptimizations = m_Preferences->gameOptimizations;
    }

    QString rtspSessionUrl;

    try {
        NvHTTP http(m_Computer.data());
        // During a restart the application is open, even if the PC has not told us yet
        http.startApp(m_Restarting || m_Computer->currentGameId != 0 ? "resume" : "launch",
                      m_Computer->isNvidiaServerSoftware,
                      m_App.id, &m_StreamConfig,
                      enableGameOptimizations,
                      m_Preferences->playAudioOnHost,
                      m_Restarting ? m_RestartGamepads : m_InputHandler->getAttachedGamepadMask(),
                      !m_Preferences->multiController,
                      rtspSessionUrl,
                      m_Restarting ? RESTART_REQUEST_TIMEOUT_MS : 0);
    } catch (const GfeHttpResponseException& e) {
        if (m_Restarting) {
            qWarning() << "Restart refused:" << e.toQString();
            return false;
        }
        emit displayLaunchError(tr("Host returned error: %1").arg(e.toQString()));
        return false;
    } catch (const QtNetworkReplyException& e) {
        if (m_Restarting) {
            qWarning() << "Restart failed:" << e.toQString();
            return false;
        }
        emit displayLaunchError(e.toQString());
        return false;
    }

    QByteArray hostnameStr = m_Computer->activeAddress.address().toUtf8();
    QByteArray siAppVersion = m_Computer->appVersion.toUtf8();

    SERVER_INFORMATION hostInfo;
    LiInitializeServerInformation(&hostInfo);
    hostInfo.address = hostnameStr.data();
    hostInfo.serverInfoAppVersion = siAppVersion.data();
    hostInfo.serverCodecModeSupport = m_Computer->serverCodecModeSupport;

    // Older GFE versions didn't have this field
    QByteArray siGfeVersion;
    if (!m_Computer->gfeVersion.isEmpty()) {
        siGfeVersion = m_Computer->gfeVersion.toUtf8();
    }
    if (!siGfeVersion.isEmpty()) {
        hostInfo.serverInfoGfeVersion = siGfeVersion.data();
    }

    // Older GFE and Sunshine versions didn't have this field
    QByteArray rtspSessionUrlStr;
    if (!rtspSessionUrl.isEmpty()) {
        rtspSessionUrlStr = rtspSessionUrl.toUtf8();
        hostInfo.rtspSessionUrl = rtspSessionUrlStr.data();
    }

    if (m_Preferences->packetSize != 0) {
        // Override default packet size and remote streaming detection
        // NB: Using STREAM_CFG_AUTO will cap our packet size at 1024 for remote hosts.
        m_StreamConfig.streamingRemotely = STREAM_CFG_LOCAL;
        m_StreamConfig.packetSize = m_Preferences->packetSize;
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "Using custom packet size: %d bytes",
                    m_Preferences->packetSize);
    }
    else {
        // Use 1392 byte video packets by default
        m_StreamConfig.packetSize = 1392;

        // getActiveAddressReachability() does network I/O, so we only attempt to check
        // reachability if we've already contacted the PC successfully.
        switch (m_Computer->getActiveAddressReachability()) {
        case NvComputer::RI_LAN:
            // This address is on-link, so treat it as a local address
            // even if it's not in RFC 1918 space or it's an IPv6 address.
            m_StreamConfig.streamingRemotely = STREAM_CFG_LOCAL;
            break;
        case NvComputer::RI_VPN:
            // It looks like our route to this PC is over a VPN, so cap at 1024 bytes.
            // Treat it as remote even if the target address is in RFC 1918 address space.
            m_StreamConfig.streamingRemotely = STREAM_CFG_REMOTE;
            m_StreamConfig.packetSize = 1024;
            break;
        default:
            // If we don't have reachability info, let moonlight-common-c decide.
            m_StreamConfig.streamingRemotely = STREAM_CFG_AUTO;
            break;
        }
    }

    // If the user has chosen YUV444 without adjusting the bitrate but the host doesn't
    // support YUV444 streaming, use the default non-444 bitrate for the stream instead.
    // This should provide equivalent image quality for YUV420 as the stream would have
    // had if the host supported YUV444 (though obviously with 4:2:0 subsampling).
    // If the user has adjusted the bitrate from default, we'll assume they really wanted
    // that value and not second guess them.
    if (m_Picture.sharpText &&
        !m_Restarting &&
        !(m_StreamConfig.supportedVideoFormats & VIDEO_FORMAT_MASK_YUV444) &&
        m_StreamConfig.bitrate == StreamingPreferences::getDefaultBitrate(m_StreamConfig.width,
                                                                          m_StreamConfig.height,
                                                                          m_StreamConfig.fps,
                                                                          true)) {
        m_StreamConfig.bitrate = StreamingPreferences::getDefaultBitrate(m_StreamConfig.width,
                                                                         m_StreamConfig.height,
                                                                         m_StreamConfig.fps,
                                                                         false);
    }

    // Copies: the library fills in what is missing, and would refuse its own additions the next time
    // (see restartConnection() and tools/livechange)
    CONNECTION_LISTENER_CALLBACKS connCallbacks = k_ConnCallbacks;
    DECODER_RENDERER_CALLBACKS videoCallbacks = m_VideoCallbacks;
    AUDIO_RENDERER_CALLBACKS audioCallbacks = m_AudioCallbacks;
    int err = LiStartConnection(&hostInfo, &m_StreamConfig, &connCallbacks,
                                &videoCallbacks, &audioCallbacks,
                                NULL, 0, NULL, 0);
    if (err != 0) {
        // We already displayed an error dialog in the stage failure
        // listener.
        return false;
    }

    if (!m_Restarting) {
        emit connectionStarted();
    }
    return true;
}

class RestartThread : public QThread
{
public:
    explicit RestartThread(Session* session) : m_Session(session) { setObjectName("Restart"); }
    void run() override { m_Session->restartConnection(); }

private:
    Session* m_Session;
};

QSize Session::sizeOf(const NotchMenu::Tuning& tuning) const
{
    switch (tuning.size) {
    case 0: return m_ExactSize;
    case 1440: return QSize(2560, 1440);
    case 1080: return QSize(1920, 1080);
    default: return QSize(m_ActiveVideoWidth, m_ActiveVideoHeight);
    }
}

NotchMenu::Tuning Session::currentTuning() const
{
    NotchMenu::Tuning tuning;
    tuning.bitrate = qRound(m_StreamConfig.bitrate / 1000.0);
    tuning.fps = m_ActiveVideoFrameRate;
    tuning.sharpText = m_ActiveVideoFormat & VIDEO_FORMAT_MASK_YUV444;
    const QSize active(m_ActiveVideoWidth, m_ActiveVideoHeight);
    tuning.size = -1;
    for (const int size : {1080, 1440, 0}) {
        NotchMenu::Tuning known;
        known.size = size;
        if (sizeOf(known) == active) {
            tuning.size = size;
        }
    }
    return tuning;
}

int Session::advisedBitrate(const NotchMenu::Tuning& tuning) const
{
    const QSize size = sizeOf(tuning);
    const int advised = StreamingPreferences::getDefaultBitrate(size.width(), size.height(), tuning.fps, tuning.sharpText);
    return qBound(NotchMenu::MIN_BITRATE, (m_Away ? StreamingPreferences::lighterBitrate(advised) : advised) / 1000, NotchMenu::MAX_BITRATE);
}

bool Session::beginRestart(const NotchMenu::Tuning& tuning, NotchController* menu)
{
    const NotchMenu::Tuning now = currentTuning();
    m_PictureOnTrial = true;
    m_Picture.bitrateKbps = m_StreamConfig.bitrate = tuning.bitrate == now.bitrate ? m_StreamConfig.bitrate : tuning.bitrate * 1000;
    m_Picture.autoBitrate = m_Picture.autoBitrate && tuning.bitrate == advisedBitrate(tuning);
    if (tuning.fps != now.fps) {
        m_Picture.fps = m_StreamConfig.fps = tuning.fps;
    }
    if (tuning.size != now.size) {
        const QSize size = sizeOf(tuning);
        m_Picture.matchDisplay = tuning.size == 0;
        m_Picture.width = m_StreamConfig.width = size.width();
        m_Picture.height = m_StreamConfig.height = size.height();
    }
    m_Picture.sharpText = tuning.sharpText;
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "New picture settings: %dx%d, %d fps, %d kbps, sharp text %d",
                m_StreamConfig.width, m_StreamConfig.height, m_StreamConfig.fps, m_StreamConfig.bitrate, tuning.sharpText);

    // Another codec may have to be probed, and matching the pixels of the screen is decided as the window opens
    const bool otherFormat = tuning.sharpText != now.sharpText;
    if ((otherFormat && m_OtherFormat == 0) || (tuning.size == 0 && now.size != 0 && !m_StartedExact)) {
        m_PictureOnTrial = false;
        m_Preferences->setPicture(m_Picture, m_Away);
        m_Preferences->save();
        m_SettingsChanged = true;
        m_ConnectionLost = true;
        m_UnexpectedTermination = true; // keeps the applications open on the PC
        return false;
    }
    if (otherFormat) {
        std::swap(m_StreamConfig.supportedVideoFormats, m_OtherFormat);
    }

    // The keys must never be used twice
    RAND_bytes(reinterpret_cast<unsigned char*>(m_StreamConfig.remoteInputAesKey), sizeof(m_StreamConfig.remoteInputAesKey));
    RAND_bytes(reinterpret_cast<unsigned char*>(m_StreamConfig.remoteInputAesIv), 4);

    m_InputHandler->raiseAllKeys();
    m_RestartGamepads = m_InputHandler->getAttachedGamepadMask();
    m_RestartStart = SDL_GetTicks();
    m_AwaitingFrame = false;
    m_Restarting = true;

    menu->freezePicture();
    SDL_LockMutex(m_DecoderLock);
    delete m_VideoDecoder;
    m_VideoDecoder = nullptr;
    SDL_UnlockMutex(m_DecoderLock);
    menu->holdPicture();

    m_RestartThread = new RestartThread(this);
    m_RestartThread->start();
    return true;
}

void Session::restartConnection()
{
    LiStopConnection();
    s_ConnectionNumber++;
    m_AudioSampleCount = 0;

    bool connected = false;
    for (int attempt = 0; attempt < 2 && !connected && !m_RestartCancelled; attempt++) {
        if (attempt > 0) {
            QThread::msleep(1000); // the PC may still be closing the previous picture
        }
        connected = !m_RestartCancelled && startConnectionAsync();
    }

    SDL_Event event = {};
    event.type = SDL_USEREVENT;
    event.user.code = SDL_CODE_STREAM_RESTARTED;
    event.user.data1 = reinterpret_cast<void*>(static_cast<intptr_t>(connected));
    SDL_PushEvent(&event);
}

void Session::endRestart(NotchController* menu)
{
    waitForRestart();
    m_Restarting = false;
    m_AwaitingFrame = true;
    IVideoDecoder::s_FrameShown = false;
    IVideoDecoder::forgetFacts();
    m_Watch.clear();
    m_InputHandler->setStreamSize(m_ActiveVideoWidth, m_ActiveVideoHeight);
    m_InputHandler->reconnectGamepads();
    menu->refresh();

    // Creates the video engine for the new picture
    SDL_Event event = {};
    event.type = SDL_RENDER_DEVICE_RESET;
    SDL_PushEvent(&event);
}

void Session::waitForRestart()
{
    if (m_RestartThread != nullptr) {
        m_RestartThread->wait();
        delete m_RestartThread;
        m_RestartThread = nullptr;
    }
}

// Twice a second: enough to say later what went wrong
void Session::watchStream(MacBridge* bridge)
{
    const Uint32 now = SDL_GetTicks();
    if (m_LastFacts != 0 && !SDL_TICKS_PASSED(now, m_LastFacts + 500)) {
        return;
    }
    m_LastFacts = now;

    if (m_LastWifi == 0 || SDL_TICKS_PASSED(now, m_LastWifi + 5000)) {
        m_LastWifi = now;
        // macOS may take its time to answer
        QThreadPool::globalInstance()->start([path = m_Path] {
            bool slowBand = false;
            s_WifiSignal = MacMedia::wifiSignal(path.interface, path.vpn, &slowBand);
            s_SlowWifi = slowBand;
        });
    }

    StreamFacts facts;
    uint32_t rtt, variance;
    if (LiGetEstimatedRttInfo(&rtt, &variance)) {
        facts.latency = int(rtt);
        facts.jitter = int(variance);
    }
    facts.lostOnTheWay = IVideoDecoder::s_LostOnTheWay;
    facts.lostOnTheMac = IVideoDecoder::s_LostOnTheMac;
    facts.fps = IVideoDecoder::s_ShownFps;
    facts.targetFps = m_ActiveVideoFrameRate;
    facts.hostMs = IVideoDecoder::s_HostMs;
    facts.decodeMs = IVideoDecoder::s_DecodeMs;
    facts.lowPower = NotchLayer::isLowPowerMode();
    facts.wifiSignal = s_WifiSignal;
    facts.slowWifi = s_SlowWifi;
#ifdef Q_OS_DARWIN
    if (IVideoDecoder::s_WifiPauses.found()) {
        // Several times in a row, to be sure
        facts.airDrop = ++m_PausesSeen >= 4;
    }
    else {
        m_PausesSeen = 0;
    }
#endif
    if (bridge != nullptr) {
        const PcHealth health = bridge->health();
        facts.processor = health.processor;
        facts.graphics = health.graphics;
        facts.degrees = health.degrees;
    }
    m_Watch.add(facts);
}

void Session::forgetTuning()
{
    if (!m_PictureOnTrial) {
        return;
    }
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "The new picture never came: back to the previous settings");
    m_PictureOnTrial = false;
    if (m_Picture.matchDisplay && m_UnexpectedTermination) {
        s_RefusedScreen = QSize(m_Picture.width, m_Picture.height);
    }

    // Unless the user is leaving, the reconnection brings the picture back as it was
    m_ConnectionLost = m_UnexpectedTermination;
}

// What must not be sent while there is no connection
static bool isForPc(const SDL_Event& event)
{
    switch (event.type) {
    case SDL_KEYDOWN:
    case SDL_KEYUP:
    case SDL_MOUSEMOTION:
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
    case SDL_MOUSEWHEEL:
    case SDL_FINGERDOWN:
    case SDL_FINGERUP:
    case SDL_FINGERMOTION:
    case SDL_CONTROLLERAXISMOTION:
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERBUTTONUP:
    // Session::endRestart() looks again at what is plugged in
    case SDL_CONTROLLERDEVICEADDED:
    case SDL_CONTROLLERDEVICEREMOVED:
#if SDL_VERSION_ATLEAST(2, 0, 14)
    case SDL_CONTROLLERSENSORUPDATE:
    case SDL_CONTROLLERTOUCHPADDOWN:
    case SDL_CONTROLLERTOUCHPADUP:
    case SDL_CONTROLLERTOUCHPADMOTION:
#endif
#if SDL_VERSION_ATLEAST(2, 24, 0)
    case SDL_JOYBATTERYUPDATED:
#endif
    case SDL_RENDER_DEVICE_RESET:
        return true;
    case SDL_USEREVENT:
        return event.user.code == SDL_CODE_MOUSE_EMULATION_TICK;
    default:
        return false;
    }
}

void Session::flushWindowEvents()
{
    // Pump events to ensure all pending OS events are posted
    SDL_PumpEvents();

    // Insert a barrier to discard any additional window events.
    // We don't use SDL_FlushEvent() here because it could cause
    // important events to be lost.
    m_FlushingWindowEventsRef++;

    // This event will cause us to set m_FlushingWindowEvents back to false.
    SDL_Event flushEvent = {};
    flushEvent.type = SDL_USEREVENT;
    flushEvent.user.code = SDL_CODE_FLUSH_WINDOW_EVENT_BARRIER;
    SDL_PushEvent(&flushEvent);
}

void Session::setShouldExit(bool quitHostApp)
{
    // If the caller has explicitly asked us to quit the host app,
    // override whatever the preferences say and do it. If the
    // caller doesn't override to force quit, let the preferences
    // dictate what we do.
    if (quitHostApp) {
        m_Preferences->quitAppAfter = true;
    }

    m_ShouldExit = true;
}

void Session::start()
{
    // Wait for any old session to finish cleanup
    s_ActiveSessionSemaphore.acquire();

    // Discard any stale session events left over from a previous session
    drainPendingSessionEvents();

    // We're now active
    s_ActiveSession = this;

    // Initialize the gamepad code with our preferences
    // NB: m_InputHandler must be initialize before starting the connection.
    m_InputHandler = new SdlInputHandler(*m_Preferences, m_StreamConfig.width, m_StreamConfig.height);

    // Kick off the async connection thread then return to the caller to pump the event loop
    auto thread = new AsyncConnectionStartThread(this);
    QObject::connect(thread, &QThread::finished, this, &Session::exec);
    QObject::connect(thread, &QThread::finished, thread, &QThread::deleteLater);
    thread->start();
}

void Session::interrupt()
{
    // Stop any connection in progress
    LiInterruptConnection();

    // Inject a quit event to our SDL event loop
    SDL_Event event;
    event.type = SDL_QUIT;
    event.quit.timestamp = SDL_GetTicks();
    SDL_PushEvent(&event);
}

void Session::dispatchDeferredCleanup()
{
    m_RestartCancelled = true;

    // Interrupt the connection immediately so moonlight-common-c does not
    // spawn new termination callbacks before LiStopConnection() runs.
    LiInterruptConnection();

    // Destroy the input handler now. This must be destroyed
    // before allowing the UI to continue execution or it could
    // interfere with SdlGamepadKeyNavigation.
    delete m_InputHandler;
    m_InputHandler = nullptr;

    // Destroy the decoder, since this must be done on the main thread.
    // NB: This must happen before LiStopConnection() for pull-based
    // decoders.
    SDL_LockMutex(m_DecoderLock);
    delete m_VideoDecoder;
    m_VideoDecoder = nullptr;
    SDL_UnlockMutex(m_DecoderLock);

    // This must be called after the decoder is deleted, because
    // the renderer may want to interact with the window.
    if (m_Window != nullptr) {
        SDL_DestroyWindow(m_Window);
        m_Window = nullptr;
    }

    // Discard any stale session events before returning to the Qt GUI.
    drainPendingSessionEvents();

    SDL_QuitSubSystem(SDL_INIT_VIDEO);

    // Transfer ownership away from QML GC so deferred cleanup cannot UAF this
    // Session after StreamSegue is popped and destroyed by StackView.
    QQmlEngine::setObjectOwnership(this, QQmlEngine::CppOwnership);

    // Cleanup can take a while, so dispatch it to a worker thread.
    // When it is complete, it will release our s_ActiveSessionSemaphore
    // reference.
    QThreadPool::globalInstance()->start(new DeferredSessionCleanupTask(this));
}

void Session::exec()
{
    // If the connection failed, clean up and abort the connection.
    if (!m_AsyncConnectionSuccess) {
        m_ConnectionLost = m_IsReconnection;
        dispatchDeferredCleanup();
        return;
    }

    // Pump the Qt event loop one last time before we create our SDL window
    // This is sometimes necessary for the QML code to process any signals
    // we've emitted from the async connection thread.
    QCoreApplication::processEvents(QEventLoop::ExcludeUserInputEvents);
    QCoreApplication::sendPostedEvents();

    int x, y, width, height;
    getWindowDimensions(m_StreamConfig.width, m_StreamConfig.height, false, x, y, width, height);
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "Initial window dimensions: %dx%d", width, height);

#ifdef STEAM_LINK
    // We need a little delay before creating the window or we will trigger some kind
    // of graphics driver bug on Steam Link that causes a jagged overlay to appear in
    // the top right corner randomly.
    SDL_Delay(500);
#endif

    // Request at least 8 bits per color for GL
    SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
    SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);

    // Disable depth and stencil buffers
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    SDL_GL_SetAttribute(SDL_GL_STENCIL_SIZE, 0);

    // We always want a resizable window with High DPI enabled
    Uint32 defaultWindowFlags = SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE;

    // If we're starting in windowed mode and the Moonlight GUI is maximized or
    // minimized, match that with the streaming window.
    if (!m_IsFullScreen && m_QtWindow != nullptr) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 10, 0)
        // Qt 5.10+ can propagate multiple states together
        if (m_QtWindow->windowStates() & Qt::WindowMaximized) {
            defaultWindowFlags |= SDL_WINDOW_MAXIMIZED;
        }
        if (m_QtWindow->windowStates() & Qt::WindowMinimized) {
            defaultWindowFlags |= SDL_WINDOW_MINIMIZED;
        }
#else
        // Qt 5.9 only supports a single state at a time
        if (m_QtWindow->windowState() == Qt::WindowMaximized) {
            defaultWindowFlags |= SDL_WINDOW_MAXIMIZED;
        }
        else if (m_QtWindow->windowState() == Qt::WindowMinimized) {
            defaultWindowFlags |= SDL_WINDOW_MINIMIZED;
        }
#endif
    }

    // We use only the computer name on macOS to match Apple conventions where the
    // app name is featured in the menu bar and the document name is in the title bar.
#ifdef Q_OS_DARWIN
    std::string windowName = QString(m_Computer->name).toStdString();
#else
    std::string windowName = QString(m_Computer->name + " - Moonlight").toStdString();
#endif

    m_Window = SDL_CreateWindow(windowName.c_str(),
                                x,
                                y,
                                width,
                                height,
                                defaultWindowFlags | StreamUtils::getPlatformWindowFlags());
    if (!m_Window) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "SDL_CreateWindow() failed with platform flags: %s",
                    SDL_GetError());

        m_Window = SDL_CreateWindow(windowName.c_str(),
                                    x,
                                    y,
                                    width,
                                    height,
                                    defaultWindowFlags);
        if (!m_Window) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "SDL_CreateWindow() failed: %s",
                         SDL_GetError());

            dispatchDeferredCleanup();
            return;
        }
    }

    m_InputHandler->setWindow(m_Window);

    QSvgRenderer svgIconRenderer(QString(":/res/moonlight.svg"));
    QImage svgImage(ICON_SIZE, ICON_SIZE, QImage::Format_RGBA8888);
    svgImage.fill(0);

    QPainter svgPainter(&svgImage);
    svgIconRenderer.render(&svgPainter);
    SDL_Surface* iconSurface = SDL_CreateRGBSurfaceWithFormatFrom((void*)svgImage.constBits(),
                                                                  svgImage.width(),
                                                                  svgImage.height(),
                                                                  32,
                                                                  4 * svgImage.width(),
                                                                  SDL_PIXELFORMAT_RGBA32);
#ifndef Q_OS_DARWIN
    // Other platforms seem to preserve our Qt icon when creating a new window.
    if (iconSurface != nullptr) {
        // This must be called before entering full-screen mode on Windows
        // or our icon will not persist when toggling to windowed mode
        SDL_SetWindowIcon(m_Window, iconSurface);
    }
#endif

    measureScreen();
    m_StartedExact = m_Picture.matchDisplay || m_ExactSize == QSize(m_ActiveVideoWidth, m_ActiveVideoHeight);
    if (m_IsFullScreen) {
        fitScreen();
    }

    // Update the window display mode based on our current monitor
    // for if/when we enter full-screen mode.
    updateOptimalWindowDisplayMode();

    // Enter full screen if requested
    if (m_IsFullScreen) {
        SDL_SetWindowFullscreen(m_Window, m_FullScreenFlag);
    }

    bool needsFirstEnterCapture = false;
    bool needsPostDecoderCreationCapture = false;

    // Avoid capturing the mouse initially for windowed relative mode.
    // We still capture in windowed absolute mode because it doesn't
    // constrain the motion of the cursor. This allows the user to
    // easily reposition or resize the window.
    if (m_IsFullScreen || m_Preferences->absoluteMouseMode) {
        // HACK: For Wayland, we wait until we get the first SDL_WINDOWEVENT_ENTER
        // event where it seems to work consistently on GNOME. For other platforms,
        // especially where SDL may call SDL_RecreateWindow(), we must only capture
        // after the decoder is created.
        if (strcmp(SDL_GetCurrentVideoDriver(), "wayland") == 0) {
            // Native Wayland: Capture on SDL_WINDOWEVENT_ENTER
            needsFirstEnterCapture = true;
        }
        else {
            // X11/XWayland: Capture after decoder creation
            needsPostDecoderCreationCapture = true;
        }
    }

    // Disable the screen saver if requested
    if (m_Preferences->keepAwake) {
        SDL_DisableScreenSaver();
    }

    // Hide Qt's fake mouse cursor on EGLFS systems
    if (QGuiApplication::platformName() == "eglfs") {
        QGuiApplication::setOverrideCursor(QCursor(Qt::BlankCursor));
    }

    // Set timer resolution to 1 ms on Windows for greater
    // sleep precision and more accurate callback timing.
    SDL_SetHint(SDL_HINT_TIMER_RESOLUTION, "1");

    int currentDisplayIndex = SDL_GetWindowDisplayIndex(m_Window);

    // Now that we're about to stream, any SDL_QUIT event is expected
    // unless it comes from the connection termination callback where
    // (m_UnexpectedTermination is set back to true).
    m_UnexpectedTermination = false;
    m_StreamingTime.start();

    // Start rich presence to indicate we're in game
    RichPresenceManager presence(*m_Preferences, m_App.name);

    // Toggle the stats overlay if requested by the user
    m_OverlayManager.setOverlayState(Overlay::OverlayDebug, m_Preferences->showPerformanceOverlay);

    // Switch to async logging mode when we enter the SDL loop
    StreamUtils::enterAsyncLoggingMode();

    std::unique_ptr<MacBridge> bridge;
    if (MacMedia::isSupported()) {
        RelayLink::Identity identity;
        identity.pc = m_Computer->serverCert;
        identity.mac = QSslCertificate(IdentityManager::get()->getCertificate());
        identity.macKey = QSslKey(IdentityManager::get()->getPrivateKey(), QSsl::Rsa);
        bridge = std::make_unique<MacBridge>(m_Computer->activeAddress.address(), identity, m_InputHandler,
                                             MacBridge::Options {m_Preferences->usbMouse, m_Preferences->sharedClipboard, m_Preferences->autoGameMode,
                                                                 m_Preferences->pcMusic, m_Preferences->pcNotifications, m_Preferences->pcFinished,
                                                                 m_Preferences->lockOnLeave});
    }

#ifdef Q_OS_DARWIN
    MacFunctionKeys functionKeys;
#endif
    std::unique_ptr<ClipRecorder> clips;
    if (bridge && m_Preferences->gameClips) {
        clips = std::make_unique<ClipRecorder>();
    }
    SessionMenuHost menuHost(this, bridge.get(), clips.get());
    MiniWindow mini(m_Window);
    bool miniFromFullScreen = false;
    const auto leaveMini = [&] {
        mini.leave();
        if (miniFromFullScreen) {
            toggleFullscreen();
        }
        m_InputHandler->setCaptureActive(true);
    };
    IVideoDecoder::forgetFacts();
    std::unique_ptr<NotchController> menu;
    if (NotchLayer::isSupported()) {
        menu = std::make_unique<NotchController>(m_Window, &menuHost);
        if (m_Away && !m_IsReconnection) {
            menu->announce(phrase("Away from home: lighter picture"), 4000);
        }
    }
#ifdef Q_OS_DARWIN
    std::unique_ptr<TrackpadGestures> trackpad;
    if (m_Preferences->trackpadGestures) {
        trackpad = std::make_unique<TrackpadGestures>(m_Window, TrackpadGestures::Events {
            [&] { return !m_Restarting && !mini.isActive() && m_InputHandler->isCaptureActive(); },
            [&](SwipeReader::Swipe swipe) {
                if (!TrackpadGestures::areTakenByMac()) {
                    menuHost.swiped(swipe);
                }
            },
            [&](int steps) { m_InputHandler->zoom(steps); }});
    }
#endif

    // Hijack this thread to be the SDL main thread. We have to do this
    // because we want to suspend all Qt processing until the stream is over.
    SDL_Event event;
    for (;;) {
        if (bridge && !m_Restarting) {
            bridge->tick();
        }
        if (menu) {
            if (bridge) {
                QString notice = bridge->takeNotice();
                if (!notice.isEmpty()) {
                    menu->announce(notice);
                }
                const MacBridge::Question question = bridge->question();
                menu->ask({question.text, question.mic, question.camera});
                menu->setRoomWanted(bridge->wantsRoom());
                PcMusic music;
                if (bridge->takeMusic(music)) {
                    menu->setMusic(music);
                }
                NotchCard card;
                while (bridge->takeCard(card)) {
                    menu->showCard(card);
                }
                const Uint32 flags = SDL_GetWindowFlags(m_Window);
                bridge->setInBackground(mini.isActive() || !(flags & SDL_WINDOW_INPUT_FOCUS) || (flags & SDL_WINDOW_MINIMIZED));
            }
            if (!m_Restarting) {
                watchStream(bridge.get());
            }
            // Once per connection: a click opens the right settings, unless the mouse is in the game
            if (m_PausesSeen >= 4 && !m_ToldAirDrop && m_Preferences->connectionWarnings && !mini.isActive()) {
                m_ToldAirDrop = true;
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "The Mac leaves the Wi-Fi every 524 ms, as AirDrop does");
                menu->showCard({NotchCard::Kind::AirDrop, {}, phrase("AirDrop makes the picture stutter"),
                                m_InputHandler->isAbsoluteMouseMode() ? phrase("Click to turn it off in the settings of the Mac")
                                                                      : phrase("Turn it off in the settings of the Mac"), {}, {}});
            }
            if (clips) {
                clips->setRunning(!m_InputHandler->isAbsoluteMouseMode() && !mini.isActive() && !m_Restarting && !NotchLayer::isLowPowerMode());
            }
            menu->tick();

            if (std::exchange(m_MiniRequested, false) && !m_Restarting && !mini.isActive()) {
                m_InputHandler->raiseAllKeys();
                m_InputHandler->setCaptureActive(false);
                miniFromFullScreen = SDL_GetWindowFlags(m_Window) & m_FullScreenFlag;
                if (miniFromFullScreen) {
                    toggleFullscreen();
                }
                mini.enter(double(m_ActiveVideoWidth) / m_ActiveVideoHeight);
                menu->setMini(true);
            }

            if (m_TuningRequested) {
                m_TuningRequested = false;
                if (!beginRestart(m_RequestedTuning, menu.get())) {
                    goto DispatchDeferredCleanup;
                }
            }
            if (!m_Restarting && !m_AwaitingFrame && !mini.isActive() && !followScreen(menu.get())) {
                goto DispatchDeferredCleanup;
            }
            if (m_Restarting && SDL_TICKS_PASSED(SDL_GetTicks(), m_RestartStart + RESTART_TIMEOUT_MS)) {
                m_UnexpectedTermination = true;
                goto DispatchDeferredCleanup;
            }
            if (m_AwaitingFrame && IVideoDecoder::s_FrameShown) {
                // The new settings work: keep them
                m_AwaitingFrame = false;
                m_PictureOnTrial = false;
                if (s_RefusedScreen == QSize(m_ActiveVideoWidth, m_ActiveVideoHeight)) {
                    s_RefusedScreen = QSize();
                }
                m_Preferences->setPicture(m_Picture, m_Away);
                m_Preferences->save();
                menu->releasePicture();
                menu->workDone();
            }
        }

#if SDL_VERSION_ATLEAST(2, 0, 18) && !defined(STEAM_LINK)
        // SDL 2.0.18 has a proper wait event implementation that uses platform
        // support to block on events rather than polling on Windows, macOS, X11,
        // and Wayland. It will fall back to 1 ms polling if a joystick is
        // connected, so we don't use it for STEAM_LINK to ensure we only poll
        // every 10 ms.
        //
        // NB: This behavior was introduced in SDL 2.0.16, but had a few critical
        // issues that could cause indefinite timeouts, delayed joystick detection,
        // and other problems.
        if (!SDL_WaitEventTimeout(&event, menu ? menu->waitTimeout(m_Restarting || m_AwaitingFrame ? 30 : m_ScreenFollower.isWaiting() ? 100 : 1000) : 1000)) {
            presence.runCallbacks();
            continue;
        }
#else
        // We explicitly use SDL_PollEvent() and SDL_Delay() because
        // SDL_WaitEvent() has an internal SDL_Delay(10) inside which
        // blocks this thread too long for high polling rate mice and high
        // refresh rate displays.
        if (!SDL_PollEvent(&event)) {
#ifndef STEAM_LINK
            SDL_Delay(1);
#else
            // Waking every 1 ms to process input is too much for the low performance
            // ARM core in the Steam Link, so we will wait 10 ms instead.
            SDL_Delay(10);
#endif
            presence.runCallbacks();
            continue;
        }
#endif
        if (const MiniWindow::Answer answer = mini.handleEvent(event); answer != MiniWindow::Answer::NotMine) {
            if (answer == MiniWindow::Answer::Back) {
                menu->setMini(false);
                leaveMini();
            }
            continue;
        }
        if (menu && menu->handleEvent(event)) {
            continue;
        }
        if (event.type == SDL_KEYDOWN || event.type == SDL_MOUSEBUTTONDOWN) {
            menuHost.usedOtherwise();
        }
        if (m_Restarting && isForPc(event)) {
            continue;
        }

        switch (event.type) {
        case SDL_QUIT:
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Quit event received");
            goto DispatchDeferredCleanup;

        case SDL_USEREVENT:
            switch (event.user.code) {
            case SDL_CODE_FRAME_READY:
                if (m_VideoDecoder != nullptr) {
                    m_VideoDecoder->renderFrameOnMainThread();
                }
                break;
            case SDL_CODE_FLUSH_WINDOW_EVENT_BARRIER:
                m_FlushingWindowEventsRef--;
                break;
            case SDL_CODE_STREAM_RESTARTED:
                if (event.user.data1 == nullptr) {
                    m_UnexpectedTermination = true;
                    goto DispatchDeferredCleanup;
                }
                endRestart(menu.get());
                break;
            case SDL_CODE_CONNECTION_TERMINATED:
                if (static_cast<int>(reinterpret_cast<intptr_t>(event.user.data2)) != s_ConnectionNumber) {
                    break; // the connection we have just closed ourselves
                }
                handleConnectionTerminated(static_cast<int>(reinterpret_cast<intptr_t>(event.user.data1)));
                goto DispatchDeferredCleanup;
            case SDL_CODE_GAMECONTROLLER_RUMBLE:
                m_InputHandler->rumble((uint16_t)(uintptr_t)event.user.data1,
                                       (uint16_t)((uintptr_t)event.user.data2 >> 16),
                                       (uint16_t)((uintptr_t)event.user.data2 & 0xFFFF));
                break;
            case SDL_CODE_GAMECONTROLLER_RUMBLE_TRIGGERS:
                m_InputHandler->rumbleTriggers((uint16_t)(uintptr_t)event.user.data1,
                                               (uint16_t)((uintptr_t)event.user.data2 >> 16),
                                               (uint16_t)((uintptr_t)event.user.data2 & 0xFFFF));
                break;
            case SDL_CODE_GAMECONTROLLER_SET_MOTION_EVENT_STATE:
                m_InputHandler->setMotionEventState((uint16_t)(uintptr_t)event.user.data1,
                                                    (uint8_t)((uintptr_t)event.user.data2 >> 16),
                                                    (uint16_t)((uintptr_t)event.user.data2 & 0xFFFF));
                break;
            case SDL_CODE_GAMECONTROLLER_SET_CONTROLLER_LED:
                m_InputHandler->setControllerLED((uint16_t)(uintptr_t)event.user.data1,
                                                 (uint8_t)((uintptr_t)event.user.data2 >> 16),
                                                 (uint8_t)((uintptr_t)event.user.data2 >> 8),
                                                 (uint8_t)((uintptr_t)event.user.data2));
                break;
            case SDL_CODE_GAMECONTROLLER_SET_ADAPTIVE_TRIGGERS:
                m_InputHandler->setAdaptiveTriggers((uint16_t)(uintptr_t)event.user.data1,
                                                    (DualSenseOutputReport *)event.user.data2);
                break;
            case SDL_CODE_MAC_BRIDGE:
                // bridge->tick() handles it on the next round
                if (menu) {
                    menu->refresh();
                }
                break;
            case SDL_CODE_MOUSE_EMULATION_TICK:
                m_InputHandler->handleMouseEmulationTick((int)(uintptr_t)event.user.data1);
                break;
            default:
                SDL_assert(false);
            }
            break;

        case SDL_WINDOWEVENT:
            // Early handling of some events
            switch (event.window.event) {
            case SDL_WINDOWEVENT_FOCUS_LOST:
                if (m_Preferences->muteOnFocusLoss) {
                    m_AudioMuted = true;
                }
                m_InputHandler->notifyFocusLost();
                break;
            case SDL_WINDOWEVENT_FOCUS_GAINED:
                if (m_Preferences->muteOnFocusLoss) {
                    m_AudioMuted = false;
                }
                m_InputHandler->notifyFocusGained();
                break;
            case SDL_WINDOWEVENT_LEAVE:
                if (!m_Restarting) {
                    m_InputHandler->notifyMouseLeave();
                }
                break;
            }

            presence.runCallbacks();

            // Capture the mouse on SDL_WINDOWEVENT_ENTER if needed
            if (needsFirstEnterCapture && event.window.event == SDL_WINDOWEVENT_ENTER) {
                m_InputHandler->setCaptureActive(true);
                needsFirstEnterCapture = false;
            }

            if (m_Restarting) {
                break; // the video engine is created once the picture is back
            }

            // We want to recreate the decoder for resizes (full-screen toggles) and the initial shown event.
            // We use SDL_WINDOWEVENT_SIZE_CHANGED rather than SDL_WINDOWEVENT_RESIZED because the latter doesn't
            // seem to fire when switching from windowed to full-screen on X11.
            if (event.window.event != SDL_WINDOWEVENT_SIZE_CHANGED &&
                (event.window.event != SDL_WINDOWEVENT_SHOWN || m_VideoDecoder != nullptr)) {
                // Check that the window display hasn't changed. If it has, we want
                // to recreate the decoder to allow it to adapt to the new display.
                // This will allow Pacer to pull the new display refresh rate.
#if SDL_VERSION_ATLEAST(2, 0, 18)
                // On SDL 2.0.18+, there's an event for this specific situation
                if (event.window.event != SDL_WINDOWEVENT_DISPLAY_CHANGED) {
                    break;
                }
#else
                // Prior to SDL 2.0.18, we must check the display index for each window event
                if (SDL_GetWindowDisplayIndex(m_Window) == currentDisplayIndex) {
                    break;
                }
#endif
            }
#ifdef Q_OS_WIN32
            // We can get a resize event after being minimized. Recreating the renderer at that time can cause
            // us to start drawing on the screen even while our window is minimized. Minimizing on Windows also
            // moves the window to -32000, -32000 which can cause a false window display index change. Avoid
            // that whole mess by never recreating the decoder if we're minimized.
            if (SDL_GetWindowFlags(m_Window) & SDL_WINDOW_MINIMIZED) {
                break;
            }
#endif

            if (m_FlushingWindowEventsRef > 0) {
                // Ignore window events for renderer reset if flushing
                SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                            "Dropping window event during flush: %d (%d %d)",
                            event.window.event,
                            event.window.data1,
                            event.window.data2);
                break;
            }

            // Allow the renderer to handle the state change without being recreated
            if (m_VideoDecoder) {
                bool forceRecreation = false;

                WINDOW_STATE_CHANGE_INFO windowChangeInfo = {};
                windowChangeInfo.window = m_Window;

                if (event.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    windowChangeInfo.stateChangeFlags |= WINDOW_STATE_CHANGE_SIZE;

                    windowChangeInfo.width = event.window.data1;
                    windowChangeInfo.height = event.window.data2;
                }

                int newDisplayIndex = SDL_GetWindowDisplayIndex(m_Window);
                if (newDisplayIndex != currentDisplayIndex) {
                    windowChangeInfo.stateChangeFlags |= WINDOW_STATE_CHANGE_DISPLAY;

                    windowChangeInfo.displayIndex = newDisplayIndex;

                    // If the refresh rates have changed, we will need to go through the full
                    // decoder recreation path to ensure Pacer is switched to the new display
                    // and that we apply any V-Sync disablement rules that may be needed for
                    // this display.
                    SDL_DisplayMode oldMode, newMode;
                    if (SDL_GetCurrentDisplayMode(currentDisplayIndex, &oldMode) < 0 ||
                            SDL_GetCurrentDisplayMode(newDisplayIndex, &newMode) < 0 ||
                            oldMode.refresh_rate != newMode.refresh_rate) {
                        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                                    "Forcing renderer recreation due to refresh rate change between displays");
                        forceRecreation = true;
                    }
                }

                if (!forceRecreation && m_VideoDecoder->notifyWindowChanged(&windowChangeInfo)) {
                    // Update the window display mode based on our current monitor
                    // NB: Avoid a useless modeset by only doing this if it changed.
                    if (newDisplayIndex != currentDisplayIndex) {
                        currentDisplayIndex = newDisplayIndex;
                        updateOptimalWindowDisplayMode();
                    }

                    break;
                }
            }

            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Recreating renderer for window event: %d (%d %d)",
                        event.window.event,
                        event.window.data1,
                        event.window.data2);

            // Fall through
        case SDL_RENDER_DEVICE_RESET:

            if (event.type != SDL_WINDOWEVENT) {
                SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                            "Recreating renderer by internal request: %d",
                            event.type);
            }

            SDL_LockMutex(m_DecoderLock);

            // Destroy the old decoder
            delete m_VideoDecoder;

            // Insert a barrier to discard any additional window events
            // that could cause the renderer to be and recreated again.
            // We don't use SDL_FlushEvent() here because it could cause
            // important events to be lost.
            flushWindowEvents();

            // Update the window display mode based on our current monitor
            // NB: Avoid a useless modeset by only doing this if it changed.
            if (currentDisplayIndex != SDL_GetWindowDisplayIndex(m_Window)) {
                currentDisplayIndex = SDL_GetWindowDisplayIndex(m_Window);
                updateOptimalWindowDisplayMode();
            }

            // Now that the old decoder is dead, flush any events it may
            // have queued to reset itself (if this reset was the result
            // of device loss or an internal error).
            SDL_PumpEvents();
            SDL_FlushEvent(SDL_RENDER_DEVICE_RESET);

            {
                // If the stream exceeds the display refresh rate (plus some slack),
                // forcefully disable V-sync to allow the stream to render faster
                // than the display.
                int displayHz = StreamUtils::getDisplayRefreshRate(m_Window);
                bool enableVsync = m_Preferences->enableVsync;
                if (displayHz + 5 < m_StreamConfig.fps) {
                    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                                "Disabling V-sync because refresh rate limit exceeded");
                    enableVsync = false;
                }

                // Choose a new decoder (hopefully the same one, but possibly
                // not if a GPU was removed or something).
                if (!chooseDecoder(m_Preferences->videoDecoderSelection,
                                   m_Preferences->rendererSelection,
                                   m_Window, m_ActiveVideoFormat, m_ActiveVideoWidth,
                                   m_ActiveVideoHeight, m_ActiveVideoFrameRate,
                                   enableVsync,
                                   enableVsync && m_Preferences->framePacing,
                                   false,
                                   s_ActiveSession->m_VideoDecoder)) {
                    SDL_UnlockMutex(m_DecoderLock);
                    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                                 "Failed to recreate decoder after reset");
                    emit displayLaunchError(tr("Unable to initialize video decoder. Please check your streaming settings and try again."));
                    goto DispatchDeferredCleanup;
                }

                // As of SDL 2.0.12, SDL_RecreateWindow() doesn't carry over mouse capture
                // or mouse hiding state to the new window. By capturing after the decoder
                // is set up, this ensures the window re-creation is already done.
                if (needsPostDecoderCreationCapture) {
                    m_InputHandler->setCaptureActive(true);
                    needsPostDecoderCreationCapture = false;
                }
            }

            if (menu) {
                menu->holdPicture(); // over the new view, until it draws
            }

            // Request an IDR frame to complete the reset
            LiRequestIdrFrame();

            // Set HDR mode. We may miss the callback if we're in the middle
            // of recreating our decoder at the time the HDR transition happens.
            m_VideoDecoder->setHdrMode(LiGetCurrentHostDisplayHdrMode());

            // After a window resize, we need to reset the pointer lock region
            m_InputHandler->updatePointerRegionLock();

            SDL_UnlockMutex(m_DecoderLock);
            break;

        case SDL_KEYUP:
        case SDL_KEYDOWN:
            presence.runCallbacks();
            m_InputHandler->handleKeyEvent(&event.key);
            break;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
            presence.runCallbacks();
            m_InputHandler->handleMouseButtonEvent(&event.button);
            break;
        case SDL_MOUSEMOTION:
            m_InputHandler->handleMouseMotionEvent(&event.motion);
            break;
        case SDL_MOUSEWHEEL:
            m_InputHandler->handleMouseWheelEvent(&event.wheel);
            break;
        case SDL_CONTROLLERAXISMOTION:
            m_InputHandler->handleControllerAxisEvent(&event.caxis);
            break;
        case SDL_CONTROLLERBUTTONDOWN:
        case SDL_CONTROLLERBUTTONUP:
            presence.runCallbacks();
            m_InputHandler->handleControllerButtonEvent(&event.cbutton);
            break;
#if SDL_VERSION_ATLEAST(2, 0, 14)
        case SDL_CONTROLLERSENSORUPDATE:
            m_InputHandler->handleControllerSensorEvent(&event.csensor);
            break;
        case SDL_CONTROLLERTOUCHPADDOWN:
        case SDL_CONTROLLERTOUCHPADUP:
        case SDL_CONTROLLERTOUCHPADMOTION:
            m_InputHandler->handleControllerTouchpadEvent(&event.ctouchpad);
            break;
#endif
#if SDL_VERSION_ATLEAST(2, 24, 0)
        case SDL_JOYBATTERYUPDATED:
            m_InputHandler->handleJoystickBatteryEvent(&event.jbattery);
            break;
#endif
        case SDL_CONTROLLERDEVICEADDED:
        case SDL_CONTROLLERDEVICEREMOVED:
            m_InputHandler->handleControllerDeviceEvent(&event.cdevice);
            break;
        case SDL_JOYDEVICEADDED:
            m_InputHandler->handleJoystickArrivalEvent(&event.jdevice);
            break;
        case SDL_FINGERDOWN:
        case SDL_FINGERMOTION:
        case SDL_FINGERUP:
            m_InputHandler->handleTouchFingerEvent(&event.tfinger);
            break;
        case SDL_DROPFILE:
            if (bridge) {
                bridge->sendFile(QString::fromUtf8(event.drop.file));
            }
            SDL_free(event.drop.file);
            break;
        case SDL_DISPLAYEVENT:
            switch (event.display.event) {
            case SDL_DISPLAYEVENT_CONNECTED:
            case SDL_DISPLAYEVENT_DISCONNECTED:
                m_InputHandler->updatePointerRegionLock();
                break;
            }
            break;
        }
    }

DispatchDeferredCleanup:
    forgetTuning();
#ifdef Q_OS_DARWIN
    trackpad.reset();
#endif
    menu.reset();
    clips.reset(); // its last film tells the bridge
    if (bridge && !m_ConnectionLost && !m_UnexpectedTermination) {
        bridge->sayGoodbye();
    }
    bridge.reset();
    m_PixelPerfect.reset();
    bringMainWindowHere();

    // Switch back to synchronous logging mode
    StreamUtils::exitAsyncLoggingMode();

    // Uncapture the mouse and hide the window immediately,
    // so we can return to the Qt GUI ASAP.
    m_InputHandler->setCaptureActive(false);
    SDL_EnableScreenSaver();
    SDL_SetHint(SDL_HINT_TIMER_RESOLUTION, "0");
    if (QGuiApplication::platformName() == "eglfs") {
        QGuiApplication::restoreOverrideCursor();
    }

    // Raise any keys and emulated mouse buttons that are still down
    m_InputHandler->raiseAllKeys();
    m_InputHandler->releaseAllEmulatedMouseButtons();

    // Propagate state changes from the SDL window back to the Qt window
    //
    // NB: We're making a conscious decision not to propagate the maximized
    // or normal state of the window here. The thinking is that users may
    // routinely maximize the streaming window simply to view the stream
    // in a larger window, but they don't necessarily want the UI in such
    // a large window.
    if (!m_IsFullScreen && m_QtWindow != nullptr && m_Window != nullptr) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 10, 0)
        if (SDL_GetWindowFlags(m_Window) & SDL_WINDOW_MINIMIZED) {
            m_QtWindow->setWindowStates(m_QtWindow->windowStates() | Qt::WindowMinimized);
        }
        else if (m_QtWindow->windowStates() & Qt::WindowMinimized) {
            m_QtWindow->setWindowStates(m_QtWindow->windowStates() & ~Qt::WindowMinimized);
        }
#else
        if (SDL_GetWindowFlags(m_Window) & SDL_WINDOW_MINIMIZED) {
            m_QtWindow->setWindowState(Qt::WindowMinimized);
        }
        else if (m_QtWindow->windowState() & Qt::WindowMinimized) {
            m_QtWindow->setWindowState(Qt::WindowNoState);
        }
#endif
    }

    if (iconSurface != nullptr) {
        SDL_FreeSurface(iconSurface);
    }

    // A reconnection resumes the display as it was, even if changed along the way
    if (m_FullScreenFlag != 0) {
        m_IsFullScreen = mini.isActive() ? miniFromFullScreen : (SDL_GetWindowFlags(m_Window) & m_FullScreenFlag) != 0;
    }

    dispatchDeferredCleanup();
}
