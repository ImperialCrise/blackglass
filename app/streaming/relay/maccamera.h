#pragma once

#include "streaming/menu/sounddevices.h"

#include <functional>

// Which camera goes to the PC. Kept from one connection to the next, and changes nothing for the other apps of the Mac.
// Callable from any thread.
class MacCamera
{
public:
    // Never waits for macOS: what was known last time, looked at again in the background
    static SoundList list();
    static void choose(const QString& id); // empty: follow macOS
    static QString chosen();

    // Called when a camera comes or goes, when macOS changes its own, or after choose()
    static void watch(const std::function<void()>& changed);
};
