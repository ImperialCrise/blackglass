#include "macsound.h"

// Elsewhere than on Mac, the system chooses
SoundList MacSound::list(Way) { return SoundList(); }
void MacSound::choose(Way, const QString&) {}
SoundDevice MacSound::wanted(Way) { return SoundDevice(); }
MacSound::Change MacSound::takeOutputChange() { return Change::None; }
void MacSound::watchInput(const std::function<void(Change)>&) {}
void MacSound::refuse(Way) {}
QString MacSound::refusedName() { return QString(); }
