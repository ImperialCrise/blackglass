#include "cliprecorder.h"

ClipRecorder::ClipRecorder() : d(nullptr) {}
ClipRecorder::~ClipRecorder() {}
void ClipRecorder::setRunning(bool) {}
bool ClipRecorder::hasClip() const { return false; }
void ClipRecorder::save(std::function<void(const QString&, const QImage&)>) {}
void ClipRecorder::addPicture(void*) {}
void ClipRecorder::addSound(const void*, int, int, bool) {}
