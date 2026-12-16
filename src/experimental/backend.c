/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "config.h"
#include "jslib.h"
#include "jllib.h"
#include "commonhd.h"
#include "wnn_string.h"
#ifndef WNN_BACKEND_CATALOG_TEST
#include "runtime_catalog.h"
#endif
#include "backend_protocol.h"
#include "session_wire.h"
#include "backend_timing.h"
#include "dictionary_policy.h"
#include <fcntl.h>
#include "encoding.h"
#include "learning_setting.h"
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
extern int jl_yomi_len(struct wnn_buf *, int, int);
#ifdef WNN_BACKEND_CATALOG_TEST
#include "backend_catalog_fixture.h"
#endif
struct prefix_segment { uint32_t reading_length, text_length; wchar_t text[1025]; };
static struct prefix_segment prefix[64];

struct output { unsigned char *data; size_t size; int failed; };
static void append(struct output *out, const void *data, size_t size) {
    unsigned char *buffer;
    if (out->failed) return;
    if (size > WNN_WIRE_LIMIT - out->size) { out->failed = 1; return; }
    buffer = realloc(out->data, out->size + size);
    if (!buffer) { out->failed = 1; return; }
    out->data = buffer;
    memcpy(buffer + out->size, data, size);
    out->size += size;
}
static void number(struct output *out, uint32_t value) { append(out, &value, sizeof(value)); }
static int to_wide(const w_char *text, wchar_t *wide) {
    char euc[4096];
    int i, count = 0, length;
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
    length = MultiByteToWideChar(20932, 0, euc, count, wide, 4096);
    if (!length || length > 1024) return 0;
    wide[length] = 0; return length;
}
static int string(struct output *out, const w_char *text) {
    wchar_t wide[4096];
    int length = to_wide(text, wide);
    if (!length) return 0;
    number(out, (uint32_t)length);
    append(out, wide, (size_t)length * sizeof(wchar_t));
    return !out->failed;
}
static int snapshot(struct wnn_buf *buf, struct output *out) {
    int i, slot, count, selected;
    w_char value[4096], current[4096];
    if (jl_bun_suu(buf) < 1 || jl_bun_suu(buf) > 64) return 0;
    number(out, WNN_WIRE_MAGIC); number(out, WNN_WIRE_VERSION);
    number(out, (uint32_t)jl_bun_suu(buf));
    for (i = 0; i < jl_bun_suu(buf); i++) {
        memset(current, 0, sizeof(current));
        jl_get_kanji(buf, i, i + 1, current);
        if (jl_zenkouho(buf, i, WNN_USE_ZENGO, WNN_UNIQ_KNJ) < 0) return 0;
        count = jl_zenkouho_suu(buf);
        if (count < 1 || count > 4096) return 0;
        selected = -1;
        for (slot = 0; slot < count; slot++) {
            memset(value, 0, sizeof(value));
            jl_get_zenkouho_kanji(buf, slot, value);
            if (!wnn_Strcmp(value, current)) { selected = slot; break; }
        }
        if (selected < 0) return 0;
        number(out, (uint32_t)jl_yomi_len(buf, i, i + 1));
        number(out, (uint32_t)count); number(out, (uint32_t)selected);
        for (slot = 0; slot < count; slot++) {
            memset(value, 0, sizeof(value));
            jl_get_zenkouho_kanji(buf, slot, value);
            if (!string(out, value)) return 0;
        }
    }
    return !out->failed;
}
static int restore_prefix(struct wnn_buf *buf, uint32_t count) {
    uint32_t i;
    int slot, candidates, found;
    w_char value[4096]; wchar_t wide[4096];
    for (i = 0; i < count; i++) {
        if ((int)i >= jl_bun_suu(buf)) return 0;
        if (jl_yomi_len(buf, i, i + 1) != (int)prefix[i].reading_length
            && jl_nobi_conv(buf, i, prefix[i].reading_length, -1, WNN_NO_USE, WNN_SHO) <= 0) return 0;
        if (jl_yomi_len(buf, i, i + 1) != (int)prefix[i].reading_length
            || jl_zenkouho(buf, i, WNN_USE_ZENGO, WNN_UNIQ_KNJ) < 0) return 0;
        candidates = jl_zenkouho_suu(buf); found = -1;
        if (candidates < 1 || candidates > 4096) return 0;
        for (slot = 0; slot < candidates; slot++) {
            memset(value, 0, sizeof(value)); jl_get_zenkouho_kanji(buf, slot, value);
            if (to_wide(value, wide) == (int)prefix[i].text_length
                && !memcmp(wide, prefix[i].text, prefix[i].text_length * sizeof(wchar_t))) { found = slot; break; }
        }
        if (found < 0 || jl_set_jikouho(buf, found) != found) return 0;
    }
    return 1;
}
static int reading_preserved(struct wnn_buf *buf, const w_char *reading) {
    w_char actual[WNN_READING_LIMIT + 1];
    memset(actual, 0, sizeof(actual)); jl_get_yomi(buf, 0, -1, actual);
    return !wnn_Strcmp(actual, reading);
}
#ifndef WNN_BACKEND_CATALOG_TEST
struct reuse_configuration { const struct wnn_runtime_catalog *catalog; int learning; };
static int configuration_current(void *context) {
    const struct reuse_configuration *state = context;
    const struct wnn_runtime_catalog *old = state->catalog;
    struct wnn_runtime_catalog *now = calloc(1, sizeof(*now));
    char error[256];unsigned i;int ok = 0;
    if (!now || (state->learning && !wnn_learning_setting())) goto done;
    if (!wnn_catalog_load(now, NULL, error, sizeof(error)) || now->count != old->count
        || strcmp(now->server, old->server) || strcmp(now->root, old->root) || strcmp(now->user, old->user)
        || strcmp(now->catalog, old->catalog) || strcmp(now->grammar, old->grammar)
        || memcmp(now->parameters, old->parameters, sizeof(old->parameters))) goto done;
    for (i = 0; i < old->count; ++i) {
        const struct probe_dictionary *a = &old->rows[i], *b = &now->rows[i];
        if (strcmp(a->id,b->id) || strcmp(a->body,b->body)
            || (a->frequency == NULL) != (b->frequency == NULL)
            || (a->frequency && strcmp(a->frequency,b->frequency)) || a->priority != b->priority
            || a->body_writable != b->body_writable || a->frequency_writable != b->frequency_writable) goto done;
    }
    ok = 1;
done: free(now); return ok;
}
#endif
int main(int argc, char **argv) {
    struct wnn_buf *buf = NULL;
    struct output out = {0};
    WNN_DIC_INFO *info;
    struct wnn_policy_dictionary policies[WNN_POLICY_LIMIT];
    unsigned dictionary_count;
    char *server = "127.0.0.1:0";
    char environment[32];
    int i, j, passed = 0, error = 0;
    int learning = 0;
    int persistent = argc == 2 && !strcmp(argv[1], "--session-readonly");
    w_char reading[WNN_READING_LIMIT + 1];
    wchar_t input[WNN_READING_LIMIT + 1];
    uint32_t header[5], metadata[2], before = 0, total_text = 0, k;
#ifdef WNN_BACKEND_CATALOG_TEST
    persistent = 1;
    if (!wnn_fixture_setup(argc, argv, &server)) return 64;
    learning = wnn_fixture_mode == 4 && wnn_learning_setting_at(wnn_fixture_setting);
    if (wnn_fixture_mode == 4 && !learning) return 64;
    wnn_timing_start(wnn_fixture_setting);
    wnn_timing_mark(WT_CONFIG);
#else
    static struct wnn_runtime_catalog catalog;
    struct probe_dictionary *probe_dictionaries;
    struct wnn_param probe_parameters;
    char *probe_fuzokugo;
    char config_error[256];
    int check_config = argc == 2 && !strcmp(argv[1], "--check-config");
    wnn_timing_start(L"Software\\wnn-win-ime");
    if (argc == 2 && !strcmp(argv[1], "--session-learning")) {
        if (!wnn_learning_setting()) return 64;
        persistent = learning = 1;
    }
    if (argc != 2 || (!persistent && !check_config && strcmp(argv[1], "--convert-reading"))) return 64;
    if (!wnn_catalog_load(&catalog, NULL, config_error, sizeof(config_error))) {
        fprintf(stderr, "CONFIG_ERROR %s\n", config_error); return 78;
    }
    wnn_timing_mark(WT_CONFIG);
    if (check_config) {
        printf("CONFIG_OK dictionaries=%u server=%s root=%s user=%s\n", catalog.count, catalog.server, catalog.root, catalog.user);
        return 0;
    }
    probe_dictionaries = catalog.rows; probe_fuzokugo = catalog.grammar;
    /* structのレイアウトに依存せず、17個の変換パラメータを渡す。 */
    probe_parameters.n = catalog.parameters[0]; probe_parameters.nsho = catalog.parameters[1];
    probe_parameters.p1 = catalog.parameters[2];
    probe_parameters.p2 = catalog.parameters[3];
    probe_parameters.p3 = catalog.parameters[4];
    probe_parameters.p4 = catalog.parameters[5];
    probe_parameters.p5 = catalog.parameters[6];
    probe_parameters.p6 = catalog.parameters[7];
    probe_parameters.p7 = catalog.parameters[8];
    probe_parameters.p8 = catalog.parameters[9];
    probe_parameters.p9 = catalog.parameters[10];
    probe_parameters.p10 = catalog.parameters[11];
    probe_parameters.p11 = catalog.parameters[12];
    probe_parameters.p12 = catalog.parameters[13];
    probe_parameters.p13 = catalog.parameters[14];
    probe_parameters.p14 = catalog.parameters[15];
    probe_parameters.p15 = catalog.parameters[16];
    server = catalog.server;

#endif
#ifdef WNN_BACKEND_CATALOG_TEST
    dictionary_count = wnn_fixture_mode == 5 ? 28 : 27;
#else
    dictionary_count = catalog.count;
#endif
    if (_setmode(_fileno(stdin), _O_BINARY) < 0 || _setmode(_fileno(stdout), _O_BINARY) < 0) return 1;
    if (!persistent) {
    if (fread(header, sizeof(uint32_t), 5, stdin) != 5 || header[0] != WNN_REQUEST_MAGIC
        || header[1] != WNN_WIRE_VERSION || !header[2] || header[2] > WNN_READING_LIMIT
        || header[3] > header[2] || header[4] >= 64 || (!header[3] && header[4])) return 1;
    if (fread(input, sizeof(wchar_t), header[2], stdin) != header[2]
        || !wnn_encode_reading(input, header[2], reading, WNN_READING_LIMIT + 1)) return 1;
    for (k = 0; k < header[4]; k++) {
        if (fread(metadata, sizeof(uint32_t), 2, stdin) != 2 || !metadata[0] || metadata[0] > WNN_READING_LIMIT
            || !metadata[1] || metadata[1] > 1024) return 1;
        before += metadata[0]; total_text += metadata[1];
        if (before + header[3] > header[2] || total_text > 4096
            || fread(prefix[k].text, sizeof(wchar_t), metadata[1], stdin) != metadata[1]) return 1;
        for (i = 0; i < (int)metadata[1]; i++)
            if (!prefix[k].text[i] || (prefix[k].text[i] >= 0xd800 && prefix[k].text[i] <= 0xdfff)) return 1;
        prefix[k].reading_length = metadata[0]; prefix[k].text_length = metadata[1];
    }
    if (fgetc(stdin) != EOF) return 1;
    }
    if (wnn_win32_startup()) return 1;
    sprintf(environment, "wnnIme-%08lx-%08lx", (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
    buf = jl_open_lang(environment, server, "ja_JP", NULL, NULL, NULL, 3);
    if (!buf || !buf->env) goto done;
    wnn_timing_mark(WT_CONNECTED);
    if (jl_fuzokugo_set_e(buf->env, probe_fuzokugo) < 0 || jl_param_set_e(buf->env, &probe_parameters) < 0) goto done;
    wnn_timing_mark(WT_PARAMETERS);
#ifdef WNN_BACKEND_CATALOG_TEST
    if (wnn_fixture_mode == 1 || wnn_fixture_mode == 5) { passed = wnn_fixture_init(buf); goto done; }
#endif
    for (i = 0; i < (int)dictionary_count; i++) {
        struct probe_dictionary *row = &probe_dictionaries[i];
        struct wnn_dictionary_policy policy;
        policy.body = row->body; policy.frequency = row->frequency; policy.priority = row->priority;
        policy.body_writable = row->body_writable; policy.frequency_writable = row->frequency_writable;
        /* 全体の明示設定と辞書一覧TSVの許可を両方適用する。 */
        if (!wnn_policy_open(buf->env, &policy, learning, &policies[i])) goto done;
    }
    wnn_timing_mark(WT_DICTIONARIES);
    if (jl_dic_list_e(buf->env, &info) != (int)dictionary_count) goto done;
    for (i = 0; i < (int)dictionary_count; i++) {
        struct probe_dictionary *row = &probe_dictionaries[i];
        for (j = 0; j < (int)dictionary_count; j++) if (!strcmp(info[j].fname, row->body)) break;
        if (j == (int)dictionary_count || info[j].rw != policies[i].body_rw || info[j].hindo_rw != policies[i].frequency_rw
            || info[j].nice != row->priority || !info[j].enablef || info[j].rev
            || (row->frequency ? strcmp(info[j].hfname, row->frequency) : info[j].hindo != -1)) goto done;
    }
#ifdef WNN_BACKEND_CATALOG_TEST
    if (wnn_fixture_mode == 2) { passed = wnn_fixture_observe(buf, policies); goto done; }
#endif
    wnn_timing_mark(WT_VERIFIED);
    if (persistent) {
        int code;
#ifdef WNN_BACKEND_CATALOG_TEST
        code = learning ? configured_policy_session_wire(buf, policies, dictionary_count) : readonly_session_wire(buf);
#else
        struct reuse_configuration current = { &catalog, learning };
        code = reusable_configured_session_wire(buf, policies, dictionary_count, learning, configuration_current, &current);
#endif
        jl_close(buf); wnn_win32_cleanup(); return code;
    }
    if (jl_ren_conv(buf, reading, 0, -1, WNN_NO_USE) <= 0) goto done;
    if (header[3]) {
        if (!restore_prefix(buf, header[4]) || (int)header[4] >= jl_bun_suu(buf)
            || jl_nobi_conv(buf, header[4], header[3], -1, WNN_NO_USE, WNN_SHO) <= 0
            || jl_yomi_len(buf, header[4], header[4] + 1) != (int)header[3]) goto done;
    }
    for (k = 0; k < header[4]; k++) {
        w_char value[4096]; wchar_t wide[4096];
        memset(value, 0, sizeof(value)); jl_get_kanji(buf, k, k + 1, value);
        if (jl_yomi_len(buf, k, k + 1) != (int)prefix[k].reading_length
            || to_wide(value, wide) != (int)prefix[k].text_length
            || memcmp(wide, prefix[k].text, prefix[k].text_length * sizeof(wchar_t))) goto done;
    }
    if (!reading_preserved(buf, reading) || !snapshot(buf, &out)) goto done;
    passed = 1;
done:
    error = wnn_errorno;
    if (buf) { jl_close(buf); if (wnn_errorno) passed = 0; }
    wnn_win32_cleanup();
    if (passed && !out.failed && fwrite(out.data, 1, out.size, stdout) == out.size && !fflush(stdout)) {
        free(out.data); return 0;
    }
    fprintf(stderr, "BACKEND_FAILED wnn_errorno=%d\n", error);
    free(out.data);
    return 1;
}
