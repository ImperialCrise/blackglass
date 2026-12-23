#include "macdesk.h"

#include "streaming/input/trackpadgestures.h"
#include "streaming/relay/macmedia.h"

#include <QCoreApplication>
#include <QEvent>

MacDesk::MacDesk(QObject* parent)
    : QObject(parent)
{
    qApp->installEventFilter(this);
}

bool MacDesk::eventFilter(QObject* target, QEvent* event)
{
    // Comes before the windows are asked to close
    if (target == qApp && event->type() == QEvent::Quit && !m_Quitting) {
        m_Quitting = true;
        emit quittingChanged();
    }
    return false;
}

void MacDesk::openTrackpadSettings()
{
    MacMedia::openSettings(MacMedia::SettingsPane::Trackpad);
}

#ifndef Q_OS_DARWIN
bool MacDesk::canAuthenticate() const { return false; }
bool MacDesk::openAtLogin() const { return false; }
void MacDesk::setOpenAtLogin(bool) {}
bool MacDesk::openedByLogin() const { return false; }
void MacDesk::authenticate(const QString&) { emit authenticated(true); }
bool MacDesk::threeFingersTaken() const { return false; }
#endif
