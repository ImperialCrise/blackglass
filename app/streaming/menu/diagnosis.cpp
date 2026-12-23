#include "diagnosis.h"
#include "settings/phrases.h"

#include <algorithm>
#include <cmath>
#include <vector>

static const int WATCHED = 40; // measurements, one every half second

Verdict diagnose(const StreamFacts& facts)
{
    using Place = Verdict::Place;
    using Fix = Verdict::Fix;
    const auto say = [](Place place, const QString& title, const QString& advice, Fix fix = Fix::None) {
        return Verdict {place, title, advice, fix, true};
    };
    const double frameMs = 1000.0 / std::max(1, facts.targetFps);

    if (facts.latency < 0 && facts.fps < 0) {
        return {Place::None, phrase("Measuring"), phrase("A few seconds of picture are needed first"), Fix::None, false};
    }
    if (facts.latency < 0) {
        return say(Place::Network, phrase("The PC does not answer"), phrase("The connection is cut, or the PC just went to sleep"));
    }

    // The way between the two
    if (facts.airDrop) {
        return say(Place::Network, phrase("AirDrop keeps cutting the Wi-Fi"), phrase("Turn off AirDrop and AirPlay Receiver on the Mac"), Fix::AirDropSettings);
    }
    if (facts.lostOnTheWay >= 2 || facts.latency > 60 || facts.jitter > 20) {
        if (facts.wifiSignal != 0 && facts.wifiSignal <= -70) {
            return say(Place::Network, phrase("The Wi-Fi is weak here"), phrase("Get closer to the router, or lower the bitrate"), Fix::LowerBitrate);
        }
        if (facts.slowWifi) {
            return say(Place::Network, phrase("The Mac is on the slow Wi-Fi"), phrase("Pick the 5 GHz network of your router, 2.4 GHz is crowded"), Fix::LowerBitrate);
        }
        return say(Place::Network, phrase("The network cannot keep up"), phrase("A lower bitrate usually fixes it at once"), Fix::LowerBitrate);
    }

    // The PC
    const bool slowPicture = facts.fps >= 0 && facts.fps < facts.targetFps * 0.85;
    if (facts.graphics >= 97 && (slowPicture || facts.hostMs > frameMs * 0.8)) {
        return say(Place::Pc, phrase("The graphics card is at its limit"), phrase("Lower the settings of the game, or cap its frame rate"));
    }
    if (facts.processor >= 95 && (slowPicture || facts.hostMs > frameMs * 0.8)) {
        return say(Place::Pc, phrase("The processor of the PC is at its limit"), phrase("Close what you do not need, or cap the game's frame rate"));
    }
    if (facts.degrees >= 87) {
        return say(Place::Pc, phrase("The graphics card is very hot"), phrase("It slows itself down: give the PC some air"));
    }
    if (facts.hostMs > frameMs) {
        return say(Place::Pc, phrase("The PC takes long to send the picture"), phrase("A smaller picture gives it some room"), Fix::LowerSize);
    }

    // The Mac
    if (facts.lowPower) {
        return say(Place::Mac, phrase("The Mac is saving its battery"), phrase("Low Power Mode slows the screen down: turn it off"), Fix::BatterySettings);
    }
    if (facts.decodeMs > frameMs * 0.8 || facts.lostOnTheMac >= 5) {
        return facts.targetFps > 60
            ? say(Place::Mac, phrase("The Mac cannot follow this many frames"), phrase("60 per second is all its screen shows"), Fix::LowerFps)
            : say(Place::Mac, phrase("The Mac struggles to show the picture"), phrase("Close heavy apps, or pick a smaller picture"), Fix::LowerSize);
    }

    if (facts.latency > 30) {
        return say(Place::Network, phrase("The network adds a little delay"),
                   facts.wifiSignal != 0 ? phrase("Fine for work. For games, a cable or a closer router helps") : phrase("Fine for work, you may feel it in fast games"));
    }
    return say(Place::None, phrase("Everything is running well"), phrase("Nothing slowed the picture down in the last seconds"));
}

static const double PAUSE_PERIOD_MS = 524.288; // 512 time units of 1024 microseconds, set by Apple
static const uint64_t PAUSES_WATCHED_US = 12000000, PAUSES_NEEDED_US = 10000000;

