#include "formername.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

void adoptFormerName()
{
#ifdef Q_OS_DARWIN
    QSettings settings;
    settings.setFallbacksEnabled(false);
    if (settings.contains("formername")) {
        return;
    }
    settings.setValue("formername", true);

    // Without a certificate, the former app was never used. With a certificate here, this one already has been.
    QSettings former("imperial.fr", "Imperial");
    former.setFallbacksEnabled(false);
    if (!former.contains("certificate") || settings.contains("certificate")) {
        return;
    }
    const QStringList keys = former.allKeys();
    for (const QString& key : keys) {
        settings.setValue(key.startsWith("imperial/") ? "relay/" + key.mid(9) : key, former.value(key));
    }
    // The Freebox knows this app by its former identifier
    settings.setValue("freeboxapp", "fr.imperial.moonlight");

    const QString token = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/freebox";
    QDir().mkpath(QFileInfo(token).path());
    // The copy keeps the file's permissions: readable by its owner only
    QFile::copy(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/Imperial/Imperial/freebox", token);
#endif
}
