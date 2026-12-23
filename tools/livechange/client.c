// Connects, closes and connects again the way Session::restartConnection() does
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <Limelight.h>

void liLogMessage(const char* format, ...) { va_list a; va_start(a, format); vprintf(format, a); va_end(a); fflush(stdout); }
static void failed(int stage, int error) { printf("!! %s failed, error %d\n", LiGetStageName(stage), error); }
static void ended(int error) { printf("!! ended by itself, error %d\n", error); }

// The Mac asks for the pictures itself instead of being handed them
static DECODER_RENDERER_CALLBACKS s_Video = { .capabilities = CAPABILITY_PULL_RENDERER };

int main(int argc, char** argv)
{
    const char* url = argv[1];
    const int turns = atoi(argv[2]);
    SERVER_INFORMATION pc;
    LiInitializeServerInformation(&pc);
    pc.address = "127.0.0.1";
    pc.serverInfoAppVersion = "7.1.431.-1";
    pc.serverCodecModeSupport = SCM_H264 | SCM_HEVC;
    pc.rtspSessionUrl = url;

    STREAM_CONFIGURATION config;
    LiInitializeStreamConfiguration(&config);
    config.width = 2560; config.height = 1664; config.fps = 60; config.packetSize = 1392;
    config.streamingRemotely = STREAM_CFG_LOCAL;
    config.audioConfiguration = AUDIO_CONFIGURATION_STEREO;
    config.supportedVideoFormats = VIDEO_FORMAT_H265 | VIDEO_FORMAT_H264;
    config.encryptionFlags = ENCFLG_ALL;
    memcpy(config.remoteInputAesKey, "0123456789abcdef", 16);

    CONNECTION_LISTENER_CALLBACKS listener;
    LiInitializeConnectionCallbacks(&listener);
    listener.stageFailed = failed;
    listener.connectionTerminated = ended;

    int bad = 0;
    for (int i = 0; i < turns; i++) {
        config.bitrate = 60000 - i * 10000;
        printf("== connection %d\n", i + 1);
        DECODER_RENDERER_CALLBACKS video = s_Video; // the library changes what it is given
        const int error = LiStartConnection(&pc, &config, &listener, &video, NULL, NULL, 0, NULL, 0);
        printf("== connection %d: %d\n", i + 1, error);
        if (error != 0) { bad++; continue; }
        usleep(1200000);
        LiStopConnection();
    }
    printf(bad ? "FAILED: %d\n" : "all good\n", bad);
    return bad != 0;
}
