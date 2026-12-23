#include "freeboxwaker.h"
#include "settings/phrases.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMessageAuthenticationCode>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTimer>

#ifdef Q_OS_DARWIN
#include <Security/Security.h>
#endif

static const char* APP_ID = "io.github.imperialcrise.blackglass";

// Access granted on the Freebox stays tied to the identifier that requested it
static QString appId()
{
    return QSettings().value("freeboxapp", APP_ID).toString();
}
static const char* FREEBOX_HOST = "192.168.1.254";
static const int TIMEOUT_MS = 6000;

// The token grants access to the Freebox. It is stored in a file only the user can read,
// like the key that opens the PC. The Mac keychain would ask for the password on every version:
// without an Apple signature, it does not recognize the app from one update to the next.
namespace TokenStore {
static QString path()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/freebox";
}

static bool exists()
{
    return QFile::exists(path());
}

static bool save(const QString& token)
{
    QDir().mkpath(QFileInfo(path()).path());
    QSaveFile file(path());
    // Permissions are restricted before writing: the token is never readable by another account
    return file.open(QIODevice::WriteOnly) &&
            file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner) &&
            file.write(token.toUtf8()) >= 0 &&
            file.commit();
}

#ifdef Q_OS_DARWIN
static CFMutableDictionaryRef oldQuery()
{
    CFMutableDictionaryRef query = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                                             &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(query, kSecAttrService, CFSTR("Imperial Freebox"));
    CFDictionarySetValue(query, kSecAttrAccount, CFSTR("app_token"));
    return query;
}

static void forgetKeychain()
{
    CFMutableDictionaryRef query = oldQuery();
    SecItemDelete(query);
    CFRelease(query);
}

// Up to version 15 the token was in the keychain: it is moved out one last time
static QString moveFromKeychain()
{
    CFMutableDictionaryRef query = oldQuery();
    CFDictionarySetValue(query, kSecReturnData, kCFBooleanTrue);
    CFTypeRef data = nullptr;
    QString token;
    if (SecItemCopyMatching(query, &data) == errSecSuccess && data != nullptr) {
        token = QString::fromUtf8(QByteArray::fromCFData(static_cast<CFDataRef>(data)));
        CFRelease(data);
    }
    CFRelease(query);
    if (!token.isEmpty() && save(token)) {
        forgetKeychain();
    }
    return token;
}
#else
static void forgetKeychain() {}
static QString moveFromKeychain() { return QString(); }
#endif

static QString load()
{
    QFile file(path());
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : moveFromKeychain();
}

static void clear()
{
    QFile::remove(path());
    forgetKeychain();
}
}

static QString messageFor(const QString& code, const QString& fallback)
{
    if (code == "invalid_token") {
        return phrase("The Freebox no longer knows this Mac. Link it again in the settings.");
    }
    if (code == "insufficient_rights") {
        return phrase("The Freebox refuses to wake the PC. In Freebox OS, Access management, Applications, let the app change the settings.");
    }
    if (code == "denied_from_external_ip") {
        return phrase("To link the Freebox, the Mac has to be at home.");
    }
    if (code == "ratelimited") {
        return phrase("Too many attempts. Try again in a few minutes.");
    }
    return fallback.isEmpty() ? phrase("The Freebox returned an error.") : fallback;
}

// The Freebox does not answer: say what is really wrong, based on the networks the Mac is on
static QString unreachableMessage()
{
    bool vpn = false, homeLike = false;
    const QList<QHostAddress> addresses = QNetworkInterface::allAddresses();
    for (const QHostAddress& address : addresses) {
        vpn = vpn || address.isInSubnet(QHostAddress("192.168.27.0"), 24);
        homeLike = homeLike || address.isInSubnet(QHostAddress("192.168.1.0"), 24);
    }
    if (vpn) {
        return phrase("The VPN is on, but the Freebox does not answer through it. Check your connection, or turn the VPN off and on again.");
    }
    if (homeLike) {
        return phrase("The Freebox does not answer. At home, allow Blackglass in System Settings, Privacy & Security, Local Network. Away from home, turn on your VPN.");
    }
    return phrase("This Mac is not on your Freebox network. Turn on your VPN, then try again.");
}

FreeboxWaker::FreeboxWaker(QObject* parent)
    : QObject(parent),
      m_Linked(TokenStore::exists() || QSettings().contains("freeboxuid"))
{
}

void FreeboxWaker::setLinking(bool linking)
{
    if (m_Linking != linking) {
        m_Linking = linking;
        emit linkingChanged();
    }
}

void FreeboxWaker::discover(const std::function<void(const QString&)>& done, const ErrorCallback& error)
{
    QNetworkRequest request(QUrl(QString("http://%1/api_version").arg(FREEBOX_HOST)));
    request.setTransferTimeout(TIMEOUT_MS);
    QNetworkReply* reply = m_Network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, done, error]() {
        reply->deleteLater();
        QJsonObject info = QJsonDocument::fromJson(reply->readAll()).object();
        int major = info["api_version"].toString().section('.', 0, 0).toInt();
        QString basePath = info["api_base_url"].toString("/api/");
        // The path comes from the network: it must not be able to change the machine contacted.
        if (reply->error() != QNetworkReply::NoError || major == 0 || !basePath.startsWith('/')) {
            qWarning() << "Freebox:" << reply->errorString();
            error(unreachableMessage());
            return;
        }
        // Many networks use this address: once linked, only that Freebox is talked to.
        m_BoxUid = info["uid"].toString();
        QString knownUid = QSettings().value("freeboxuid").toString();
        if (isLinked() && !knownUid.isEmpty() && m_BoxUid != knownUid) {
            error(phrase("This is not your Freebox's network. Turn on your VPN."));
            return;
        }
        done(QString("http://%1%2v%3").arg(FREEBOX_HOST, basePath).arg(major));
    });
}

