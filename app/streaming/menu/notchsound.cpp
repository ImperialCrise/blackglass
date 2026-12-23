#include "notchmenu.h"
#include "notchpaint.h"
#include "settings/phrases.h"

#include <QLinearGradient>
#include <QPainter>

// The page that chooses the mic sent to the PC, and where the PC is heard

static const double CARD_TOP = 88, CARD_WIDTH = 299, CARD_HEIGHT = 246;
static const double LIST_TOP = CARD_TOP + 46, LINE = 38;
static const int SEEN = 5; // the others come with the wheel
static const int MOST = 7;

static double leftOf(bool input) { return input ? LEFT : LEFT + CARD_WIDTH + 10; }
static QRectF listArea(bool input) { return QRectF(leftOf(input), LIST_TOP, CARD_WIDTH, SEEN * LINE); }
static double overflow(const SoundList& list) { return std::max(0, int(list.devices.size()) + 1 - SEEN); }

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
    m_Status.inputs = fitted(m_Status.inputs);
    m_Status.outputs = fitted(m_Status.outputs);
    if (m_Inputs.devices == m_Status.inputs.devices && m_Outputs.devices == m_Status.outputs.devices) {
        m_Inputs = m_Status.inputs;
        m_Outputs = m_Status.outputs;
        return;
    }
    m_Inputs = m_Status.inputs;
    m_Outputs = m_Status.outputs;

    // These buttons come last, so the others keep their place
    while (!m_Items.isEmpty() && m_Items.last().slot >= 0) {
        m_Items.removeLast();
    }
    for (int* index : {&m_Hovered, &m_Pressed, &m_Focused}) {
        if (*index >= m_Items.size()) {
            *index = -1;
        }
    }
    for (const bool input : {true, false}) {
        const SoundList& list = input ? m_Inputs : m_Outputs;
        for (int slot = 0; slot <= list.devices.size(); slot++) {
            const SoundDevice device = slot > 0 ? list.devices[slot - 1] : SoundDevice();
            QString hint;
            if (slot == 0) {
                hint = input ? phrase("Follows the mic chosen in the settings of the Mac") : phrase("Follows the output chosen in the settings of the Mac");
            }
            else if (!device.present) {
                hint = phrase("Unplugged: the one of the Mac is used until it comes back");
            }
            else if (input && device.kind == SoundDevice::Kind::Bluetooth) {
                hint = phrase("A Bluetooth mic can lower the sound quality of the headset");
            }
            m_Items.append({input ? Action::PickInput : Action::PickOutput, Kind::Device, SOUND_ROW + 2 + slot,
                            QRectF(leftOf(input) + 8, LIST_TOP + slot * LINE + 1, CARD_WIDTH - 16, LINE - 2),
                            slot == 0 ? phrase("Same as the Mac") : device.name, 0, hint, slot});
        }
        double& scroll = input ? m_InputScroll : m_OutputScroll;
        double& goal = input ? m_InputGoal : m_OutputGoal;
        goal = std::min(goal, overflow(list));
        scroll = std::min(scroll, overflow(list));
    }
    m_InputThumb = slotOfChosen(m_Inputs);
    m_OutputThumb = slotOfChosen(m_Outputs);
}

void NotchMenu::openSound()
{
    if (!isOpen() || m_Page == Page::Sound) {
        return;
    }
    openPage(Page::Sound);
    m_InputThumb = slotOfChosen(m_Inputs);
    m_OutputThumb = slotOfChosen(m_Outputs);
    m_InputGoal = m_InputScroll = std::clamp(m_InputThumb - SEEN + 1, 0.0, overflow(m_Inputs));
    m_OutputGoal = m_OutputScroll = std::clamp(m_OutputThumb - SEEN + 1, 0.0, overflow(m_Outputs));
}

QString NotchMenu::pickedDevice() const
{
    const SoundList& list = m_PickedInput ? m_Inputs : m_Outputs;
    return m_PickedSlot > 0 && m_PickedSlot <= list.devices.size() ? list.devices[m_PickedSlot - 1].id : QString();
}

NotchMenu::Action NotchMenu::pick(int index)
{
    const Item& item = m_Items[index];
    if (item.kind == Kind::Device) {
        m_PickedInput = item.action == Action::PickInput;
        m_PickedSlot = item.slot;
    }
    return item.action;
}

bool NotchMenu::isPicked(const Item& item) const
{
    return item.slot == slotOfChosen(item.action == Action::PickInput ? m_Inputs : m_Outputs);
}

