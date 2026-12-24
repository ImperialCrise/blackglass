#pragma once

#include "renderer.h"
#include "SDL_compat.h"

#include <QString>

class SdlAudioRenderer : public IAudioRenderer
{
public:
    SdlAudioRenderer();

    virtual ~SdlAudioRenderer();

    virtual bool prepareForPlayback(const OPUS_MULTISTREAM_CONFIGURATION* opusConfig);

    virtual void* getAudioBuffer(int* size);

    virtual bool submitAudio(int bytesWritten);

    virtual AudioFormat getAudioBufferFormat();

    virtual bool isOutdated();

private:
    SDL_AudioDeviceID m_AudioDevice;
    void* m_AudioBuffer;
    QString m_Output; // empty: the one of the system
    bool m_Moved = false; // devices came or went, not looked at yet
    Uint32 m_OpenedAt = 0;
    Uint32 m_FrameSize;
    Uint32 m_FrameDurationMs;
};
