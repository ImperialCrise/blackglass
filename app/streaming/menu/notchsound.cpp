#include "notchmenu.h"
#include "notchpaint.h"
#include "settings/phrases.h"

#include <QLinearGradient>
#include <QPainter>

// The page that chooses the mic and the camera sent to the PC, and where the PC is heard

static const double CARD_TOP = 88, CARD_WIDTH = 299, CARD_HEIGHT = 208;
static const double LIST_TOP = CARD_TOP + 46, LINE = 38;
static const double CAMERA_TOP = CARD_TOP + CARD_HEIGHT + 10;
static const int SEEN = 4, CAMERAS_SEEN = 5; // the others come with the wheel
static const int MOST = 7;

static double leftOf(int column) { return LEFT + column * (CARD_WIDTH + 10); }

// The list of cameras opens upwards, over the sound output
static QRectF cameraPanel(const SoundList& list)
{
    const double height = std::min<int>(list.devices.size() + 1, CAMERAS_SEEN) * LINE + 16;
    return QRectF(leftOf(1), CAMERA_TOP - 8 - height, CARD_WIDTH, height);
}

static QRectF areaOf(int which, bool camera, const SoundList& list)
{
    return camera ? cameraPanel(list).adjusted(0, 8, 0, -8) : QRectF(leftOf(which), LIST_TOP, CARD_WIDTH, SEEN * LINE);
}

static double overflow(bool camera, const SoundList& list) { return std::max(0, int(list.devices.size()) + 1 - (camera ? CAMERAS_SEEN : SEEN)); }

static int slotOfChosen(const SoundList& list)
{
    for (int i = 0; i < list.devices.size(); i++) {
        if (list.devices[i].id == list.chosen) {
            return i + 1;
        }
    }
    return 0;
}

// Never more than the page can hold, and always the chosen one
static SoundList fitted(SoundList list)
{
    const int chosen = slotOfChosen(list) - 1;
    if (chosen >= MOST) {
        list.devices.swapItemsAt(chosen, MOST - 1);
    }
    list.devices.resize(std::min<int>(list.devices.size(), MOST));
    return list;
}

void NotchMenu::refreshSounds()
{
    SoundList* fresh[LISTS] = {&m_Status.inputs, &m_Status.outputs, &m_Status.cameras};
    bool same = true;
    for (int i = 0; i < LISTS; i++) {
        *fresh[i] = fitted(*fresh[i]);
        same = same && m_Pickers[i].list.devices == fresh[i]->devices;
        m_Pickers[i].list = *fresh[i];
    }
    if (same) {
        return;
    }

    // These buttons come last, so the others keep their place
    while (!m_Items.isEmpty() && m_Items.last().slot >= 0) {
        m_Items.removeLast();
    }
    for (int* index : {&m_Hovered, &m_Pressed, &m_Focused}) {
        if (*index >= m_Items.size()) {
            *index = -1;
        }
    }
    const QString follows[LISTS] = {phrase("Follows the mic chosen in the settings of the Mac"), phrase("Follows the output chosen in the settings of the Mac"),
                                    phrase("Follows the camera preferred by the Mac")};
    for (int i = 0; i < LISTS; i++) {
        Picker& picker = m_Pickers[i];
        const QRectF area = areaOf(i, i == CAMERAS, picker.list);
        for (int slot = 0; slot <= picker.list.devices.size(); slot++) {
            const SoundDevice device = slot > 0 ? picker.list.devices[slot - 1] : SoundDevice();
            QString hint;
            if (slot == 0) {
                hint = follows[i];
            }
            else if (!device.present) {
                hint = phrase("Unplugged: the one of the Mac is used until it comes back");
            }
            else if (i == MICS && device.kind == SoundDevice::Kind::Bluetooth) {
                hint = phrase("A Bluetooth mic can lower the sound quality of the headset");
            }
            m_Items.append({actionOf(i), Kind::Device, (i == CAMERAS ? CAMERA_ROW + 1 : SOUND_ROW + 2) + slot,
                            QRectF(area.left() + 8, area.top() + slot * LINE + 1, CARD_WIDTH - 16, LINE - 2),
                            slot == 0 ? phrase("Same as the Mac") : device.name, 0, hint, slot});
        }
        const double most = overflow(i == CAMERAS, picker.list);
        picker.goal = std::min(picker.goal, most);
        picker.scroll = std::min(picker.scroll, most);
        picker.thumb = slotOfChosen(picker.list);
    }
}

