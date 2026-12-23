#include "updater.h"

#include <QCoreApplication>
#include <QDebug>
#include <QDesktopServices>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QPointer>
#include <QThreadPool>

#include <openssl/evp.h>

static const qint64 MAX_FEED = 64 * 1024;
static const qint64 MAX_SIZE = 600ll * 1024 * 1024;
// The private half is on the developer's computer only: tools/updatefeed.sh
static const char KEY[] = "58862bb0bf77c8c9e3d2640bbfc6631e98d56f089bf8419af1f436961cfb1eea";

Updater::Source Updater::official()
{
    Source source;
    source.feed = QUrl("https://raw.githubusercontent.com/ImperialCrise/blackglass/master/updates/mac.json");
    source.downloads = "https://github.com/ImperialCrise/blackglass/releases/download/";
    source.key = QByteArray::fromHex(KEY);
#ifdef VERSION_STR
    source.current = VERSION_STR;
#endif
    source.app = AppSwap::bundle();
    return source;
}

Updater::Updater(const Source& source, QObject* parent)
    : QObject(parent),
      m_Source(source)
{
    // GitHub sends its downloads from another address, still in HTTPS
    m_Network.setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
}

Updater::~Updater()
{
    if (m_Download != nullptr) {
        m_Download->disconnect(this);
        m_Download->abort();
        delete m_Download;
    }
}

void Updater::become(State state, Problem problem)
{
    m_State = state;
    m_Problem = problem;
    emit changed();
}

QStringList Updater::notes() const
{
    const QString name = m_Source.language();
    QJsonArray lines;
    for (const QString& language : {name, name.section('_', 0, 0), QStringLiteral("en")}) {
        lines = m_Notes[language].toArray();
        if (!lines.isEmpty()) {
            break;
        }
    }
    QStringList result;
    for (const QJsonValue& line : lines) {
        result.append(line.toString());
    }
    return result;
}

QJsonObject Updater::opened(const QByteArray& envelope, const QByteArray& key)
{
    const QJsonObject outside = QJsonDocument::fromJson(envelope).object();
    const QByteArray content = QByteArray::fromBase64(outside["content"].toString().toLatin1());
    const QByteArray signature = QByteArray::fromBase64(outside["signature"].toString().toLatin1());
    if (content.isEmpty() || signature.size() != 64 || key.size() != 32) {
        return QJsonObject();
    }

    bool good = false;
    EVP_PKEY* made = EVP_PKEY_new_raw_public_key(EVP_PKEY_ED25519, nullptr, (const unsigned char*)key.constData(), key.size());
    EVP_MD_CTX* context = EVP_MD_CTX_new();
    if (made != nullptr && context != nullptr && EVP_DigestVerifyInit(context, nullptr, nullptr, nullptr, made) == 1) {
        good = EVP_DigestVerify(context, (const unsigned char*)signature.constData(), signature.size(),
                                (const unsigned char*)content.constData(), content.size()) == 1;
    }
    EVP_MD_CTX_free(context);
    EVP_PKEY_free(made);
    return good ? QJsonDocument::fromJson(content).object() : QJsonObject();
}

