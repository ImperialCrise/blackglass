// The mic with a headset that misbehaves. Build: g++ -std=c++17 -pthread -I app/streaming/relay tools/mictest/mic.cpp app/streaming/relay/mickeeper.cpp
#include "mickeeper.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <thread>
#include <vector>

using Clock = std::chrono::steady_clock;

static int s_Failures = 0;

static void check(bool good, const char* what)
{
    printf("%s %s\n", good ? "ok  " : "KO  ", what);
    s_Failures += !good;
}

static void pass(int milliseconds) { std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds)); }
static int since(Clock::time_point then) { return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - then).count(); }

// Ten times faster than the real one
static MicKeeper::Timing quick()
{
    MicKeeper::Timing timing;
    timing.settle = 150; timing.retry = 300; timing.retryMost = 6000; timing.opening = 800; timing.quiet = 300; timing.calm = 12000; timing.step = 20;
    return timing;
}

// Turning its mic on makes the headset leave, then come back; turning it off too
struct Headset {
    std::atomic<int> starts {0}, stops {0}, opening {0}, quiet {0};
    std::atomic<bool> present {true}, works {true}, live {false}, onHeadset {false}, chosen {true};
    std::atomic<MicKeeper*> keeper {nullptr};
    std::vector<std::thread> moves;
    std::mutex lock;
    int away = 60;

    void move()
    {
        std::lock_guard<std::mutex> locker(lock);
        moves.emplace_back([this] {
            pass(10);
            present = false;
            if (MicKeeper* k = keeper) k->changed(MicKeeper::Change::Devices);
            pass(away);
            present = true;
            if (MicKeeper* k = keeper) k->changed(MicKeeper::Change::Devices);
        });
    }
    MicKeeper::Mic mic()
    {
        return {
            [this] { pass(opening); starts++; const bool before = onHeadset; onHeadset = present && chosen; if (onHeadset || before) move(); return works.load(); },
            [this] { stops++; if (onHeadset) { onHeadset = false; move(); } },
            [this](bool) { return onHeadset != (present && chosen); },
            [this] { return quiet.load(); },
        };
    }
    ~Headset() { for (std::thread& move : moves) move.join(); }
};

int main()
{
    {
        Headset headset;
        {
            MicKeeper keeper(headset.mic(), [&](bool on) { headset.live = on; }, quick());
            headset.keeper = &keeper;
            keeper.want(true);
            pass(3000);
            printf("     %d start(s) in 3 s\n", headset.starts.load());
            check(headset.live && headset.onHeadset && headset.starts == 1, "a headset that leaves for an instant does not restart the mic");
            headset.chosen = false;
            const Clock::time_point asked = Clock::now();
            keeper.changed(MicKeeper::Change::Chosen);
            while (headset.starts < 2 && since(asked) < 1000) pass(2);
            check(since(asked) < 100, "a choice is applied at once");
            pass(500);
            keeper.want(false);
            pass(100);
            check(!headset.live && headset.starts == headset.stops, "no longer wanted, the mic is off");
            headset.keeper = nullptr;
        }
    }
    {
        Headset headset;
        headset.away = 250; // longer than it takes to look settled
        MicKeeper keeper(headset.mic(), [&](bool on) { headset.live = on; }, quick());
        headset.keeper = &keeper;
        keeper.want(true);
        pass(12000);
        printf("     %d start(s) in 12 s\n", headset.starts.load());
        check(headset.starts <= 8, "a headset that leaves for long never makes it go round in circles");
        headset.keeper = nullptr;
    }
    {
        Headset headset;
        headset.opening = 1500;
        const Clock::time_point asked = Clock::now();
        MicKeeper keeper(headset.mic(), [&](bool on) { headset.live = on; }, quick());
        keeper.want(true);
        keeper.changed(MicKeeper::Change::Devices);
        pass(100);
        keeper.want(false);
        check(since(asked) < 200, "a mic that blocks makes nobody wait");
        pass(1700);
        check(headset.starts == 1 && headset.stops == 1 && !headset.live, "and it goes off as soon as it can");
    }
    {
        Headset headset;
        headset.works = false;
        headset.chosen = false;
        MicKeeper keeper(headset.mic(), [&](bool on) { headset.live = on; }, quick());
        keeper.want(true);
        for (int i = 0; i < 300; i++) { keeper.changed(MicKeeper::Change::Devices); pass(10); }
        printf("     %d start(s) in 3 s\n", headset.starts.load());
        check(headset.starts >= 2 && headset.starts <= 5, "a mic that refuses is tried again, less and less often");
        headset.works = true;
        keeper.changed(MicKeeper::Change::Chosen);
        pass(100);
        check(headset.live, "a permission just given is used at once");
        headset.quiet = 5000;
        const int before = headset.starts;
        pass(1500);
        check(headset.starts > before, "a mic that says nothing any more is restarted");
    }
    {
        auto headset = std::make_shared<Headset>();
        headset->opening = 3000;
        headset->chosen = false;
        std::atomic<int> reports {0};
        Clock::time_point left;
        {
            MicKeeper::Mic mic = headset->mic();
            mic.start = [headset, start = mic.start] { return start(); };
            MicKeeper keeper(mic, [&](bool) { reports++; }, quick());
            keeper.want(true);
            pass(100);
            left = Clock::now();
        }
        check(since(left) < 2500, "leaving does not wait for a mic that blocks");
        pass(1500);
        check(headset->stops == 1 && reports == 0, "it goes off later, and nobody is told");
    }
    printf("Mic: %s\n", s_Failures ? "FAILED" : "all good");
    return s_Failures;
}
