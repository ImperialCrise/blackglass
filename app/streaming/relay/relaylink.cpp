#include "relaylink.h"

#include <openssl/x509.h>

#include <QElapsedTimer>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkProxy>
#include <QQueue>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QStorageInfo>
#include <QTimer>
#include <QtEndian>

#include <utility>

// Same values as pc/companion/src/protocol.rs
static const char VERSION_NUMBER = 1;
static const char ROLE_LIVE = 0, ROLE_FILES = 1, ROLE_MOUSE = 2, ROLE_CLIPBOARD = 3, ROLE_OUTBOX = 4;
static const char HELLO = 0x01, SOUND = 0x02, VIDEO = 0x03, ALIVE = 0x04, CURSOR_MODE = 0x05;
static const char FILE_BEGIN = 0x06, FILE_DATA = 0x07, FILE_END = 0x08, MOUSE = 0x09, USB_MOUSE_WANTED = 0x0a;
static const char CLIP_BEGIN = 0x0b, CLIP_DATA = 0x0c, ASK = 0x0d;
static const quint8 WANTED = 0x81, KEYFRAME = 0x82, CURSOR = 0x83, FILE_RESULT = 0x84, USB_MOUSE = 0x85, PC_STATE = 0x86, MIC_APP = 0x87, NEWS = 0x88;
static const quint8 HAS_CLIPBOARD = 1, IN_GAME = 2, MAKE_ROOM = 4;

static const int RETRY_MS = 5000;
static const int ALIVE_MS = 2000;
static const int SILENCE_MS = 6000;
static const int FILE_STALL_MS = 10000;
static const quint32 MAX_MESSAGE = 64 * 1024;
static const qint64 MAX_VIDEO_BACKLOG = 200 * 1024;
static const qint64 MAX_BACKLOG = 600 * 1024;
static const qint64 FILE_CHUNK = 64 * 1024;
static const int CLIP_CHUNK = 60 * 1024;
static const qint64 FILE_BACKLOG = 256 * 1024;

static QByteArray message(char kind, const QByteArray& content = QByteArray())
{
    QByteArray result(5, 0);
    result[0] = kind;
    qToLittleEndian<quint32>(content.size(), result.data() + 1);
    return result + content;
}

static qint64 backlog(QSslSocket* socket)
{
    return socket->bytesToWrite() + socket->encryptedBytesToWrite();
}