void NotchMenu::openSound()
{
    if (!isOpen() || m_Page == Page::Sound) {
        return;
    }
    openPage(Page::Sound);
    m_Drop = 0;
    for (int i = 0; i < LISTS; i++) {
        Picker& picker = m_Pickers[i];
        picker.thumb = slotOfChosen(picker.list);
        picker.goal = picker.scroll = std::clamp(picker.thumb - (i == CAMERAS ? CAMERAS_SEEN : SEEN) + 1, 0.0, overflow(i == CAMERAS, picker.list));
    }
}

void NotchMenu::dropCameras(bool open)
{
    m_Dropped = open;
    m_Hovered = m_Pressed = -1;
    m_Dirty = true;
    if (open) {
        Picker& picker = m_Pickers[CAMERAS];
        picker.thumb = slotOfChosen(picker.list);
        picker.goal = picker.scroll = std::clamp(picker.thumb - CAMERAS_SEEN + 1, 0.0, overflow(true, picker.list));
    }
    else if (m_Focused >= 0) {
        for (int i = 0; i < m_Items.size(); i++) {
            if (m_Items[i].action == Action::OpenCameras) m_Focused = i;
        }
    }
}

QString NotchMenu::pickedDevice() const
{
    const SoundList& list = m_Pickers[m_PickedList].list;
    return m_PickedSlot > 0 && m_PickedSlot <= list.devices.size() ? list.devices[m_PickedSlot - 1].id : QString();
}

NotchMenu::Action NotchMenu::pick(int index)
{
    const Item item = m_Items[index];
    if (item.kind == Kind::Device) {
        m_PickedList = listOf(item.action);
        m_PickedSlot = item.slot;
        if (m_PickedList == CAMERAS) {
            dropCameras(false);
        }
    }
    return item.action;
}

bool NotchMenu::isPicked(const Item& item) const
{
    return item.slot == slotOfChosen(m_Pickers[listOf(item.action)].list);
}

bool NotchMenu::isInList(const Item& item) const
{
    const List list = listOf(item.action);
    return areaOf(list, list == CAMERAS, m_Pickers[list].list).contains(place(item).center());
}

void NotchMenu::wheel(const QPointF& point, double lines)
{
    const List list = m_Dropped ? CAMERAS : point.x() < CENTER ? MICS : SPEAKERS;
    Picker& picker = m_Pickers[list];
    m_WheelLeft += lines;
    const int whole = int(m_WheelLeft); // a trackpad gives fractions
    m_WheelLeft -= whole;
    picker.goal = std::clamp(picker.goal - whole, 0.0, overflow(list == CAMERAS, picker.list));
    m_Dirty = true;
}

void NotchMenu::revealFocused()
{
    if (m_Focused < 0 || m_Items[m_Focused].kind != Kind::Device) {
        return;
    }
    const Item& item = m_Items[m_Focused];
    const List list = listOf(item.action);
    double& goal = m_Pickers[list].goal;
    goal = std::clamp(goal, double(item.slot - (list == CAMERAS ? CAMERAS_SEEN : SEEN) + 1), double(item.slot));
}

double NotchMenu::scrollOf(const Item& item) const
{
    return item.slot < 0 ? 0 : LINE * m_Pickers[listOf(item.action)].scroll;
}

bool NotchMenu::isSoundMoving() const
{
    return m_Drop != (m_Dropped ? 1 : 0) || std::any_of(m_Pickers, m_Pickers + LISTS, [](const Picker& picker) {
        return picker.thumb != slotOfChosen(picker.list) || picker.scroll != picker.goal;
    });
}

