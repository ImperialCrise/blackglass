#pragma once

#include <QDateTime>
#include <QFileSystemWatcher>
#include <QSet>
#include <QString>
#include <QThread>

#include <functional>

// Spots the screenshots macOS saves while connected, and only those.
// In its own thread: macOS may block it while asking for access to the folder.
class ScreenshotWatcher
{
public:
    using Check = std::function<bool(const QString& path)>;
    using Found = std::function<void(const QString& path)>;

    ScreenshotWatcher(const QString& folder, Check isScreenshot, Found found);
    ~ScreenshotWatcher();

private:
    void scan();

    const QString m_Folder;
    const Check m_IsScreenshot;
    const Found m_Found;
    const QDateTime m_Start;
    QSet<QString> m_Seen;
    QThread m_Thread;
    QFileSystemWatcher* m_Watcher;
};
