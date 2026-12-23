// Checks what needs neither screen nor Mac: the reason of a slow picture, the way to the PC, the fingers.
#include "../../app/backend/networkpath.h"
#include "../../app/streaming/input/trackpadgestures.h"
#include "../../app/streaming/menu/diagnosis.h"
#include "../../app/streaming/screenfollower.h"

#include <cmath>
#include <cstdio>
#include <random>

static int s_Failures = 0;
#define CHECK(condition) do { if (!(condition)) { s_Failures++; std::printf("FAILED line %d: %s\n", __LINE__, #condition); } } while (0)

static StreamFacts good()
{
    StreamFacts facts;
    facts.latency = 4; facts.jitter = 1; facts.fps = 60; facts.hostMs = 3; facts.decodeMs = 2;
    facts.processor = 20; facts.graphics = 30; facts.degrees = 55; facts.wifiSignal = -50;
    return facts;
}

static SwipeReader::Swipe slide(double x, double y, int count = 3, int still = 0)
{
    SwipeReader reader;
    SwipeReader::Swipe found = SwipeReader::Swipe::None;
    int answers = 0;
    for (int step = 0; step <= 20; step++) {
        QHash<quintptr, QPointF> fingers;
        for (int i = 0; i < count; i++) {
            const double done = i < still ? 0 : step / 20.0;
            fingers.insert(i + 1, QPointF(0.3 + 0.15 * i + x * done, 0.5 + y * done));
        }
        const SwipeReader::Swipe now = reader.touched(fingers);
        if (now != SwipeReader::Swipe::None) { found = now; answers++; }
    }
    CHECK(answers <= 1);
    return found;
}

// Frames sent at a steady rate over a Wi-Fi that pauses with some rhythm. Whether AirDrop is recognized.
static bool blamesAirDrop(double periodMs, double pauseMs, double jitterMs, double fps = 60, double seconds = 12, double hiccups = 0)
{
    std::mt19937 dice(7);
    std::uniform_real_distribution<double> chance(0, 1);
    WifiPauses pauses;
    double last = 0;
    for (double sent = 0; sent < seconds * 1000; sent += 1000 / fps) {
        double arrived = sent + 15 + jitterMs * chance(dice) + (chance(dice) < hiccups ? 50 * chance(dice) : 0);
        const double inside = periodMs > 0 ? std::fmod(arrived + 130, periodMs) : pauseMs;
        if (inside < pauseMs) arrived += pauseMs - inside;
        last = std::max(last + 0.1, arrived);
        pauses.add(uint64_t(sent * 1000) + 987654321, uint64_t(last * 1000));
    }
    return pauses.found();
}

