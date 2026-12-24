#include "macbridge.h"
#include "macsound.h"
#include "settings/phrases.h"

#include "SDL_compat.h"
#include "streaming/input/input.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSettings>
#include <QStandardPaths>

#include <utility>

static const char MIC_SETTING[] = "relay/micro";
static const char CAMERA_SETTING[] = "relay/camera";
static const char SCREENSHOT_SETTING[] = "relay/captures";

// An application often opens the mic for an instant, just to test it
static const int NEED_DELAY_MS = 600;
static const int QUESTION_MS = 20000;
// Between two calls, the question can be asked again
static const int NEED_FORGET_MS = 60000;

// Mic and camera stay off until they are requested
static bool setting(const char* name, bool initial)
{
    return QSettings().value(name, initial).toBool();
}

static void wakeMainLoop()
{
    SDL_Event event = {};
    event.type = SDL_USEREVENT;
    event.user.code = SDL_CODE_MAC_BRIDGE;
    SDL_PushEvent(&event);
}

MacBridge::MacBridge(const QString& host, const RelayLink::Identity& identity, SdlInputHandler* input, const Options& options)
    : m_Input(input),
      m_MicAllowed(setting(MIC_SETTING, false)),
      m_CameraAllowed(setting(CAMERA_SETTING, false)),
      m_Options(options)
{
    m_ClipWorker.setMaxThreadCount(1); // in copy order
    MacMedia::Events media;
    media.video = [this](const QByteArray& image, bool keyframe) { m_Link->sendVideo(image, keyframe); };

    RelayLink::Events link;
    link.connection = [this](bool connected) {
        m_Connected = connected;
        if (!connected) {
            m_Cursor = -1;
            m_MakeRoom = false;
            QMutexLocker locker(&m_NewsLock);
            m_MusicChanged = m_MusicChanged || !m_Music.isEmpty();
            m_Music = {};
            m_Health = {};
            m_MusicHeard = false;
        }
        wakeMainLoop();
    };
    link.wanted = [this](bool mic, bool camera) {
        apply(mic, camera);
        if (m_MicNeed.wanted.exchange(mic) != mic || m_CameraNeed.wanted.exchange(camera) != camera) {
            wakeMainLoop();
        }
    };
    link.micApp = [this](const QString& name) {
        QMutexLocker locker(&m_MicAppLock);
        m_MicApp = name.left(24);
    };
    link.keyframe = [this] { m_Media->requestKeyframe(); };
    link.cursor = [this](int cursor) {
        m_Cursor = cursor;
        wakeMainLoop();
    };
    link.usbMouse = [this](bool plugged) {
        m_UsbMouse = plugged;
        wakeMainLoop();
    };
    link.game = [this](bool playing) {
        if (m_Playing.exchange(playing) != playing) {
            wakeMainLoop();
        }
    };
    link.makeRoom = [this](bool wanted) {
        if (m_MakeRoom.exchange(wanted) != wanted) {
            wakeMainLoop();
        }
    };
    link.clip = [this](int kind, const QByteArray& content) {
        {
            QMutexLocker locker(&m_ClipLock);
            m_ClipFromPc = kind == RelayLink::ClipPicture ? MacMedia::Copied {{}, content} : MacMedia::Copied {content, {}};
            m_ClipArrived = true;
        }
        wakeMainLoop();
    };
    link.news = [this](const QJsonObject& news) { hear(news); };
    link.received = [this](const QString& path) {
        showCard({NotchCard::Kind::File, {}, phrase("%1 arrived from the PC").arg(path.section('/', -1)), phrase("In your Downloads. Click to show it"), {}, path});
    };
    link.file = [this](const QString& name, bool screenshot, bool sent) {
        notice(!sent ? phrase("%1 did not reach the PC").arg(name)
                     : screenshot ? phrase("Screenshot ready to paste in Windows")
                                  : phrase("%1 is on the PC desktop").arg(name));
    };

    m_Link = std::make_unique<RelayLink>(host, RelayLink::PORT, identity, link);
    m_Media = std::make_unique<MacMedia>(media);

    // Never from the link thread: a headset can block it for so long that the PC believes the Mac is gone
    m_Mic = std::make_shared<MacMic>([this](const QByteArray& samples) { m_Link->sendSound(samples); });
    const std::shared_ptr<MacMic> mic = m_Mic;
    m_MicKeeper = std::make_unique<MicKeeper>(MicKeeper::Mic {
        [mic] { return mic->start(); }, [mic] { mic->stop(); },
        [mic](bool standard) { return mic->isOutdated(standard); }, [mic] { return mic->quietFor(); }
    }, [this](bool live) {
        m_MicLive = live;
        wakeMainLoop();
    });
    MacSound::watchInput([this](MacSound::Change change) {
        if (change == MacSound::Change::Refused) {
            return notice(phrase("%1 does not respond, the Mac takes over").arg(MacSound::refusedName().left(24)));
        }
        m_MicKeeper->changed(change == MacSound::Change::Chosen ? MicKeeper::Change::Chosen
                           : change == MacSound::Change::Standard ? MicKeeper::Change::Standard : MicKeeper::Change::Devices);
    });
    m_Link->setUsbMouseWanted(options.usbMouse);
    m_Link->setClipboardShared(options.clipboard);
    m_Link->setInbox(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation), MacMedia::markDownloaded);
    tellWishes();
    m_Link->start();
    if (setting(SCREENSHOT_SETTING, true)) {
        setScreenshots(true);
    }
}

