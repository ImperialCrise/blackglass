#include "mickeeper.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

static const milliseconds PATIENCE(2000);

struct MicKeeper::State {
    Mic mic;
    Timing timing;

    std::mutex reportLock;
    std::function<void(bool)> live;

    std::mutex lock;
    std::condition_variable wake;
    bool wanted = false, quit = false, finished = false;
    bool chosen = false, standard = false, moved = false;
    Clock::time_point movedAt;

    void report(bool on)
    {
        std::lock_guard<std::mutex> locker(reportLock);
        if (live) {
            live(on);
        }
    }
};

MicKeeper::MicKeeper(const Mic& mic, const std::function<void(bool)>& live) : MicKeeper(mic, live, Timing())
{
}

MicKeeper::MicKeeper(const Mic& mic, const std::function<void(bool)>& live, const Timing& timing)
    : m_State(std::make_shared<State>())
{
    m_State->mic = mic;
    m_State->live = live;
    m_State->timing = timing;
    std::thread([state = m_State] { run(state); }).detach();
}

MicKeeper::~MicKeeper()
{
    {
        std::lock_guard<std::mutex> locker(m_State->reportLock);
        m_State->live = nullptr;
    }
    std::unique_lock<std::mutex> locker(m_State->lock);
    m_State->quit = true;
    m_State->wake.notify_all();
    m_State->wake.wait_for(locker, PATIENCE, [this] { return m_State->finished; });
}

void MicKeeper::want(bool on)
{
    std::lock_guard<std::mutex> locker(m_State->lock);
    m_State->wanted = on;
    m_State->wake.notify_all();
}

void MicKeeper::changed(Change change)
{
    std::lock_guard<std::mutex> locker(m_State->lock);
    if (change == Change::Chosen) {
        m_State->chosen = true;
    }
    else {
        m_State->moved = true;
        m_State->standard = m_State->standard || change == Change::Standard;
        m_State->movedAt = Clock::now();
    }
    m_State->wake.notify_all();
}

void MicKeeper::run(const std::shared_ptr<State>& state)
{
    const Timing& timing = state->timing;
    const Mic& mic = state->mic;
    bool on = false;
    int pause = timing.retry;
    Clock::time_point startedAt, notBefore;

    std::unique_lock<std::mutex> locker(state->lock);
    while (true) {
        if (state->quit || !state->wanted) {
            if (on) {
                on = false;
                locker.unlock();
                mic.stop();
                state->report(false);
                locker.lock();
                continue;
            }
            if (state->quit) {
                break;
            }
            pause = timing.retry;
            notBefore = Clock::time_point();
            state->wake.wait(locker);
            continue;
        }

        const Clock::time_point now = Clock::now();
        const bool chosen = std::exchange(state->chosen, false);
        const bool allowed = now >= notBefore;
        const bool settled = state->moved && now - state->movedAt >= milliseconds(timing.settle);
        bool restart = !on && allowed;
        if (chosen) {
            restart = !on || mic.isOutdated(state->standard);
        }
        else if (on && settled && allowed) {
            restart = mic.isOutdated(state->standard);
            state->moved = state->standard = false;
        }
        if (on && !restart && allowed && now - startedAt > milliseconds(timing.opening)) {
            restart = mic.quietFor() > timing.quiet;
        }

        if (restart) {
            if (chosen || !startedAt.time_since_epoch().count()) {
                pause = timing.retry;
            }
            // What moves from here on is seen after the start
            state->moved = state->standard = false;
            locker.unlock();
            if (on) {
                mic.stop();
                state->report(false);
            }
            on = mic.start();
            state->report(on);
            locker.lock();
            startedAt = Clock::now();
            notBefore = startedAt + milliseconds(pause);
            pause = std::min(pause * 2, timing.retryMost);
            continue;
        }
        if (on && now - startedAt > milliseconds(timing.calm)) {
            pause = timing.retry;
        }
        state->wake.wait_for(locker, milliseconds(timing.step));
    }
    state->finished = true;
    state->wake.notify_all();
}