void NotchMenu::advanceSound(double seconds)
{
    const double speed = m_ReducedMotion ? 1e6 : 22;
    for (Picker& picker : m_Pickers) {
        glide(picker.thumb, slotOfChosen(picker.list), seconds, speed);
        glide(picker.scroll, picker.goal, seconds, speed);
    }
    glide(m_Drop, m_Dropped ? 1 : 0, seconds, speed);
}

static void paintThumb(QPainter& painter, const QRectF& area, double line)
{
    painter.save();
    painter.setClipRect(area, Qt::IntersectClip);
    painter.setPen(Qt::NoPen);
    painter.setBrush(LIT);
    painter.drawRoundedRect(QRectF(area.left() + 8, area.top() + line * LINE + 1, CARD_WIDTH - 16, LINE - 2), 18, 18);
    painter.restore();
}

void NotchMenu::paintSoundCards(QPainter& painter) const
{
    for (const List i : {MICS, SPEAKERS}) {
        const Picker& picker = m_Pickers[i];
        painter.setPen(Qt::NoPen);
        painter.setBrush(RAISED);
        painter.drawRoundedRect(QRectF(leftOf(i), CARD_TOP, CARD_WIDTH, CARD_HEIGHT), 22, 22);
        paintThumb(painter, areaOf(i, false, picker.list), picker.thumb - picker.scroll);

        if (picker.list.devices.isEmpty()) {
            painter.setPen(MUTED);
            painter.setFont(font(13, QFont::Normal));
            drawLabel(painter, QRectF(leftOf(i) + 20, LIST_TOP + LINE + 8, CARD_WIDTH - 40, 24), Qt::AlignCenter,
                      i == MICS ? phrase("No mic found") : phrase("No output found"));
        }
    }
}

