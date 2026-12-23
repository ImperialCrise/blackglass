#pragma once

#include "diagnosis.h"
#include "pcnews.h"
#include "sounddevices.h"

#include <QImage>
#include <QElapsedTimer>
#include <QPainterPath>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

class QPainter;

// The menu that comes out of the notch while connected: drawing, animation and clickable areas.
// Knows neither SDL nor macOS, so it can be tested anywhere.
// Coordinates are in points, in a CANVAS_WIDTH x CANVAS_HEIGHT frame stuck at the top middle of the screen.
class NotchMenu
{
public:
    static constexpr int CANVAS_WIDTH = 720;
    static constexpr int CANVAS_HEIGHT = 450;
    static constexpr int MIN_BITRATE = 5, MAX_BITRATE = 150, BITRATE_STEP = 5; // in Mbps

    enum class Action {
        None,
        MouseDesktop,
        MouseGame,
        ToggleKeyboard,
        ToggleStats,
        ToggleMic,
        ToggleCamera,
        ToggleScreenshots,
        SendFile,
        StartMenu,
        ShowDesktop,
        TaskView,
        TaskManager,
        Snip,
        SaveClip, // takes the place of Snip in game
        PasteText,
        MiniWindow,
        PreviousTrack,
        PlayPause,
        NextTrack,
        ToggleFullScreen,
        ToggleIsland,
        Quit,
        More, // shows or hides the rest of the menu
        // The settings page
        OpenSettings,
        ClosePage,
        Bitrate,
        Fps30,
        Fps60,
        Fps120,
        SizeExact,
        Size1440,
        Size1080,
        ToggleSharpText,
        ToggleSound,
        ToggleScroll,
        UndoSettings,
        ApplySettings,
        // The page that tells how the PC is doing
        OpenHealth,
        FixIt,
        // The page that chooses the mic, the output and the camera
        OpenSound,
        PickInput,
        PickOutput,
        OpenCameras,
        PickCamera,
        // Answers to a question
        NotNow,
        Allow
    };

    enum class Key { Left, Right, Up, Down, Activate };

    // What the PC encodes: changing it takes a short restart of the picture
    struct Tuning {
        int bitrate = 60; // in Mbps
        int fps = 60;
        int size = 0; // 0: one PC pixel for each Mac pixel; otherwise the height; -1: another size
        bool sharpText = false;
        bool operator==(const Tuning& other) const
        {
            return bitrate == other.bitrate && fps == other.fps && size == other.size && sharpText == other.sharpText;
        }
        bool operator!=(const Tuning& other) const { return !(*this == other); }
    };

    struct Status {
        QString title;
        QString detail;
        bool desktopMouse = true;
        bool windowsKeyboard = false;
        bool stats = false;
        bool fullScreen = true;
        // Lent by the Mac, when the PC relay answers
        bool relay = false;
        bool mic = false;
        bool camera = false;
        bool screenshots = false;
        bool micLive = false;
        bool cameraLive = false;
        // Shown on each side of the notch
        bool island = true;
        int fps = -1; // -1 if unknown
        int targetFps = 60;
        int lost = 0; // lost frames, in %
        bool usbMouse = false; // game mode goes through a USB mouse
        Tuning tuning {};
        bool canSharpText = false;
        bool autoBitrate = false; // follows the size and frame rate
        bool sound = true;
        bool reverseScroll = false;
        bool canClip = false; // the last seconds of the game are kept
        double hostMs = -1, decodeMs = -1; // time spent on each frame, on the PC then here
        PcHealth health {};
        Verdict verdict {};
        SoundList inputs {}, outputs {}, cameras {}; // those of the Mac
    };

    NotchMenu();

    void setStatus(const Status& status);
    void addLatency(int milliseconds);
    // The screen's real notch when the picture goes under it, inset 0 otherwise.
    // The closed menu then stays visible: an island extending the notch on both sides.
    void setNotch(double width, double inset);
    double topInset() const { return m_TopInset; }
    // In a window there is no notch to push: a small white bar stays at the top of the picture instead
    void setHandle(bool handle);
    bool hasHandle() const { return m_HasHandle && m_TopInset <= 0; }
    // The bar wakes up when the cursor comes close
    void setNear(bool near);
    // The two sides of the notch fold away, to reach what is behind them
    void setTucked(bool tucked);
    bool isTucked() const { return m_Tucked; }
    double islandWidth() const;
    bool isExpanded() const { return m_Expanded; }
    void toggleMore();

