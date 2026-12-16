#include "config.h"
#include "jslib.h"
#include "jllib.h"
#include "commonhd.h"
/* K&R ヘッダーを C++ 側へ公開する前に、主要 API がリンクできることを確認する。 */
static int (*volatile conversion_api[] )() = {
    jl_ren_conv, jl_zenkouho, jl_set_jikouho, jl_nobi_conv, jl_update_hindo
};
extern WNN_JSERVER_ID *js_open_lang(char *, char *, int);
extern int js_version(WNN_JSERVER_ID *, int *, int *);
extern int js_close(WNN_JSERVER_ID *);

enum scenario { NORMAL, TRUNCATED, STALLED, REJECTED };
struct peer { SOCKET listener; enum scenario scenario; int failed; int commands; };
static int read_exact(SOCKET socket, unsigned char *bytes, int size) {
    int offset = 0;
    while (offset < size) {
        int got = recv(socket, (char *)bytes + offset, size - offset, 0);
        if (got <= 0) return 0;
        offset += got;
    }
    return 1;
}
static int read_command(struct peer *peer, SOCKET socket, unsigned expected) {
    unsigned char b[4];
    unsigned value;
    if (!read_exact(socket, b, 4)) return 0;
    value = ((unsigned)b[0] << 24) | ((unsigned)b[1] << 16) | ((unsigned)b[2] << 8) | b[3];
    peer->commands++;
    return value == expected;
}
static int read_string(SOCKET socket) {
    unsigned char byte;
    int length;
    for (length = 0; length < 256; length++) {
        if (!read_exact(socket, &byte, 1)) return 0;
        if (!byte) return 1;
    }
    return 0;
}
static int send_integer(SOCKET socket, unsigned value) {
    unsigned char b[4];
    int i;
    b[0] = (unsigned char)(value >> 24); b[1] = (unsigned char)(value >> 16);
    b[2] = (unsigned char)(value >> 8); b[3] = (unsigned char)value;
    /* TCP の分割受信を libwnn の実コードで試す。 */
    for (i = 0; i < 4; i++) {
        if (send(socket, (char *)&b[i], 1, 0) != 1) return 0;
        Sleep(2);
    }
    return 1;
}
static DWORD WINAPI serve(void *argument) {
    struct peer *peer = (struct peer *)argument;
    SOCKET socket = accept(peer->listener, NULL, NULL);
    DWORD timeout = 4000;
    if (socket == INVALID_SOCKET) { peer->failed = 1; return 0; }
    setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, (char *)&timeout, sizeof(timeout));
    if (!read_command(peer, socket, 1) || !read_command(peer, socket, 0x4003)
        || !read_string(socket) || !read_string(socket)) goto failed;
    if (peer->scenario == REJECTED) {
        if (!send_integer(socket, 0xffffffff) || !send_integer(socket, WNN_BAD_VERSION)) goto failed;
    } else {
        if (!send_integer(socket, 0)) goto failed;
        if (!read_command(peer, socket, 0)) goto failed;
        if (peer->scenario == TRUNCATED) {
            send(socket, "\0\0", 2, 0);
            goto done;
        }
        if (peer->scenario == STALLED) { Sleep(2500); goto done; }
        if (!send_integer(socket, 0x4200)) goto failed;
    }
    if (!read_command(peer, socket, 3) || !send_integer(socket, 0)) goto failed;
    goto done;
failed:
    peer->failed = 1;
done:
    closesocket(socket);
    return 0;
}
static int run_case(enum scenario scenario) {
    struct sockaddr_in address;
    struct peer peer;
    HANDLE thread;
    int address_size = sizeof(address), passed = 1, version = 0, library = 0;
    char endpoint[64];
    WNN_JSERVER_ID *server;
    ULONGLONG start;
    memset(&peer, 0, sizeof(peer));
    peer.scenario = scenario;
    peer.listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (peer.listener == INVALID_SOCKET) return 0;
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    /* 空きポートを OS に選ばせ、実サーバーとは接続しない。 */
    if (bind(peer.listener, (struct sockaddr *)&address, sizeof(address))
        || listen(peer.listener, 1) || getsockname(peer.listener, (struct sockaddr *)&address, &address_size)) {
        closesocket(peer.listener); return 0;
    }
    thread = CreateThread(NULL, 0, serve, &peer, 0, NULL);
    if (!thread) { closesocket(peer.listener); return 0; }
    sprintf(endpoint, "127.0.0.1:%d", (int)ntohs(address.sin_port) - 22273);
    start = GetTickCount64();
    server = js_open_lang(endpoint, "ja_JP", 1);
    if (scenario == REJECTED) {
        if (server || wnn_errorno != WNN_BAD_VERSION) passed = 0;
        if (server) js_close(server);
    } else if (!server) passed = 0;
    else {
        int result = js_version(server, &version, &library);
        if (scenario == NORMAL) {
            if (result != 0x4200 || version != 0x4200 || library != 0x4003) passed = 0;
            if (js_close(server) != 0) passed = 0;
        } else {
            if (result != -1 || wnn_errorno != WNN_JSERVER_DEAD) passed = 0;
            if (js_close(server) != -1) passed = 0;
        }
    }
    if (scenario == STALLED) {
        ULONGLONG elapsed = GetTickCount64() - start;
        if (elapsed < 700 || elapsed > 2200) passed = 0;
    }
    /* クライアント側失敗時にも accept を解除し、スレッド完了前に引数を破棄しない。 */
    closesocket(peer.listener);
    if (WaitForSingleObject(thread, 6000) != WAIT_OBJECT_0) {
        fputs("FAIL mock thread did not finish\n", stderr);
        ExitProcess(2);
    }
    CloseHandle(thread);
    if (peer.failed) passed = 0;
    if (scenario == NORMAL && peer.commands != 4) passed = 0;
    printf("%s libwnn transport case=%d commands=%d elapsed=%llu ms\n", passed ? "PASS" : "FAIL",
        scenario, peer.commands, (unsigned long long)(GetTickCount64() - start));
    return passed;
}
int main(void) {
    int i, passed = 1;
    for (i = 0; i < 5; i++) if (!conversion_api[i]) return 1;
    if (wnn_win32_startup()) return 1;
    if (wnn_win32_open_server("127.0.0.1:2147483647", 1) != INVALID_SOCKET
        || wnn_win32_open_server("127.0.0.1:abc", 1) != INVALID_SOCKET
        || wnn_win32_open_server("localhost:0", 1) != INVALID_SOCKET
        || wnn_win32_open_server("127.0.0.1:0", 0) != INVALID_SOCKET) passed = 0;
    for (i = NORMAL; i <= REJECTED; i++) if (!run_case((enum scenario)i)) passed = 0;
    wnn_win32_cleanup();
    return passed ? 0 : 1;
}