int main()
{
    using Place = Verdict::Place;
    using Fix = Verdict::Fix;
    CHECK(diagnose(good()).place == Place::None && diagnose(good()).known);
    CHECK(!diagnose({}).known);
    { StreamFacts f = good(); f.latency = -1; CHECK(diagnose(f).place == Place::Network); }
    { StreamFacts f = good(); f.lostOnTheWay = 4; CHECK(diagnose(f).place == Place::Network && diagnose(f).fix == Fix::LowerBitrate);
      const QString strong = diagnose(f).title; f.wifiSignal = -80; const QString weak = diagnose(f).title; f.wifiSignal = -50; f.slowWifi = true;
      CHECK(strong != weak && diagnose(f).title != strong && diagnose(f).title != weak); }
    { StreamFacts f = good(); f.graphics = 99; CHECK(diagnose(f).place == Place::None); f.fps = 41; CHECK(diagnose(f).place == Place::Pc); } // busy is not slow
    { StreamFacts f = good(); f.fps = 3; CHECK(diagnose(f).place == Place::None); } // a still desktop sends few frames
    { StreamFacts f = good(); f.degrees = 90; CHECK(diagnose(f).place == Place::Pc); }
    { StreamFacts f = good(); f.hostMs = 25; CHECK(diagnose(f).place == Place::Pc && diagnose(f).fix == Fix::LowerSize); }
    { StreamFacts f = good(); f.airDrop = true; f.jitter = 25; CHECK(diagnose(f).place == Place::Network && diagnose(f).fix == Fix::AirDropSettings); }
    CHECK(blamesAirDrop(524.288, 60, 2) && blamesAirDrop(524.288, 60, 15) && blamesAirDrop(524.288, 40, 4) && blamesAirDrop(524.288, 60, 4, 30));
    CHECK(blamesAirDrop(524.288, 60, 4, 60, 12, 0.03));
    CHECK(!blamesAirDrop(0, 0, 2) && !blamesAirDrop(0, 0, 30) && !blamesAirDrop(0, 0, 4, 60, 12, 0.05) && !blamesAirDrop(0, 0, 4, 60, 12, 0.2));
    CHECK(!blamesAirDrop(500, 60, 4) && !blamesAirDrop(1000, 60, 4) && !blamesAirDrop(550, 60, 4) && !blamesAirDrop(262, 40, 4)); // another rhythm
    CHECK(!blamesAirDrop(524.288, 5, 4)); // too short to be seen
    CHECK(!blamesAirDrop(524.288, 60, 2, 60, 6) && !blamesAirDrop(524.288, 60, 2, 10)); // too early, too few frames
    { StreamFacts f = good(); f.lowPower = true; CHECK(diagnose(f).place == Place::Mac && diagnose(f).fix == Fix::BatterySettings); }
    { StreamFacts f = good(); f.targetFps = 120; f.decodeMs = 9; CHECK(diagnose(f).fix == Fix::LowerFps); f.targetFps = 60; f.decodeMs = 15; CHECK(diagnose(f).fix == Fix::LowerSize); }
    { StreamFacts f = good(); f.latency = 40; CHECK(diagnose(f).place == Place::Network && diagnose(f).fix == Fix::None); }

    { StreamWatch watch; for (int i = 0; i < 30; i++) { StreamFacts f = good(); if (i == 12) f.latency = 90; watch.add(f); } // one bad moment alone
      CHECK(diagnose(watch.recent()).place == Place::None);
      for (int i = 0; i < 8; i++) { StreamFacts f = good(); f.lostOnTheWay = 9; watch.add(f); }
      for (int i = 0; i < 10; i++) watch.add(good()); // over for five seconds, still told
      CHECK(diagnose(watch.recent()).place == Place::Network);
      for (int i = 0; i < 45; i++) watch.add(good());
      CHECK(diagnose(watch.recent()).place == Place::None); }

    const QList<QPair<QHostAddress, int>> home {{QHostAddress("192.168.1.20"), 24}, {QHostAddress("2a01:e0a:1:2::20"), 64}};
    CHECK(!NetworkPath::judge(QHostAddress("192.168.1.7"), "en0", home).away);
    CHECK(!NetworkPath::judge(QHostAddress("2a01:e0a:1:2::7"), "en0", home).away);
    CHECK(NetworkPath::judge(QHostAddress("192.168.27.7"), "en0", home).away);
    CHECK(NetworkPath::judge(QHostAddress("10.1.1.1"), "utun4", {{QHostAddress("10.1.1.2"), 24}}).away);
    CHECK(NetworkPath::judge(QHostAddress("10.1.1.1"), "utun4", {}).vpn);
    CHECK(!NetworkPath::to("127.0.0.1").away && !NetworkPath::to("127.0.0.1").interface.isEmpty());
    CHECK(!NetworkPath::to("not an address").away);

    using Step = ScreenFollower::Step;
    const QSize mac(2560, 1664), wide(3440, 1440), uhd(3840, 2160);
    { ScreenFollower f; f.fitted(mac); CHECK(f.look(mac, mac, 0) == Step::None && !f.isWaiting()); // nothing new
      f.fitted(uhd); CHECK(f.look(uhd, mac, 1000) == Step::None && f.isWaiting()); // full screen on the monitor
      CHECK(f.look(uhd, mac, 1500) == Step::None && f.look(uhd, mac, 1700) == Step::NewPicture);
      CHECK(f.look(uhd, mac, 5000) == Step::None && !f.isWaiting()); // asked once only
      CHECK(f.look(uhd, uhd, 6000) == Step::None);
      f.fitted(mac); f.look(mac, uhd, 7000); CHECK(f.look(mac, uhd, 7700) == Step::NewPicture); } // and back
    { ScreenFollower f; f.fitted(uhd); f.look(mac, uhd, 0); CHECK(f.look(mac, uhd, 700) == Step::Refit); // the cable was pulled out
      f.fitted(mac); f.look(mac, uhd, 800); CHECK(f.look(mac, uhd, 1400) == Step::None && f.look(mac, uhd, 1500) == Step::NewPicture); }
    { ScreenFollower f; f.fitted(mac); f.look(wide, mac, 0); f.look(uhd, mac, 600); // screens settling down
      CHECK(f.look(uhd, mac, 900) == Step::None && f.look(mac, mac, 1000) == Step::None && !f.isWaiting());
      f.look(uhd, mac, 0xFFFFFF00u); CHECK(f.look(uhd, mac, 0x00000300u) == Step::Refit); } // the clock starts over
    CHECK(ScreenFollower().look(QSize(), mac, 9000) == Step::None);

    using Swipe = SwipeReader::Swipe;
    CHECK(slide(0, 0.4) == Swipe::Up && slide(0, -0.4) == Swipe::Down && slide(0.3, 0) == Swipe::Right && slide(-0.3, 0.05) == Swipe::Left);
    CHECK(slide(0.02, 0.05) == Swipe::None && slide(0.2, 0.32) == Swipe::None); // too short, then slanted
    CHECK(slide(0, 0.4, 2) == Swipe::None && slide(0, 0.4, 4) == Swipe::None && slide(0, 0.5, 3, 1) == Swipe::None);
    PinchReader pinch; int steps = 0; for (int i = 0; i < 30; i++) steps += pinch.pinched(0.01);
    CHECK(steps == 3); pinch.ended(); CHECK(pinch.pinched(-0.2) == -2);

    std::printf(s_Failures ? "%d failure(s)\n" : "Facts: all good\n", s_Failures);
    return s_Failures != 0;
}
