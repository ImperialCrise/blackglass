#pragma once

#include "streaming/menu/sounddevices.h"

#include <functional>

// Which mic goes to the PC, and where the sound of the PC is heard. Kept from one connection to the next.
// Changes nothing for the other apps of the Mac. Callable from any thread.
class MacSound
{
public:
    enum class Way { Input, Output };

    static SoundList list(Way way);
    static void choose(Way way, const QString& id); // empty: follow macOS

    // The chosen one if it is plugged in, otherwise nothing: macOS decides
    static SoundDevice wanted(Way way);
    // True once after something that may have changed the output
    static bool takeOutputChange();

    // Called when a device comes or goes, when macOS changes its own, or after choose()
    static void watchInput(const std::function<void(bool standardChanged)>& changed);
};