void FreeboxWaker::call(const QString& url, const QJsonObject* body, const QString& session,
                        const Callback& done, const ErrorCallback& error)
{
    QNetworkRequest request{QUrl(url)};
    request.setTransferTimeout(TIMEOUT_MS);
    if (!session.isEmpty()) {
        request.setRawHeader("X-Fbx-App-Auth", session.toUtf8());
    }

    QNetworkReply* reply;
    if (body != nullptr) {
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        reply = m_Network.post(request, QJsonDocument(*body).toJson(QJsonDocument::Compact));
    }
    else {
        reply = m_Network.get(request);
    }

    connect(reply, &QNetworkReply::finished, this, [reply, done, error]() {
        reply->deleteLater();
        // Refusals arrive as HTTP 403 with a JSON body: read the body before the HTTP code.
        QJsonObject answer = QJsonDocument::fromJson(reply->readAll()).object();
        if (answer["success"].toBool()) {
            done(answer["result"].toObject());
        }
        else {
            error(messageFor(answer["error_code"].toString(), answer["msg"].toString()));
        }
    });
}

void FreeboxWaker::link()
{
    if (m_Linking) {
        return;
    }
    setLinking(true);

    auto fail = [this](const QString& message) {
        setLinking(false);
        emit failed(message);
    };

    discover([this, fail](const QString& baseUrl) {
        QJsonObject body {
            {"app_id", APP_ID},
            {"app_name", "Blackglass"},
            {"app_version", "1.0"},
            {"device_name", QSysInfo::machineHostName()},
        };
        call(baseUrl + "/login/authorize/", &body, QString(), [this, baseUrl](const QJsonObject& result) {
            pollAuthorization(baseUrl, result["track_id"].toInt(), result["app_token"].toString(), 90);
        }, fail);
    }, fail);
}

void FreeboxWaker::pollAuthorization(const QString& baseUrl, int trackId, const QString& token, int attemptsLeft)
{
    auto fail = [this](const QString& message) {
        setLinking(false);
        emit failed(message);
    };

    call(QString("%1/login/authorize/%2").arg(baseUrl).arg(trackId), nullptr, QString(),
         [this, fail, baseUrl, trackId, token, attemptsLeft](const QJsonObject& result) {
        QString status = result["status"].toString();
        if (status == "granted") {
            if (!TokenStore::save(token)) {
                fail(phrase("Could not save the Freebox access on this Mac."));
                return;
            }
            m_AppToken = token;
            m_Linked = true;
            QSettings().setValue("freeboxuid", m_BoxUid);
            QSettings().setValue("freeboxapp", APP_ID);
            setLinking(false);
            emit linkedChanged();
        }
        else if (status == "pending" && attemptsLeft > 0) {
            QTimer::singleShot(1000, this, [this, baseUrl, trackId, token, attemptsLeft]() {
                pollAuthorization(baseUrl, trackId, token, attemptsLeft - 1);
            });
        }
        else if (status == "denied") {
            fail(phrase("The request was declined on the Freebox."));
        }
        else {
            fail(phrase("Nobody accepted the request on the Freebox in time. Try again."));
        }
    }, fail);
}

void FreeboxWaker::unlink()
{
    TokenStore::clear();
    QSettings().remove("freeboxuid");
    m_AppToken.clear();
    m_Linked = false;
    emit linkedChanged();
}

void FreeboxWaker::wake(const QString& mac)
{
    if (!isLinked()) {
        return;
    }

    auto fail = [this](const QString& message) { emit failed(message); };

    // Read only when needed, never at launch
    if (m_AppToken.isEmpty()) {
        m_AppToken = TokenStore::load();
    }
    if (m_AppToken.isEmpty()) {
        fail(phrase("The Freebox access is no longer on this Mac. Link it again in the settings."));
        return;
    }

    discover([this, mac, fail](const QString& baseUrl) {
        call(baseUrl + "/login/", nullptr, QString(), [this, baseUrl, mac, fail](const QJsonObject& login) {
            QByteArray password = QMessageAuthenticationCode::hash(login["challenge"].toString().toUtf8(),
                                                                   m_AppToken.toUtf8(),
                                                                   QCryptographicHash::Sha1).toHex();
            QJsonObject body {{"app_id", appId()}, {"password", QString::fromLatin1(password)}};
            call(baseUrl + "/login/session/", &body, QString(), [this, baseUrl, mac, fail](const QJsonObject& opened) {
                QString session = opened["session_token"].toString();
                auto logout = [this, baseUrl, session]() {
                    QJsonObject empty;
                    call(baseUrl + "/login/logout/", &empty, session, [](const QJsonObject&) {}, [](const QString&) {});
                };
                QJsonObject wol {{"mac", mac}, {"password", ""}};
                call(baseUrl + "/lan/wol/pub/", &wol, session, [this, logout](const QJsonObject&) {
                    logout();
                    emit wakeSent();
                }, [fail, logout](const QString& message) {
                    logout();
                    fail(message);
                });
            }, fail);
        }, fail);
    }, fail);
}
