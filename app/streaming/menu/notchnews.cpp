// The parts of the notch that tell something about the PC: its music, its news, how it is doing
#include "notchmenu.h"
#include "notchpaint.h"
#include "settings/phrases.h"

#include <QTextLayout>

static const double MUSIC_TOP = 142;
static const double MUSIC_HEIGHT = 56;
static const double GAUGE_TOP = 88, GAUGE_HEIGHT = 98;
static const double PATH_TOP = 196, PATH_HEIGHT = 62;
static const double VERDICT_TOP = 268, VERDICT_HEIGHT = 64;
static const double CARD_PICTURE = 48;
static const double CARD_TOP = 15;

static QString elided(const QFont& font, const QString& text, double width)
{
    return QFontMetricsF(font).elidedText(text, Qt::ElideRight, width);
}

// A color of the cover that stays readable on black
static QColor toneOf(const QImage& cover)
{
    if (cover.isNull()) {
        return LIT;
    }
    const QImage small = cover.scaled(12, 12, Qt::IgnoreAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
    double red = 0, green = 0, blue = 0, total = 0;
    for (int y = 0; y < small.height(); y++) {
        for (int x = 0; x < small.width(); x++) {
            const QColor color = small.pixelColor(x, y);
            const double weight = 0.02 + color.hsvSaturationF() * color.valueF();
            red += color.redF() * weight;
            green += color.greenF() * weight;
            blue += color.blueF() * weight;
            total += weight;
        }
    }
    const QColor average = QColor::fromRgbF(red / total, green / total, blue / total);
    const float saturation = average.hsvSaturationF();
    return saturation < 0.12f ? QColor(0xe8, 0xee, 0xed) : QColor::fromHsvF(std::max(0.0f, average.hsvHueF()), std::min(0.62f, saturation * 1.2f), 0.95f);
}

static QString clockText(double seconds)
{
    const int whole = int(seconds);
    const QString end = QString("%1").arg(whole % 60, 2, 10, QChar('0'));
    return whole >= 3600 ? QString("%1:%2:%3").arg(whole / 3600).arg(whole / 60 % 60, 2, 10, QChar('0')).arg(end) : QString("%1:%2").arg(whole / 60).arg(end);
}

void NotchMenu::setMusic(const PcMusic& music)
{
    const bool appears = m_Music.isEmpty() != music.isEmpty();
    m_Music = music;
    m_MusicTone = toneOf(music.cover);
    m_MusicSince.start();
    m_Dirty = true;
    if (m_State == State::Card && m_Card.kind == NotchCard::Kind::Music && m_Card.title == music.title && !music.cover.isNull()) {
        m_Card.picture = music.cover; // it often comes a little after the title
    }
    if (appears && isOpen() && m_Page == Page::Menu) {
        m_Closing = music.isEmpty();
        m_Height.target = sheetHeight();
    }
}

double NotchMenu::musicPosition() const
{
    const double since = m_Music.playing && m_MusicSince.isValid() ? m_MusicSince.elapsed() / 1000.0 : 0;
    return std::clamp(m_Music.position + since, 0.0, std::max(0.0, m_Music.duration));
}

double NotchMenu::musicRoom() const
{
    return MUSIC_ROOM * smooth(0, 1, m_MusicRoom);
}

QRectF NotchMenu::place(const Item& item) const
{
    return item.row > 2 && pageOf(item.row) == Page::Menu ? item.rect.translated(0, musicRoom()) : item.rect.translated(0, -scrollOf(item));
}

QVector<QRectF> NotchMenu::barsAt(double left, double middle, double height) const
{
    // Their heights at rest; they all grow from the middle
    static const double SHARES[] = {0.55, 1, 0.7, 0.85};
    const double width = height / 5.6, step = width * 1.75;
    QVector<QRectF> bars;
    for (int i = 0; i < 4; i++) {
        bars.append(QRectF(left + i * step, middle - height * SHARES[i] / 2, width, height * SHARES[i]));
    }
    return bars;
}

NotchMenu::Bars NotchMenu::bars() const
{
    if (m_Music.isEmpty() || !m_Music.playing || !m_Width.resting() || !m_Height.resting()) {
        return {};
    }
    if (m_State == State::Island && m_IslandContent >= 1) {
        return {barsAt(CENTER + m_NotchWidth / 2 + 9 + 28, m_TopInset / 2, 14), m_MusicTone};
    }
    if (m_State == State::Card && m_Card.kind == NotchCard::Kind::Music && m_CardContent >= 1) {
        return {barsAt(CENTER + m_Width.target / 2 - 24 - 24, m_TopInset + CARD_TOP + CARD_PICTURE / 2, 22), m_MusicTone};
    }
    return {};
}

void NotchMenu::paintBars(QPainter& painter) const
{
    // On their way in or out they are drawn here, then macOS makes them dance
    if (m_BarsElsewhere && !bars().bars.isEmpty()) {
        return;
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(m_MusicTone);
    for (const QRectF& bar : barsAt(CENTER + m_NotchWidth / 2 + 9 + 28, m_TopInset / 2, 14)) {
        painter.drawRoundedRect(bar, bar.width() / 2, bar.width() / 2);
    }
}

void NotchMenu::paintMusic(QPainter& painter) const
{
    if (m_MusicRoom <= 0) {
        return;
    }
    const QRectF strip(LEFT, MUSIC_TOP, RIGHT - LEFT, MUSIC_HEIGHT);
    // The cover lends its color to the glass
    QLinearGradient glass(strip.topLeft(), strip.topRight());
    glass.setColorAt(0, mix(RAISED, m_MusicTone, 0.26));
    glass.setColorAt(0.6, mix(RAISED, m_MusicTone, 0.06));
    glass.setColorAt(1, RAISED);
    painter.setPen(Qt::NoPen);
    painter.setBrush(glass);
    painter.drawRoundedRect(strip, 20, 20);
    drawCover(painter, QRectF(strip.left() + 8, strip.top() + 8, 40, 40), m_Music.cover, 11);

    const double left = strip.left() + 60, buttons = RIGHT - 146;
    const bool timed = m_Music.duration > 0;
    const double room = (timed ? buttons - 194 : buttons) - left;
    const QFont strong = font(14, QFont::DemiBold), plain = font(12, QFont::Normal);
    const QString artist = m_Music.artist.isEmpty() ? m_Music.app : m_Music.artist;
    painter.setPen(TEXT);
    painter.setFont(strong);
    painter.drawText(QRectF(left, strip.top() + 9, room, 20), Qt::AlignLeft | Qt::AlignVCenter, elided(strong, m_Music.title, room));
    painter.setPen(MUTED);
    painter.setFont(plain);
    painter.drawText(QRectF(left, strip.top() + 28, room, 18), Qt::AlignLeft | Qt::AlignVCenter, elided(plain, artist, room));

    if (timed) {
        const double from = buttons - 182, to = buttons - 14, y = strip.center().y() - 5;
        const double share = musicPosition() / m_Music.duration;
        painter.setPen(Qt::NoPen);
        painter.setBrush(fade(Qt::white, 0.14));
        painter.drawRoundedRect(QRectF(from, y - 2, to - from, 4), 2, 2);
        painter.setBrush(m_MusicTone);
        painter.drawRoundedRect(QRectF(from, y - 2, std::max(4.0, (to - from) * share), 4), 2, 2);
        painter.setPen(MUTED);
        painter.setFont(font(11, QFont::Medium));
        painter.drawText(QRectF(from, y + 5, 60, 16), Qt::AlignLeft | Qt::AlignVCenter, clockText(musicPosition()));
        painter.drawText(QRectF(to - 60, y + 5, 60, 16), Qt::AlignRight | Qt::AlignVCenter, clockText(m_Music.duration));
    }
}

void NotchMenu::paintPlayer(QPainter& painter, Action action, const QPointF& c, const QColor& color) const
{
    painter.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(color);
    if (action == Action::PlayPause) {
        if (m_Music.playing) {
            painter.setPen(Qt::NoPen);
            painter.drawRoundedRect(QRectF(c.x() - 6, c.y() - 7, 4, 14), 1.4, 1.4);
            painter.drawRoundedRect(QRectF(c.x() + 2, c.y() - 7, 4, 14), 1.4, 1.4);
        }
        else {
            painter.drawPolygon(QPolygonF({c + QPointF(-3.8, -6), c + QPointF(-3.8, 6), c + QPointF(6, 0)}));
        }
        return;
    }
    const double way = action == Action::NextTrack ? 1 : -1;
    for (const double x : {-6.5, 0.0}) {
        painter.drawPolygon(QPolygonF({c + QPointF(way * x, -4.4), c + QPointF(way * x, 4.4), c + QPointF(way * (x + 5.6), 0)}));
    }
    painter.drawLine(c + QPointF(way * 7.2, -4.4), c + QPointF(way * 7.2, 4.4));
}

QStringList NotchMenu::cardDetail() const
{
    QStringList lines;
    const QFont plain = font(13, QFont::Normal);
    const double room = m_Width.target - 24 - CARD_PICTURE - 14 - 28;
    const int most = m_Card.kind == NotchCard::Kind::Notification ? 2 : 1;
    const QString text = m_Card.detail.simplified();
    if (text.isEmpty()) {
        return lines;
    }
    QTextLayout layout(text, plain);
    layout.beginLayout();
    for (;;) {
        QTextLine line = layout.createLine();
        if (!line.isValid()) {
            break;
        }
        line.setLineWidth(room);
        if (lines.size() == most - 1) {
            lines.append(elided(plain, text.mid(line.textStart()), room));
            break;
        }
        lines.append(text.mid(line.textStart(), line.textLength()).trimmed());
    }
    layout.endLayout();
    return lines;
}

double NotchMenu::cardHeight() const
{
    const double text = (m_Card.source.isEmpty() ? 0 : 15) + 21 + cardDetail().size() * 18;
    return CARD_TOP + std::max(CARD_PICTURE, text) + 23;
}

void NotchMenu::showCard(const NotchCard& card)
{
    if (m_State == State::Open) {
        return;
    }
    m_State = State::Card;
    m_Card = card;
    m_CardTime = m_CardContent = 0;
    m_Closing = false;
    const double text = std::max(QFontMetricsF(font(15, QFont::DemiBold)).horizontalAdvance(card.title),
                                 QFontMetricsF(font(13, QFont::Normal)).horizontalAdvance(card.detail.simplified()) /
                                     (card.kind == NotchCard::Kind::Notification ? 1.6 : 1));
    const double beside = 24 + CARD_PICTURE + 14 + 28 + (card.kind == NotchCard::Kind::Music ? 38 : 0);
    m_Width.target = std::clamp(text + beside, std::max(360.0, hasIsland() ? islandWidth() : 0.0), 460.0);
    m_Height.target = m_TopInset + cardHeight();
    m_Dirty = true;
}

void NotchMenu::paintCard(QPainter& painter) const
{
    using Kind = NotchCard::Kind;
    const double shown = smooth(0, 0.8, m_CardContent);
    const double left = CENTER - m_Width.target / 2 + 24, top = m_TopInset + CARD_TOP;
    const QStringList detail = cardDetail();
    const double textHeight = (m_Card.source.isEmpty() ? 0 : 15) + 21 + detail.size() * 18;
    const double height = std::max(CARD_PICTURE, textHeight);
    const QColor tone = m_Card.kind == Kind::Music ? m_MusicTone : m_Card.kind == Kind::AirDrop ? STANDBY : LIT;

    // A light that crosses the card once
    const double shine = (m_CardTime - 0.25) / (CARD_SHINE_LENGTH - 0.25);
    if (!m_ReducedMotion && shine > 0 && shine < 1) {
        const double x = CENTER - m_Width.value / 2 - 120 + (m_Width.value + 240) * smooth(0, 1, shine);
        QLinearGradient light(x - 110, 0, x + 110, 46);
        light.setColorAt(0, fade(tone, 0));
        light.setColorAt(0.5, fade(tone, 0.18 * std::sin(shine * M_PI)));
        light.setColorAt(1, fade(tone, 0));
        painter.fillRect(QRectF(CENTER - m_Width.value / 2, 0, m_Width.value, m_Height.value), light);
    }

    painter.setOpacity(shown);
    const double grown = m_ReducedMotion ? 1 : 0.8 + 0.2 * shown;
    const QRectF picture(left, top + (height - CARD_PICTURE) / 2, CARD_PICTURE, CARD_PICTURE);
    painter.save();
    painter.translate(picture.center());
    painter.scale(grown, grown);
    painter.translate(-picture.center());
    const QPointF c = picture.center();
    if (m_Card.kind == Kind::Music || m_Card.kind == Kind::Clip) {
        drawCover(painter, picture, m_Card.picture, 13);
        if (m_Card.kind == Kind::Clip) {
            painter.setBrush(fade(Qt::black, 0.55));
            painter.drawEllipse(c, 12, 12);
            painter.setBrush(Qt::white);
            painter.drawPolygon(QPolygonF({c + QPointF(-3.4, -5.4), c + QPointF(-3.4, 5.4), c + QPointF(5.4, 0)}));
        }
    }
    else if (m_Card.kind == Kind::Notification && !m_Card.picture.isNull()) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(RAISED_HOVER);
        painter.drawRoundedRect(picture, 13, 13);
        drawCover(painter, picture.adjusted(8, 8, -8, -8), m_Card.picture, 5);
    }
    else {
        painter.setPen(Qt::NoPen);
        painter.setBrush(m_Card.kind == Kind::AirDrop ? mix(Qt::black, STANDBY, 0.2) : LIT_DEEP);
        painter.drawEllipse(picture);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(tone, 2.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        const double drawn = m_ReducedMotion ? 1 : smooth(0.25, 0.7, m_CardTime);
        if (m_Card.kind == Kind::Done && drawn > 0) {
            // The circle closes, then the check mark is written
            painter.drawArc(picture.adjusted(3, 3, -3, -3), 90 * 16, -int(360 * 16 * smooth(0, 0.6, drawn)));
            const QPointF a = c + QPointF(-8.5, 1), b = c + QPointF(-2.8, 7), e = c + QPointF(9, -6.5);
            const double pen = smooth(0.5, 1, drawn);
            QPolygonF mark({a, a + (b - a) * std::min(1.0, pen / 0.4)});
            if (pen > 0.4) {
                mark.append(b + (e - b) * (pen - 0.4) / 0.6);
            }
            if (pen > 0) {
                painter.drawPolyline(mark);
            }
        }
        else if (m_Card.kind == Kind::File) {
            // An arrow that lands in its tray
            const double fall = -7 * (1 - drawn);
            painter.drawLine(c + QPointF(0, -10 + fall), c + QPointF(0, 4 + fall));
            painter.drawPolyline(QPolygonF({c + QPointF(-5.5, -1.5 + fall), c + QPointF(0, 4 + fall), c + QPointF(5.5, -1.5 + fall)}));
            painter.drawPolyline(QPolygonF({c + QPointF(-10, 5), c + QPointF(-10, 10.5), c + QPointF(10, 10.5), c + QPointF(10, 5)}));
        }
        else if (m_Card.kind == Kind::AirDrop) {
            // Waves that leave one after the other, open at the bottom like the sign of AirDrop
            const QPointF heart = c + QPointF(0, 2);
            for (int i = 0; i < 3; i++) {
                const double wave = m_ReducedMotion ? 1 : smooth(0.2 + 0.18 * i, 0.55 + 0.18 * i, m_CardTime);
                const double radius = (4.6 + 4.4 * i) * (0.7 + 0.3 * wave);
                painter.setPen(QPen(fade(tone, wave * (1 - 0.22 * i)), 2.2, Qt::SolidLine, Qt::RoundCap));
                painter.drawArc(QRectF(heart - QPointF(radius, radius), QSizeF(2 * radius, 2 * radius)), -48 * 16, 276 * 16);
            }
            painter.setPen(Qt::NoPen);
            painter.setBrush(tone);
            painter.drawEllipse(heart, 1.8, 1.8);
        }
        else if (m_Card.kind == Kind::Notification) {
            QPainterPath bell;
            bell.moveTo(c + QPointF(-9, 6));
            bell.cubicTo(c + QPointF(-5.5, 2), c + QPointF(-8, -10), c + QPointF(0, -10));
            bell.cubicTo(c + QPointF(8, -10), c + QPointF(5.5, 2), c + QPointF(9, 6));
            bell.closeSubpath();
            painter.drawPath(bell);
            painter.drawLine(c + QPointF(-2.5, 10.5), c + QPointF(2.5, 10.5));
        }
    }
    painter.restore();

    const double text = picture.right() + 14 + (1 - shown) * 14;
    const double room = m_Width.target - 24 - CARD_PICTURE - 14 - 28 - (m_Card.kind == Kind::Music ? 38 : 0);
    double y = top + (height - textHeight) / 2;
    if (!m_Card.source.isEmpty()) {
        const QFont tiny = font(11, QFont::DemiBold);
        painter.setPen(fade(tone, 0.9));
        painter.setFont(tiny);
        painter.drawText(QRectF(text, y - 1, room, 15), Qt::AlignLeft | Qt::AlignVCenter, elided(tiny, m_Card.source, room));
        y += 15;
    }
    const QFont strong = font(15, QFont::DemiBold), plain = font(13, QFont::Normal);
    painter.setPen(TEXT);
    painter.setFont(strong);
    painter.drawText(QRectF(text, y, room, 21), Qt::AlignLeft | Qt::AlignVCenter, elided(strong, m_Card.title.simplified(), room));
    y += 21;
    painter.setPen(MUTED);
    painter.setFont(plain);
    for (const QString& line : detail) {
        painter.drawText(QRectF(text, y, room, 18), Qt::AlignLeft | Qt::AlignVCenter, elided(plain, line, room));
        y += 18;
    }

    if (m_Card.kind == Kind::Music && m_Music.playing && !(m_BarsElsewhere && !bars().bars.isEmpty())) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(m_MusicTone);
        for (const QRectF& bar : barsAt(CENTER + m_Width.target / 2 - 48, m_TopInset + CARD_TOP + CARD_PICTURE / 2, 22)) {
            painter.drawRoundedRect(bar, bar.width() / 2, bar.width() / 2);
        }
    }
    painter.setOpacity(1);
}

// Shares of a full circle, -1 when the PC says nothing
double NotchMenu::gaugeTarget(int index) const
{
    const PcHealth& health = m_Status.health;
    switch (index) {
    case 0: return health.graphics < 0 ? -1 : health.graphics / 100.0;
    case 1: return health.degrees < 0 ? -1 : std::clamp((health.degrees - 20) / 75.0, 0.0, 1.0);
    case 2: return health.processor < 0 ? -1 : health.processor / 100.0;
    default: return health.memory < 0 || health.memoryTotal <= 0 ? -1 : std::clamp(health.memory / health.memoryTotal, 0.0, 1.0);
    }
}

void NotchMenu::paintGauges(QPainter& painter) const
{
    const PcHealth& health = m_Status.health;
    const QString names[] = {phrase("Graphics card"), phrase("Temperature"), phrase("Processor"), phrase("Memory")};
    const QString details[] = {health.graphicsName, phrase("of the graphics card"), health.processorName,
                               health.memoryTotal > 0 ? phrase("of %1 GB").arg(qRound(health.memoryTotal)) : QString()};
    const double gap = 10, width = (RIGHT - LEFT - 3 * gap) / GAUGES;
    for (int i = 0; i < GAUGES; i++) {
        const QRectF card(LEFT + i * (width + gap), GAUGE_TOP, width, GAUGE_HEIGHT);
        const bool known = gaugeTarget(i) >= 0;
        const double value = m_Gauges[i];
        // The temperature warns at 80 and alarms at 87, the rest only warns when full
        const QColor tone = i == 1 ? (health.degrees >= 87 ? DANGER : health.degrees >= 80 ? STANDBY : LIT) : value > 0.93 ? STANDBY : LIT;
        painter.setPen(Qt::NoPen);
        painter.setBrush(RAISED);
        painter.drawRoundedRect(card, 20, 20);

        const QRectF ring(card.left() + 14, card.top() + 13, 46, 46);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(QColor(0x2a, 0x36, 0x3c), 5, Qt::SolidLine, Qt::RoundCap));
        painter.drawArc(ring, 225 * 16, -270 * 16);
        if (known) {
            painter.setPen(QPen(fade(tone, 0.16), 11, Qt::SolidLine, Qt::RoundCap));
            painter.drawArc(ring, 225 * 16, -int(270 * 16 * std::max(0.01, value)));
            painter.setPen(QPen(tone, 5, Qt::SolidLine, Qt::RoundCap));
            painter.drawArc(ring, 225 * 16, -int(270 * 16 * std::max(0.01, value)));
        }

        const QString figure = !known ? QStringLiteral("…") : i == 1 ? QString::fromUtf8("%1°").arg(health.degrees)
                               : i == 3 ? phrase("%1 GB").arg(health.memory, 0, 'f', health.memory < 10 ? 1 : 0)
                                        : QString("%1 %").arg(i == 0 ? health.graphics : health.processor);
        painter.setPen(known ? TEXT : MUTED);
        painter.setFont(font(20, QFont::DemiBold));
        drawLabel(painter, QRectF(ring.right() + 9, ring.top() + 5, card.right() - ring.right() - 19, 36), Qt::AlignRight | Qt::AlignVCenter, figure);
        const QFont strong = font(12, QFont::DemiBold), tiny = font(11, QFont::Normal);
        painter.setPen(TEXT);
        painter.setFont(strong);
        drawLabel(painter, QRectF(card.left() + 14, card.bottom() - 36, width - 24, 16), Qt::AlignLeft | Qt::AlignVCenter, names[i]);
        painter.setPen(MUTED);
        painter.setFont(tiny);
        painter.drawText(QRectF(card.left() + 14, card.bottom() - 21, width - 24, 15), Qt::AlignLeft | Qt::AlignVCenter, elided(tiny, details[i], width - 24));
    }
}