    // The settings page slides in over the menu. Its picture settings are only a draft until they are applied.
    void openSettings();
    void openHealth();
    void openSound();
    void closePage();
    bool isInPage() const { return isOpen() && m_Page != Page::Menu; }
    bool isInHealth() const { return isOpen() && m_Page == Page::Health; }
    bool isInSound() const { return isOpen() && m_Page == Page::Sound; }
    // After PickInput, PickOutput or PickCamera; empty: the one of macOS
    QString pickedDevice() const;
    // On the sound page, for long lists
    void wheel(const QPointF& point, double lines);
    // Opens the settings with a lighter picture ready to be applied
    void proposeFix(Verdict::Fix fix);
    // Does what a button of the page asks for, if the menu can do it alone
    bool tune(Action action);
    const Tuning& draft() const { return m_Draft; }
    bool hasDraft() const { return m_Page == Page::Settings && m_Draft != m_Status.tuning; }
    // The bitrate that suits a picture, in Mbps
    void setAdvice(const std::function<int(const Tuning&)>& advice) { m_Advice = advice; }

    // The battery of the Mac, which full screen hides. A level below 0 when there is none.
    void setBattery(int level, bool plugged);

    // What plays on the PC; empty when nothing does
    void setMusic(const PcMusic& music);
    const PcMusic& music() const { return m_Music; }
    // The little bars that dance with the music, in points from the canvas corner. Empty when they must not be seen.
    struct Bars {
        QVector<QRectF> bars; // at their tallest
        QColor color;
    };
    Bars bars() const;
    // Someone else animates them: they are not drawn here
    void setBarsElsewhere(bool elsewhere) { m_BarsElsewhere = elsewhere; }

    // News under the notch; close() puts it away
    void showCard(const NotchCard& card);
    bool isShowingCard() const { return m_State == State::Card; }
    const NotchCard& card() const { return m_Card; }

    const Verdict& verdict() const { return m_Status.verdict; }
    bool canSaveClip() const { return clips(); }

    void setReducedMotion(bool reduced) { m_ReducedMotion = reduced; }

    // The notch stretches a bit to announce the opening; progress goes from 0 to 1
    void peek(double progress);
    void open();
    void close();
    void hideNow();
    // Small message under the notch; close() puts it away
    void announce(const QString& text);
    // Says what the new mouse mode changes; close() puts it away
    void announceMode();
    bool isShowingMode() const { return m_State == State::Mode; }
    // While the picture restarts: a ring turns, then becomes a check mark. close() puts it away.
    void showWork(const QString& title, const QString& detail);
    void finishWork(const QString& title, const QString& detail);
    bool isWorking() const { return m_State == State::Work; }
    bool isWorkDone() const { return isWorking() && m_WorkDone; }
    // A PC application wants the mic or the camera: two buttons under the notch
    struct Question {
        QString text;
        bool mic = false;
        bool camera = false;
        bool operator==(const Question& other) const { return text == other.text && mic == other.mic && camera == other.camera; }
    };
    void ask(const Question& question);
    bool isAsking() const { return m_State == State::Question; }

    bool isOpen() const { return m_State == State::Open; }
    bool isPeeking() const { return m_State == State::Peek; }
    bool isAnnouncing() const { return m_State == State::Notice; }
    bool isIsland() const { return m_State == State::Island; }
    bool isHandle() const { return m_State == State::Handle; }
    bool isVisible() const;
    bool isAnimating() const;
    bool needsPaint() const { return m_Dirty || isAnimating(); }

    bool contains(const QPointF& point) const;
    // The island, or the notch alone when it is put away
    bool isOnNotch(const QPointF& point) const;
    bool isOnHandle(const QPointF& point) const;
    bool isOverItem() const { return m_Hovered >= 0 || m_AnswerHovered != Action::None; }
    void pointerMoved(const QPointF& point);
    void pointerPressed(const QPointF& point);
    Action pointerReleased(const QPointF& point);
    Action keyPressed(Key key);

    void advance(double seconds);
    // The smallest frame containing everything drawn
    QRectF visibleArea() const;
    // The latency line, to run glows along it. Empty if the PC no longer answers or if the menu is moving.
    struct Track {
        QPolygonF line; // in points, from the canvas corner
        QColor color;
    };
    Track track() const;
    QImage render(double scale, const QRectF& area = QRectF(0, 0, CANVAS_WIDTH, CANVAS_HEIGHT));