MacBridge::~MacBridge()
{
    m_Screenshots.reset();
    m_ClipWorker.waitForDone();
    // The link first: only it can turn the mic or camera back on
    m_Link->stop();
    MacSound::watchInput({});
    m_Mic->silence();
    m_MicKeeper.reset();
    m_Media.reset();
    m_Link.reset();
    m_Input->setLocalCursor(-1);
    m_Input->setUsbMouse(nullptr);
}

// The mode changes when a game comes or goes. In between, the choice made in the menu is kept.
void MacBridge::followGame()
{
    const bool playing = m_Playing && m_Options.autoGame;
    if (playing == m_PlayingSeen) {
        return;
    }
    m_PlayingSeen = playing;
    if (playing) {
        m_SwitchedToGame = m_Input->isAbsoluteMouseMode();
        if (m_SwitchedToGame) {
            m_Input->setAbsoluteMouseMode(false);
        }
    }
    else if (std::exchange(m_SwitchedToGame, false) && !m_Input->isAbsoluteMouseMode()) {
        m_Input->setAbsoluteMouseMode(true);
    }
}

void MacBridge::shareClipboard()
{
    if (!m_Options.clipboard) {
        return;
    }
    {
        QMutexLocker locker(&m_ClipLock);
        if (std::exchange(m_ClipArrived, false)) {
            m_ClipNumber = MacMedia::writeClipboard(std::exchange(m_ClipFromPc, {}));
            return;
        }
    }
    // A copy happens in another application: only checked once back here
    if (!m_Connected || SDL_GetKeyboardFocus() == nullptr || (m_ClipChecked.isValid() && m_ClipChecked.elapsed() < 200)) {
        return;
    }
    m_ClipChecked.start();
    const qint64 number = MacMedia::clipboardNumber();
    if (number == m_ClipNumber) {
        return;
    }
    m_ClipNumber = number;
    MacMedia::Copied copied = MacMedia::readClipboard();
    if (!copied.text.isEmpty()) {
        m_Link->sendClip(RelayLink::ClipText, copied.text);
    }
    else if (!copied.picture.isEmpty()) {
        m_ClipWorker.start([this, picture = copied.picture] {
            const QByteArray png = MacMedia::toPng(picture);
            if (!png.isEmpty()) {
                m_Link->sendClip(RelayLink::ClipPicture, png);
            }
        });
    }
}

