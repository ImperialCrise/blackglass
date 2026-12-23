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

static QImage someCover()
{
    QImage cover(160, 160, QImage::Format_RGB32);
    QPainter painter(&cover);
    painter.setRenderHint(QPainter::Antialiasing);
    QLinearGradient dusk(0, 0, 160, 160);
    dusk.setColorAt(0, QColor("#ff9a5a"));
    dusk.setColorAt(0.5, QColor("#d2447a"));
    dusk.setColorAt(1, QColor("#3a1c71"));
    painter.fillRect(cover.rect(), dusk);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#ffe2a8"));
    painter.drawEllipse(QPointF(96, 66), 30, 30);
    painter.setBrush(QColor("#1c0f3a"));
    painter.drawPolygon(QPolygonF({{0, 160}, {52, 84}, {92, 132}, {116, 104}, {160, 160}}));
    return cover;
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

    menu.setBattery(82, false);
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
    menu.setBattery(64, true); run(60); onDesktop(menu, 162).save(dir + "notch-battery-plugged.png");
    menu.setBattery(8, false); run(90); onDesktop(menu, 162).save(dir + "notch-battery-low.png");
    std::printf("battery at rest: %s\n", menu.isAnimating() ? "still moving" : "still");
    menu.setBattery(17, false); run(90); onDesktop(menu, 162).save(dir + "notch-battery-soon.png");
    menu.setBattery(100, true); run(90); onDesktop(menu, 162).save(dir + "notch-battery-full.png");
    menu.setBattery(-1, false); run(30); onDesktop(menu, 162).save(dir + "notch-battery-none.png");
    menu.setBattery(82, false);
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

    // The settings page
    menu.hideNow();
    status = {"Gaming PC", "2560 × 1664, 60 fps", true, false, false, true, true, true, false, true};
    status.fps = 60;
    status.canSharpText = true;
    status.tuning.bitrate = 80;
    menu.setAdvice([](const NotchMenu::Tuning& tuning) { return tuning.fps > 60 ? 80 : tuning.fps == 60 ? 60 : 30; });
    menu.setStatus(status);
    for (int value : samples) menu.addLatency(value);
    run(90); menu.open(); run(90);
    menu.pointerMoved(menu.centerOf(NotchMenu::Action::OpenSettings));
    run(30); onDesktop(menu, 162).save(dir + "notch-k-link.png");
    {
        using Kind = SoundDevice::Kind;
        NotchMenu::Status sounds = status;
        sounds.inputs = {{{"1", "MacBook Air Microphone", Kind::BuiltIn}, {"2", "AirPods Pro", Kind::Bluetooth}, {"3", "Yeti Stereo Microphone", Kind::Other}}, "", "MacBook Air Microphone"};
        sounds.outputs = {{{"4", "MacBook Air Speakers", Kind::BuiltIn}, {"5", "AirPods Pro", Kind::Bluetooth}, {"6", "DELL U2723QE", Kind::Screen}, {"7", "External Headphones with a very long name indeed", Kind::Headphones},
                           {"8", "Microsoft Teams Audio", Kind::Other}, {"9", "Speakers of the living room", Kind::Other, false}}, "5", "MacBook Air Speakers"};
        sounds.cameras = {{{"a", "MacBook Air Camera", Kind::BuiltIn}, {"b", "iPhone Camera", Kind::Phone}, {"c", "Logitech BRIO", Kind::Other}}, "", "MacBook Air Camera"};
        menu.setStatus(sounds);
        menu.pointerMoved(menu.centerOf(NotchMenu::Action::OpenSound)); run(30); onDesktop(menu, 162).save(dir + "notch-sound-button.png");
        menu.openSound(); run(90); menu.pointerMoved(menu.centerOf(NotchMenu::Action::PickInput, 2)); run(30); onDesktop(menu, 162).save(dir + "notch-sound-page.png");
        sounds.inputs.chosen = "2"; sounds.outputs.chosen = "9"; sounds.relay = false;
        menu.setStatus(sounds); run(5); onDesktop(menu, 162).save(dir + "notch-sound-moving.png");
        menu.wheel(QPointF(NotchMenu::CANVAS_WIDTH - 100, 200), -5); run(90); onDesktop(menu, 162).save(dir + "notch-sound-scrolled.png");
        sounds.relay = true; menu.setStatus(sounds); menu.wheel(QPointF(NotchMenu::CANVAS_WIDTH - 100, 200), 9);
        menu.tune(NotchMenu::Action::OpenCameras); run(4); onDesktop(menu, 162).save(dir + "notch-sound-dropping.png");
        run(60); menu.pointerMoved(menu.centerOf(NotchMenu::Action::PickCamera, 2)); run(30); onDesktop(menu, 162).save(dir + "notch-sound-cameras.png");
        menu.tune(NotchMenu::Action::OpenCameras);
        sounds.cameras.chosen = "b"; sounds.camera = true; menu.setStatus(sounds); run(60); onDesktop(menu, 162).save(dir + "notch-sound-chosen.png");
        menu.tune(NotchMenu::Action::OpenCameras); for (const char* id : {"d", "e", "f"}) sounds.cameras.devices.append({id, "Capture card", Kind::Other});
        sounds.cameras.devices.last().present = false; menu.setStatus(sounds); run(60); onDesktop(menu, 162).save(dir + "notch-sound-many.png");
        menu.tune(NotchMenu::Action::OpenCameras); sounds.cameras = {}; menu.setStatus(sounds); run(60); onDesktop(menu, 162).save(dir + "notch-sound-none.png");
        menu.pointerMoved(QPointF(5, 5)); run(60);
        std::printf("sound at rest: %s\n", menu.isAnimating() ? "still moving" : "still");
        menu.setStatus(status); menu.closePage(); run(90);
    }
    menu.openSettings(); run(9); onDesktop(menu, 162).save(dir + "notch-l-turning.png");
    run(90); onDesktop(menu, 162).save(dir + "notch-m-settings.png");
    std::printf("settings at rest: %s\n", menu.isAnimating() ? "still moving" : "still");
    menu.tune(NotchMenu::Action::Fps120);
    const QPointF slider = menu.centerOf(NotchMenu::Action::Bitrate) + QPointF(110, 20);
    menu.pointerPressed(slider); run(60); onDesktop(menu, 162).save(dir + "notch-n-changing.png");
    menu.pointerReleased(slider); menu.pointerMoved(QPointF(5, 5)); run(60); onDesktop(menu, 162).save(dir + "notch-o-changed.png");
    std::printf("draft at rest: %s\n", menu.isAnimating() ? "still moving" : "still");
    menu.close(); menu.showWork(phrase("Applying…"), phrase("%1 Mbps").arg(105) + ", " + phrase("%1 fps").arg(120));
    run(70); onDesktop(menu, 162).save(dir + "notch-p-applying.png");
    menu.finishWork(phrase("All set"), phrase("%1 Mbps").arg(105) + ", " + phrase("%1 fps").arg(120));
    run(26); onDesktop(menu, 162).save(dir + "notch-q-check.png");
    run(120); onDesktop(menu, 162).save(dir + "notch-r-done.png");
    std::printf("work at rest: %s\n", menu.isAnimating() ? "still moving" : "still");

    // What plays on the PC
    menu.close(); menu.hideNow();
    PcMusic music {"Spotify", "Midnight Drive", "The Long Way Home", someCover(), true, true, true, 83, 225};
    status = {"Gaming PC", "2560 × 1664, 60 fps", true, false, false, true, true, true, false, true};
    status.fps = 60;
    menu.setStatus(status);
    menu.setMusic(music);
    run(120); onDesktop(menu, 162).save(dir + "notch-s-music-island.png");
    menu.showCard({NotchCard::Kind::Music, music.app, music.title, music.artist, music.cover, {}});
    run(150); onDesktop(menu, 162).save(dir + "notch-t-music-card.png");
    std::printf("music card at rest: %s, %d bars\n", menu.isAnimating() ? "still moving" : "still", int(menu.bars().bars.size()));
    menu.close(); run(120);
    menu.open(); run(120); menu.pointerMoved(menu.centerOf(NotchMenu::Action::NextTrack)); run(20);
    onDesktop(menu, 162).save(dir + "notch-u-music-menu.png");
    menu.pointerMoved(QPointF(5, 5)); menu.toggleMore(); run(120); onDesktop(menu, 162).save(dir + "notch-v-music-whole.png");
    std::printf("menu with music at rest: %s\n", menu.isAnimating() ? "still moving" : "still");
    menu.setMusic({}); run(9); onDesktop(menu, 162).save(dir + "notch-v-music-gone.png");
    run(120); std::printf("music gone at rest: %s\n", menu.isAnimating() ? "still moving" : "still");
    menu.close(); run(60);

    // News of the PC
    QImage logo(48, 48, QImage::Format_RGB32);
    logo.fill(QColor("#5865f2"));
    const struct { const char* name; NotchCard card; } cards[] = {
        {"notification", {NotchCard::Kind::Notification, "Discord", "Sam", "Are you coming tonight? We start at nine, and bring the big speaker if you still have it at home", logo, {}}},
        {"notification-short", {NotchCard::Kind::Notification, "Calendar", "Team lunch in 15 minutes", "", {}, {}}},
        {"done", {NotchCard::Kind::Done, "", phrase("Download finished"), "summer-holidays-2026.zip", {}, {}}},
        {"file", {NotchCard::Kind::File, "", phrase("%1 arrived from the PC").arg("report.pdf"), phrase("In your Downloads. Click to show it"), {}, "x"}},
        {"clip", {NotchCard::Kind::Clip, "", phrase("Clip saved"), phrase("In Movies, folder Blackglass. Click to show it"), someCover(), "x"}},
        {"airdrop", {NotchCard::Kind::AirDrop, "", phrase("AirDrop makes the picture stutter"), phrase("Click to turn it off in the settings of the Mac"), {}, {}}},
    };
    for (const auto& one : cards) {
        menu.showCard(one.card);
        run(130); onDesktop(menu, 162).save(dir + "notch-w-" + one.name + ".png");
        menu.close(); run(60);
    }

    // How the PC is doing, then something wrong on the way
    status.health = {23, 61, 64, 48.2, 256, "Threadripper 9980X", "GeForce RTX 5090"};
    status.hostMs = 3.1; status.decodeMs = 2.4;
    StreamFacts facts;
    facts.latency = 5; facts.fps = 60; facts.hostMs = 3.1; facts.decodeMs = 2.4;
    status.verdict = diagnose(facts);
    menu.setStatus(status);
    menu.open(); run(120);
    menu.pointerMoved(menu.centerOf(NotchMenu::Action::OpenHealth)); run(30); onDesktop(menu, 162).save(dir + "notch-x-health-link.png");
    menu.openHealth(); run(200); menu.pointerMoved(QPointF(5, 5)); run(30); onDesktop(menu, 162).save(dir + "notch-y-health.png");
    std::printf("health at rest: %s\n", menu.isAnimating() ? "still moving" : "still");
    facts.lostOnTheWay = 6; facts.wifiSignal = -78; facts.latency = 44;
    status.verdict = diagnose(facts); status.lost = 6; status.health.degrees = 83;
    menu.setStatus(status);
    for (int i = 0; i < 28; i++) menu.addLatency(20 + (i * 37) % 45);
    menu.pointerMoved(menu.centerOf(NotchMenu::Action::FixIt)); run(90); onDesktop(menu, 162).save(dir + "notch-z-health-slow.png");
    { StreamFacts wifi = facts; wifi.airDrop = true; NotchMenu::Status cut = status; cut.verdict = diagnose(wifi); menu.setStatus(cut); run(60);
      onDesktop(menu, 162).save(dir + "notch-z-health-airdrop.png"); menu.setStatus(status); }
    menu.proposeFix(status.verdict.fix); menu.pointerMoved(QPointF(5, 5)); run(120); onDesktop(menu, 162).save(dir + "notch-z-proposed.png");
    std::printf("fix proposed at rest: %s, %d Mbps\n", menu.isAnimating() ? "still moving" : "still", menu.draft().bitrate);
    menu.close(); run(60);

    QElapsedTimer timer;
    timer.start();
    for (int i = 0; i < 60; i++) menu.render(2);
    std::printf("drawing: %.1f ms per frame\n", timer.elapsed() / 60.0);
    return 0;
}