    // For tests
    QPointF centerOf(Action action, int slot = 0) const;

private:
    enum class State { Hidden, Island, Handle, Peek, Notice, Mode, Work, Question, Card, Open };
    enum class Kind { Segment, Toggle, Tile, Plain, Danger, More, Live, Link, Back, Slider, Apply, Player, Zone, Round, Device, Dropdown };
    enum class Page { Menu, Settings, Health, Sound };

    struct Spring {
        double value = 0;
        double target = 0;
        double velocity = 0;
        void step(double seconds, double stiffness, double damping);
        bool resting() const;
        void settle();
    };

    struct Item {
        Action action;
        Kind kind;
        int row;
        QRectF rect;
        QString label;
        double glow;
        QString hint; // what the button does, shown while pointing at it
        int slot = -1; // in a list of devices, 0 for the one of macOS
    };

    void rest();
    bool isResting() const { return m_State == State::Hidden || m_State == State::Island || m_State == State::Handle; }
    void paintHandle(QPainter& painter) const;
    void paintQuestion(QPainter& painter) const;
    void paintMode(QPainter& painter) const;
    void paintWork(QPainter& painter) const;
    double workWidth() const;
    void paintSlider(QPainter& painter, const Item& item) const;
    void paintPageHeader(QPainter& painter) const;
    QString footText() const;
    double sheetHeight() const;
    void refreshLink();
    bool clips() const { return m_Status.canClip && !m_Status.desktopMouse; }
    static Page pageOf(int row) { return row >= SOUND_ROW ? Page::Sound : row >= HEALTH_ROW ? Page::Health : row >= SETTINGS_ROW ? Page::Settings : Page::Menu; }
    void openPage(Page page);
    // Where a button is right now: the music makes room for itself
    QRectF place(const Item& item) const;
    double musicRoom() const;
    double musicPosition() const;
    bool showsMusicOnIsland() const { return !m_Music.isEmpty() && m_Music.playing && !(m_State == State::Card && m_Card.kind == NotchCard::Kind::Music); }
    void paintMusic(QPainter& painter) const;
    void paintPlayer(QPainter& painter, Action action, const QPointF& center, const QColor& color) const;
    void paintBars(QPainter& painter) const;
    QVector<QRectF> barsAt(double left, double middle, double height) const;
    void paintCard(QPainter& painter) const;
    double cardHeight() const;
    QStringList cardDetail() const;
    void paintGauges(QPainter& painter) const;
    void paintPath(QPainter& painter) const;
    void paintVerdict(QPainter& painter) const;
    double gaugeTarget(int index) const;
    QString fixText() const;
    void setBitrateAt(double x);
    // The lists of the sound page. The cameras are in a list that drops down.
    enum List { MICS, SPEAKERS, CAMERAS, LISTS };
    struct Picker {
        SoundList list; // the one the buttons were made for
        double thumb = 0; // which line is lit, on its way to the next one
        double scroll = 0, goal = 0; // in lines
    };
    static List listOf(Action action) { return action == Action::PickInput ? MICS : action == Action::PickOutput ? SPEAKERS : CAMERAS; }
    static Action actionOf(int list) { return list == MICS ? Action::PickInput : list == SPEAKERS ? Action::PickOutput : Action::PickCamera; }
    void refreshSounds();
    void dropCameras(bool open);
    Action pick(int index);
    bool isPicked(const Item& item) const;
    bool isInList(const Item& item) const;
    void revealFocused();
    double scrollOf(const Item& item) const;
    bool isSoundMoving() const;
    void advanceSound(double seconds);
    bool canChooseSound() const { return std::any_of(m_Pickers, m_Pickers + LISTS, [](const Picker& picker) { return !picker.list.devices.isEmpty(); }); }
    void paintSoundCards(QPainter& painter) const;
    void paintListEdges(QPainter& painter, int list) const;
    void paintDropdown(QPainter& painter, const Item& item) const;
    void paintCameras(QPainter& painter) const;
    void paintSoundButton(QPainter& painter, const Item& item) const;
    void paintDeviceLine(QPainter& painter, const Item& item, const QRectF& rect) const;
    void change(const Tuning& draft);
    void paintNetwork(QPainter& painter) const;
    // In a window, the menu bar of the Mac already tells
    bool showsBattery() const { return m_Battery >= 0 && m_Status.fullScreen; }
    void paintBattery(QPainter& painter) const;
    double pageProgress(int row) const;
    int advised() const { return m_Advice ? m_Advice(m_Draft) : 0; }
    void paintModeIcon(QPainter& painter, bool desktop, const QPointF& center, const QColor& color) const;
    QString modeTitle() const;
    QString modeDetail() const;
    QString hintAt(int index) const;
    void paintDevice(QPainter& painter, bool camera, const QPointF& center, const QColor& color) const;
    QRectF answerRect(Action action) const;
    double questionTextWidth() const;
    bool hasIsland() const { return m_Status.island && m_TopInset > 0; }
    int itemAt(const QPointF& point) const;
    bool isChecked(const Item& item) const;
    bool isEnabled(const Item& item) const;
    bool isShown(const Item& item) const;
    bool isLive(const Item& item) const;
    QPainterPath outline(double width, double height) const;
    double rowProgress(int row) const;