void MacBridge::tick()
{
    followGame();
    shareClipboard();
    applyAnswer(MacMedia::Device::Mic);
    applyAnswer(MacMedia::Device::Camera);
    watchNeed(MacMedia::Device::Mic);
    watchNeed(MacMedia::Device::Camera);
    updateQuestion();

    // In game mode the mouse has no position: the cursor stays in the video
    bool onMac = m_Connected && m_Input->isAbsoluteMouseMode();
    if (onMac != m_CursorOnMac) {
        m_CursorOnMac = onMac;
        m_Cursor = -1;
        m_Link->setCursorOnMac(onMac);
    }
    m_Input->setLocalCursor(onMac ? m_Cursor.load() : -1);

    // In game mode the mouse goes through the PC's USB mouse. Without it, through Sunshine as before.
    bool usbMouse = m_UsbMouse && !m_Input->isAbsoluteMouseMode();
    if (usbMouse != m_UsbMouseUsed) {
        m_UsbMouseUsed = usbMouse;
        if (usbMouse) {
            m_Input->setUsbMouse([this](quint8 buttons, int x, int y, int wheel, int pan) { m_Link->sendMouse(buttons, x, y, wheel, pan); });
            if (!std::exchange(m_UsbMouseTold, true)) {
                notice(phrase("USB mouse plugged into the PC"));
            }
        }
        else {
            m_Input->setUsbMouse(nullptr);
        }
    }
}

void MacBridge::tellWishes()
{
    m_Link->setWishes({{"music", m_Options.music}, {"notifications", m_Options.notifications}, {"finished", m_Options.finished},
                       {"files", true}, {"lock", m_Options.lock}, {"health", m_HealthWatched}});
}

static QImage pictureIn(const QJsonValue& value)
{
    const QImage picture = QImage::fromData(QByteArray::fromBase64(value.toString().toLatin1()));
    return picture.width() <= 1024 && picture.height() <= 1024 ? picture : QImage();
}

// In the link thread. What it says is shown and forgotten, never written anywhere.
void MacBridge::hear(const QJsonObject& news)
{
    const QString kind = news["kind"].toString();
    const auto text = [&news](const char* name) { return news[QLatin1String(name)].toString().left(300).simplified(); };
    if (kind == "music") {
        PcMusic music;
        music.app = text("app");
        music.title = text("title");
        music.artist = text("artist");
        music.playing = news["playing"].toBool();
        music.next = news["next"].toBool();
        music.previous = news["previous"].toBool();
        music.position = news["position"].toDouble();
        music.duration = news["duration"].toDouble();
        music.cover = pictureIn(news["cover"]);
        bool fresh;
        {
            QMutexLocker locker(&m_NewsLock);
            fresh = m_MusicHeard && !music.isEmpty() && music.playing && !music.isSameTrack(m_Music);
            m_MusicHeard = m_MusicChanged = true;
            m_Music = music;
        }
        if (fresh) {
            showCard({NotchCard::Kind::Music, music.app, music.title, music.artist, music.cover, {}});
        }
        wakeMainLoop();
    }
    else if (kind == "health") {
        PcHealth health;
        health.processor = news["processor"].toInt(-1);
        health.graphics = news["graphics"].toInt(-1);
        health.degrees = news["degrees"].toInt(-1);
        health.memory = news["memory"][0].toDouble(-1);
        health.memoryTotal = news["memory"][1].toDouble();
        health.processorName = text("processorName");
        health.graphicsName = text("graphicsName");
        QMutexLocker locker(&m_NewsLock);
        m_Health = health;
    }
    else if (kind == "notification") {
        showCard({NotchCard::Kind::Notification, text("app"), text("title"), text("text"), pictureIn(news["logo"]), {}});
    }
    else if (kind == "finished") {
        const QString what = news["what"].toString();
        showCard({NotchCard::Kind::Done, {}, what == "download" ? phrase("Download finished") : what == "game" ? phrase("Game ready to play") : phrase("The PC is done"),
                  text("name"), {}, {}});
    }
    else if (kind == "folder") {
        notice(phrase("Folders cannot be sent, zip them first"));
    }
}