void NotchMenu::paintPath(QPainter& painter) const
{
    using Place = Verdict::Place;
    const Verdict& verdict = m_Status.verdict;
    const QRectF card(LEFT, PATH_TOP, RIGHT - LEFT, PATH_HEIGHT);
    painter.setPen(Qt::NoPen);
    painter.setBrush(RAISED);
    painter.drawRoundedRect(card, 20, 20);

    const auto time = [](double ms) { return ms < 0 ? QStringLiteral("…") : ms < 10 ? QString("%1 ms").arg(ms, 0, 'f', 1) : QString("%1 ms").arg(qRound(ms)); };
    const int latency = latestLatency();
    struct { Place place; QString name, figure; } const stops[] = {
        {Place::Pc, phrase("PC"), phrase("prepares in %1").arg(time(m_Status.hostMs))},
        {Place::Network, phrase("Network"), m_Status.lost > 0 ? phrase("%1, %2 % lost").arg(delayText(latency)).arg(m_Status.lost) : phrase("%1, nothing lost").arg(delayText(latency))},
        {Place::Mac, phrase("Mac"), phrase("shows in %1").arg(time(m_Status.decodeMs))},
    };
    const double width = (card.width() - 20) / 3, y = card.center().y();
    const QFont strong = font(14, QFont::DemiBold), plain = font(12, QFont::Normal);
    for (int i = 0; i < 3; i++) {
        const bool guilty = verdict.known && verdict.place == stops[i].place;
        const QColor tone = guilty ? STANDBY : verdict.known ? LIT : MUTED;
        const QPointF c(card.left() + 34 + i * width, y);
        if (guilty) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(fade(STANDBY, 0.13));
            painter.drawEllipse(c, 26, 26);
        }
        painter.setPen(Qt::NoPen);
        painter.setBrush(guilty ? QColor(0x3a, 0x2a, 0x14) : LIT_DEEP);
        painter.drawEllipse(c, 20, 20);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(tone, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (stops[i].place == Place::Pc) {
            painter.drawRoundedRect(QRectF(c.x() - 6, c.y() - 9, 12, 18), 2.5, 2.5);
            painter.drawLine(c + QPointF(-2.5, -4.5), c + QPointF(2.5, -4.5));
            painter.drawPoint(c + QPointF(0, 4.5));
        }
        else if (stops[i].place == Place::Network) {
            for (int wave = 1; wave <= 2; wave++) {
                const double r = 5.5 * wave;
                painter.drawArc(QRectF(c.x() - r, c.y() + 5.5 - r, 2 * r, 2 * r), 45 * 16, 90 * 16);
            }
            painter.setBrush(tone);
            painter.drawEllipse(c + QPointF(0, 5.5), 1, 1);
        }
        else {
            painter.drawRoundedRect(QRectF(c.x() - 8, c.y() - 7.5, 16, 11), 2, 2);
            painter.drawLine(c + QPointF(-10.5, 7), c + QPointF(10.5, 7));
        }

        const double text = c.x() + 29, room = width - 54 - (i < 2 ? 22 : 4);
        painter.setPen(guilty ? STANDBY : TEXT);
        painter.setFont(strong);
        drawLabel(painter, QRectF(text, y - 19, room, 19), Qt::AlignLeft | Qt::AlignVCenter, stops[i].name);
        painter.setPen(MUTED);
        painter.setFont(plain);
        drawLabel(painter, QRectF(text, y, room, 17), Qt::AlignLeft | Qt::AlignVCenter, stops[i].figure);
        if (i < 2) {
            // The picture goes this way
            const double x = card.left() - 6 + (i + 1) * width;
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(fade(MUTED, 0.6), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.drawPolyline(QPolygonF({QPointF(x - 2.5, y - 5), QPointF(x + 2.5, y), QPointF(x - 2.5, y + 5)}));
        }
    }
}

QString NotchMenu::fixText() const
{
    switch (m_Status.verdict.fix) {
    case Verdict::Fix::LowerBitrate: return phrase("Lower the bitrate");
    case Verdict::Fix::LowerFps: return phrase("Go to 60 fps");
    case Verdict::Fix::LowerSize: return phrase("Smaller picture");
    case Verdict::Fix::BatterySettings: return phrase("Open Battery");
    case Verdict::Fix::AirDropSettings: return phrase("Open AirDrop");
    case Verdict::Fix::None: break;
    }
    return QString();
}

void NotchMenu::paintVerdict(QPainter& painter) const
{
    const Verdict& verdict = m_Status.verdict;
    const bool trouble = verdict.known && verdict.place != Verdict::Place::None;
    const QRectF card(LEFT, VERDICT_TOP, RIGHT - LEFT, VERDICT_HEIGHT);
    const QColor tone = trouble ? STANDBY : LIT;
    QLinearGradient glass(card.topLeft(), card.topRight());
    glass.setColorAt(0, mix(RAISED, tone, 0.17));
    glass.setColorAt(0.75, RAISED);
    painter.setPen(Qt::NoPen);
    painter.setBrush(glass);
    painter.drawRoundedRect(card, 20, 20);

    const QPointF c(card.left() + 34, card.center().y());
    painter.setBrush(tone);
    painter.drawEllipse(c, 13, 13);
    painter.setPen(QPen(INK, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    if (trouble) {
        painter.drawLine(c + QPointF(0, -5.5), c + QPointF(0, 1));
        painter.drawPoint(c + QPointF(0, 5.5));
    }
    else {
        painter.drawPolyline(QPolygonF({c + QPointF(-4.8, 0.4), c + QPointF(-1.5, 3.8), c + QPointF(5, -3.6)}));
    }

    const double text = card.left() + 63;
    const double room = (verdict.fix == Verdict::Fix::None ? card.right() - 20 : RIGHT - 180) - text;
    painter.setPen(TEXT);
    painter.setFont(font(15, QFont::DemiBold));
    drawLabel(painter, QRectF(text, c.y() - 21, room, 22), Qt::AlignLeft | Qt::AlignVCenter, verdict.title);
    painter.setPen(MUTED);
    painter.setFont(font(13, QFont::Normal));
    drawLabel(painter, QRectF(text, c.y() + 1, room, 19), Qt::AlignLeft | Qt::AlignVCenter, verdict.advice);
}
