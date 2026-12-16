#include "config.h"
#include "jslib.h"
#include "jllib.h"
#include "commonhd.h"
#include "wnn_string.h"
#include "catalog.h"
extern struct wnn_buf *jl_open_lang(char *, char *, char *, char *, int (*)(), int (*)(), int);
extern void jl_close(struct wnn_buf *);
extern int jl_dic_add_e(struct wnn_env *, char *, char *, int, int, int, int, char *, char *, int (*)(), int (*)());
extern int jl_fuzokugo_set_e(struct wnn_env *, char *);
extern int jl_param_set_e(struct wnn_env *, struct wnn_param *);
extern int jl_dic_list_e(struct wnn_env *, WNN_DIC_INFO **);
extern int jl_ren_conv(struct wnn_buf *, w_char *, int, int, int);
extern int jl_zenkouho(struct wnn_buf *, int, int, int);
extern void jl_get_zenkouho_kanji(struct wnn_buf *, int, w_char *);
extern int jl_set_jikouho(struct wnn_buf *, int);
extern int jl_nobi_conv(struct wnn_buf *, int, int, int, int, int);
extern WNN_JSERVER_ID *js_open_lang(char *, char *, int);
extern int js_close(WNN_JSERVER_ID *);
extern int js_env_exist(WNN_JSERVER_ID *, char *);
extern int jl_yomi_len(struct wnn_buf *, int, int);

