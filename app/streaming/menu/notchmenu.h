#pragma once

#include <QImage>
#include <QPainterPath>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

class QPainter;

// The menu that comes out of the notch while connected: drawing, animation and clickable areas.
// Knows neither SDL nor macOS, so it can be tested anywhere.
// Coordinates are in points, in a CANVAS_WIDTH x CANVAS_HEIGHT frame stuck at the top middle of the screen.
class NotchMenu
{
public:
    static constexpr int CANVAS_WIDTH = 720;
    static constexpr int CANVAS_HEIGHT = 450;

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
        PasteText,
        ToggleFullScreen,
        ToggleIsland,
        Quit,
        More, // shows or hides the rest of the menu
        // Answers to a question
        NotNow,
        Allow
    };

    enum class Key { Left, Right, Up, Down, Activate };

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
    QPointF centerOf(Action action) const;

private:
    enum class State { Hidden, Island, Handle, Peek, Notice, Mode, Question, Open };
    enum class Kind { Segment, Toggle, Tile, Plain, Danger, More, Live };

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
    };

    void rest();
    bool isResting() const { return m_State == State::Hidden || m_State == State::Island || m_State == State::Handle; }
    void paintHandle(QPainter& painter) const;
    void paintQuestion(QPainter& painter) const;
    void paintMode(QPainter& painter) const;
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

    State m_State = State::Hidden;
    Spring m_Width;
    Spring m_Height;
    double m_Content = 0;
    bool m_Expanded = false;
    double m_MoreContent = 0;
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