void MacBridge::showCard(const NotchCard& card)
{
    static const int MOST = 4;
    if (m_InBackground && card.kind != NotchCard::Kind::Music) {
        MacMedia::notify(card.source.isEmpty() ? card.title : card.source + ": " + card.title, card.detail);
        return;
    }
    {
        QMutexLocker locker(&m_NewsLock);
        // Skipping through tracks: only the last one matters
        for (int i = m_Cards.size() - 1; i >= 0 && card.kind == NotchCard::Kind::Music; i--) {
            if (m_Cards[i].kind == NotchCard::Kind::Music) {
                m_Cards.removeAt(i);
            }
        }
        m_Cards.append(card);
        if (m_Cards.size() > MOST) {
            m_Cards.removeFirst();
        }
    }
    wakeMainLoop();
}

bool MacBridge::takeCard(NotchCard& card)
{
    QMutexLocker locker(&m_NewsLock);
    if (m_Cards.isEmpty()) {
        return false;
    }
    card = m_Cards.takeFirst();
    return true;
}

bool MacBridge::takeMusic(PcMusic& music)
{
    QMutexLocker locker(&m_NewsLock);
    music = m_Music;
    return std::exchange(m_MusicChanged, false);
}

void MacBridge::orderMusic(Player order)
{
    m_Link->order({{"music", order == Player::Toggle ? "toggle" : order == Player::Next ? "next" : "previous"}});
}

void MacBridge::watchHealth(bool watched)
{
    if (watched != m_HealthWatched) {
        m_HealthWatched = watched;
        tellWishes();
    }
}

PcHealth MacBridge::health()
{
    QMutexLocker locker(&m_NewsLock);
    return m_Health;
}

void MacBridge::sayGoodbye()
{
    m_Link->sayGoodbye();
}

QString MacBridge::takeNotice()
{
    QMutexLocker locker(&m_NoticeLock);
    return m_Notices.isEmpty() ? QString() : m_Notices.takeFirst();
}

void MacBridge::notice(const QString& text)
{
    {
        QMutexLocker locker(&m_NoticeLock);
        m_Notices = {text};
    }
    wakeMainLoop();
}

// Only turns on what a Windows app is really using, and if allowed here
void MacBridge::apply(bool micWanted, bool cameraWanted)
{
    m_MicWanted = micWanted;
    m_CameraWanted = cameraWanted;

    m_MicKeeper->want(micWanted && m_MicAllowed);

    if (cameraWanted && m_CameraAllowed && MacMedia::access(MacMedia::Device::Camera) == MacMedia::Access::Granted) {
        if (!m_CameraLive.exchange(true)) {
            m_Media->startCamera();
        }
    }
    else if (m_CameraLive.exchange(false)) {
        m_Media->stopCamera();
    }
}

void MacBridge::reapply()
{
    apply(m_MicWanted, m_CameraWanted);
}

void MacBridge::askAccess(MacMedia::Device device)
{
    switch (MacMedia::access(device)) {
    case MacMedia::Access::Unknown:
        MacMedia::requestAccess(device, [answers = m_Answers, device](bool granted) {
            answers->of(device) = granted ? Answer::Granted : Answer::Refused;
            wakeMainLoop();
        });
        break;
    case MacMedia::Access::Denied:
        notice(device == MacMedia::Device::Mic ? phrase("Mic blocked: Settings > Privacy")
                                               : phrase("Camera blocked: Settings > Privacy"));
        break;
    case MacMedia::Access::Granted:
        break;
    }
}

// Asks at the moment a PC application really needs it, neither before nor for nothing
void MacBridge::watchNeed(MacMedia::Device device)
{
    Need& need = this->need(device);
    if (!need.wanted || !m_Connected) {
        need.open = false;
        need.since.invalidate();
        if (!need.gone.isValid()) {
            need.gone.start();
        }
        else if (need.gone.elapsed() > NEED_FORGET_MS) {
            need.declined = need.accessAsked = false;
        }
        return;
    }
    need.gone.invalidate();
    if (!need.since.isValid()) {
        need.since.start();
    }
    if (need.since.elapsed() < NEED_DELAY_MS) {
        return;
    }
    if (device == MacMedia::Device::Mic ? m_MicAllowed : m_CameraAllowed) {
        // Already allowed here: only macOS may still have to ask
        need.open = false;
        if (!std::exchange(need.accessAsked, true)) {
            askAccess(device);
        }
        return;
    }
    if (!need.open && !need.declined) {
        need.open = true;
        need.opened.start();
    }
    else if (need.open && need.opened.elapsed() > QUESTION_MS) {
        need.open = false;
        need.declined = true;
    }
}

