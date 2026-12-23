#include "macsound.h"

// Elsewhere than on Mac, the system chooses
SoundList MacSound::list(Way) { return SoundList(); }
void MacSound::choose(Way, const QString&) {}
SoundDevice MacSound::wanted(Way) { return SoundDevice(); }
bool MacSound::takeOutputChange() { return false; }
void MacSound::watchInput(const std::function<void(bool)>&) {}
