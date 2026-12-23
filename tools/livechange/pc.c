// The part of a PC that a connection needs: the RTSP handshake, encrypted, and the control stream
#include "Limelight-internal.h"
#include <pthread.h>
#include <arpa/inet.h>
#include <stdio.h>

static const char KEY[] = "0123456789abcdef";
static uint32_t s_Sent;

void liLogMessage(const char* format, ...) {}

static void* control(void* unused)
{
    ENetAddress address;
    enet_address_set_host(&address, "127.0.0.1");
    enet_address_set_port(&address, 57999);
    ENetHost* host = enet_host_create(AF_INET, &address, 8, 0x30, 0, 0);
    ENetEvent event;
    while (enet_host_service(host, &event, 1000) >= 0) {
        if (event.type == ENET_EVENT_TYPE_CONNECT) printf("control: connected\n");
        if (event.type == ENET_EVENT_TYPE_DISCONNECT) printf("control: disconnected\n");
        if (event.type == ENET_EVENT_TYPE_RECEIVE) enet_packet_destroy(event.packet);
        fflush(stdout);
    }
    return NULL;
}

static bool readAll(int s, void* to, int size)
{
    for (int got = 0; got < size;) {
        const int n = recv(s, (char*)to + got, size - got, 0);
        if (n <= 0) return false;
        got += n;
    }
    return true;
}

static void iv(uint8_t* to, uint32_t number, char who)
{
    memset(to, 0, 12);
    memcpy(to, &number, 4);
    to[10] = who; to[11] = 'R';
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    enet_initialize();
    pthread_t thread;
    pthread_create(&thread, NULL, control, NULL);
    const int door = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    setsockopt(door, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in at = { .sin_family = AF_INET, .sin_port = htons(58010), .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    if (bind(door, (struct sockaddr*)&at, sizeof(at)) || listen(door, 8)) { perror("58010"); return 1; }

    PPLT_CRYPTO_CONTEXT in = PltCreateCryptoContext(1), out = PltCreateCryptoContext(0);
    for (;;) {
        const int s = accept(door, NULL, NULL);
        uint8_t header[24], nonce[12], sealed[16384], reply[4096];
        static char text[16385];
        if (!readAll(s, header, 24)) { close(s); continue; }
        uint32_t length, number;
        memcpy(&length, header, 4); memcpy(&number, header + 4, 4);
        length = ntohl(length) & 0x7fffffff; number = ntohl(number);
        readAll(s, sealed, length);
        iv(nonce, number, 'C');
        if (number == 1) { // a new connection starts counting again
            PltDestroyCryptoContext(in); PltDestroyCryptoContext(out);
            in = PltCreateCryptoContext(1); out = PltCreateCryptoContext(0);
            s_Sent = 0;
        }
        int size = sizeof(text) - 1;
        if (!PltDecryptMessage(in, ALGORITHM_AES_GCM, 0, 0, number, (unsigned char*)KEY, 16, nonce, 12, header + 8, 16, sealed, length, (unsigned char*)text, &size)) {
            printf("bad seal\n"); close(s); continue;
        }
        text[size] = 0;
        const int sequence = atoi(strstr(text, "CSeq:") + 5);
        const char* bitrate = strstr(text, "configuredBitrateKbps:");
        printf("%.*s%s%.*s\n", (int)strcspn(text, "\r"), text, bitrate ? "  bitrate " : "", bitrate ? (int)strcspn(bitrate + 22, " \r\n") : 0, bitrate ? bitrate + 22 : "");
        char answer[2048], extra[256] = "", body[512] = "";
        if (!strncmp(text, "SETUP", 5)) {
            const bool video = strstr(text, "video/0/0") != NULL, sound = strstr(text, "audio/0/0") != NULL;
            sprintf(extra, "Session: DEADBEEFCAFE;timeout = 90\r\nTransport: server_port=%d\r\n%s\r\n", sound ? 58000 : video ? 57998 : 57999,
                    sound || video ? "X-SS-Ping-Payload: 0123456789ABCDEF" : "X-SS-Connect-Data: 1234");
        }
        else if (!strncmp(text, "DESCRIBE", 8)) {
            strcpy(body, "a=x-ss-general.featureFlags:3\na=x-ss-general.encryptionSupported:7\na=x-ss-general.encryptionRequested:1\nsprop-parameter-sets=AAAAAU\na=fmtp:97 surround-params=21101\n");
        }
        sprintf(answer, "RTSP/1.0 200 OK\r\nCSeq: %d\r\n%s\r\n%s", sequence, extra, body);
        s_Sent++;
        iv(nonce, s_Sent, 'H');
        int sealedSize = sizeof(reply) - 24;
        PltEncryptMessage(out, ALGORITHM_AES_GCM, 0, (unsigned char*)KEY, 16, nonce, 12, reply + 8, 16, (unsigned char*)answer, strlen(answer), reply + 24, &sealedSize);
        length = htonl(0x80000000u | sealedSize); number = htonl(s_Sent);
        memcpy(reply, &length, 4); memcpy(reply + 4, &number, 4);
        send(s, reply, 24 + sealedSize, 0);
        close(s);
    }
}
