#pragma once

#include <QObject>
#include <QString>

// The app's place on the Mac: Touch ID, opening at login, staying in the menu bar
class MacDesk : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool canAuthenticate READ canAuthenticate CONSTANT)
    Q_PROPERTY(bool openAtLogin READ openAtLogin WRITE setOpenAtLogin NOTIFY openAtLoginChanged)
    // macOS has just opened the app along with the session, nobody asked to see it
    Q_PROPERTY(bool openedByLogin READ openedByLogin CONSTANT)
    // Cmd + Q, or the Mac shutting down: closing the window must not keep the app
    Q_PROPERTY(bool quitting MEMBER m_Quitting NOTIFY quittingChanged)

public:
    explicit MacDesk(QObject* parent = nullptr);

    bool canAuthenticate() const;
    bool openAtLogin() const;
    void setOpenAtLogin(bool open);
    bool openedByLogin() const;

    // macOS shows: "Blackglass" is trying to <reason>. Touch ID, Apple Watch or the password of the Mac.
    Q_INVOKABLE void authenticate(const QString& reason);

    Q_INVOKABLE bool threeFingersTaken() const;
    Q_INVOKABLE void openTrackpadSettings();

    bool eventFilter(QObject* target, QEvent* event) override;

signals:
    void authenticated(bool allowed);
    void openAtLoginChanged();
    void quittingChanged();

private:
    bool m_Quitting = false;
};
