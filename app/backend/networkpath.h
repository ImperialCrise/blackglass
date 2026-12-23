#pragma once

#include <QHostAddress>
#include <QList>
#include <QPair>
#include <QString>

// How the Mac reaches a PC: on the same network, or from further away
struct NetworkPath
{
    QString interface; // such as en0, empty when unknown
    bool vpn = false;
    bool away = false; // a lighter picture suits it better

    static NetworkPath to(const QString& address);

    // subnets: address and prefix length of the interface used
    static NetworkPath judge(const QHostAddress& pc, const QString& interface, const QList<QPair<QHostAddress, int>>& subnets);
};