/* Wnn の内部 EUC 表現を Windows の EUC-JP を経由して表示する。 */
static int to_utf8(const w_char *text, char *output, int capacity) {
    char euc[4096];
    wchar_t wide[4096];
    int count = 0, length, i;
    for (i = 0; text[i]; i++) {
        unsigned value = text[i], mask = value & 0x8080;
        if (count > (int)sizeof(euc) - 4) return 0;
        if (value < 0x80) euc[count++] = (char)value;
        else if (mask == 0x8080) { euc[count++] = (char)(value >> 8); euc[count++] = (char)value; }
        else if (mask == 0x0080) { euc[count++] = (char)0x8e; euc[count++] = (char)value; }
        else if (mask == 0x8000) {
            euc[count++] = (char)0x8f; euc[count++] = (char)((value >> 8) | 0x80); euc[count++] = (char)(value | 0x80);
        } else return 0;
    }
    length = MultiByteToWideChar(20932, 0, euc, count, wide, 4095);
    if (!length) return 0;
    wide[length] = 0;
    return WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide, -1, output, capacity, NULL, NULL) > 0;
}
static int report(struct wnn_buf *buf, const char *stage) {
    w_char text[4096] = {0};
    char utf8[16384];
    int i;
    jl_get_kanji(buf, 0, -1, text);
    if (!to_utf8(text, utf8, sizeof(utf8))) return 0;
    printf("%s segments=%d result=%s\n", stage, jl_bun_suu(buf), utf8);
    for (i = 0; i < jl_bun_suu(buf); i++) {
        memset(text, 0, sizeof(text));
        jl_get_kanji(buf, i, i + 1, text);
        if (!to_utf8(text, utf8, sizeof(utf8))) return 0;
        printf("  segment=%d reading_length=%d text=%s\n", i, jl_yomi_len(buf, i, i + 1), utf8);
    }
    return 1;
}
static int preserved_reading(struct wnn_buf *buf, w_char *input) {
    w_char actual[4096] = {0};
    jl_get_yomi(buf, 0, -1, actual);
    return wnn_Strcmp(actual, input) == 0;
}
static int run_conversion(struct wnn_buf *buf, w_char *reading) {
    w_char candidate[4096] = {0}, selected[4096] = {0};
    char utf8[16384];
    int total = wnn_Strlen(reading), original_length, count, i, choice;
    if (jl_ren_conv(buf, reading, 0, -1, WNN_NO_USE) <= 0 || !preserved_reading(buf, reading)) return 0;
    if (!report(buf, "CONVERT")) return 0;
    original_length = jl_yomi_len(buf, 0, 1);
    for (i = 0; i < jl_bun_suu(buf); i++) {
        int slot;
        if (jl_zenkouho(buf, i, WNN_USE_ZENGO, WNN_UNIQ_KNJ) < 0) return 0;
        count = jl_zenkouho_suu(buf);
        if (count <= 0) return 0;
        printf("CANDIDATES segment=%d count=%d\n", i, count);
        for (slot = 0; slot < count && slot < 5; slot++) {
            memset(candidate, 0, sizeof(candidate));
            jl_get_zenkouho_kanji(buf, slot, candidate);
            if (!to_utf8(candidate, utf8, sizeof(utf8))) return 0;
            printf("  candidate=%d text=%s\n", slot, utf8);
        }
        choice = count > 1 ? 1 : 0;
        memset(candidate, 0, sizeof(candidate));
        memset(selected, 0, sizeof(selected));
        jl_get_zenkouho_kanji(buf, choice, candidate);
        if (jl_set_jikouho(buf, choice) != choice || !preserved_reading(buf, reading)) return 0;
        jl_get_kanji(buf, i, i + 1, selected);
        if (wnn_Strcmp(selected, candidate)) return 0;
    }
    if (!report(buf, "SELECT")) return 0;
    if (original_length < total) {
        if (jl_nobi_conv(buf, 0, original_length + 1, -1, WNN_NO_USE, WNN_SHO) <= 0
            || jl_yomi_len(buf, 0, 1) != original_length + 1 || !preserved_reading(buf, reading)) return 0;
        if (!report(buf, "GROW")) return 0;
        if (jl_nobi_conv(buf, 0, original_length, -1, WNN_NO_USE, WNN_SHO) <= 0
            || jl_yomi_len(buf, 0, 1) != original_length || !preserved_reading(buf, reading)) return 0;
        if (!report(buf, "SHRINK")) return 0;
    } else if (original_length > 1) {
        if (jl_nobi_conv(buf, 0, original_length - 1, -1, WNN_NO_USE, WNN_SHO) <= 0
            || jl_yomi_len(buf, 0, 1) != original_length - 1 || !preserved_reading(buf, reading)) return 0;
        if (!report(buf, "SHRINK")) return 0;
    } else return 0;
    return 1;
}
int main(int argc, char **argv) {
    struct wnn_buf *buf = NULL;
    WNN_DIC_INFO *info;
    char environment[32];
    int i, j, count, passed = 0;
    /* にほんごにゅうりょく / きょうはいいてんきです */
    w_char reading1[] = {0xa4cb,0xa4db,0xa4f3,0xa4b4,0xa4cb,0xa4e5,0xa4a6,0xa4ea,0xa4e7,0xa4af,0};
    w_char reading2[] = {0xa4ad,0xa4e7,0xa4a6,0xa4cf,0xa4a4,0xa4a4,0xa4c6,0xa4f3,0xa4ad,0xa4c7,0xa4b9,0};
    if (argc != 2 || strcmp(argv[1], "--run-readonly")) return 64;
    if (wnn_win32_startup()) return 1;
    sprintf(environment, "wnnProbe-%08lx-%08lx", (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
    printf("ENVIRONMENT=%s mode=readonly\n", environment);
    /* wnnrc=NULL。既存の日常環境や設定ファイルを流用しない。 */
    buf = jl_open_lang(environment, "127.0.0.1:0", "ja_JP", NULL, NULL, NULL, 3);
    if (!buf || !buf->env) goto done;
    if (jl_fuzokugo_set_e(buf->env, probe_fuzokugo) < 0 || jl_param_set_e(buf->env, &probe_parameters) < 0) goto done;
    for (i = 0; i < 27; i++) {
        struct probe_dictionary *row = &probe_dictionaries[i];
        if (jl_dic_add_e(buf->env, row->body, row->frequency, 0, row->priority,
            WNN_DIC_RDONLY, WNN_DIC_RDONLY, NULL, NULL, NULL, NULL) < 0) {
            fprintf(stderr, "DICTIONARY_FAILED id=%s wnn_errorno=%d\n", row->id, wnn_errorno);
            goto done;
        }
        printf("ATTACHED id=%s priority=%d\n", row->id, row->priority);
    }
    count = jl_dic_list_e(buf->env, &info);
    if (count != 27) goto done;
    for (i = 0; i < 27; i++) {
        struct probe_dictionary *row = &probe_dictionaries[i];
        for (j = 0; j < count; j++) if (!strcmp(info[j].fname, row->body)) break;
        if (j == count || info[j].rw != WNN_DIC_RDONLY || info[j].hindo_rw != WNN_DIC_RDONLY
            || info[j].nice != row->priority || !info[j].enablef || info[j].rev
            || (row->frequency ? strcmp(info[j].hfname, row->frequency) : info[j].hindo != -1)) goto done;
    }
    puts("PASS catalog=27 external_frequencies=26 priority_and_readonly_verified");
    if (!run_conversion(buf, reading1) || !run_conversion(buf, reading2)) goto done;
    passed = 1;
done:
    if (!passed) fprintf(stderr, "CONVERSION_FAILED wnn_errorno=%d\n", wnn_errorno);
    if (buf) {
        WNN_JSERVER_ID *check;
        int exists;
        jl_close(buf);
        if (wnn_errorno) passed = 0;
        check = js_open_lang("127.0.0.1:0", "ja_JP", 3);
        if (!check) passed = 0;
        else {
            exists = js_env_exist(check, environment);
            if (exists != 0) passed = 0;
            else puts("PASS temporary environment removed");
            if (js_close(check) != 0) passed = 0;
        }
    }
    wnn_win32_cleanup();
    puts(passed ? "PASS native conversion/candidates/resize; no learning or save" : "FAIL native conversion");
    return passed ? 0 : 1;
}