// Above the lines: what is cut fades away instead of stopping dead
void NotchMenu::paintListEdges(QPainter& painter, int which) const
{
    const Picker& picker = m_Pickers[which];
    const double most = overflow(which == CAMERAS, picker.list);
    const QRectF area = areaOf(which, which == CAMERAS, picker.list).adjusted(8, 0, -8, 0); // clear of the rounded corners
    for (const bool top : {true, false}) {
        const double hidden = std::clamp(top ? picker.scroll : most - picker.scroll, 0.0, 1.0);
        if (hidden <= 0) {
            continue;
        }
        const QRectF edge(area.left(), top ? area.top() - 1 : area.bottom() - 25, area.width(), 26);
        QLinearGradient veil(edge.topLeft(), edge.bottomLeft());
        veil.setColorAt(top ? 0 : 1, fade(RAISED, hidden));
        veil.setColorAt(top ? 1 : 0, fade(RAISED, 0));
        painter.setPen(Qt::NoPen);
        painter.setBrush(veil);
        painter.drawRect(edge);
        const QPointF c(area.center().x(), top ? area.top() + 4 : area.bottom() + 1);
        const double tip = top ? -2.5 : 2.5;
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(fade(LIT, hidden), 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(QPolygonF({c + QPointF(-6, -tip), c + QPointF(0, tip), c + QPointF(6, -tip)}));
    }
}

static void paintPhone(QPainter& painter, const QPointF& c)
{
    painter.drawRoundedRect(QRectF(c.x() - 5, c.y() - 8.5, 10, 17), 2.6, 2.6);
    painter.drawLine(c + QPointF(-1.2, -5.6), c + QPointF(1.2, -5.6));
}

// The camera in use, and the arrow that opens the others
void NotchMenu::paintDropdown(QPainter& painter, const Item& item) const
{
    const SoundList& list = m_Pickers[CAMERAS].list;
    const int slot = slotOfChosen(list);
    const SoundDevice device = slot > 0 ? list.devices[slot - 1] : SoundDevice();
    const bool usable = !list.devices.isEmpty() && device.present;
    const QRectF rect = place(item);
    painter.setPen(Qt::NoPen);
    painter.setBrush(mix(RAISED, RAISED_HOVER, std::max(item.glow, m_Drop)));
    painter.drawRoundedRect(rect, 22, 22);
    if (m_Drop > 0) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(fade(LIT, 0.55 * m_Drop), 1.4));
        painter.drawRoundedRect(rect.adjusted(0.7, 0.7, -0.7, -0.7), 21.3, 21.3);
    }

    const QColor color = usable ? mix(TEXT, Qt::white, item.glow * 0.5) : MUTED;
    const QPointF c(rect.left() + 29, rect.center().y());
    if (device.kind == SoundDevice::Kind::Phone) {
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(usable ? LIT : MUTED, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        paintPhone(painter, c);
    }
    else {
        paintDevice(painter, true, c, usable ? LIT : MUTED);
    }

    const double left = rect.left() + 50, room = rect.right() - left - 46;
    const QString name = slot > 0 ? device.name : list.devices.isEmpty() ? phrase("No camera found") : list.standard.isEmpty() ? phrase("Same as the Mac") : list.standard;
    painter.setPen(color);
    painter.setFont(font(14, QFont::Medium));
    painter.drawText(QRectF(left, rect.top(), room, rect.height()), Qt::AlignLeft | Qt::AlignVCenter, QFontMetricsF(painter.font()).elidedText(name, Qt::ElideRight, room));

    // It turns over as the list opens
    const QPointF arrow(rect.right() - 28, rect.center().y());
    const double tip = 3 - 6 * m_Drop;
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(mix(MUTED, LIT, std::max(item.glow, m_Drop)), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolyline(QPolygonF({arrow + QPointF(-5.5, -tip), arrow + QPointF(0, tip), arrow + QPointF(5.5, -tip)}));
}

void NotchMenu::paintCameras(QPainter& painter) const
{
    if (m_Drop <= 0) {
        return;
    }
    // The rest of the page steps back
    painter.setPen(Qt::NoPen);
    painter.setBrush(fade(Qt::black, 0.55 * m_Drop));
    for (const int column : {0, 1}) {
        painter.drawRoundedRect(QRectF(leftOf(column), CARD_TOP, CARD_WIDTH, CARD_HEIGHT), 22, 22);
    }
    painter.drawRoundedRect(QRectF(leftOf(0), CAMERA_TOP, CARD_WIDTH, 44), 22, 22);

    const Picker& picker = m_Pickers[CAMERAS];
    const QRectF panel = cameraPanel(picker.list);
    painter.save();
    painter.setOpacity(painter.opacity() * m_Drop);
    painter.translate(0, (1 - m_Drop) * 12);
    for (int i = 5; i > 0; i--) {
        painter.setBrush(QColor(0, 0, 0, 38));
        painter.drawRoundedRect(panel.adjusted(-i * 2, -i * 2, i * 2, i * 2), 22 + i * 2, 22 + i * 2);
    }
    painter.setPen(QPen(fade(LIT, 0.35), 1.2));
    painter.setBrush(RAISED);
    painter.drawRoundedRect(panel.adjusted(0.6, 0.6, -0.6, -0.6), 22, 22);
    paintThumb(painter, areaOf(CAMERAS, true, picker.list), picker.thumb - picker.scroll);
    for (int i = 0; i < m_Items.size(); i++) {
        if (m_Items[i].action == Action::PickCamera) {
            painter.save();
            paintItem(painter, i);
            painter.restore();
        }
    }
    paintListEdges(painter, CAMERAS);
    painter.restore();
}

static void paintSpeaker(QPainter& painter, const QPointF& c, const QColor& color, double waves)
{
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolygon(QPolygonF({c + QPointF(-7.5, -2.5), c + QPointF(-4.5, -2.5), c + QPointF(-0.5, -6), c + QPointF(-0.5, 6), c + QPointF(-4.5, 2.5), c + QPointF(-7.5, 2.5)}));
    painter.drawArc(QRectF(c.x() - 2.5, c.y() - 3.5, 7, 7), -50 * 16, 100 * 16);
    painter.setPen(QPen(fade(color, waves), 1.6, Qt::SolidLine, Qt::RoundCap));
    painter.drawArc(QRectF(c.x() - 4, c.y() - 6.5, 13, 13), -50 * 16, 100 * 16);
}

void NotchMenu::paintSoundButton(QPainter& painter, const Item& item) const
{
    const QRectF rect = place(item);
    painter.setPen(Qt::NoPen);
    painter.setBrush(mix(RAISED, RAISED_HOVER, item.glow));
    painter.drawEllipse(rect);
    paintSpeaker(painter, rect.center(), LIT, 0.45 + 0.55 * item.glow);
}

void NotchMenu::paintDeviceLine(QPainter& painter, const Item& item, const QRectF& rect) const
{
    const List which = listOf(item.action);
    const SoundList& list = m_Pickers[which].list;
    const SoundDevice device = item.slot > 0 && item.slot <= list.devices.size() ? list.devices[item.slot - 1] : SoundDevice();
    painter.setClipRect(areaOf(which, which == CAMERAS, list), Qt::IntersectClip);

    // Dark on the light as it passes under the line, not only once it has arrived
    const double lit = std::clamp(1 - std::abs(m_Pickers[which].thumb - item.slot), 0.0, 1.0);
    painter.setPen(Qt::NoPen);
    painter.setBrush(fade(RAISED_HOVER, item.glow * (1 - lit)));
    painter.drawRoundedRect(rect, 18, 18);

    const QColor color = mix(mix(TEXT, Qt::white, item.glow * 0.5), INK, lit), quiet = mix(MUTED, mix(INK, LIT, 0.25), lit);
    const QPointF c(rect.left() + 21, rect.center().y());
    const QPen pen(device.present ? color : quiet, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    if (item.slot == 0) {
        // The Mac itself
        painter.drawRoundedRect(QRectF(c.x() - 7, c.y() - 6, 14, 9.5), 2, 2);
        painter.drawLine(c + QPointF(-9.5, 6), c + QPointF(9.5, 6));
    }
    else if (device.kind == SoundDevice::Kind::Bluetooth || device.kind == SoundDevice::Kind::Headphones) {
        painter.drawArc(QRectF(c.x() - 7.5, c.y() - 7.5, 15, 15), 0, 180 * 16);
        painter.drawRoundedRect(QRectF(c.x() - 8, c.y(), 4, 7), 1.8, 1.8);
        painter.drawRoundedRect(QRectF(c.x() + 4, c.y(), 4, 7), 1.8, 1.8);
    }
    else if (device.kind == SoundDevice::Kind::Screen) {
        painter.drawRoundedRect(QRectF(c.x() - 8.5, c.y() - 7, 17, 10.5), 2, 2);
        painter.drawLine(c + QPointF(0, 3.5), c + QPointF(0, 7));
        painter.drawLine(c + QPointF(-4, 7), c + QPointF(4, 7));
    }
    else if (device.kind == SoundDevice::Kind::Phone) {
        paintPhone(painter, c);
    }
    else if (which != SPEAKERS) {
        painter.save();
        painter.translate(c);
        painter.scale(0.86, 0.86);
        paintDevice(painter, which == CAMERAS, QPointF(0, 0), pen.color());
        painter.restore();
    }
    else {
        paintSpeaker(painter, c, pen.color(), 1);
    }

    const double left = rect.left() + 42, room = rect.right() - left - 34;
    const QString second = item.slot == 0 ? list.standard : device.present ? QString() : phrase("Unplugged");
    auto write = [&](const QFont& font, const QColor& tone, double top, double height, const QString& text) {
        painter.setPen(tone);
        painter.setFont(font);
        painter.drawText(QRectF(left, top, room, height), Qt::AlignLeft | Qt::AlignVCenter, QFontMetricsF(font).elidedText(text, Qt::ElideRight, room));
    };
    write(font(14, QFont::Medium), device.present ? color : quiet, second.isEmpty() ? rect.top() : rect.top() + 2, second.isEmpty() ? rect.height() : 18, item.label);
    if (!second.isEmpty()) {
        write(font(11, QFont::Normal), quiet, rect.top() + 19, 14, second);
    }

    if (lit > 0) {
        const QPointF mark(rect.right() - 20, rect.center().y());
        painter.setPen(QPen(fade(INK, lit), 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.drawPolyline(QPolygonF({mark + QPointF(-5, 0), mark + QPointF(-1.5, 3.8), mark + QPointF(5.5, -4)}));
    }
}