void MacBridge::updateQuestion()
{
    Question question;
    question.mic = m_MicNeed.open;
    question.camera = m_CameraNeed.open;
    if (question.mic || question.camera) {
        QString app;
        if (question.mic) {
            QMutexLocker locker(&m_MicAppLock);
            app = m_MicApp;
        }
        const QString text = question.mic && question.camera ? phrase("%1 wants your mic and camera")
                                             : question.mic ? phrase("%1 wants your mic")
                                                            : phrase("%1 wants your camera");
        question.text = text.arg(app.isEmpty() ? phrase("The PC") : app);
    }
    m_Question = question;
}

void MacBridge::answer(bool allowed)
{
    const bool mic = m_MicNeed.open, camera = m_CameraNeed.open;
    for (Need* need : {&m_MicNeed, &m_CameraNeed}) {
        need->declined = need->declined || need->open;
        need->open = false;
    }
    if (allowed) {
        if (mic) setMic(true);
        if (camera) setCamera(true);
    }
    updateQuestion();
}

// The permission has just been answered: start right away, without turning the switch off and on again
void MacBridge::applyAnswer(MacMedia::Device device)
{
    const bool mic = device == MacMedia::Device::Mic;
    switch (m_Answers->of(device).exchange(Answer::None)) {
    case Answer::None:
        break;
    case Answer::Granted:
        notice(mic ? phrase("Mic ready") : phrase("Camera ready"));
        m_Link->post([this] { reapply(); });
        if (mic) {
            m_MicKeeper->changed(MicKeeper::Change::Chosen); // without waiting for the next try
        }
        break;
    case Answer::Refused:
        mic ? setMic(false) : setCamera(false);
        notice(mic ? phrase("Mic blocked: Settings > Privacy") : phrase("Camera blocked: Settings > Privacy"));
        break;
    }
}

void MacBridge::setMic(bool allowed)
{
    QSettings().setValue(MIC_SETTING, allowed);
    m_MicAllowed = allowed;
    m_MicNeed.declined = true; // just chosen by hand: no question about it
    m_MicNeed.accessAsked = true;
    if (allowed) {
        askAccess(MacMedia::Device::Mic);
    }
    m_Link->post([this] { reapply(); });
}

void MacBridge::setCamera(bool allowed)
{
    QSettings().setValue(CAMERA_SETTING, allowed);
    m_CameraAllowed = allowed;
    m_CameraNeed.declined = true;
    m_CameraNeed.accessAsked = true;
    if (allowed) {
        askAccess(MacMedia::Device::Camera);
    }
    m_Link->post([this] { reapply(); });
}

void MacBridge::setScreenshots(bool wanted)
{
    if (wanted != sendsScreenshots()) {
        QSettings().setValue(SCREENSHOT_SETTING, wanted);
    }
    m_Input->setMacScreenshotKeys(wanted);
    if (!wanted) {
        m_Screenshots.reset();
    }
    else if (m_Screenshots == nullptr) {
        m_Screenshots = std::make_unique<ScreenshotWatcher>(MacMedia::screenshotFolder(), MacMedia::isScreenshot, [this](const QString& path) {
            if (m_Connected) {
                m_Link->sendFile(path, path.endsWith(".png", Qt::CaseInsensitive));
            }
        });
    }
}

void MacBridge::sendFile(const QString& path)
{
    if (m_Connected) {
        m_Link->sendFile(path, false);
    }
    else {
        notice(phrase("The PC cannot receive files yet"));
    }
}
