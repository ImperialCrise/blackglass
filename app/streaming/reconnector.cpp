#include "reconnector.h"
#include "backend/computermanager.h"

#include <QNetworkAccessManager>
#include <QQmlEngine>

static const int GIVE_UP_AFTER_MS = 5 * 60 * 1000;
static const int PAUSE_MS = 1000;

HostProbeThread::HostProbeThread(QSharedPointer<NvComputer> computer, QDeadlineTimer deadline)
    : m_Computer(computer),
      m_Deadline(deadline)
{
    setObjectName("Reconnexion");
}

void HostProbeThread::run()
{
    QNetworkAccessManager network;
    while (!m_Deadline.hasExpired()) {
        // The network just dropped, or the previous attempt failed: give it a moment
        msleep(PAUSE_MS);

        // All known addresses: we may have left home and gone through the VPN
        const QVector<NvAddress> addresses = m_Computer->uniqueAddresses();
        for (const NvAddress& address : addresses) {
            if (isInterruptionRequested()) {
                return;
            }
            bool changed;
            if (ComputerManager::pollComputer(nullptr, m_Computer, &network, address, changed)) {
                emit finishedProbing(true);
                return;
            }
        }
    }
    emit finishedProbing(false);
}

Reconnector::~Reconnector()
{
    cancel();
}

void Reconnector::start(Session* lost)
{
    cancel();
    if (lost == nullptr) {
        qWarning() << "The lost session is already gone";
        emit gaveUp();
        return;
    }

    // A connection that held well gives the next one its full time again
    if (!m_Started || lost->ranWell()) {
        m_Started = true;
        m_Deadline = QDeadlineTimer(GIVE_UP_AFTER_MS);
    }

    m_Computer = lost->computer();
    m_Next = lost->createSuccessor();

    // The old session is still closing in the background and would block the next one
    connect(lost, &QObject::destroyed, this, &Reconnector::probe);
}

void Reconnector::probe()
{
    if (!m_Next || m_Probe) {
        return;
    }

    HostProbeThread* thread = new HostProbeThread(m_Computer, m_Deadline);
    m_Probe = thread;
    connect(m_Probe, &HostProbeThread::finishedProbing, this, [this, thread](bool answered) {
        if (m_Probe != thread || !m_Next) {
            return;
        }
        m_Probe = nullptr;
        if (answered) {
            Session* next = m_Next;
            m_Next = nullptr;
            QQmlEngine::setObjectOwnership(next, QQmlEngine::JavaScriptOwnership);
            emit ready(next);
        }
        else {
            cancel();
            emit gaveUp();
        }
    });
    connect(m_Probe, &QThread::finished, m_Probe, &QObject::deleteLater);
    m_Probe->start(QThread::LowPriority);
}

void Reconnector::cancel()
{
    if (m_Probe) {
        // It stops by itself after the current request
        m_Probe->disconnect(this);
        m_Probe->requestInterruption();
        m_Probe = nullptr;
    }
    delete m_Next.data();
}
