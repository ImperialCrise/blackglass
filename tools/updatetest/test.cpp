// Real updates from a small local server: a good one, and all those that must be refused.
// Usage: test <server address> <public key> <app to replace>. The last case replaces it, on Mac.
#include "../../app/backend/updater.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QGuiApplication>
#include <QTimer>
#include <cstdio>

using State = Updater::State;
using Problem = Updater::Problem;

static int s_Failures = 0;
static QString s_Server;
static Updater::Source s_Source;

static void check(bool good, const QString& what)
{
    std::printf("%s %s\n", good ? "good  " : "FAILED", qPrintable(what));
    std::fflush(stdout);
    s_Failures += !good;
}

static void settle(Updater& updater, int milliseconds = 60000)
{
    QEventLoop loop;
    auto look = [&] {
        const State state = updater.state();
        if (state != State::Checking && state != State::Downloading && state != State::Unpacking) {
            loop.quit();
        }
    };
    QObject::connect(&updater, &Updater::changed, &loop, look, Qt::QueuedConnection);
    QTimer::singleShot(0, &loop, look);
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

static Updater* open(const QString& feed)
{
    Updater::Source source = s_Source;
    source.feed = QUrl(s_Server + feed + ".json");
    Updater* updater = new Updater(source, qApp);
    updater->check(true);
    settle(*updater);
    return updater;
}

static void sees(const QString& feed, State state, Problem problem)
{
    Updater* updater = open(feed);
    check(updater->state() == state && updater->problem() == problem,
          QString("list \"%1\": state %2, problem %3").arg(feed).arg(int(updater->state())).arg(int(updater->problem())));
    delete updater;
}

static void refuses(const QString& feed, Problem problem)
{
    Updater* updater = open(feed);
    const bool offered = updater->isAvailable();
    updater->download();
    settle(*updater);
    check(offered && updater->state() == State::Available && updater->problem() == problem && !updater->install(),
          QString("download \"%1\" refused: offered %2, state %3, problem %4").arg(feed).arg(offered).arg(int(updater->state())).arg(int(updater->problem())));
    delete updater;
}

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    const QStringList arguments = app.arguments();
    s_Server = arguments[1];
    s_Source.key = QByteArray::fromHex(arguments[2].toLatin1());
    s_Source.app = arguments[3];
    s_Source.downloads = s_Server;
    s_Source.current = "1.1.0";
    s_Source.processor = "arm64";
    s_Source.language = [] { return QStringLiteral("pt_BR"); };
    s_Source.system = QVersionNumber(15, 0);

    sees("good", State::Available, Problem::None);
    sees("same", State::UpToDate, Problem::None);
    sees("older", State::UpToDate, Problem::None);
    sees("elsewhere", State::UpToDate, Problem::None); // signed, but the download is not on our page
    sees("future", State::UpToDate, Problem::None); // for a later macOS
    sees("otherapp", State::UpToDate, Problem::None);
    sees("otherkey", State::Idle, Problem::Forged);
    sees("changed", State::Idle, Problem::Forged); // one word of the content
    sees("junk", State::Idle, Problem::Forged);
    {
        // Cut on the way, or refused once here, depending on how fast it comes
        const std::unique_ptr<Updater> updater(open("huge"));
        check(updater->state() == State::Idle && updater->problem() != Problem::None, "a huge list is refused");
    }
    sees("missing", State::Idle, Problem::Offline);
    refuses("altered", Problem::Forged); // same size, one byte changed
    refuses("short", Problem::Forged);
    refuses("long", Problem::Forged);
    refuses("gone", Problem::Offline);

#ifdef Q_OS_DARWIN
    {
        Updater::Source nowhere = s_Source;
        nowhere.app = "/private/var/folders/x/AppTranslocation/y/d/Blackglass.app";
        nowhere.feed = QUrl(s_Server + "good.json");
        Updater updater(nowhere);
        updater.check(true);
        settle(updater);
        updater.download();
        check(updater.problem() == Problem::BadPlace, "the hidden copy of macOS is not replaced");
    }
    refuses("otherversion", Problem::Forged); // the archive is not the version announced
    refuses("broken", Problem::Forged); // a file changed after the app was sealed
#endif

    Updater* updater = open("good");
    check(updater->notes() == QStringList {"Um", "Dois"}, "what is new: " + updater->notes().join(" / "));
    int steps = 0;
    QObject::connect(updater, &Updater::progressed, [&] { steps++; });
    QElapsedTimer time;
    time.start();
    updater->download();
    check(updater->state() == State::Downloading, "downloading");
    updater->check(true);
    check(updater->state() == State::Downloading, "looking again does not disturb a download");
    settle(*updater);
#ifdef Q_OS_DARWIN
    check(updater->state() == State::Ready && updater->progress() == 1 && steps > 1,
          QString("ready in %1 ms, problem %2").arg(time.elapsed()).arg(int(updater->problem())));
    int done = 0;
    QObject::connect(updater, &Updater::installed, [&] { done++; });
    check(updater->install() && done == 1 && updater->state() == State::Restarting, "replaced");
    check(QFileInfo::exists(s_Source.app + "/Contents/MacOS/Blackglass"), "an app is in its place");
#else
    check(updater->progress() == 1 && steps > 1, "whole download"); // unpacking belongs to macOS
#endif
    delete updater;
    std::printf("Updates: %d failure(s)\n", s_Failures);
    return s_Failures;
}
