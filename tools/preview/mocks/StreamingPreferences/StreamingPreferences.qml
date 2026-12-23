pragma Singleton
import QtQuick
// Generated from app/settings/streamingpreferences.h
QtObject {
    enum AudioConfig { AC_STEREO = 0, AC_51_SURROUND = 1, AC_71_SURROUND = 2 }
    enum VideoCodecConfig { VCC_AUTO = 0, VCC_FORCE_H264 = 1, VCC_FORCE_HEVC = 2, VCC_FORCE_HEVC_HDR_DEPRECATED = 3, VCC_FORCE_AV1 = 4 }
    enum VideoDecoderSelection { VDS_AUTO = 0, VDS_FORCE_HARDWARE = 1, VDS_FORCE_SOFTWARE = 2 }
    enum RendererSelection { RS_PROBE_ONLY = -1, RS_AUTO = 0, RS_VULKAN = 1, RS_METAL = 2, RS_AVSBDL = 3 }
    enum WindowMode { WM_FULLSCREEN = 0, WM_FULLSCREEN_DESKTOP = 1, WM_WINDOWED = 2 }
    enum UIDisplayMode { UI_WINDOWED = 0, UI_MAXIMIZED = 1, UI_FULLSCREEN = 2 }
    enum Language { LANG_AUTO = 0, LANG_EN = 1, LANG_FR = 2, LANG_ZH_CN = 3, LANG_DE = 4, LANG_NB_NO = 5, LANG_RU = 6, LANG_ES = 7, LANG_JA = 8, LANG_VI = 9, LANG_TH = 10, LANG_KO = 11, LANG_HU = 12, LANG_NL = 13, LANG_SV = 14, LANG_TR = 15, LANG_UK = 16, LANG_ZH_TW = 17, LANG_PT = 18, LANG_PT_BR = 19, LANG_EL = 20, LANG_IT = 21, LANG_HI = 22, LANG_PL = 23, LANG_CS = 24, LANG_HE = 25, LANG_CKB = 26, LANG_LT = 27, LANG_ET = 28, LANG_BG = 29, LANG_EO = 30, LANG_TA = 31 }
    enum CaptureSysKeysMode { CSK_OFF = 0, CSK_FULLSCREEN = 1, CSK_ALWAYS = 2 }
    enum RemoteWake { RW_NONE = 0, RW_FREEBOX = 1, RW_LINK = 2 }
    property int width: 2560
    property int height: 1600
    property int fps: 60
    property bool matchDisplay: true
    property int bitrateKbps: 60000
    property bool unlockBitrate: false
    property bool autoAdjustBitrate: false
    property bool enableVsync: true
    property bool gameOptimizations: true
    property bool playAudioOnHost: false
    property bool multiController: true
    property bool enableMdns: true
    property bool quitAppAfter: true
    property bool absoluteMouseMode: true
    property bool absoluteTouchMode: true
    property bool framePacing: false
    property bool connectionWarnings: true
    property bool configurationWarnings: true
    property bool richPresence: true
    property bool gamepadMouse: true
    property bool detectNetworkBlocking: true
    property bool showPerformanceOverlay: false
    property int audioConfig: 0
    property int videoCodecConfig: 0
    property bool enableHdr: false
    property bool enableYUV444: true
    property int videoDecoderSelection: 0
    property int rendererSelection: 0
    property int windowMode: 1
    property int recommendedFullScreenMode: 0
    property int uiDisplayMode: 0
    property bool swapMouseButtons: false
    property bool muteOnFocusLoss: false
    property bool backgroundGamepad: false
    property bool reverseScrollDirection: false
    property bool swapFaceButtons: false
    property bool keepAwake: true
    property int captureSysKeysMode: 0
    property int language: 0
    property int remoteWake: 0
    property string wakeLink: ""
    property bool sharedClipboard: true
    property bool autoGameMode: true
    property bool macShortcuts: true
    property bool usbMouse: false
    property bool pcMusic: true
    property bool pcNotifications: true
    property bool pcFinished: true
    property bool lockOnLeave: false
    property bool checkUpdates: true
    property bool gameClips: true
    property bool trackpadGestures: true
    property bool lighterAway: true
    property bool touchId: false
    property bool menuBarIcon: false
    function save() {}
    function retranslate() {}
}
