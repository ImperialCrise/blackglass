#pragma once

#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>

#include <functional>

// Wakes the PC through the Freebox OS API. Useful away from home: a Wake-on-LAN
// packet does not cross the VPN, but the Freebox can send it itself.
class FreeboxWaker : public QObject
{
    Q_OBJECT

    Q_PROPERTY(bool linked READ isLinked NOTIFY linkedChanged)
    Q_PROPERTY(bool linking READ isLinking NOTIFY linkingChanged)

public:
    explicit FreeboxWaker(QObject* parent = nullptr);

    bool isLinked() const { return m_Linked; }
    bool isLinking() const { return m_Linking; }

    // Requests permission, to be approved on the Freebox screen (local network only)
    Q_INVOKABLE void link();
    Q_INVOKABLE void unlink();
    Q_INVOKABLE void wake(const QString& mac);

signals:
    void linkedChanged();
    void linkingChanged();
    void wakeSent();
    void failed(const QString& message);

private:
    using Callback = std::function<void(const QJsonObject& result)>;
    using ErrorCallback = std::function<void(const QString& message)>;

    void discover(const std::function<void(const QString& baseUrl)>& done, const ErrorCallback& error);
    void call(const QString& url, const QJsonObject* body, const QString& session,
              const Callback& done, const ErrorCallback& error);
    void pollAuthorization(const QString& baseUrl, int trackId, const QString& token, int attemptsLeft);
    void setLinking(bool linking);

    QNetworkAccessManager m_Network;
    bool m_Linked;
    QString m_AppToken; // Empty until it has been used
    QString m_BoxUid; // Identifier of the Freebox that answers
    bool m_Linking = false;
};