    void paintShadow(QPainter& painter, double strength) const;
    void paintHeader(QPainter& painter) const;
    void paintIsland(QPainter& painter) const;
    // A small latency graph: where it is and how many measurements it shows
    struct Pulse {
        QRectF graph;
        int samples;
    };
    Pulse islandPulse() const;
    Pulse headerPulse() const;
    QPainterPath pulseLine(const Pulse& pulse) const;
    void paintPulse(QPainter& painter, const Pulse& pulse, double thickness, const QColor& tone) const;
    int latestLatency() const;
    void paintItem(QPainter& painter, int index) const;
    void paintIcon(QPainter& painter, Action action, const QPointF& center, const QColor& color) const;

    static constexpr int SETTINGS_ROW = 10, HEALTH_ROW = 20, SOUND_ROW = 30, CAMERA_ROW = 40;
    static constexpr int GAUGES = 4;

    State m_State = State::Hidden;
    Spring m_Width;
    Spring m_Height;
    double m_Content = 0;
    bool m_Expanded = false;
    double m_MoreContent = 0;
    Page m_Page = Page::Menu;
    Page m_Side = Page::Settings; // the page seen, or the last one
    double m_Turn = 0; // 0: the menu, 1: the page
    Tuning m_Draft;
    double m_DraftContent = 0;
    double m_DraftLevel = 0; // where the slider is drawn, which glides to its value
    double m_SlideLevel = 0;
    bool m_Sliding = false;
    bool m_BitrateByHand = false;
    double m_FpsThumb = -1, m_SizeThumb = -1; // which choice is lit, on its way to the next one
    std::function<int(const Tuning&)> m_Advice;
    bool m_Tucked = false;
    double m_NoticeContent = 0;
    Question m_Question;
    double m_QuestionContent = 0;
    double m_QuestionTime = 0;
    Action m_AnswerHovered = Action::None;
    Action m_AnswerPressed = Action::None;
    double m_AllowGlow = 0;
    double m_NotNowGlow = 0;
    double m_IslandContent = 0;
    double m_ModeContent = 0;
    double m_ModeTime = 0;
    QString m_WorkTitle, m_WorkDetail;
    double m_WorkContent = 0;
    double m_WorkTime = 0;
    double m_WorkCheck = 0;
    bool m_WorkDone = false;
    PcMusic m_Music;
    QColor m_MusicTone;
    QElapsedTimer m_MusicSince;
    double m_MusicRoom = 0; // 1 once the menu made room for it
    bool m_BarsElsewhere = false;
    NotchCard m_Card;
    double m_CardContent = 0;
    double m_CardTime = 0;
    double m_Gauges[GAUGES] = {};
    Picker m_Pickers[LISTS];
    double m_WheelLeft = 0;
    bool m_Dropped = false; // the list of cameras is open
    double m_Drop = 0;
    List m_PickedList = MICS;
    int m_PickedSlot = 0;
    int m_Battery = -1; // in %
    bool m_Plugged = false;
    double m_BatteryLevel = 0; // where it is drawn: it fills up as the menu opens
    QString m_Hint;
    double m_HintContent = 0;
    bool m_HasHandle = false;
    bool m_IsNear = false;
    double m_Near = 0;
    bool m_Closing = false;
    QString m_Notice;
    double m_PeekProgress = 0;
    double m_TopInset = 0;
    double m_NotchWidth = 184;
    bool m_Dirty = false;
    bool m_ReducedMotion = false;

    Status m_Status;
    QVector<int> m_Latency;
    QVector<Item> m_Items;
    int m_Hovered = -1;
    int m_Pressed = -1;
    int m_Focused = -1;
};
