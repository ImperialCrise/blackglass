// Films the notch on a drawn MacBook, for the pictures of the guide. The menu is the real one.
// Usage: notch <menu|modes|question> [font.ttf]... > frames (1120 x 748, RGB24, 30 per second). See film.sh
#include "../../app/settings/phrases.h"
#include "../../app/streaming/menu/notchmenu.h"

#include <QFontDatabase>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QtMath>
#include <cstdio>

using Action = NotchMenu::Action;

static const int W = 1120, H = 748, SCREEN_W = 1024, SCREEN_H = 640;
static const QPointF SCREEN(48, 42);
static const double S = 2; // drawn twice as big, then reduced
static const QColor MINT("#a9f2d8");

static double ease(double t) { t = qBound(0.0, t, 1.0); return t * t * t * (t * (6 * t - 15) + 10); }

class Film
{
public:
    NotchMenu menu;
    NotchMenu::Status status {"Gaming PC", "2560 × 1664, 60 fps", true, false, false, true, true};
    double time = 0;

    Film()
    {
        status.fps = 60;
        status.screenshots = true;
        menu.setStatus(status);
        menu.setNotch(162, 32);
        menu.setBattery(82, false);
        for (int value : {4, 5, 4, 4, 6, 5, 4, 9, 5, 4, 4, 5, 4, 7, 4, 4, 5, 4, 11, 6, 4, 4, 5, 4, 4, 5, 4, 4}) menu.addLatency(value);
        for (int i = 0; i < 120; i++) menu.advance(1 / 60.0);
    }

    void wait(double seconds) { for (int i = 0, n = qRound(seconds * 30); i < n; i++) frame(); }

    void moveTo(QPointF target, double seconds)
    {
        const QPointF from = m_Cursor;
        for (int i = 1, n = qRound(seconds * 30); i <= n; i++) {
            const double t = ease(double(i) / n);
            m_Cursor = from + (target - from) * t + QPointF(0, -14 * qSin(t * M_PI)); // a hand never goes quite straight
            menu.pointerMoved(onMenu());
            frame();
        }
    }
    void moveTo(Action action, double seconds) { moveTo(menu.centerOf(action) + QPointF((SCREEN_W - NotchMenu::CANVAS_WIDTH) / 2.0 + 16, action == Action::TaskView || action == Action::PasteText ? 26 : 9), seconds); }

    void click()
    {
        m_Click = time;
        menu.pointerPressed(onMenu());
        wait(0.1);
        act(menu.pointerReleased(onMenu()));
    }

    void act(Action action)
    {
        if (action == Action::More) menu.toggleMore();
        if (action == Action::ToggleMic || action == Action::Allow) status.mic = !status.mic;
        if (action == Action::Allow) { status.micLive = true; menu.close(); }
        if (action == Action::MouseGame || action == Action::MouseDesktop) {
            setGame(action == Action::MouseGame);
            return;
        }
        menu.setStatus(status);
    }

    void setGame(bool game)
    {
        menu.close();
        status.desktopMouse = !game;
        menu.setStatus(status);
        menu.announceMode();
        m_GameTarget = game;
    }
    void showCursor(bool shown) { m_CursorTarget = shown; }

private:
    QPointF m_Cursor {690, 380};
    double m_Click = -9, m_Game = 0, m_GameTarget = 0, m_CursorShown = 1, m_CursorTarget = 1;
    int m_Sample = 0;

    QPointF onMenu() const { return m_Cursor - QPointF((SCREEN_W - NotchMenu::CANVAS_WIDTH) / 2.0, 0); }

    static void slab(QPainter& p, const QRectF& r, double radius, const QColor& color) { p.setBrush(color); p.drawRoundedRect(r, radius, radius); }

