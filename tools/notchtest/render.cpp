// Draws the notch menu at several moments, with no Mac or connection.
// Usage: render <folder> <font.ttf>...   (BLACKGLASS_LANGUAGE=de for a language other than English)
#include "../../app/settings/phrases.h"
#include "../../app/streaming/menu/notchmenu.h"

#include <QElapsedTimer>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QPainter>
#include <cstdio>

static QImage onDesktop(NotchMenu& menu, double notch = 0)
{
    const int width = 1280, height = 500;
    QImage image(width * 2, height * 2, QImage::Format_ARGB32_Premultiplied);
    QPainter painter(&image);
    QLinearGradient sky(0, 0, width * 2, height * 2);
    sky.setColorAt(0, QColor("#3b6fb5"));
    sky.setColorAt(0.55, QColor("#8fb7dd"));
    sky.setColorAt(1, QColor("#e9c7a6"));
    painter.fillRect(image.rect(), sky);
    painter.setBrush(Qt::black);
    painter.setPen(Qt::NoPen);
    const QRectF area = menu.visibleArea();
    painter.drawImage(QPointF(width - NotchMenu::CANVAS_WIDTH, 0) + area.topLeft() * 2, menu.render(2, area));
    if (notch > 0) {
        // The real notch, where there is no screen
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setBrush(QColor("#ff00c8"));
        painter.drawRoundedRect(QRectF(width - notch, -40, notch * 2, 64 + 40), 20, 20);
    }
    return image;
}

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    QString family;
    for (int i = 2; i < argc; i++) {
        family = QFontDatabase::applicationFontFamilies(QFontDatabase::addApplicationFont(argv[i])).value(0);
    }
    app.setFont(QFont(family));
    PhraseBook book;
    if (book.open(qEnvironmentVariable("BLACKGLASS_LANGUAGE"))) app.installTranslator(&book);
    QString dir = QString::fromLocal8Bit(argv[1]) + "/";

    NotchMenu menu;
    menu.setStatus({"Gaming PC", "2560 × 1600, 60 fps", true, false, false, true, true, true, true, true, true, true});
    const int samples[] = {4, 5, 4, 4, 6, 5, 4, 9, 5, 4, 4, 5, 4, 7, 4, 4, 5, 4, 11, 6, 4, 4, 5, 4, 4, 5, 4, 4};
    for (int value : samples) menu.addLatency(value);

    menu.peek(0.7);
    for (int i = 0; i < 30; i++) menu.advance(1 / 60.0);
    onDesktop(menu).save(dir + "notch-0-peek.png");

    menu.open();
    int frame = 0;
    for (; frame < 10; frame++) menu.advance(1 / 60.0);
    onDesktop(menu).save(dir + "notch-1-opening.png");
    for (; menu.isAnimating() && frame < 600; frame++) menu.advance(1 / 60.0);
    std::printf("opened in %d ms\n", frame * 1000 / 60);

    menu.pointerMoved(menu.centerOf(NotchMenu::Action::MouseGame));
    for (int i = 0; i < 20; i++) menu.advance(1 / 60.0);
    onDesktop(menu).save(dir + "notch-2-small.png");
    menu.toggleMore();
    for (int i = 0; i < 90; i++) menu.advance(1 / 60.0);
    menu.pointerMoved(menu.centerOf(NotchMenu::Action::TaskView));
    for (int i = 0; i < 20; i++) menu.advance(1 / 60.0);
    onDesktop(menu).save(dir + "notch-2-open.png");

    menu.setStatus({"Gaming PC", "2560 × 1600, 60 fps", false, true, true, false});
    for (int i = 0; i < 28; i++) menu.addLatency(20 + (i * 37) % 45);
    menu.pointerMoved(menu.centerOf(NotchMenu::Action::Quit));
    for (int i = 0; i < 20; i++) menu.advance(1 / 60.0);
    onDesktop(menu).save(dir + "notch-3-quit.png");

    menu.hideNow();
    menu.setNotch(162, 32);
    menu.announce(phrase("Screenshot ready to paste in Windows"));
    for (int i = 0; i < 60; i++) menu.advance(1 / 60.0);
    onDesktop(menu).save(dir + "notch-4-message.png");
    menu.setNotch(162, 0);
    menu.open();
    for (int i = 0; i < 90; i++) menu.advance(1 / 60.0);


    // With the MacBook notch: at rest, on a slow network, swelling, then open
    menu.hideNow();
    NotchMenu::Status status {"Gaming PC", "2560 × 1664, 60 fps", true, false, false, true, true, true, true, true};
    status.fps = 60;
    menu.setStatus(status);
    menu.setNotch(162, 32);
    for (int value : samples) menu.addLatency(value);
    auto run = [&](int frames) { for (int i = 0; i < frames; i++) menu.advance(1 / 60.0); };
    run(5); onDesktop(menu, 162).save(dir + "notch-5-emerging.png");
    run(90); onDesktop(menu, 162).save(dir + "notch-6-island.png");
    std::printf("island at rest: %s\n", menu.isAnimating() ? "still moving" : "still");
    NotchMenu::Track track = menu.track();
    bool forward = track.line.size() > 1;
    for (int i = 1; i < track.line.size(); i++) forward = forward && track.line[i].x() >= track.line[i - 1].x();
    std::printf("glows: %s, from %.0f to %.0f\n", forward ? "rightward" : "KO", track.line.value(0).x(), track.line.isEmpty() ? 0 : track.line.last().x());
    menu.addLatency(-1);
    std::printf("glows with no reply from the PC: %s\n", menu.track().line.isEmpty() ? "none" : "KO");
    menu.addLatency(4);
    status.usbMouse = true;
    status.fps = 41; status.lost = 6; status.micLive = status.cameraLive = true;
    menu.setStatus(status);
    for (int i = 0; i < 28; i++) menu.addLatency(20 + (i * 37) % 25);
    run(60); onDesktop(menu, 162).save(dir + "notch-7-slow.png");
    menu.peek(0.7); run(20); onDesktop(menu, 162).save(dir + "notch-8-swelling.png");
    menu.open(); run(120); onDesktop(menu, 162).save(dir + "notch-9-open.png");
    menu.toggleMore(); run(12); onDesktop(menu, 162).save(dir + "notch-9-growing.png");
    run(120); onDesktop(menu, 162).save(dir + "notch-9-whole.png");
    std::printf("whole menu at rest: %s\n", menu.isAnimating() ? "still moving" : "still");
    menu.close(); run(60); menu.setTucked(true); run(60); onDesktop(menu, 162).save(dir + "notch-9-tucked.png");
    menu.setTucked(false); run(90);

    // In a window: the bar at rest, with the cursor close, swelling, then open
    menu.hideNow();
    menu.setNotch(184, 0);
    status = {"Gaming PC", "2560 × 1664, 60 fps", true, false, false, false, true, true};
    menu.setStatus(status);
    menu.setHandle(true);
    run(60); onDesktop(menu).save(dir + "notch-a-bar.png");
    std::printf("bar at rest: %s\n", menu.isAnimating() ? "still moving" : "still");
    menu.setNear(true); run(30); onDesktop(menu).save(dir + "notch-b-bar-near.png");
    menu.peek(0.6); run(20); onDesktop(menu).save(dir + "notch-c-bar-swelling.png");
    menu.open(); run(120); onDesktop(menu).save(dir + "notch-d-window-open.png");

    // A PC application wants the mic, then the camera too
    menu.hideNow();
    menu.setNotch(162, 32);
    menu.setStatus({"Gaming PC", "2560 × 1664, 60 fps", true, false, false, true, true, false, false, true});
    for (int value : samples) menu.addLatency(value);
    run(90);
    const QString who = QStringLiteral("Discord");
    menu.ask({phrase("%1 wants your mic").arg(who), true, false});
    run(38); onDesktop(menu, 162).save(dir + "notch-e-question.png");
    menu.pointerMoved(menu.centerOf(NotchMenu::Action::Allow));
    run(300); onDesktop(menu, 162).save(dir + "notch-f-question-allow.png");
    std::printf("question at rest: %s\n", menu.isAnimating() ? "still moving" : "still");
    menu.setNotch(184, 0);
    menu.ask({phrase("%1 wants your mic and camera").arg(who), true, true});
    run(120); onDesktop(menu).save(dir + "notch-g-question-both.png");

    // What each mode changes
    menu.hideNow();
    menu.setNotch(162, 32);
    status = {"Gaming PC", "2560 × 1664, 60 fps", false, false, false, true, true};
    menu.setStatus(status);
    run(90);
    menu.announceMode();
    run(22); onDesktop(menu, 162).save(dir + "notch-h-mode-arriving.png");
    run(32); onDesktop(menu, 162).save(dir + "notch-i-mode-game.png");
    run(120); std::printf("mode at rest: %s\n", menu.isAnimating() ? "still moving" : "still");
    status.desktopMouse = true;
    menu.setStatus(status);
    menu.announceMode();
    run(150); onDesktop(menu, 162).save(dir + "notch-j-mode-desktop.png");

    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < 60; i++) menu.render(2);
    std::printf("drawing: %.1f ms per frame\n", timer.elapsed() / 60.0);
    return 0;
}
