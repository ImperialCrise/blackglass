// Makes the Mac's real link talk to the PC's real relay (built with --features trial).
// Usage: link <trial identity folder> [discreet | slow <port>]. "discreet" leaves the Windows cursor alone,
// "slow" only sends a file through slow.py: it has to survive a transfer longer than every silence limit.
#include "../../app/streaming/relay/relaylink.h"
#include "../../app/streaming/relay/screenshotwatcher.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QMutex>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtEndian>
#include <cstdio>

static const quint16 TEST_PORT = 48120; // alongside the installed relay
static int s_Failures = 0;
static void check(const char* name, bool good)
{
    std::printf("%s %s\n", good ? "ok  " : "KO  ", name);
    s_Failures += !good;
}

template <typename Test> static bool waitFor(Test test, int limit = 4000)
{
    QElapsedTimer timer;
    timer.start();
    while (!test() && timer.elapsed() < limit) QThread::msleep(10);
    return test();
}

static QByteArray load(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv); // no exec(): as during a real connection
    const QString dir = QString::fromLocal8Bit(argv[1]) + "/";
    auto identity = [&](const char* pc, const char* mac) {
        return RelayLink::Identity {QSslCertificate(load(dir + pc)), QSslCertificate(load(dir + mac + ".crt")),
                                    QSslKey(load(dir + mac + ".key"), QSsl::Rsa)};
    };

    std::atomic<int> connections {0}, wanted {0}, cursor {-1}, files {0}, failed {0};
    RelayLink::Events events;
    events.connection = [&](bool connected) { connected ? connections++ : connections--; };
    std::atomic<bool> micWanted {false};
    QMutex micLock;
    QString micApp;
    events.micApp = [&](const QString& name) { QMutexLocker locker(&micLock); micApp = name; };
    events.wanted = [&](bool mic, bool) { micWanted = mic; wanted++; };
    events.cursor = [&](int shape) { cursor = shape; };
    std::atomic<bool> usbMouse {false};
    events.usbMouse = [&](bool plugged) { usbMouse = plugged; };
    std::atomic<int> games {0}, clips {0};
    QMutex clipLock;
    int clipKind = -1;
    QByteArray clip;
    events.game = [&](bool) { games++; };
    std::atomic<int> room {0}, roomAgain {0};
    events.makeRoom = [&](bool wanted) { if (wanted) room = 1; else if (room) roomAgain = 1; };
    events.clip = [&](int kind, const QByteArray& content) { QMutexLocker locker(&clipLock); clipKind = kind; clip = content; clips++; };
    events.file = [&](const QString&, bool, bool sent) { sent ? files++ : failed++; };

    QMutex newsLock;
    QVector<QJsonObject> news;
    QStringList received;
    events.news = [&](const QJsonObject& one) { QMutexLocker locker(&newsLock); news.append(one); };
    events.received = [&](const QString& path) { QMutexLocker locker(&newsLock); received.append(path); };
    auto told = [&](const char* kind) {
        QMutexLocker locker(&newsLock);
        return std::count_if(news.begin(), news.end(), [&](const QJsonObject& one) { return one["kind"] == kind; });
    };

    if (argc > 3 && QByteArray(argv[2]) == "slow") {
        QTemporaryDir downloads;
        const QByteArray content(40 * 1000 * 1000, 'b');
        QDir(dir).mkpath("to-mac");
        QFile out(dir + "to-mac/slow.dat");
        if (out.open(QIODevice::WriteOnly)) out.write(content);
        out.close();
        RelayLink link("127.0.0.1", quint16(atoi(argv[3])), identity("cacert.pem", "mac"), events);
        link.setInbox(downloads.path(), [](const QString&) {});
        link.setWishes({{"files", true}});
        QElapsedTimer transfer;
        transfer.start();
        link.start();
        const bool arrived = waitFor([&] { QMutexLocker locker(&newsLock); return !received.isEmpty(); }, 25000);
        std::printf("     40 MB in %lld ms\n", (long long)transfer.elapsed());
        check("a long transfer goes to its end", arrived && load(downloads.filePath("slow.dat")) == content);
        QThread::msleep(300);
        QDir(dir + "to-mac").removeRecursively(); // made by this trial
        return s_Failures != 0;
    }

    check("harmless names", RelayLink::safeName("../../.ssh/a:b\n") == "_.._.ssh_a_b_" && RelayLink::safeName("...") == "file" &&
                            RelayLink::safeName(QString::fromUtf8("Été 2.pdf")) == QString::fromUtf8("Été 2.pdf"));
    check("signature recognized", RelayLink::isSignedBy(QSslCertificate(load(dir + "companion.crt")), QSslCertificate(load(dir + "cacert.pem"))));
    check("fake signature refused", !RelayLink::isSignedBy(QSslCertificate(load(dir + "companion.crt")), QSslCertificate(load(dir + "intrus.crt"))));
    check("empty certificate refused", !RelayLink::isSignedBy(QSslCertificate(), QSslCertificate()));

    {
        RelayLink link("127.0.0.1", TEST_PORT, identity("cacert.pem", "intrus"), events);
        link.start();
        check("unknown Mac: no connection", !waitFor([&] { return connections != 0; }, 1500));
    }
    {
        RelayLink link("127.0.0.1", TEST_PORT, identity("intrus.crt", "mac"), events);
        link.start();
        check("fake PC: no connection", !waitFor([&] { return connections != 0; }, 1500));
    }
    {
        RelayLink link("127.0.0.1", TEST_PORT, identity("cacert.pem", "mac"), events);
        const bool discreet = argc > 2;
        link.setCursorOnMac(!discreet);
        link.start();
        check("connected", waitFor([&] { return connections == 1; }));
        if (!discreet) check("cursor shape received", waitFor([&] { return cursor >= 0; }));
        link.setCursorOnMac(false);

        // The trial relay has its own clipboard, and "echo" copies into it as an application would
        check("PC state received", waitFor([&] { return games > 0; }));
        const QByteArray sentence = QString::fromUtf8("Été\n2 lignes 👍").toUtf8();
        link.sendClip(RelayLink::ClipText, "echo lost");
        check("clipboard off at first", !waitFor([&] { return clips > 0; }, 1500));
        link.setClipboardShared(true);
        link.sendClip(RelayLink::ClipText, "echo " + sentence);
        check("text copied on the PC received", waitFor([&] { return clips == 1; }) && clipKind == RelayLink::ClipText && clip == sentence);
        link.sendClip(RelayLink::ClipText, "simple");
        link.sendClip(RelayLink::ClipText, "secret");
        check("neither echo nor password sent back", !waitFor([&] { return clips > 1; }, 800));
        link.sendClip(RelayLink::ClipText, "image");
        check("image copied on the PC received", waitFor([&] { return clips == 2; }) && clipKind == RelayLink::ClipPicture && clip.startsWith("\x89PNG"));
        const QByteArray large = QByteArray("echo ") + QByteArray(9 * 1000 * 1000, 'a') + "end";
        QElapsedTimer transfer;
        transfer.start();
        link.sendClip(RelayLink::ClipText, large);
        check("large text there and back", waitFor([&] { return clips == 3; }, 10000) && clip == large.mid(5));
        std::printf("     clipboard: 9 MB there and back in %lld ms\n", (long long)transfer.elapsed());
        link.sendClip(RelayLink::ClipText, QByteArray(RelayLink::MAX_CLIP + 1, 'a'));

        // A screenshot appears in the watched folder, with a decomposed accent as on a Mac
        QTemporaryDir desktop;
        const QString name = QString::fromUtf8("Capture d’e\u0301cran.dat");
        QByteArray big(40 * 1000 * 1000, 0);
        for (int i = 0; i < big.size(); i += 7) big[i] = char(i >> 3);
        QFile shot(desktop.filePath(name));
        if (shot.open(QIODevice::WriteOnly)) shot.write(big);
        shot.close();
        link.sendFile(shot.fileName(), false);
        link.sendFile(desktop.filePath("absent.txt"), false);
        check("large file arrived", waitFor([&] { return files == 1; }, 20000));
        check("missing file reported", waitFor([&] { return failed == 1; }));
        check("identical content, accent recomposed", load(dir + "desktop/" + name.normalized(QString::NormalizationForm_C)) == big);

        // What the PC tells, only once asked
        check("no news without asking", told("health") == 0);
        QTemporaryDir downloads;
        int finished = 0;
        link.setInbox(downloads.path(), [&](const QString& path) { finished += path.endsWith(".blackglass"); });
        QDir(dir).mkpath("to-mac");
        QFile already(downloads.filePath("Report.final.pdf"));
        if (already.open(QIODevice::WriteOnly)) already.write("mine");
        already.close();
        for (const auto& [file, content] : {std::pair {QString("Report.final.pdf"), QByteArray("from the PC")}, {QString::fromUtf8("Été.dat"), big}, {QString("empty.txt"), QByteArray()}}) {
            QFile out(dir + "to-mac/" + file);
            if (out.open(QIODevice::WriteOnly)) out.write(content);
        }
        link.setWishes({{"health", true}, {"files", true}});
        check("state of the PC received", waitFor([&] { return told("health") >= 2; }));
        {
            QMutexLocker locker(&newsLock);
            const QJsonObject health = news.isEmpty() ? QJsonObject() : news.last();
            check("figures make sense", health["processor"].toInt(-1) >= 0 && health["memory"].toArray().size() == 2);
        }
        check("files of the PC arrived", waitFor([&] { QMutexLocker locker(&newsLock); return received.size() == 3; }, 20000));
        check("nothing overwritten", load(downloads.filePath("Report.final.pdf")) == "mine" && load(downloads.filePath("Report.final 2.pdf")) == "from the PC");
        check("large and empty files intact", load(downloads.filePath(QString::fromUtf8("Été.dat"))) == big && QFileInfo(downloads.filePath("empty.txt")).size() == 0);
        check("each one prepared, no leftovers", finished == 3 && QDir(downloads.path()).entryList(QDir::Files | QDir::Hidden).size() == 4);
        check("put away on the PC, not deleted", waitFor([&] { return QDir(dir + "to-mac").entryList(QDir::Files).isEmpty(); }) &&
                                                   QDir(dir + "to-mac").entryList(QDir::Dirs | QDir::NoDotAndDotDot).size() == 1);
        QDir(dir + "to-mac").removeRecursively(); // made by this trial
        link.setWishes({{"lock", true}});
        QThread::msleep(300);
        const auto before = told("health");
        QThread::msleep(1500);
        check("news stop when no longer wanted", told("health") - before <= 1);

        std::atomic<int> found {0};
        QMutex lock;
        QString path;
        {
            ScreenshotWatcher watcher(desktop.path(), [](const QString& file) { return file.contains("Capture"); },
                                      [&](const QString& file) { QMutexLocker locker(&lock); path = file; found++; });
            QThread::msleep(300);
            for (const char* file : {"Capture 1.png", "photo.png", ".Capture 2.png", "Capture 3.mov"}) {
                QFile out(desktop.filePath(file));
                if (out.open(QIODevice::WriteOnly)) out.write("x");
            }
            waitFor([&] { return found > 1; }, 900);
        }
        check("only the screenshot is detected", found == 1 && path.endsWith("Capture 1.png"));

        // Plays the USB driver's part: plugs in the mouse, then reads its movements
        check("no USB mouse without a driver", !usbMouse);
        QTcpSocket driver;
        driver.connectToHost("127.0.0.1", TEST_PORT + 1);
        driver.waitForConnected(2000);
        const QByteArray import = QByteArray::fromHex("0111800300000000") + QByteArray("1-1").leftJustified(32, 0);
        auto take = [&](int size) {
            while (driver.bytesAvailable() < size && driver.waitForReadyRead(2000)) {}
            return driver.read(size);
        };
        driver.write(import);
        check("USB mouse off: nothing to plug in", take(320) == QByteArray::fromHex("0111000300000004"));
        driver.close();
        link.setUsbMouseWanted(true);
        QThread::msleep(300);
        driver.connectToHost("127.0.0.1", TEST_PORT + 1);
        driver.waitForConnected(2000);
        driver.write(import);
        check("USB mouse lent to the driver", take(320).size() == 320);
        quint32 number = 0;
        auto ask = [&] {
            QByteArray request(48, 0);
            const quint32 words[] = {1, ++number, 0x10001, 1, 1, 0, 9};
            for (int i = 0; i < 7; i++) qToBigEndian(words[i], request.data() + i * 4);
            driver.write(request);
            driver.flush();
        };
        auto report = [](quint8 buttons, qint16 x, qint16 y, qint16 wheel) {
            QByteArray bytes(9, 0);
            bytes[0] = buttons;
            qToLittleEndian(x, bytes.data() + 1);
            qToLittleEndian(y, bytes.data() + 3);
            qToLittleEndian(wheel, bytes.data() + 5);
            return bytes;
        };
        ask();
        check("USB mouse announced to the Mac", waitFor([&] { return usbMouse.load(); }));
        link.sendMouse(0, 12, -5, 0, 0);
        check("movement received", take(57).mid(48) == report(0, 12, -5, 0));
        ask();
        link.sendMouse(1, 0, 0, 0, 0);
        check("click received", take(57).mid(48) == report(1, 0, 0, 0));

        // A thousand movements: nothing gets lost, and the one-way delay stays short
        QElapsedTimer clock;
        qint64 worst = 0, total = 0, sum = 0;
        for (int i = 0; i < 1000; i++) {
            ask();
            clock.start();
            link.sendMouse(1, 3, 0, 0, 0);
            QByteArray answer = take(57);
            const qint64 spent = clock.nsecsElapsed() / 1000;
            worst = qMax(worst, spent);
            total += spent;
            sum += answer.size() == 57 ? qFromLittleEndian<qint16>(answer.constData() + 49) : 0;
        }
        std::printf("     mouse: %.2f ms on average, %.2f ms at worst\n", total / 1e6, worst / 1e3);
        check("no movement lost", sum == 3000);

        QThread::msleep(7500);
        check("mouse held without moving", usbMouse);
        ask();
        driver.waitForBytesWritten(500);
        link.setUsbMouseWanted(false);
        check("mouse turned off on the Mac", waitFor([&] { return !usbMouse; }));
        check("mouse removed from the PC", driver.state() == QAbstractSocket::UnconnectedState || driver.waitForDisconnected(2000));
        if (qEnvironmentVariableIsSet("ROOM")) {
            // A bar was shown for a moment at the top of the PC screen
            check("bar behind the notch noticed, then gone", waitFor([&] { return room && roomAgain; }));
        }
        if (qEnvironmentVariableIsSet("LISTENER")) {
            // Some Windows program listens to the cable, and the companion has BLACKGLASS_COMPANION_TEST_MIC
            check("the PC says who listens to the mic", waitFor([&] {
                QMutexLocker locker(&micLock);
                return micWanted && !micApp.isEmpty();
            }));
            std::printf("     listener: \"%s\", mic %s\n", qPrintable(micApp), micWanted ? "wanted" : "not wanted");
        }
        check("link held without sending anything", connections == 1 && wanted > 6);
        link.sayGoodbye();
        link.stop();
        // The trial only writes it down
        check("Windows locks after a goodbye", waitFor([&] { return load(dir + "Blackglass Companion/companion.log").contains("would be locked"); }, 6000));
    }
    std::printf(s_Failures ? "%d failure(s)\n" : "Link: all good\n", s_Failures);
    return s_Failures != 0;
}