void Updater::check(bool byHand)
{
    if (m_Source.app.isEmpty() || m_State == State::Checking || m_State >= State::Available) {
        return;
    }
    m_ByHand = byHand;
    become(State::Checking);

    QNetworkRequest request(m_Source.feed);
    request.setTransferTimeout(20000);
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Blackglass");
    QNetworkReply* reply = m_Network.get(request);
    connect(reply, &QNetworkReply::downloadProgress, reply, [reply](qint64 received, qint64) {
        if (received > MAX_FEED) {
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        readFeed(reply);
    });
}

void Updater::readFeed(QNetworkReply* reply)
{
    if (reply->error() != QNetworkReply::NoError) {
        qWarning() << "Updates:" << reply->error();
        become(State::Idle, m_ByHand ? Problem::Offline : Problem::None);
        return;
    }
    const QJsonObject content = opened(reply->readAll(), m_Source.key);
    if (content.isEmpty()) {
        qWarning() << "Updates: the list is not signed by Blackglass";
        become(State::Idle, m_ByHand ? Problem::Forged : Problem::None);
        return;
    }

    const QString version = content["version"].toString(), url = content["url"].toString();
    const QByteArray sha256 = QByteArray::fromHex(content["sha256"].toString().toLatin1());
    const qint64 size = content["size"].toInteger();
    const QVersionNumber offered = QVersionNumber::fromString(version), current = QVersionNumber::fromString(m_Source.current);
    const bool fits = content["app"].toString() == m_Source.identifier && content["arch"].toString() == m_Source.processor &&
                      m_Source.system >= QVersionNumber::fromString(content["system"].toString());
    if (!fits || offered.isNull() || current.isNull() || offered.normalized() <= current.normalized() ||
            !url.startsWith(m_Source.downloads) || sha256.size() != 32 || size <= 0 || size > MAX_SIZE) {
        become(State::UpToDate);
        return;
    }
    m_Version = version;
    m_Url = QUrl(url);
    m_Sha256 = sha256;
    m_Size = size;
    m_Notes = content["notes"].toObject();
    become(State::Available);
}

void Updater::download()
{
    if (m_State != State::Available) {
        return;
    }
    if (AppSwap::isHiddenCopy(m_Source.app)) {
        become(State::Available, Problem::BadPlace);
        return;
    }
    const QString room = AppSwap::roomNextTo(m_Source.app);
    m_Folder = room.isEmpty() ? nullptr : std::make_unique<QTemporaryDir>(room + "/blackglass-XXXXXX");
    if (!m_Folder || !m_Folder->isValid()) {
        become(State::Available, Problem::Refused);
        return;
    }
    m_File.setFileName(m_Folder->filePath("update.zip"));
    if (!m_File.open(QIODevice::WriteOnly)) {
        become(State::Available, Problem::Refused);
        return;
    }
    m_Hash.reset();
    m_Received = 0;
    become(State::Downloading);
    emit progressed();

    QNetworkRequest request(m_Url);
    request.setTransferTimeout(30000); // without news for that long, not in total
    request.setHeader(QNetworkRequest::UserAgentHeader, "Blackglass");
    m_Download = m_Network.get(request);
    connect(m_Download, &QNetworkReply::readyRead, this, &Updater::keepReceived);
    connect(m_Download, &QNetworkReply::finished, this, &Updater::finishDownload);
}

void Updater::keepReceived()
{
    const QByteArray part = m_Download->readAll();
    m_Received += part.size();
    m_Hash.addData(part);
    if (m_Received > m_Size || m_File.write(part) != part.size()) {
        m_Download->abort();
        return;
    }
    emit progressed();
}

void Updater::finishDownload()
{
    QNetworkReply* reply = m_Download;
    if (reply->error() == QNetworkReply::NoError && reply->bytesAvailable() > 0) {
        keepReceived();
    }
    m_Download = nullptr;
    reply->deleteLater();
    const bool written = m_File.flush();
    m_File.close();

    if (m_Received > m_Size || (reply->error() == QNetworkReply::NoError && (m_Received != m_Size || m_Hash.result() != m_Sha256))) {
        qWarning() << "Updates: the download is not the signed one";
        m_Folder.reset();
        become(State::Available, Problem::Forged);
    }
    else if (reply->error() != QNetworkReply::NoError || !written) {
        qWarning() << "Updates:" << reply->error();
        m_Folder.reset();
        become(State::Available, Problem::Offline);
    }
    else {
        unpack();
    }
}

void Updater::unpack()
{
    become(State::Unpacking);
    // The folder is not deleted under the unpacking, even if the app quits: it goes with the last one that holds it
    const std::shared_ptr<QTemporaryDir> folder(std::move(m_Folder));
    const QPointer<Updater> self(this);
    QThreadPool::globalInstance()->start([self, folder, archive = m_File.fileName(), identifier = m_Source.identifier, version = m_Version] {
        QString app;
        const bool good = AppSwap::unpack(archive, folder->path(), identifier, version, &app);
        QFile::remove(archive);
        QMetaObject::invokeMethod(qApp, [self, folder, app, good] {
            if (!self) {
                return;
            }
            self->m_Unpacked = folder;
            self->m_Fresh = app;
            self->become(good ? State::Ready : State::Available, good ? Problem::None : Problem::Forged);
        });
    });
}

bool Updater::install()
{
    if (m_State != State::Ready) {
        return false;
    }
    if (!AppSwap::swap(m_Source.app, m_Fresh)) {
        become(State::Ready, Problem::NotAllowed);
        return false;
    }
    // The old one can be taken back from the Trash
    AppSwap::throwAway(m_Fresh);
    m_Unpacked.reset();
    become(State::Restarting);
    AppSwap::openAfterExit(m_Source.app);
    emit installed();
    return true;
}

void Updater::openDownloadPage()
{
    QDesktopServices::openUrl(QUrl("https://github.com/ImperialCrise/blackglass/releases"));
}

void Updater::openPermission()
{
    QDesktopServices::openUrl(QUrl("x-apple.systempreferences:com.apple.preference.security?Privacy_AppBundles"));
}

#ifndef Q_OS_DARWIN
// Elsewhere than on Mac, the app is never replaced
QString AppSwap::bundle() { return QString(); }
bool AppSwap::isHiddenCopy(const QString&) { return false; }
QString AppSwap::roomNextTo(const QString&) { return QDir::tempPath(); }
bool AppSwap::unpack(const QString&, const QString&, const QString&, const QString&, QString*) { return false; }
bool AppSwap::swap(const QString&, const QString&) { return false; }
void AppSwap::throwAway(const QString&) {}
void AppSwap::openAfterExit(const QString&) {}
#endif
