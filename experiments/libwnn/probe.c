#include "config.h"
#include "jslib.h"
#include "jllib.h"
#include "commonhd.h"
#include "wnn_string.h"
/* 古い C ヘッダーの宣言を、この呼び出し境界では型付きで補う。 */
extern WNN_JSERVER_ID *js_open_lang(char *, char *, int);
extern int js_version(WNN_JSERVER_ID *, int *, int *);
extern int js_close(WNN_JSERVER_ID *);
extern int js_file_loaded_local(WNN_JSERVER_ID *, char *);

int main(int argc, char **argv) {
    WNN_JSERVER_ID *server;
    int version = 0, library = 0, status;
    if (argc == 2 && !strcmp(argv[1], "--self-test")) {
        w_char text[] = { 0xa4cb, 0xa4db, 0xa4f3, 0 };
        w_char copy[4];
        /* 上流の EUC-JP リテラルがビルド時に別のバイトへ変わっていないこと。 */
        if (strcmp(wnn_dic_types[1], "\xb8\xc7\xc4\xea")) return 4;
        wnn_Strcpy(copy, text);
        if (wnn_Strlen(copy) != 3 || wnn_Strcmp(text, copy) != 0) return 1;
        /* NULL と架空のパスでも通信・ファイル処理より先に非対応を返す。 */
        if (js_file_loaded_local(NULL, "must-not-open") != -1 || wnn_errorno != NOT_SUPPORTED_OPERATION) return 2;
        if (sizeof(((WNN_JSERVER_ID *)0)->sd) != sizeof(SOCKET)) return 3;
        puts("PASS native libwnn strings, socket width, unsupported local-file rejection");
        return 0;
    }
    if (argc != 3 || strcmp(argv[1], "--server")) {
        fputs("Usage: wnn_port_probe --self-test | --server NUMERIC_IPV4:PORT_OFFSET\n", stderr);
        return 64;
    }
    if (wnn_win32_startup()) return 1;
    server = js_open_lang(argv[2], "ja_JP", 2);
    if (!server) {
        fprintf(stderr, "OPEN_FAILED wnn_errorno=%d\n", wnn_errorno);
        wnn_win32_cleanup();
        return 1;
    }
    status = js_version(server, &version, &library);
    if (status < 0) fprintf(stderr, "VERSION_FAILED wnn_errorno=%d\n", wnn_errorno);
    else printf("SERVER_VERSION=0x%04x LIBRARY_VERSION=0x%04x\n", version, library);
    if (js_close(server) < 0) { fprintf(stderr, "CLOSE_FAILED wnn_errorno=%d\n", wnn_errorno); status = -1; }
    wnn_win32_cleanup();
    if (status < 0) return 1;
    puts("PASS native libwnn open/version/close (no conversion environment)");
    return 0;
}
