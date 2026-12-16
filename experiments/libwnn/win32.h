#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <time.h>
#include <io.h>
#include <direct.h>
#include <sys/stat.h>
#include <setjmp.h>
typedef SOCKET wnn_socket_t;
#define bzero(p, n) memset((p), 0, (n))
#define bcopy(s, d, n) memmove((d), (s), (n))
#define F_OK 0
#define access _access
#define unlink _unlink
#define chmod _chmod
#define fileno _fileno
#define fstat _fstat
#define stat _stat
#define sleep(s) Sleep((s) * 1000)
int wnn_win32_startup(void);
void wnn_win32_cleanup(void);
wnn_socket_t wnn_win32_open_server(const char *server, int timeout);
wnn_socket_t wnn_win32_open(const char *host, int port, int timeout);
int wnn_win32_send(SOCKET socket, const char *data, int size, int flags);
int wnn_win32_recv(SOCKET socket, char *data, int size, int flags);
char *wnn_win32_username(void);
int wnn_win32_unsupported(void);
#define chown(p, u, g) wnn_win32_unsupported()
#define mkdir(p, m) wnn_win32_unsupported()