static QByteArray compact(const QJsonObject& object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

QString RelayLink::safeName(const QString& name)
{
    QString safe;
    for (const QChar letter : name.left(200)) {
        safe += letter.category() == QChar::Other_Control || letter.category() == QChar::Other_Format || letter == '/' || letter == ':' || letter == '\\' ? QChar('_') : letter;
    }
    // A hidden file would arrive without being seen
    while (safe.startsWith('.') || safe.startsWith(' ')) {
        safe.remove(0, 1);
    }
    return safe.trimmed().isEmpty() ? QStringLiteral("file") : safe.trimmed();
}

bool RelayLink::isSignedBy(const QSslCertificate& certificate, const QSslCertificate& authority)
{
    auto parse = [](const QSslCertificate& source) {
        const QByteArray der = source.toDer();
        const unsigned char* data = reinterpret_cast<const unsigned char*>(der.constData());
        return source.isNull() ? nullptr : d2i_X509(nullptr, &data, der.size());
    };
    X509* leaf = parse(certificate);
    X509* root = parse(authority);
    bool valid = leaf != nullptr && root != nullptr && X509_verify(leaf, X509_get0_pubkey(root)) == 1;
    X509_free(leaf);
    X509_free(root);
    return valid;
}

class RelayWorker : public QObject
{
public:
    RelayWorker(const QString& host, quint16 port, const RelayLink::Identity& identity, const RelayLink::Events& events)
        : m_Host(host), m_Port(port), m_Identity(identity), m_Events(events) {}

    void start()
    {
        m_Tick = new QTimer(this);
        connect(m_Tick, &QTimer::timeout, this, [this] { tick(); });
        m_Tick->start(1000);
        connectLive();
    }

    void stop()
    {
        delete m_Tick;
        m_Tick = nullptr;
        dropFile();
        m_Files.clear();
        inboxLost();
        drop(m_Mouse);
        clipLost();
        drop(m_Live);
    }

    void sendSound(const QByteArray& samples)
    {
        if (m_Connected && backlog(m_Live) < MAX_BACKLOG) {
            m_Live->write(message(SOUND, samples));
        }
    }

    void sendVideo(const QByteArray& image, bool keyframe)
    {
        if (!m_Connected) {
            return;
        }
        // Network too slow: frames are skipped rather than piling up delay
        if (backlog(m_Live) > MAX_VIDEO_BACKLOG) {
            m_VideoBroken = true;
            return;
        }
        if (m_VideoBroken && !keyframe) {
            if (m_Events.keyframe) m_Events.keyframe();
            return;
        }
        m_VideoBroken = false;
        m_Live->write(message(VIDEO, image));
    }

    void setCursorOnMac(bool onMac)
    {
        m_CursorOnMac = onMac;
        if (m_Connected) {
            m_Live->write(message(CURSOR_MODE, QByteArray(1, onMac)));
        }
    }

    void setUsbMouseWanted(bool wanted)
    {
        m_UsbMouseWanted = wanted;
        if (m_Connected) {
            m_Live->write(message(USB_MOUSE_WANTED, QByteArray(1, wanted)));
        }
        if (!wanted) {
            mouseLost();
        }
    }

    void setClipboardShared(bool shared)
    {
        m_ClipShared = shared;
        if (!shared) {
            clipLost();
            m_ClipWaiting.clear();
        }
    }

    void sendClip(int kind, const QByteArray& content)
    {
        if (!m_ClipShared || content.size() > RelayLink::MAX_CLIP) {
            return;
        }
        m_ClipWaitingKind = kind;
        m_ClipWaiting = content;
        pushClip();
    }

    void setWishes(const QJsonObject& wishes)
    {
        m_Wishes = wishes;
        if (m_Connected) {
            m_Live->write(message(ASK, compact({{"wishes", m_Wishes}})));
        }
    }

    void order(const QJsonObject& order)
    {
        if (m_Connected) {
            m_Live->write(message(ASK, compact(order)));
        }
    }

    void setInbox(const QString& folder, const std::function<void(const QString&)>& finish)
    {
        m_InboxFolder = folder;
        m_FinishFile = finish;
    }

    void sayGoodbye()
    {
        if (m_Connected) {
            order({{"goodbye", true}});
            // stop() cuts without waiting: let this one leave first
            QElapsedTimer timer;
            timer.start();
            while (m_Live != nullptr && backlog(m_Live) > 0 && timer.elapsed() < 300 && m_Live->waitForBytesWritten(100)) {}
        }
    }

    void sendMouse(quint8 buttons, int x, int y, int wheel, int pan)
    {
        if (!m_MouseReady) {
            return;
        }
        QByteArray content(9, 0);
        content[0] = buttons;
        int offset = 1;
        for (int value : {x, y, wheel, pan}) {
            qToLittleEndian<qint16>(qBound(-32767, value, 32767), content.data() + offset);
            offset += 2;
        }
        m_Mouse->write(message(MOUSE, content));
        m_Mouse->flush();
    }

    void sendFile(const QString& path, bool screenshot)
    {
        m_Files.enqueue({path, screenshot});
        if (m_FileSocket == nullptr) {
            nextFile();
        }
    }

private:
    struct Outgoing {
        QString path;
        bool screenshot;
    };

    // Nothing is sent before the PC has proven its identity
    QSslSocket* open(char role, std::function<void()> ready, std::function<void()> failed)
    {
        QSslSocket* socket = new QSslSocket(this);
        socket->setProxy(QNetworkProxy::NoProxy);
        QSslConfiguration config = socket->sslConfiguration();
        config.setLocalCertificate(m_Identity.mac);
        config.setPrivateKey(m_Identity.macKey);
        config.setProtocol(QSsl::TlsV1_2OrLater);
        config.setCaCertificates({});
        // No public authority here: the check is done once encrypted
        config.setPeerVerifyMode(QSslSocket::VerifyNone);
        socket->setSslConfiguration(config);

        connect(socket, &QSslSocket::encrypted, this, [this, socket, role, ready, failed] {
            if (!RelayLink::isSignedBy(socket->peerCertificate(), m_Identity.pc)) {
                qWarning("Relay: this PC is not the one that was paired");
                failed();
                return;
            }
            socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
            const char hello[] = {VERSION_NUMBER, role};
            socket->write(message(HELLO, QByteArray(hello, sizeof(hello))));
            ready();
        });
        connect(socket, &QAbstractSocket::disconnected, this, failed);
        connect(socket, &QAbstractSocket::errorOccurred, this, failed);
        socket->connectToHostEncrypted(m_Host, m_Port);
        return socket;
    }

    static void drop(QSslSocket*& socket)
    {
        if (QSslSocket* old = std::exchange(socket, nullptr)) {
            old->disconnect();
            old->abort();
            old->deleteLater();
        }
    }

    // Splits the received messages; false if the content makes no sense
    static bool read(QSslSocket* socket, QByteArray& buffer, const std::function<void(quint8, const QByteArray&)>& handle)
    {
        buffer += socket->readAll();
        while (buffer.size() >= 5) {
            quint32 size = qFromLittleEndian<quint32>(buffer.constData() + 1);
            if (size > MAX_MESSAGE) {
                return false;
            }
            if (buffer.size() < qsizetype(size) + 5) {
                break;
            }
            quint8 kind = buffer.at(0);
            QByteArray content = buffer.mid(5, size);
            buffer.remove(0, size + 5);
            handle(kind, content);
        }
        return true;
    }

    void connectLive()
    {
        drop(m_Live);
        m_LiveBuffer.clear();
        m_LastTry.start();
        m_Live = open(ROLE_LIVE, [] {}, [this] { liveLost(); });
        connect(m_Live, &QIODevice::readyRead, this, [this] {
            bool valid = read(m_Live, m_LiveBuffer, [this](quint8 kind, const QByteArray& content) { liveMessage(kind, content); });
            if (!valid) {
                liveLost();
            }
        });
    }

    void liveMessage(quint8 kind, const QByteArray& content)
    {
        m_LastHeard.start();
        if (!m_Connected) {
            // The PC only speaks once our own identity is accepted
            m_Connected = true;
            m_VideoBroken = true;
            m_LastAlive.start();
            if (m_Events.connection) m_Events.connection(true);
            setCursorOnMac(m_CursorOnMac);
            setUsbMouseWanted(m_UsbMouseWanted);
            setWishes(m_Wishes);
        }
        if (kind == WANTED && content.size() == 1) {
            if (m_Events.wanted) m_Events.wanted(content[0] & 1, content[0] & 2);
        }
        else if (kind == MIC_APP && content.size() <= 200) {
            if (m_Events.micApp) m_Events.micApp(QString::fromUtf8(content).simplified());
        }
        else if (kind == NEWS) {
            const QJsonObject news = QJsonDocument::fromJson(content).object();
            if (news["kind"] == "files") {
                // Repeated while files are waiting: a lost link restores itself
                if (m_Inbox == nullptr && news["count"].toInt() > 0 && m_Wishes["files"].toBool() && !m_InboxFolder.isEmpty()) {
                    connectInbox();
                }
            }
            else if (m_Events.news) {
                m_Events.news(news);
            }
        }
        else if (kind == KEYFRAME) {
            if (m_Events.keyframe) m_Events.keyframe();
        }
        else if (kind == CURSOR && content.size() == 1) {
            if (m_Events.cursor) m_Events.cursor(quint8(content[0]));
        }
        else if (kind == USB_MOUSE && content.size() == 1) {
            if (content[0] == 0 || !m_UsbMouseWanted) {
                mouseLost();
            }
            else if (m_Mouse == nullptr) {
                // Repeated every second by the PC: a lost link restores itself
                m_Mouse = open(ROLE_MOUSE, [this] {
                    m_MouseReady = true;
                    if (m_Events.usbMouse) m_Events.usbMouse(true);
                }, [this] { mouseLost(); });
            }
        }
        else if (kind == PC_STATE && content.size() == 1) {
            if (m_Events.game) m_Events.game(content[0] & IN_GAME);
            if (m_Events.makeRoom) m_Events.makeRoom(content[0] & MAKE_ROOM);
            // Repeated every second: a lost link restores itself
            if ((content[0] & HAS_CLIPBOARD) && m_ClipShared && m_Clip == nullptr) {
                connectClip();
            }
        }
    }

    void connectInbox()
    {
        m_InboxBuffer.clear();
        m_InboxProgress.start();
        m_Inbox = open(ROLE_OUTBOX, [] {}, [this] { inboxLost(); });
        connect(m_Inbox, &QIODevice::readyRead, this, [this] {
            m_InboxProgress.start();
            bool valid = true;
            bool framed = read(m_Inbox, m_InboxBuffer, [this, &valid](quint8 kind, const QByteArray& content) {
                valid = valid && inboxMessage(kind, content);
            });
            if (!framed || !valid) {
                inboxLost();
            }
        });
    }

    bool inboxMessage(quint8 kind, const QByteArray& content)
    {
        if (kind == quint8(FILE_BEGIN) && content.size() > 9 && !m_Incoming.isOpen()) {
            m_IncomingLeft = qFromLittleEndian<quint64>(content.constData());
            m_IncomingName = RelayLink::safeName(QString::fromUtf8(content.mid(9)));
            const QDir folder(m_InboxFolder);
            const qint64 room = QStorageInfo(m_InboxFolder).bytesAvailable();
            m_IncomingGood = m_IncomingLeft >= 0 && (room < 0 || m_IncomingLeft < room - 512LL * 1024 * 1024);
            if (m_IncomingGood) {
                m_Incoming.setFileName(folder.filePath(QString(".%1.blackglass").arg(m_IncomingName.left(80))));
                m_IncomingGood = m_Incoming.open(QIODevice::WriteOnly | QIODevice::Truncate);
            }
            return true;
        }
        if (kind == quint8(FILE_DATA)) {
            m_IncomingLeft -= content.size();
            if (m_IncomingLeft < 0) {
                return false;
            }
            m_IncomingGood = m_IncomingGood && m_Incoming.write(content) == content.size();
            return true;
        }
        if (kind == quint8(FILE_END)) {
            QString path;
            m_IncomingGood = m_IncomingGood && m_IncomingLeft == 0 && m_Incoming.flush();
            m_Incoming.close();
            if (m_IncomingGood) {
                if (m_FinishFile) {
                    m_FinishFile(m_Incoming.fileName());
                }
                path = freePath(m_IncomingName);
                m_IncomingGood = QFile::rename(m_Incoming.fileName(), path);
            }
            if (!m_IncomingGood) {
                forgetIncoming();
            }
            m_Inbox->write(message(char(FILE_RESULT), QByteArray(1, m_IncomingGood)));
            if (m_IncomingGood && m_Events.received) {
                m_Events.received(path);
            }
            return true;
        }
        return true;
    }

    // Never over a file that is already there
    QString freePath(const QString& name) const
    {
        const QDir folder(m_InboxFolder);
        const QFileInfo about(name);
        const QString base = about.completeBaseName().isEmpty() ? name : about.completeBaseName();
        const QString end = about.suffix().isEmpty() || base == name ? QString() : "." + about.suffix();
        QString path = folder.filePath(base + end);
        for (int i = 2; QFileInfo::exists(path); i++) {
            path = folder.filePath(QString("%1 %2%3").arg(base).arg(i).arg(end));
        }
        return path;
    }

    void forgetIncoming()
    {
        m_Incoming.close();
        if (m_Incoming.fileName().endsWith(".blackglass")) {
            m_Incoming.remove(); // only our own unfinished copy
        }
    }

    void inboxLost()
    {
        if (m_Incoming.isOpen()) {
            forgetIncoming();
        }
        drop(m_Inbox);
    }

    void connectClip()
    {
        m_ClipBuffer.clear();
        m_ClipLeft = -1;
        m_Clip = open(ROLE_CLIPBOARD, [this] {
            m_ClipReady = true;
            pushClip();
        }, [this] { clipLost(); });
        connect(m_Clip, &QIODevice::readyRead, this, [this] {
            bool valid = true;
            bool framed = read(m_Clip, m_ClipBuffer, [this, &valid](quint8 kind, const QByteArray& content) {
                valid = valid && clipMessage(kind, content);
            });
            if (!framed || !valid) {
                clipLost();
            }
        });
    }

    bool clipMessage(quint8 kind, const QByteArray& content)
    {
        if (kind == CLIP_BEGIN && content.size() == 5) {
            m_ClipKind = quint8(content[0]);
            m_ClipLeft = qFromLittleEndian<quint32>(content.constData() + 1);
            m_ClipContent.clear();
            return m_ClipLeft > 0 && m_ClipLeft <= RelayLink::MAX_CLIP;
        }
        if (kind != CLIP_DATA) {
            return true;
        }
        m_ClipLeft -= content.size();
        if (m_ClipLeft < 0) {
            return false;
        }
        m_ClipContent += content;
        if (m_ClipLeft == 0) {
            m_ClipLeft = -1;
            if (m_Events.clip) m_Events.clip(m_ClipKind, std::exchange(m_ClipContent, {}));
        }
        return true;
    }

    void pushClip()
    {
        if (!m_ClipReady || m_ClipWaiting.isEmpty()) {
            return;
        }
        const QByteArray content = std::exchange(m_ClipWaiting, {});
        QByteArray head(5, 0);
        head[0] = m_ClipWaitingKind;
        qToLittleEndian<quint32>(content.size(), head.data() + 1);
        m_Clip->write(message(CLIP_BEGIN, head));
        for (qsizetype at = 0; at < content.size(); at += CLIP_CHUNK) {
            m_Clip->write(message(CLIP_DATA, content.mid(at, CLIP_CHUNK)));
        }
    }

    void clipLost()
    {
        m_ClipReady = false;
        drop(m_Clip);
    }

    void mouseLost()
    {
        drop(m_Mouse);
        if (std::exchange(m_MouseReady, false) && m_Events.usbMouse) {
            m_Events.usbMouse(false);
        }
    }

    void liveLost()
    {
        mouseLost();
        clipLost();
        inboxLost();
        drop(m_Live);
        if (std::exchange(m_Connected, false)) {
            if (m_Events.wanted) m_Events.wanted(false, false);
            if (m_Events.connection) m_Events.connection(false);
        }
    }

    void tick()
    {
        if (m_Connected) {
            if (m_LastHeard.elapsed() > SILENCE_MS) {
                liveLost();
            }
            else if (m_LastAlive.elapsed() >= ALIVE_MS) {
                m_LastAlive.start();
                m_Live->write(message(ALIVE));
                if (m_MouseReady) {
                    m_Mouse->write(message(ALIVE));
                }
                if (m_ClipReady) {
                    m_Clip->write(message(ALIVE));
                }
                if (m_Inbox != nullptr && m_Inbox->isEncrypted()) {
                    m_Inbox->write(message(ALIVE));
                }
            }
        }
        else if (m_LastTry.elapsed() >= RETRY_MS) {
            connectLive();
        }
        if (m_FileSocket != nullptr && m_FileProgress.elapsed() > FILE_STALL_MS) {
            finishFile(false);
        }
        if (m_Inbox != nullptr && m_InboxProgress.elapsed() > FILE_STALL_MS) {
            inboxLost();
        }
    }

    void nextFile()
    {
        if (m_Files.isEmpty()) {
            return;
        }
        m_FileBuffer.clear();
        m_FileProgress.start();
        m_File.setFileName(m_Files.head().path);
        if (!QFileInfo(m_File.fileName()).isFile() || !m_File.open(QIODevice::ReadOnly)) {
            finishFile(false);
            return;
        }
        m_FileLeft = m_File.size();
        m_FileSocket = open(ROLE_FILES, [this] {
            QByteArray head(9, 0);
            qToLittleEndian<quint64>(m_FileLeft, head.data());
            head[8] = m_Files.head().screenshot;
            // macOS may separate accents from letters, Windows does not
            QString name = QFileInfo(m_File.fileName()).fileName().normalized(QString::NormalizationForm_C);
            m_FileSocket->write(message(FILE_BEGIN, head + name.toUtf8()));
            connect(m_FileSocket, &QSslSocket::encryptedBytesWritten, this, [this] {
                m_FileProgress.start();
                pushFile();
            });
            pushFile();
        }, [this] { finishFile(false); });
        connect(m_FileSocket, &QIODevice::readyRead, this, [this] {
            int result = -1;
            bool valid = read(m_FileSocket, m_FileBuffer, [&result](quint8 kind, const QByteArray& content) {
                if (kind == FILE_RESULT) result = content == QByteArray(1, 1);
            });
            if (!valid || result >= 0) {
                finishFile(valid && result == 1);
            }
        });
    }

    void pushFile()
    {
        while (m_File.isOpen() && m_FileSocket != nullptr && backlog(m_FileSocket) < FILE_BACKLOG) {
            if (m_FileLeft == 0) {
                m_File.close();
                m_FileSocket->write(message(FILE_END));
                return;
            }
            QByteArray chunk = m_File.read(qMin(FILE_CHUNK, m_FileLeft));
            if (chunk.isEmpty()) {
                finishFile(false);
                return;
            }
            m_FileLeft -= chunk.size();
            m_FileSocket->write(message(FILE_DATA, chunk));
        }
    }

    void dropFile()
    {
        drop(m_FileSocket);
        m_File.close();
    }

    void finishFile(bool sent)
    {
        dropFile();
        Outgoing done = m_Files.dequeue();
        if (m_Events.file) m_Events.file(QFileInfo(done.path).fileName(), done.screenshot, sent);
        QMetaObject::invokeMethod(this, [this] {
            if (m_FileSocket == nullptr) nextFile();
        }, Qt::QueuedConnection);
    }

    const QString m_Host;
    const quint16 m_Port;
    const RelayLink::Identity m_Identity;
    const RelayLink::Events m_Events;

    QTimer* m_Tick = nullptr;
    QSslSocket* m_Live = nullptr;
    QByteArray m_LiveBuffer;
    QSslSocket* m_Mouse = nullptr;
    bool m_MouseReady = false;
    QSslSocket* m_Clip = nullptr;
    bool m_ClipShared = false;
    bool m_ClipReady = false;
    QByteArray m_ClipBuffer, m_ClipContent, m_ClipWaiting;
    int m_ClipKind = 0, m_ClipWaitingKind = 0;
    qint64 m_ClipLeft = -1;
    QElapsedTimer m_LastTry, m_LastHeard, m_LastAlive;
    bool m_Connected = false;
    bool m_CursorOnMac = false;
    bool m_UsbMouseWanted = false;
    bool m_VideoBroken = true;

    QJsonObject m_Wishes;
    QSslSocket* m_Inbox = nullptr;
    QByteArray m_InboxBuffer;
    QElapsedTimer m_InboxProgress;
    QString m_InboxFolder;
    std::function<void(const QString&)> m_FinishFile;
    QFile m_Incoming;
    QString m_IncomingName;
    qint64 m_IncomingLeft = 0;
    bool m_IncomingGood = false;

    QQueue<Outgoing> m_Files;
    QSslSocket* m_FileSocket = nullptr;
    QByteArray m_FileBuffer;
    QElapsedTimer m_FileProgress;
    QFile m_File;
    qint64 m_FileLeft = 0;
};

RelayLink::RelayLink(const QString& host, quint16 port, const Identity& identity, const Events& events)
    : m_Worker(new RelayWorker(host, port, identity, events))
{
    m_Thread.setObjectName("Relay");
    m_Worker->moveToThread(&m_Thread);
}

RelayLink::~RelayLink()
{
    stop();
    delete m_Worker;
}

void RelayLink::start()
{
    m_Thread.start();
    post([this] { m_Worker->start(); });
}

void RelayLink::stop()
{
    if (m_Thread.isRunning()) {
        QMetaObject::invokeMethod(m_Worker, [this] { m_Worker->stop(); }, Qt::BlockingQueuedConnection);
        m_Thread.quit();
        m_Thread.wait();
    }
}

void RelayLink::post(std::function<void()> work)
{
    QMetaObject::invokeMethod(m_Worker, std::move(work), Qt::QueuedConnection);
}

void RelayLink::sendSound(const QByteArray& samples)
{
    post([this, samples] { m_Worker->sendSound(samples); });
}

void RelayLink::sendVideo(const QByteArray& image, bool keyframe)
{
    post([this, image, keyframe] { m_Worker->sendVideo(image, keyframe); });
}

void RelayLink::setCursorOnMac(bool onMac)
{
    post([this, onMac] { m_Worker->setCursorOnMac(onMac); });
}

void RelayLink::setUsbMouseWanted(bool wanted)
{
    post([this, wanted] { m_Worker->setUsbMouseWanted(wanted); });
}

void RelayLink::sendFile(const QString& path, bool screenshot)
{
    post([this, path, screenshot] { m_Worker->sendFile(path, screenshot); });
}

void RelayLink::setClipboardShared(bool shared)
{
    post([this, shared] { m_Worker->setClipboardShared(shared); });
}

void RelayLink::sendClip(int kind, const QByteArray& content)
{
    post([this, kind, content] { m_Worker->sendClip(kind, content); });
}

void RelayLink::sendMouse(quint8 buttons, int x, int y, int wheel, int pan)
{
    post([this, buttons, x, y, wheel, pan] { m_Worker->sendMouse(buttons, x, y, wheel, pan); });
}

void RelayLink::setWishes(const QJsonObject& wishes)
{
    post([this, wishes] { m_Worker->setWishes(wishes); });
}

void RelayLink::order(const QJsonObject& order)
{
    post([this, order] { m_Worker->order(order); });
}

void RelayLink::setInbox(const QString& folder, std::function<void(const QString& path)> finish)
{
    post([this, folder, finish = std::move(finish)] { m_Worker->setInbox(folder, finish); });
}

void RelayLink::sayGoodbye()
{
    if (m_Thread.isRunning()) {
        QMetaObject::invokeMethod(m_Worker, [this] { m_Worker->sayGoodbye(); }, Qt::BlockingQueuedConnection);
    }
}