void WifiPauses::add(uint64_t capturedUs, uint64_t arrivedUs)
{
    std::lock_guard<std::mutex> lock(m_Lock);
    if (!m_Frames.empty() && (arrivedUs < m_Frames.back().arrivedUs || arrivedUs - m_Frames.back().arrivedUs > 1000000)) {
        m_Frames.clear();
    }
    m_Frames.push_back({arrivedUs, (double(arrivedUs) - double(capturedUs)) / 1000});
    while (arrivedUs - m_Frames.front().arrivedUs > PAUSES_WATCHED_US) {
        m_Frames.pop_front();
    }
}

void WifiPauses::clear()
{
    std::lock_guard<std::mutex> lock(m_Lock);
    m_Frames.clear();
}

bool WifiPauses::found() const
{
    std::vector<Frame> frames;
    {
        std::lock_guard<std::mutex> lock(m_Lock);
        frames.assign(m_Frames.begin(), m_Frames.end());
    }
    // A still desktop sends too few frames to tell
    if (frames.size() < 250 || frames.back().arrivedUs - frames.front().arrivedUs < PAUSES_NEEDED_US) {
        return false;
    }

    // How late each frame is, compared with the others
    std::vector<double> delays;
    for (const Frame& frame : frames) {
        delays.push_back(frame.delayMs);
    }
    std::nth_element(delays.begin(), delays.begin() + delays.size() / 2, delays.end());
    const double usual = delays[delays.size() / 2];
    double mean = 0;
    for (Frame& frame : frames) {
        frame.delayMs = std::clamp(frame.delayMs - usual, -20.0, 80.0);
        mean += frame.delayMs / frames.size();
    }

    // How strongly the lateness follows a rhythm, in ms
    const auto strength = [&](double periodMs) {
        double x = 0, y = 0;
        for (const Frame& frame : frames) {
            const double angle = 2 * M_PI * double(frame.arrivedUs - frames.front().arrivedUs) / 1000 / periodMs;
            x += (frame.delayMs - mean) * std::cos(angle);
            y += (frame.delayMs - mean) * std::sin(angle);
        }
        return std::hypot(x, y) * 2 / frames.size();
    };
    const double here = strength(PAUSE_PERIOD_MS);
    double elsewhere = 0;
    for (const double period : {340.0, 380.0, 420.0, 455.0, 480.0, 500.0, 560.0, 600.0, 660.0, 740.0, 850.0, 1000.0}) {
        elsewhere = std::max(elsewhere, strength(period));
    }
    return here > 1.5 && here > elsewhere * 2.5;
}

void StreamWatch::add(const StreamFacts& facts)
{
    m_Facts.append(facts);
    if (m_Facts.size() > WATCHED) {
        m_Facts.removeFirst();
    }
}

// Average of the worst fifth
template <typename Value> static Value worst(const QVector<StreamFacts>& facts, Value StreamFacts::*field, bool low = false)
{
    QVector<Value> values;
    for (const StreamFacts& one : facts) {
        if (one.*field >= 0) {
            values.append(one.*field);
        }
    }
    if (values.isEmpty()) {
        return Value(-1);
    }
    std::sort(values.begin(), values.end());
    if (!low) {
        std::reverse(values.begin(), values.end());
    }
    const int count = std::max<int>(1, (values.size() + 4) / 5);
    double sum = 0;
    for (int i = 0; i < count; i++) {
        sum += double(values[i]);
    }
    return Value(sum / count);
}

StreamFacts StreamWatch::recent() const
{
    if (m_Facts.isEmpty()) {
        return {};
    }
    StreamFacts facts = m_Facts.last();
    if (facts.latency >= 0) {
        facts.latency = worst(m_Facts, &StreamFacts::latency);
    }
    facts.jitter = worst(m_Facts, &StreamFacts::jitter);
    facts.lostOnTheWay = worst(m_Facts, &StreamFacts::lostOnTheWay);
    facts.lostOnTheMac = worst(m_Facts, &StreamFacts::lostOnTheMac);
    facts.hostMs = worst(m_Facts, &StreamFacts::hostMs);
    facts.decodeMs = worst(m_Facts, &StreamFacts::decodeMs);
    facts.processor = worst(m_Facts, &StreamFacts::processor);
    facts.graphics = worst(m_Facts, &StreamFacts::graphics);
    facts.degrees = worst(m_Facts, &StreamFacts::degrees);
    facts.fps = worst(m_Facts, &StreamFacts::fps, true);
    facts.airDrop = std::any_of(m_Facts.begin(), m_Facts.end(), [](const StreamFacts& one) { return one.airDrop; });
    return facts;
}
