#pragma once

#include "session.h"

#include <QDeadlineTimer>
#include <QObject>
#include <QPointer>
#include <QSharedPointer>
#include <QThread>

// Polls the PC until it answers, without blocking the interface
class HostProbeThread : public QThread
{
    Q_OBJECT

public:
    HostProbeThread(QSharedPointer<NvComputer> computer, QDeadlineTimer deadline);

signals:
    void finishedProbing(bool answered);

private:
    void run() override;

    QSharedPointer<NvComputer> m_Computer;
    QDeadlineTimer m_Deadline;
};

// After a network outage, waits for the PC to answer then prepares an identical session.
class Reconnector : public QObject
{
    Q_OBJECT

public:
    explicit Reconnector(QObject* parent = nullptr) : QObject(parent) {}
    ~Reconnector() override;

    // Call as soon as the lost session ends, before it is destroyed
    Q_INVOKABLE void start(Session* lost);
    Q_INVOKABLE void cancel();

signals:
    void ready(Session* session);
    void gaveUp();

private:
    void probe();

    QSharedPointer<NvComputer> m_Computer;
    QPointer<Session> m_Next;
    QPointer<HostProbeThread> m_Probe;
    QDeadlineTimer m_Deadline;
    bool m_Started = false;
};