    static void window(QPainter& p, const QRectF& r, const QColor& color)
    {
        p.setPen(Qt::NoPen);
        for (int i = 14; i > 0; i--) slab(p, r.adjusted(-i, -i + 8, i, i + 8), 10 + i, QColor(0, 0, 0, 7));
        slab(p, r, 9, color);
        p.setPen(QPen(QColor(255, 255, 255, 26), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 9, 9);
        // Windows puts its buttons on the right
        p.setPen(QPen(QColor(255, 255, 255, 130), 1.2));
        const double y = r.top() + 16, x = r.right() - 20;
        p.drawLine(QPointF(x - 4, y - 4), QPointF(x + 4, y + 4));
        p.drawLine(QPointF(x + 4, y - 4), QPointF(x - 4, y + 4));
        p.drawRect(QRectF(x - 32, y - 4, 8, 8));
        p.drawLine(QPointF(x - 60, y), QPointF(x - 52, y));
        p.setPen(Qt::NoPen);
    }

    void desktop(QPainter& p) const
    {
        QLinearGradient sky(0, 0, SCREEN_W, SCREEN_H);
        sky.setColorAt(0, QColor("#0d2430")); sky.setColorAt(0.5, QColor("#1f5a63")); sky.setColorAt(1, QColor("#5c9a83"));
        p.fillRect(QRectF(0, 0, SCREEN_W, SCREEN_H), sky);
        p.setPen(Qt::NoPen);
        for (int i = 0; i < 4; i++) {
            QPainterPath hill;
            hill.moveTo(0, SCREEN_H);
            for (int x = 0; x <= SCREEN_W; x += 8) hill.lineTo(x, 400 + i * 58 - 46 * qSin(x / (210.0 - i * 24) + i * 1.9) - 20 * qSin(x / 97.0 + i));
            hill.lineTo(SCREEN_W, SCREEN_H);
            p.setBrush(QColor::fromRgbF(0.05 - i * 0.008, 0.2 - i * 0.035, 0.22 - i * 0.035, 0.75));
            p.drawPath(hill);
        }

        // An editor
        const QRectF code(92, 150, 500, 350);
        window(p, code, QColor("#12191d"));
        slab(p, QRectF(code.left() + 14, code.top() + 11, 88, 10), 5, QColor(255, 255, 255, 60));
        slab(p, QRectF(code.left(), code.top() + 32, 92, code.height() - 41), 0, QColor(255, 255, 255, 8));
        for (int i = 0; i < 9; i++) slab(p, QRectF(code.left() + 14 + (i % 3 ? 10 : 0), code.top() + 48 + i * 22, 38 + (i * 23) % 26, 6), 3, QColor(255, 255, 255, 38));
        const QColor inks[] = {QColor("#a9f2d8"), QColor("#7fb2ff"), QColor("#e8eeed"), QColor("#ffb454"), QColor("#c89bff")};
        for (int i = 0; i < 14; i++) {
            double x = code.left() + 112 + ((i * 5) % 4) * 14;
            for (int j = 0; j < 2 + (i * 7) % 3; j++) {
                const double w = 24 + (i * 31 + j * 47) % 70;
                QColor ink = inks[(i + j * 2) % 5];
                ink.setAlpha(150);
                slab(p, QRectF(x, code.top() + 50 + i * 20, w, 7), 3.5, ink);
                x += w + 9;
            }
        }
        // A player
        const QRectF player(640, 230, 290, 250);
        window(p, player, QColor("#171d24"));
        QLinearGradient cover(player.left(), player.top() + 40, player.right(), player.bottom());
        cover.setColorAt(0, QColor("#ff8a5c")); cover.setColorAt(0.5, QColor("#b1487f")); cover.setColorAt(1, QColor("#3c2a78"));
        p.setBrush(cover);
        p.drawRoundedRect(QRectF(player.left() + 18, player.top() + 38, 254, 138), 8, 8);
        p.setBrush(QColor(255, 226, 190, 220));
        p.drawEllipse(QPointF(player.center().x(), player.top() + 112), 30, 30);
        slab(p, QRectF(player.left() + 18, player.bottom() - 58, 120, 8), 4, QColor(255, 255, 255, 170));
        slab(p, QRectF(player.left() + 18, player.bottom() - 40, 76, 6), 3, QColor(255, 255, 255, 70));
        slab(p, QRectF(player.left() + 18, player.bottom() - 20, 254, 4), 2, QColor(255, 255, 255, 40));
        slab(p, QRectF(player.left() + 18, player.bottom() - 20, 96 + time * 1.5, 4), 2, MINT);

        // The taskbar
        p.fillRect(QRectF(0, SCREEN_H - 40, SCREEN_W, 40), QColor(14, 22, 26, 225));
        for (int i = 0; i < 6; i++) {
            const double x = SCREEN_W / 2.0 - 105 + i * 38;
            if (i == 0) {
                for (int k = 0; k < 9; k++) slab(p, QRectF(x + (k % 3) * 6.5, SCREEN_H - 29 + (k / 3) * 6.5, 4.5, 4.5), 2.2, MINT);
            } else {
                QColor tone = inks[i % 5];
                tone.setAlpha(210);
                slab(p, QRectF(x, SCREEN_H - 29, 17, 17), 5, tone);
            }
        }
        slab(p, QRectF(SCREEN_W - 62, SCREEN_H - 26, 44, 5), 2.5, QColor(255, 255, 255, 150));
        slab(p, QRectF(SCREEN_W - 50, SCREEN_H - 17, 32, 5), 2.5, QColor(255, 255, 255, 80));
    }

    // A made-up game: a road at night
    void game(QPainter& p) const
    {
        const double horizon = 330, run = time * 1.6, turn = 60 * qSin(time * 0.9);
        QLinearGradient sky(0, 0, 0, horizon);
        sky.setColorAt(0, QColor("#0a0a24")); sky.setColorAt(0.6, QColor("#4a1d5e")); sky.setColorAt(1, QColor("#ff7a59"));
        p.fillRect(QRectF(0, 0, SCREEN_W, horizon), sky);
        p.setPen(Qt::NoPen);
        QLinearGradient sun(0, horizon - 170, 0, horizon);
        sun.setColorAt(0, QColor("#ffe29a")); sun.setColorAt(1, QColor("#ff5d7a"));
        p.setBrush(sun);
        const QPointF center(SCREEN_W / 2.0 - turn * 0.6, horizon - 40);
        p.drawEllipse(center, 105, 105);
        for (int layer = 0; layer < 2; layer++) {
            QPainterPath ridge;
            ridge.moveTo(0, horizon + 2);
            for (int i = 0; i <= 26; i++) {
                const double x = i * 42.0 - 20 - turn * (0.8 + layer * 0.5);
                ridge.lineTo(x, horizon - (i % 2 ? 62 : 18) * (1.2 - layer * 0.45) - 22 * qSin(i * 1.7 + layer * 2));
            }
            ridge.lineTo(SCREEN_W + 40, horizon + 2);
            p.setBrush(layer ? QColor("#160c2c") : QColor("#34164a"));
            p.drawPath(ridge);
        }
        p.fillRect(QRectF(0, horizon, SCREEN_W, SCREEN_H - horizon), QColor("#0e0820"));
        auto at = [&](double depth, double side) {
            const double z = 1 / depth;
            return QPointF(SCREEN_W / 2.0 + turn * (1 - z) * -0.9 + side * z * 620, horizon + z * 330);
        };
        for (int i = 34; i >= 1; i--) {
            const double d = i - fmod(run * 3, 1.0) + 0.06, next = d + 0.55;
            if (d < 0.9) continue;
            p.setPen(QPen(QColor(255, 93, 160, qMin(200, int(300 / d))), qMax(0.6, 2.4 / d)));
            p.drawLine(at(d, -6), at(d, 6));
            p.setPen(Qt::NoPen);
            p.setBrush(QColor("#ffe29a"));
            p.drawPolygon(QPolygonF({at(d, -0.025), at(d, 0.025), at(next, 0.025), at(next, -0.025)}));
        }
        for (int i = -7; i <= 7; i++) {
            if (!i) continue;
            p.setPen(QPen(qAbs(i) == 1 ? QColor("#7ff5ff") : QColor(255, 93, 160, 90), qAbs(i) == 1 ? 3 : 1));
            p.drawLine(at(30, i * 0.8), at(0.9, i * 0.8));
        }
        // The car
        p.setPen(Qt::NoPen);
        const QPointF car(SCREEN_W / 2.0 + turn * 0.5, 548 + 1.5 * qSin(time * 22));
        slab(p, QRectF(car.x() - 82, car.y() + 34, 164, 16), 8, QColor(0, 0, 0, 150));
        slab(p, QRectF(car.x() - 76, car.y() + 18, 30, 30), 7, QColor("#07050e"));
        slab(p, QRectF(car.x() + 46, car.y() + 18, 30, 30), 7, QColor("#07050e"));
        p.setBrush(QColor("#1b2338"));
        p.drawPolygon(QPolygonF({{car.x() - 50, car.y() - 28}, {car.x() + 50, car.y() - 28}, {car.x() + 70, car.y() + 2}, {car.x() - 70, car.y() + 2}}));
        slab(p, QRectF(car.x() - 84, car.y() - 2, 168, 34), 11, QColor("#27304d"));
        slab(p, QRectF(car.x() - 74, car.y() + 7, 40, 8), 4, QColor("#ff4d6a"));
        slab(p, QRectF(car.x() + 34, car.y() + 7, 40, 8), 4, QColor("#ff4d6a"));
        // Speed
        p.setPen(QPen(QColor(255, 255, 255, 40), 7, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        const QRectF dial(SCREEN_W - 150, SCREEN_H - 140, 104, 104);
        p.drawArc(dial, 220 * 16, -260 * 16);
        p.setPen(QPen(QColor("#7ff5ff"), 7, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(dial, 220 * 16, int(-(190 + 14 * qSin(time * 2.2)) * 16));
        QFont font = qApp->font();
        font.setPixelSize(30); font.setWeight(QFont::Bold);
        p.setFont(font);
        p.setPen(Qt::white);
        p.drawText(dial, Qt::AlignCenter, QString::number(214 + int(6 * qSin(time * 2.2))));
        p.setPen(Qt::NoPen);
    }

    void cursor(QPainter& p) const
    {
        const double press = 1 - 0.14 * qMax(0.0, 1 - qAbs(time - m_Click - 0.08) / 0.12);
        const double since = time - m_Click;
        if (since >= 0 && since < 0.45) {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(QColor(169, 242, 216, int(190 * (1 - since / 0.45))), 2));
            p.drawEllipse(m_Cursor, 6 + since * 50, 6 + since * 50);
        }
        p.save();
        p.setOpacity(m_CursorShown);
        p.translate(m_Cursor);
        p.scale(1.35 * press, 1.35 * press);
        QPainterPath arrow;
        arrow.addPolygon(QPolygonF({{0, 0}, {0, 17}, {4.2, 13.2}, {7, 19.6}, {9.9, 18.3}, {7.1, 12.1}, {12.6, 12.1}, {0, 0}}));
        p.setPen(QPen(QColor(0, 0, 0, 220), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.setBrush(Qt::white);
        p.drawPath(arrow);
        p.restore();
    }

    // Same light as NotchLayer::showSparks(), which macOS animates by itself
    void light(QPainter& p) const
    {
        const NotchMenu::Track track = menu.track();
        const double t = fmod(time, 1.8) / 1.25;
        if (track.line.size() < 2 || t > 1) return;
        double length = 0;
        for (int i = 1; i < track.line.size(); i++) length += QLineF(track.line[i - 1], track.line[i]).length();
        QColor tone = track.color.lighter(150);
        tone.setAlphaF(0.3);
        p.save();
        p.translate((SCREEN_W - NotchMenu::CANVAS_WIDTH) / 2.0, 0);
        p.setOpacity(qBound(0.0, qMin(t / 0.2, (1 - t) / 0.15), 1.0));
        p.setBrush(Qt::NoBrush);
        for (int i = 0; i < 7; i++) {
            const double size = 2.5 + 13.5 * (6 - i) / 6;
            const double head = t * length, tail = t * length < size ? 0 : (t - size / length) / (1 - size / length) * (length - size);
            p.setPen(QPen(i == 6 ? QColor(Qt::white) : tone, 2.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPolyline(piece(track.line, tail, head));
        }
        p.restore();
    }

    static QPolygonF piece(const QPolygonF& line, double from, double to)
    {
        QPolygonF part;
        double at = 0;
        for (int i = 1; i < line.size(); i++) {
            const QLineF side(line[i - 1], line[i]);
            const double next = at + side.length();
            if (next >= from && at <= to && next > at) {
                if (part.isEmpty()) part << side.pointAt(qMax(0.0, (from - at) / (next - at)));
                part << side.pointAt(qMin(1.0, (to - at) / (next - at)));
            }
            at = next;
        }
        return part;
    }

    void frame()
    {
        menu.advance(1 / 60.0);
        menu.advance(1 / 60.0);
        time += 1 / 30.0;
        m_Game += qBound(-1 / 18.0, m_GameTarget - m_Game, 1 / 18.0);
        m_CursorShown += qBound(-1 / 8.0, m_CursorTarget - m_CursorShown, 1 / 8.0);
        if (++m_Sample % 15 == 0) menu.addLatency(4 + (m_Sample / 15 * 7) % 3 % 2 + (m_Sample % 90 == 0 ? 4 : 0));

        QImage image(int(W * S), int(H * S), QImage::Format_RGB32);
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(S, S);
        p.fillRect(QRectF(0, 0, W, H), QColor("#05080a"));
        QRadialGradient halo(W / 2.0, 30, 640);
        halo.setColorAt(0, QColor(169, 242, 216, 34)); halo.setColorAt(1, QColor(169, 242, 216, 0));
        p.fillRect(QRectF(0, 0, W, H), halo);

        // The computer
        const QRectF screen(SCREEN, QSizeF(SCREEN_W, SCREEN_H));
        p.setPen(Qt::NoPen);
        slab(p, screen.adjusted(-16, -16, 16, 20), 26, QColor("#3a4347"));
        slab(p, screen.adjusted(-14.6, -14.6, 14.6, 20), 25, Qt::black);
        QLinearGradient metal(0, screen.bottom() + 14, 0, screen.bottom() + 36);
        metal.setColorAt(0, QColor("#6d787c")); metal.setColorAt(0.25, QColor("#454f53")); metal.setColorAt(1, QColor("#1b2124"));
        p.setBrush(metal);
        QPainterPath base;
        const double left = 10, right = W - 10, up = screen.bottom() + 14, down = up + 20;
        base.moveTo(left, up);
        base.lineTo(right, up);
        base.quadTo(right, down, right - 34, down);
        base.lineTo(left + 34, down);
        base.quadTo(left, down, left, up);
        p.drawPath(base);
        slab(p, QRectF(W / 2.0 - 70, screen.bottom() + 14, 140, 7), 4, QColor("#20272a"));

        QPainterPath glass;
        glass.addRoundedRect(screen, 12, 12);
        p.setClipPath(glass);
        p.translate(SCREEN);
        if (m_Game < 1) desktop(p);
        if (m_Game > 0) {
            // Drawn apart, so that it fades as one picture
            QImage scene(int(SCREEN_W * S), int(SCREEN_H * S), QImage::Format_RGB32);
            QPainter q(&scene);
            q.setRenderHint(QPainter::Antialiasing);
            q.scale(S, S);
            game(q);
            q.end();
            p.setOpacity(ease(m_Game));
            p.drawImage(QRectF(0, 0, SCREEN_W, SCREEN_H), scene);
            p.setOpacity(1);
        }
        if (menu.isVisible()) {
            const QRectF area = menu.visibleArea();
            p.drawImage(QRectF(area.topLeft() + QPointF((SCREEN_W - NotchMenu::CANVAS_WIDTH) / 2.0, 0), area.size()), menu.render(S, area));
        }
        light(p);
        slab(p, QRectF(SCREEN_W / 2.0 - 81, -20, 162, 52), 10, Qt::black);
        p.setBrush(QColor("#10181c"));
        p.drawEllipse(QPointF(SCREEN_W / 2.0, 14), 4, 4);
        p.setBrush(QColor("#1d3350"));
        p.drawEllipse(QPointF(SCREEN_W / 2.0, 14), 2, 2);
        cursor(p);
        p.end();

        const QImage out = image.scaled(W, H, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB888);
        for (int y = 0; y < H; y++) fwrite(out.constScanLine(y), 1, W * 3, stdout);
    }
};

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);
    QString family;
    for (int i = 2; i < argc; i++) family = QFontDatabase::applicationFontFamilies(QFontDatabase::addApplicationFont(argv[i])).value(0);
    if (!family.isEmpty()) app.setFont(QFont(family));
    const QString scene = QString::fromLocal8Bit(argv[1]);
    const QPointF top(SCREEN_W / 2.0 + 4, 6);
    Film film;

    auto openMenu = [&] {
        film.moveTo(top, 0.8);
        for (int i = 1; i <= 7; i++) { film.menu.peek(i / 7.0); film.wait(1 / 30.0); }
        film.menu.open();
        film.wait(0.75);
    };
    if (scene == "menu") {
        film.wait(1.1);
        openMenu();
        film.moveTo(Action::Snip, 0.6); film.wait(0.6);
        film.moveTo(Action::More, 0.5); film.wait(0.15); film.click(); film.wait(0.6);
        film.moveTo(Action::ToggleMic, 0.7); film.wait(0.15); film.click(); film.wait(0.5);
        film.moveTo(Action::TaskView, 0.6); film.wait(0.7);
        film.moveTo(Action::PasteText, 0.55); film.wait(0.8);
        film.menu.close();
        film.moveTo({690, 380}, 0.9); film.wait(0.5);
    } else if (scene == "modes") {
        film.wait(0.7);
        openMenu();
        film.moveTo(Action::MouseGame, 0.6); film.wait(0.75); film.click();
        film.showCursor(false);
        film.wait(3.0); film.menu.close(); film.wait(1.6);
        film.setGame(false); film.showCursor(true);
        film.moveTo({690, 380}, 0.9);
        film.wait(1.7); film.menu.close(); film.wait(0.7);
    } else {
        film.wait(0.9);
        film.menu.ask({phrase("%1 wants your mic").arg("Discord"), true, false});
        film.wait(1.1);
        film.moveTo(Action::Allow, 0.8); film.wait(0.5); film.click();
        film.moveTo({690, 380}, 0.9); film.wait(1.6);
    }
    return 0;
}
