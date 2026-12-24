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

    // The chosen one if it is plugged in, otherwise nothing: macOS decides.
    // One that has just left still counts for a few seconds: a Bluetooth headset does it when its mic turns on.
    static SoundDevice wanted(Way way);
    // macOS could not turn on the wanted one: it no longer is for a while, then for good after a few refusals.
    // Choosing it again or plugging it back in gives it another chance.
    static void refuse(Way way);
    enum class Change { None, Devices, Standard, Chosen, Refused }; // Standard: macOS changed its own
    // Once after something that may have changed the output
    static Change takeOutputChange();

    // Called when a device comes or goes, when macOS changes its own, after choose(), or once per device after refuse()
    static QString refusedName(); // of the last one
    static void watchInput(const std::function<void(Change)>& changed);
};