bool NotchMenu::isInList(const Item& item) const
{
    const QRectF rect = place(item);
    return listArea(item.action == Action::PickInput).contains(rect.center());
}

void NotchMenu::wheel(const QPointF& point, double lines)
{
    const bool input = point.x() < CENTER;
    double& goal = input ? m_InputGoal : m_OutputGoal;
    m_WheelLeft += lines;
    const int whole = int(m_WheelLeft); // a trackpad gives fractions
    m_WheelLeft -= whole;
    goal = std::clamp(goal - whole, 0.0, overflow(input ? m_Inputs : m_Outputs));
    m_Dirty = true;
}

void NotchMenu::revealFocused()
{
    if (m_Focused < 0 || m_Items[m_Focused].kind != Kind::Device) {
        return;
    }
    const Item& item = m_Items[m_Focused];
    double& goal = item.action == Action::PickInput ? m_InputGoal : m_OutputGoal;
    goal = std::clamp(goal, double(item.slot - SEEN + 1), double(item.slot));
}

double NotchMenu::scrollOf(const Item& item) const
{
    return item.slot < 0 ? 0 : LINE * (item.action == Action::PickInput ? m_InputScroll : m_OutputScroll);
}

bool NotchMenu::isSoundMoving() const
{
    return m_InputThumb != slotOfChosen(m_Inputs) || m_OutputThumb != slotOfChosen(m_Outputs) ||
           m_InputScroll != m_InputGoal || m_OutputScroll != m_OutputGoal;
}

void NotchMenu::advanceSound(double seconds)
{
    const double speed = m_ReducedMotion ? 1e6 : 22;
    glide(m_InputThumb, slotOfChosen(m_Inputs), seconds, speed);
    glide(m_OutputThumb, slotOfChosen(m_Outputs), seconds, speed);
    glide(m_InputScroll, m_InputGoal, seconds, speed);
    glide(m_OutputScroll, m_OutputGoal, seconds, speed);
}

void NotchMenu::paintSoundCards(QPainter& painter) const
{
    for (const bool input : {true, false}) {
        const SoundList& list = input ? m_Inputs : m_Outputs;
        const double scroll = input ? m_InputScroll : m_OutputScroll;
        painter.setPen(Qt::NoPen);
        painter.setBrush(RAISED);
        painter.drawRoundedRect(QRectF(leftOf(input), CARD_TOP, CARD_WIDTH, CARD_HEIGHT), 22, 22);

        painter.save();
        painter.setClipRect(listArea(input), Qt::IntersectClip);
        const double y = LIST_TOP + ((input ? m_InputThumb : m_OutputThumb) - scroll) * LINE + 1;
        painter.setBrush(LIT);
        painter.drawRoundedRect(QRectF(leftOf(input) + 8, y, CARD_WIDTH - 16, LINE - 2), 18, 18);
        painter.restore();

        if (list.devices.isEmpty()) {
            painter.setPen(MUTED);
            painter.setFont(font(13, QFont::Normal));
            drawLabel(painter, QRectF(leftOf(input) + 20, LIST_TOP + LINE + 8, CARD_WIDTH - 40, 24), Qt::AlignCenter,
                      input ? phrase("No mic found") : phrase("No output found"));
        }
    }
}

// Above the lines: what is cut fades away instead of stopping dead
void NotchMenu::paintSoundEdges(QPainter& painter) const
{
    for (const bool input : {true, false}) {
        const double scroll = input ? m_InputScroll : m_OutputScroll, most = overflow(input ? m_Inputs : m_Outputs);
        const QRectF area = listArea(input).adjusted(8, 0, -8, 0); // clear of the rounded corners
        for (const bool top : {true, false}) {
            const double hidden = std::clamp(top ? scroll : most - scroll, 0.0, 1.0);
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
    const bool input = item.action == Action::PickInput;
    const SoundList& list = input ? m_Inputs : m_Outputs;
    const SoundDevice device = item.slot > 0 && item.slot <= list.devices.size() ? list.devices[item.slot - 1] : SoundDevice();
    painter.setClipRect(listArea(input), Qt::IntersectClip);

    // Dark on the light as it passes under the line, not only once it has arrived
    const double lit = std::clamp(1 - std::abs((input ? m_InputThumb : m_OutputThumb) - item.slot), 0.0, 1.0);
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
    else if (input) {
        painter.save();
        painter.translate(c);
        painter.scale(0.86, 0.86);
        paintDevice(painter, false, QPointF(0, 0), pen.color());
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
