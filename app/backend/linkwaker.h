#pragma once

#include <QNetworkAccessManager>
#include <QObject>

// Wakes the PC by opening a link: Home Assistant, UpSnap or your own server, left on at home.
class LinkWaker : public QObject
{
    Q_OBJECT

public:
    explicit LinkWaker(QObject* parent = nullptr) : QObject(parent) {}

    // {mac} in the link is replaced by the address of the PC's network card
    Q_INVOKABLE void wake(const QString& link, const QString& mac);

signals:
    void failed(const QString& message);

private:
    void open(const QUrl& url, bool post);

    QNetworkAccessManager m_Network;
};
