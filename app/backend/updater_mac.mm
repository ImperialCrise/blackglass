#include "updater.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QProcess>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <unistd.h>

#include <Foundation/Foundation.h>

static bool run(const QString& program, const QStringList& arguments)
{
    QProcess process;
    process.setStandardInputFile(QProcess::nullDevice());
    process.start(program, arguments);
    const bool good = process.waitForFinished(120000) && process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
    if (!good) {
        qWarning() << "Updates:" << program << process.exitCode() << process.readAllStandardError().left(400);
    }
    return good;
}

QString AppSwap::bundle()
{ @autoreleasepool {
    const QString path = QString::fromNSString(NSBundle.mainBundle.bundlePath);
    return path.endsWith(".app") ? path : QString();
}}

bool AppSwap::isHiddenCopy(const QString& app)
{
    return app.contains("/AppTranslocation/");
}

QString AppSwap::roomNextTo(const QString& app)
{ @autoreleasepool {
    if (access(QFile::encodeName(QFileInfo(app).path()).constData(), W_OK) != 0 || access(QFile::encodeName(app).constData(), W_OK) != 0) {
        return QString();
    }
    NSError* error = nil;
    NSURL* room = [NSFileManager.defaultManager URLForDirectory:NSItemReplacementDirectory inDomain:NSUserDomainMask
                                              appropriateForURL:[NSURL fileURLWithPath:app.toNSString()] create:YES error:&error];
    if (room == nil) {
        qWarning() << "Updates:" << QString::fromNSString(error.localizedDescription);
        return QString();
    }
    return QString::fromNSString(room.path);
}}

bool AppSwap::unpack(const QString& archive, const QString& folder, const QString& identifier, const QString& version, QString* app)
{ @autoreleasepool {
    const QString inside = folder + "/new";
    if (!QDir().mkpath(inside) || !run("/usr/bin/ditto", {"-x", "-k", archive, inside})) {
        return false;
    }
    *app = inside + "/Blackglass.app";
    NSDictionary* info = [NSDictionary dictionaryWithContentsOfFile:(*app + "/Contents/Info.plist").toNSString()];
    if (QFileInfo(*app).isSymLink() || QString::fromNSString([info objectForKey:@"CFBundleIdentifier"]) != identifier ||
            QString::fromNSString([info objectForKey:@"CFBundleShortVersionString"]) != version) {
        qWarning() << "Updates: the archive holds something else";
        return false;
    }
    return run("/usr/bin/codesign", {"--verify", "--deep", "--strict", *app});
}}

bool AppSwap::swap(const QString& app, const QString& fresh)
{
    // In one step: whatever happens, there is always a whole app in its place
    if (renamex_np(QFile::encodeName(fresh).constData(), QFile::encodeName(app).constData(), RENAME_SWAP) == 0) {
        return true;
    }
    qWarning() << "Updates: the app could not be replaced:" << std::strerror(errno);
    return false;
}

void AppSwap::throwAway(const QString& app)
{ @autoreleasepool {
    NSError* error = nil;
    if (![NSFileManager.defaultManager trashItemAtURL:[NSURL fileURLWithPath:app.toNSString()] resultingItemURL:nil error:&error]) {
        qWarning() << "Updates:" << QString::fromNSString(error.localizedDescription); // deleted with its folder
    }
}}

void AppSwap::openAfterExit(const QString& app)
{
    QProcess::startDetached("/bin/sh", {"-c", "while /bin/kill -0 \"$1\" 2>/dev/null; do /bin/sleep 0.2; done; exec /usr/bin/open \"$2\"",
                                        "sh", QString::number(getpid()), app});
}
