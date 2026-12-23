#include "screenshotwatcher.h"

#include <QDir>
#include <QFileInfo>
#include <QTimer>

ScreenshotWatcher::ScreenshotWatcher(const QString& folder, Check isScreenshot, Found found)
    : m_Folder(folder),
      m_IsScreenshot(isScreenshot),
      m_Found(found),
      m_Start(QDateTime::currentDateTime()),
      m_Watcher(new QFileSystemWatcher)
{
    m_Thread.setObjectName("Captures");
    m_Watcher->moveToThread(&m_Thread);
    QObject::connect(m_Watcher, &QFileSystemWatcher::directoryChanged, m_Watcher, [this] {
        // The "screenshot" mark may arrive just after the file
        scan();
        QTimer::singleShot(400, m_Watcher, [this] { scan(); });
    });
    m_Thread.start();
    QMetaObject::invokeMethod(m_Watcher, [this] { m_Watcher->addPath(m_Folder); }, Qt::QueuedConnection);
}

ScreenshotWatcher::~ScreenshotWatcher()
{
    m_Watcher->deleteLater();
    m_Thread.quit();
    m_Thread.wait();
}

void ScreenshotWatcher::scan()
{
    static const QSet<QString> pictures = {"png", "jpg", "jpeg", "heic", "tiff", "gif"};
    const QFileInfoList files = QDir(m_Folder).entryInfoList(QDir::Files | QDir::NoSymLinks, QDir::Time);
    for (const QFileInfo& file : files) {
        if (file.lastModified() < m_Start) {
            break; // sorted from newest to oldest
        }
        const QString path = file.absoluteFilePath();
        if (!file.isHidden() && file.size() > 0 && !m_Seen.contains(path) &&
                pictures.contains(file.suffix().toLower()) && m_IsScreenshot(path)) {
            m_Seen.insert(path);
            m_Found(path);
        }
    }
}
