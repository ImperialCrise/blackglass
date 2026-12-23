#pragma once

#include <QCryptographicHash>
#include <QFile>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QObject>
#include <QOperatingSystemVersion>
#include <QStringList>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QUrl>
#include <QVersionNumber>

#include <functional>
#include <memory>

class QNetworkReply;

// Finds a newer Blackglass, checks that it is really ours, and puts it in the place of this one.
// Only a file signed with a key that never leaves the developer's computer is believed: neither GitHub nor the network is trusted.
class Updater : public QObject
{
    Q_OBJECT
    Q_PROPERTY(State state READ state NOTIFY changed)
    Q_PROPERTY(Problem problem READ problem NOTIFY changed)
    Q_PROPERTY(bool available READ isAvailable NOTIFY changed)
    Q_PROPERTY(QString version READ version NOTIFY changed)
    Q_PROPERTY(QStringList notes READ notes NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY progressed)

public:
    // Ready: checked and unpacked, only the swap is left
    enum class State { Idle, Checking, UpToDate, Available, Downloading, Unpacking, Ready, Restarting };
    Q_ENUM(State)
    enum class Problem {
        None,
        Offline,
        Forged, // not what was signed: nothing was kept
        BadPlace, // started from the downloads: macOS runs a hidden copy, which cannot be replaced
        Refused, // the folder does not let the app be replaced
        NotAllowed // macOS keeps the app as it is until the user allows it
    };
    Q_ENUM(Problem)

    struct Source {
        QUrl feed;
        QString downloads; // every download address starts with this
        QByteArray key; // Ed25519, public
        QString current; // the version running
        QString app; // the bundle to replace
        QString identifier = QStringLiteral("io.github.imperialcrise.blackglass");
        std::function<QString()> language = [] { return QLocale().name(); }; // such as pt_BR
        QString processor = QSysInfo::buildCpuArchitecture();
        QVersionNumber system {QOperatingSystemVersion::current().majorVersion(), QOperatingSystemVersion::current().minorVersion()};
    };
    static Source official();

    explicit Updater(const Source& source = official(), QObject* parent = nullptr);
    ~Updater() override;

    State state() const { return m_State; }
    Problem problem() const { return m_Problem; }
    bool isAvailable() const { return m_State >= State::Available; }
    QString version() const { return m_Version; }
    QStringList notes() const;
    double progress() const { return m_Size > 0 ? double(m_Received) / m_Size : 0; }

    // By hand, it also tells what went wrong
    Q_INVOKABLE void check(bool byHand);
    Q_INVOKABLE void download();
    // Swaps the two apps and quits. Never on its own: the caller knows whether the user is in the middle of something.
    Q_INVOKABLE bool install();
    // For when the app could not be replaced
    Q_INVOKABLE void openDownloadPage();
    Q_INVOKABLE void openPermission();

    // What the signed file says, empty if it is not signed by us
    static QJsonObject opened(const QByteArray& envelope, const QByteArray& key);

signals:
    void changed();
    void progressed();
    void installed(); // the new one is in place and opens as soon as this one is gone

private:
    void become(State state, Problem problem = Problem::None);
    void readFeed(QNetworkReply* reply);
    void keepReceived();
    void finishDownload();
    void unpack();

    const Source m_Source;
    QNetworkAccessManager m_Network;
    State m_State = State::Idle;
    Problem m_Problem = Problem::None;
    bool m_ByHand = false;

    QString m_Version;
    QUrl m_Url;
    QByteArray m_Sha256;
    qint64 m_Size = 0;
    QJsonObject m_Notes;

    std::unique_ptr<QTemporaryDir> m_Folder; // on the same disk as the app
    std::shared_ptr<QTemporaryDir> m_Unpacked;
    QString m_Fresh; // the new app, in it
    QFile m_File;
    QCryptographicHash m_Hash {QCryptographicHash::Sha256};
    qint64 m_Received = 0;
    QNetworkReply* m_Download = nullptr;
};

// The parts that belong to macOS
namespace AppSwap {
QString bundle(); // the app running, empty if it is not one
bool isHiddenCopy(const QString& app);
QString roomNextTo(const QString& app); // where a file can be moved from in one step; empty if impossible
// Checks what the archive holds: the right app, the right version, nothing altered
bool unpack(const QString& archive, const QString& folder, const QString& identifier, const QString& version, QString* app);
bool swap(const QString& app, const QString& fresh); // both exist after: the old one is where the new one was
void throwAway(const QString& app);
void openAfterExit(const QString& app);
}
