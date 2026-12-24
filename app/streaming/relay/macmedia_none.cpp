#include "macmedia.h"

// Elsewhere than on Mac, the relay is not used
MacMedia::MacMedia(const Events&) : d(nullptr) {}
MacMedia::~MacMedia() {}
bool MacMedia::isSupported() { return false; }
MacMedia::Access MacMedia::access(Device) { return Access::Denied; }
void MacMedia::requestAccess(Device, std::function<void(bool)>) {}
void MacMedia::startCamera() {}
void MacMedia::stopCamera() {}
void MacMedia::requestKeyframe() {}
qint64 MacMedia::clipboardNumber() { return 0; }
MacMedia::Copied MacMedia::readClipboard() { return Copied(); }
qint64 MacMedia::writeClipboard(const Copied&) { return 0; }
QByteArray MacMedia::toPng(const QByteArray&) { return QByteArray(); }
QString MacMedia::screenshotFolder() { return QString(); }
bool MacMedia::isScreenshot(const QString&) { return false; }
void MacMedia::chooseFiles(SDL_Window*, std::function<void(const QStringList&)>) {}
int MacMedia::wifiSignal(const QString&, bool, bool*) { return 0; }
void MacMedia::markDownloaded(const QString&) {}
void MacMedia::showInFinder(const QString&) {}
void MacMedia::openSettings(SettingsPane) {}
void MacMedia::notify(const QString&, const QString&) {}

MacMic::MacMic(std::function<void(const QByteArray&)>) : d(nullptr) {}
MacMic::~MacMic() {}
void MacMic::silence() {}
bool MacMic::start() { return false; }
void MacMic::stop() {}
bool MacMic::isOutdated(bool) const { return false; }
int MacMic::quietFor() const { return 0; }
