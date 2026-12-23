#include "networkpath.h"

#include <QNetworkInterface>
#include <QUdpSocket>

NetworkPath NetworkPath::judge(const QHostAddress& pc, const QString& interface, const QList<QPair<QHostAddress, int>>& subnets)
{
    NetworkPath path;
    path.interface = interface;
    for (const char* tunnel : {"utun", "ipsec", "ppp", "tun", "tap", "wg"}) {
        path.vpn = path.vpn || interface.startsWith(QLatin1String(tunnel));
    }
    bool near = pc.isLoopback() || pc.isLinkLocal();
    for (const auto& subnet : subnets) {
        near = near || (subnet.second > 0 && pc.isInSubnet(subnet.first, subnet.second));
    }
    path.away = path.vpn || !near;
    return path;
}

NetworkPath NetworkPath::to(const QString& address)
{
    const QHostAddress pc(address);
    if (pc.isNull()) {
        return {};
    }
    // Nothing is sent: this only asks the system which way it would take
    QUdpSocket probe;
    probe.connectToHost(pc, 9);
    if (!probe.waitForConnected(200)) {
        return {};
    }
    const QHostAddress mine = probe.localAddress();
    for (const QNetworkInterface& interface : QNetworkInterface::allInterfaces()) {
        QList<QPair<QHostAddress, int>> subnets;
        bool used = false;
        for (const QNetworkAddressEntry& entry : interface.addressEntries()) {
            subnets.append({entry.ip(), entry.prefixLength()});
            used = used || entry.ip().isEqual(mine, QHostAddress::ConvertV4MappedToIPv4 | QHostAddress::ConvertUnspecifiedAddress);
        }
        if (used) {
            return judge(pc, interface.name(), subnets);
        }
    }
    return {};
}
