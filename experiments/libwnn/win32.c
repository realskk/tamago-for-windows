#include "win32.h"
#include "wnnerror.h"
extern int wnn_errorno;

int wnn_win32_startup(void) { WSADATA data; return WSAStartup(MAKEWORD(2, 2), &data); }
void wnn_win32_cleanup(void) { WSACleanup(); }
int wnn_win32_unsupported(void) {
    errno = ENOSYS;
    wnn_errorno = NOT_SUPPORTED_OPERATION;
    return -1;
}
char *wnn_win32_username(void) {
    static char name[256];
    DWORD size = sizeof(name);
    if (!GetUserNameA(name, &size)) strcpy(name, "wnndev");
    return name;
}
wnn_socket_t wnn_win32_open_server(const char *server, int timeout) {
    const char *colon = strchr(server, ':');
    char host[64], *end;
    long offset = 0;
    size_t length = colon ? (size_t)(colon - server) : strlen(server);
    if (!length || length >= sizeof(host)) return INVALID_SOCKET;
    memcpy(host, server, length); host[length] = 0;
    if (colon) {
        errno = 0;
        offset = strtol(colon + 1, &end, 10);
        if (errno || end == colon + 1 || *end || offset < 1 - 22273 || offset > 65535 - 22273)
            return INVALID_SOCKET;
    }
    return wnn_win32_open(host, 22273 + (int)offset, timeout);
}
wnn_socket_t wnn_win32_open(const char *host, int port, int timeout) {
    struct addrinfo hints, *addresses = NULL, *entry;
    SOCKET result = INVALID_SOCKET;
    char service[6];
    if (port < 1 || port > 65535 || timeout < 1 || timeout > 60) return INVALID_SOCKET;
    memset(&hints, 0, sizeof(hints));
    /* 最初の試験は数値アドレスだけ。名前解決の待ち時間を持ち込まない。 */
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_flags = AI_NUMERICHOST | AI_NUMERICSERV;
    sprintf(service, "%d", port);
    if (getaddrinfo(host, service, &hints, &addresses)) return INVALID_SOCKET;
    for (entry = addresses; entry; entry = entry->ai_next) {
        SOCKET candidate = socket(entry->ai_family, entry->ai_socktype, entry->ai_protocol);
        u_long nonblocking = 1;
        int connected;
        if (candidate == INVALID_SOCKET) continue;
        if (ioctlsocket(candidate, FIONBIO, &nonblocking)) { closesocket(candidate); continue; }
        connected = connect(candidate, entry->ai_addr, (int)entry->ai_addrlen);
        if (connected == SOCKET_ERROR && WSAGetLastError() == WSAEWOULDBLOCK) {
            fd_set writable, failed;
            struct timeval wait;
            int error = 0, length = sizeof(error);
            FD_ZERO(&writable); FD_SET(candidate, &writable);
            FD_ZERO(&failed); FD_SET(candidate, &failed);
            wait.tv_sec = timeout; wait.tv_usec = 0;
            connected = select(0, NULL, &writable, &failed, &wait);
            if (connected > 0 && !getsockopt(candidate, SOL_SOCKET, SO_ERROR, (char *)&error, &length)
                && error == 0 && FD_ISSET(candidate, &writable)) connected = 0;
            else connected = SOCKET_ERROR;
        }
        if (connected == 0) {
            DWORD wait = (DWORD)timeout * 1000;
            nonblocking = 0;
            if (!ioctlsocket(candidate, FIONBIO, &nonblocking)
                && !setsockopt(candidate, SOL_SOCKET, SO_SNDTIMEO, (char *)&wait, sizeof(wait))
                && !setsockopt(candidate, SOL_SOCKET, SO_RCVTIMEO, (char *)&wait, sizeof(wait))) {
                result = candidate;
                break;
            }
        }
        closesocket(candidate);
    }
    freeaddrinfo(addresses);
    return result;
}
static void socket_errno(void) {
    /* タイムアウトを EAGAIN にすると元のループが際限なく再試行する。 */
    errno = WSAGetLastError() == WSAEINTR ? EINTR : EIO;
}
int wnn_win32_send(SOCKET socket, const char *data, int size, int flags) {
    int result = send(socket, data, size, flags);
    if (result <= 0) { if (!result) WSASetLastError(WSAECONNRESET); socket_errno(); return -1; }
    return result;
}
int wnn_win32_recv(SOCKET socket, char *data, int size, int flags) {
    int result = recv(socket, data, size, flags);
    if (result == SOCKET_ERROR) socket_errno();
    return result;
}
