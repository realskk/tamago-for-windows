/* SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma once
/* backend.c の隔離試験ビルドだけで使用。通常EXEへ組み込まない。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
extern int jl_dic_save_e(struct wnn_env *, int);
extern int jl_word_search_e(struct wnn_env *, int, w_char *, struct wnn_jdata **);
extern struct wnn_jdata *jl_word_info_e(struct wnn_env *, int, int);
struct probe_dictionary { char *id, *body, *frequency; int priority, body_writable, frequency_writable; };
static struct probe_dictionary probe_dictionaries[28];
static char fixture_body[28][100], fixture_frequency[28][100], fixture_id[28][16], fixture_grammar[100];
static struct wnn_param probe_parameters = {2,10,2,45,100,200,5,1,40,-100,200,-100,200,80,200,200,200};
static char *probe_fuzokugo = fixture_grammar;
static int wnn_fixture_mode;
static wchar_t wnn_fixture_setting[160];
static int wnn_fixture_setup(int argc, char **argv, char **server) {
    const char *prefix = "/exp/home/skk/tmp/codex/wnn-learn-";
    char *end;
    long offset;
    unsigned i;
    if (argc != 4 || strncmp(argv[2], "127.0.0.1:", 10)
        || strncmp(argv[3], prefix, strlen(prefix)) || strlen(argv[3]) != strlen(prefix) + 8) return 0;
    for (i = (unsigned)strlen(prefix); argv[3][i]; ++i)
        if (!(argv[3][i] >= 'a' && argv[3][i] <= 'z') && !(argv[3][i] >= '0' && argv[3][i] <= '9') && argv[3][i] != '_') return 0;
    offset = strtol(argv[2] + 10, &end, 10);
    if (*end || offset < 10000 || offset > 65535 - 22273) return 0;
    if (!strcmp(argv[1], "--isolated-init")) wnn_fixture_mode = 1;
    else if (!strcmp(argv[1], "--isolated-init-runtime")) wnn_fixture_mode = 5;
    else if (!strcmp(argv[1], "--isolated-observe")) wnn_fixture_mode = 2;
    else if (!strcmp(argv[1], "--isolated-readonly")) wnn_fixture_mode = 3;
    else if (!strcmp(argv[1], "--isolated-learning")) wnn_fixture_mode = 4;
    else return 0;
    swprintf(wnn_fixture_setting, 160, L"Software\\wnn-win-ime\\Tests\\Catalog\\%S", argv[3] + strlen(prefix));
    *server = argv[2];
    sprintf(fixture_grammar, "%s/full.fzk", argv[3]);
    for (i = 0; i < (wnn_fixture_mode == 5 ? 28u : 27u); ++i) {
        struct probe_dictionary *row = &probe_dictionaries[i];
        sprintf(fixture_body[i], "%s/%02u.dic", argv[3], i);
        sprintf(fixture_id[i], "fixture%02u", i);
        row->id = fixture_id[i]; row->body = fixture_body[i]; row->frequency = NULL;
        if (i < 26 || wnn_fixture_mode == 5) { sprintf(fixture_frequency[i], "%s/%02u.h", argv[3], i); row->frequency = fixture_frequency[i]; }
        row->priority = 10 + i % 3;
        row->body_writable = i == 26 || i % 2;
        row->frequency_writable = i == 26 || i % 3 != 0;
    }
    return 1;
}
static int wnn_fixture_create(char *message) { (void)message; return 1; }
static int wnn_fixture_init(struct wnn_buf *buf) {
    unsigned i;
    for (i = 0; i < (wnn_fixture_mode == 5 ? 28u : 27u); ++i) {
        struct probe_dictionary *row = &probe_dictionaries[i];
        int id = jl_dic_add_e(buf->env, row->body, row->frequency, 0, row->priority,
            !row->frequency ? WNN_DIC_RW : WNN_DIC_RDONLY, WNN_DIC_RW, NULL, NULL, wnn_fixture_create, NULL);
        if (id < 0) return 0;
        wnn_errorno = 0;
        if (jl_dic_save_e(buf->env, id) != 0 || wnn_errorno) return 0;
    }
    return 1;
}
static int wnn_fixture_observe(struct wnn_buf *buf, struct wnn_policy_dictionary *policies) {
    char command[32];
    int i, j, learned;
    struct wnn_jdata *words, *word;
    w_char reading[] = {0xa4a2, 0xa4a4, 0};
    puts("CATALOG_OBSERVER_READY"); fflush(stdout);
    if (!fgets(command, sizeof(command), stdin)) return 0;
    learned = !strcmp(command, "VERIFY\n");
    if (!learned && strcmp(command, "INSPECT\n")) return 0;
    for (i = 0; i < (wnn_fixture_mode == 5 ? 28u : 27u); ++i) {
        int entries[2];
        if (jl_word_search_e(buf->env, policies[i].dictionary, reading, &words) != 2) return 0;
        entries[0] = words[0].serial; entries[1] = words[1].serial;
        for (j = 0; j < 2; ++j) {
            word = jl_word_info_e(buf->env, policies[i].dictionary, entries[j]);
            if (!word) return 0;
            /* 各辞書の甲を1回ずつ選ぶ。書込禁止の頻度は変わらない。 */
            if (word->hindo != (learned && probe_dictionaries[i].frequency_writable && word->kanji[0] == 0xb9c3 ? 1 : 0)) {
                fprintf(stderr, "CATALOG_MISMATCH row=%d entry=%d hindo=%d\n", i, entries[j], word->hindo); return 0;
            }
            if (!learned && word->ima) return 0;
        }
    }
    puts(learned ? "CATALOG_OBSERVER_LEARNED entries=54 eligible=18" : "CATALOG_OBSERVER_ZERO entries=54"); fflush(stdout);
    return 1;
}
