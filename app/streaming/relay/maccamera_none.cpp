#include "maccamera.h"

// Elsewhere than on Mac, the relay is not used
SoundList MacCamera::list() { return SoundList(); }
void MacCamera::choose(const QString&) {}
QString MacCamera::chosen() { return QString(); }
void MacCamera::watch(const std::function<void()>&) {}
