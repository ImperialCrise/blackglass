#pragma once

#include <functional>
#include <memory>

// Keeps the right mic on, from a thread of its own. With a Bluetooth headset, turning the mic on can take
// seconds, and the headset leaves and comes back while it changes mode: without care, each return
// would restart the mic, which would make the headset leave again.
class MicKeeper
{
public:
    // Called from the thread of the keeper, one at a time
    struct Mic {
        std::function<bool()> start;
        std::function<void()> stop;
        std::function<bool(bool standardChanged)> isOutdated;
        std::function<int()> quietFor; // milliseconds since the last sound, silence included
    };

    // In milliseconds
    struct Timing {
        int settle = 1500; // no more news of the devices: they are ready
        int retry = 3000; // doubles each time
        int retryMost = 60000;
        int opening = 8000; // the first sound of a headset takes time
        int quiet = 3000; // a mic always sends something: this one is dead
        int calm = 120000; // everything is fine again
        int step = 200;
    };

    enum class Change { Chosen, Standard, Devices };

    MicKeeper(const Mic& mic, const std::function<void(bool live)>& live, const Timing& timing);
    MicKeeper(const Mic& mic, const std::function<void(bool live)>& live);
    // Does not wait forever for a mic that blocks: it is stopped later, and nothing is reported any more
    ~MicKeeper();

    MicKeeper(const MicKeeper&) = delete;
    MicKeeper& operator=(const MicKeeper&) = delete;

    // Both return at once
    void want(bool on);
    void changed(Change change);

private:
    struct State;
    static void run(const std::shared_ptr<State>& state);

    std::shared_ptr<State> m_State;
};
