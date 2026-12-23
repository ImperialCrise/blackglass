#pragma once

#include <QString>
#include <QVector>

#include <deque>
#include <mutex>

// Finds out what slows the picture down: the network, the PC or the Mac.
// Only figures in and a sentence out, so it can be tested anywhere.

struct StreamFacts
{
    // -1 when unknown
    int latency = -1, jitter = 0; // in ms
    double lostOnTheWay = 0; // frames, in %
    double lostOnTheMac = 0; // received but too late for the screen, in %
    int fps = -1, targetFps = 60;
    double hostMs = -1; // capture and encoding on the PC
    double decodeMs = -1;
    int processor = -1, graphics = -1, degrees = -1;
    bool lowPower = false;
    int wifiSignal = 0; // in dBm, 0 when the Mac is not on Wi-Fi
    bool slowWifi = false; // 2.4 GHz
    bool airDrop = false; // the Mac leaves the Wi-Fi twice a second
};

struct Verdict
{
    enum class Place { None, Pc, Network, Mac };
    enum class Fix { None, LowerBitrate, LowerFps, LowerSize, BatterySettings, AirDropSettings };
    Place place = Place::None;
    QString title, advice;
    Fix fix = Fix::None;
    bool known = false; // false until something was measured
    bool opensMacSettings() const { return fix == Fix::BatterySettings || fix == Fix::AirDropSettings; }
};

Verdict diagnose(const StreamFacts& facts);

// While AirDrop or AirPlay looks for devices around, the Mac leaves its Wi-Fi channel for a moment every 524 ms.
// The frames then come late with that very rhythm, which nothing else has.
class WifiPauses
{
public:
    // When a frame was captured by the PC and when it came, each on its own clock. From any thread.
    void add(uint64_t capturedUs, uint64_t arrivedUs);
    bool found() const;
    void clear();

private:
    struct Frame {
        uint64_t arrivedUs;
        double delayMs;
    };
    mutable std::mutex m_Lock;
    std::deque<Frame> m_Frames;
};

// Keeps the last seconds: one looks for the reason after the picture stuttered, not during
class StreamWatch
{
public:
    void add(const StreamFacts& facts);
    void clear() { m_Facts.clear(); }
    // The bad moments of these seconds, without being fooled by a single one
    StreamFacts recent() const;

private:
    QVector<StreamFacts> m_Facts;
};
