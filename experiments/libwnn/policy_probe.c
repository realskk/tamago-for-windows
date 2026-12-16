/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "config.h"
#include "jslib.h"
#include "jllib.h"
#include "commonhd.h"
#include "candidate_session.h"
#include "dictionary_policy.h"
#include "session_wire.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <fcntl.h>
extern struct wnn_buf *jl_open_lang(char *, char *, char *, char *, int (*)(), int (*)(), int);
extern void jl_close(struct wnn_buf *);
extern int jl_dic_list_e(struct wnn_env *, WNN_DIC_INFO **);
extern int jl_fuzokugo_set_e(struct wnn_env *, char *);
extern int jl_ren_conv(struct wnn_buf *, w_char *, int, int, int);
extern int jl_word_search_e(struct wnn_env *, int, w_char *, struct wnn_jdata **);
extern struct wnn_jdata *jl_word_info_e(struct wnn_env *, int, int);
extern int js_hindo_set(struct wnn_env *, int, int, int, int);
extern int js_file_write(struct wnn_env *, int, char *);
static int fault_kind, fault_dictionary = -1, fault_file = -1;
static unsigned update_calls, save_calls;
/* 応答喪失は実 API 成功後に DEAD を返して模擬する。実 TCP 切断とは区別する。 */
int wnn_policy_test_hindo_set(struct wnn_env *env, int dictionary, int entry, int ima, int frequency) {
    int result;
    if (fault_kind == 1 && dictionary == fault_dictionary && frequency == WNN_HINDO_INC) {
        wnn_errorno = WNN_RDONLY_HINDO; return -1;
    }
    ++update_calls;
    result = js_hindo_set(env, dictionary, entry, ima, frequency);
    if (fault_kind == 2 && dictionary == fault_dictionary && frequency == WNN_HINDO_INC && result >= 0 && !wnn_errorno) {
        wnn_errorno = WNN_JSERVER_DEAD; return -1;
    }
    return result;
}
int wnn_policy_test_file_write(struct wnn_env *env, int file, char *name) {
    int result;
    if (fault_kind == 3 && file == fault_file) { wnn_errorno = WNN_FILE_WRITE_ERROR; return -1; }
    ++save_calls;
    result = js_file_write(env, file, name);
    if (fault_kind == 4 && file == fault_file && result >= 0 && !wnn_errorno) {
        wnn_errorno = WNN_JSERVER_DEAD; return -1;
    }
    return result;
}
static int mode_fault(const char *mode) {
    if (!strcmp(mode, "fault-update")) return 1;
    if (!strcmp(mode, "lost-update")) return 2;
    if (!strcmp(mode, "fault-save")) return 3;
    if (!strcmp(mode, "lost-save")) return 4;
    return 0;
}
static int supported_mode(const char *mode) {
    return !strcmp(mode, "policy-pipe") || mode_fault(!strncmp(mode, "policy-", 7) ? mode + 7 : "") || mode_fault(mode) || !strcmp(mode, "run") || !strcmp(mode, "verify") || !strcmp(mode, "disabled")
        || !strcmp(mode, "verify-fault-update") || !strcmp(mode, "verify-lost-update")
        || !strcmp(mode, "verify-fault-save") || !strcmp(mode, "verify-lost-save")
        || !strcmp(mode, "peer-a") || !strcmp(mode, "peer-b") || !strcmp(mode, "verify-peers") || !strcmp(mode, "metadata-guards");
}
static int check(int condition, const char *name) {
    if (!condition) fprintf(stderr, "FAIL %s wnn_errorno=%d\n", name, wnn_errorno);
    return condition;
}
static int flags_test(void) {
    struct wnn_dictionary_policy row = {"body", "frequency", 10, 0, 1};
    int body, frequency;
    if (!check(wnn_policy_flags(&row, 1, &body, &frequency) && body == WNN_DIC_RDONLY && frequency == WNN_DIC_RW, "external flags")) return 0;
    if (!check(wnn_policy_flags(&row, 0, &body, &frequency) && body == WNN_DIC_RDONLY && frequency == WNN_DIC_RDONLY, "global disable")) return 0;
    row.frequency = NULL;
    if (!check(!wnn_policy_flags(&row, 1, &body, &frequency), "internal contradiction")) return 0;
    row.body_writable = 1;
    if (!check(wnn_policy_flags(&row, 1, &body, &frequency) && body == WNN_DIC_RW && frequency == WNN_DIC_RW, "internal flags")) return 0;
    row.frequency_writable = 2;
    if (!check(!wnn_policy_flags(&row, 1, &body, &frequency), "invalid boolean")) return 0;
    puts("POLICY_FLAGS_OK"); return 1;
}
static int state(struct wnn_buf *buf, struct wnn_policy_dictionary *items, int entries[3][2], int expected[3][2], int dump) {
    int i, j;
    for (i = 0; i < 3; ++i) for (j = 0; j < 2; ++j) {
        struct wnn_jdata *word = jl_word_info_e(buf->env, items[i].dictionary, entries[i][j]);
        if (!word || word->hindo != expected[i][j] || (i == 2 && word->ima)) return check(0, "frequency/locked IMA");
        if (dump) printf("STATE role=%d entry=%d frequency=%d ima=%d\n", i, entries[i][j], word->hindo, word->ima);
    }
    return 1;
}
static int commit(struct wnn_buf *buf, struct candidate_session *session, struct wnn_policy_dictionary *items,
                  int *roles, int *entries, unsigned count, int disabled) {
    w_char reading[] = {0xa4a2, 0xa4a4, 0xa4a2, 0xa4a4, 0};
    uint32_t slots[2], generation;
    unsigned i;
    struct wnn_policy_batch batch = {0};
    batch.dictionaries = items; batch.count = 3;
    if (count == 1) reading[2] = 0;
    candidate_session_invalidate(session);
    if (!check(jl_ren_conv(buf, reading, 0, -1, WNN_NO_USE) == (int)count, "convert")) return 0;
    generation = candidate_session_snapshot(session);
    for (i = 0; i < count; ++i) {
        int slot = candidate_session_find(session, i, items[roles[i]].dictionary, entries[i]);
        if (!check(slot >= 0, "find identity")) return 0;
        slots[i] = slot;
    }
    if (!check(candidate_session_commit_with(session, generation, slots, count, wnn_policy_update, &batch), "policy commit")) return 0;
    if (!check(!candidate_session_commit_with(session, generation, slots, count, wnn_policy_update, &batch), "replay rejected")) return 0;
    if (!check(!wnn_policy_update(buf, &batch), "batch replay rejected")) return 0;
    if (!check(wnn_policy_save(buf->env, &batch), "policy save")) return 0;
    if (!check(!wnn_policy_save(buf->env, &batch), "save replay rejected")) return 0;
    if (!check(!batch.failed && !batch.error && !batch.uncertain && (disabled ? batch.updated == 0 : batch.updated > 0), "update outcome")) return 0;
    printf("BATCH updated=%u skipped=%u disabled=%d\n", batch.updated, batch.skipped, disabled);
    return 1;
}
static int fault_case(struct wnn_buf *buf, struct candidate_session *session,
                      struct wnn_policy_dictionary *items, int entries[3][2], int kind) {
    w_char reading[] = {0xa4a2, 0xa4a4, 0xa4a2, 0xa4a4, 0};
    struct wnn_policy_batch batch = {0};
    uint32_t generation, slots[2];
    int slot, update_result, save_result, expected[3][2] = {{1,0},{1,0},{0,0}};
    unsigned update_before, save_before;
    batch.dictionaries = items; batch.count = 3;
    if (!check(jl_ren_conv(buf, reading, 0, -1, WNN_NO_USE) == 2, "fault conversion")) return 0;
    generation = candidate_session_snapshot(session);
    slot = candidate_session_find(session, 0, items[0].dictionary, entries[0][0]);
    if (!check(slot >= 0, "external selection")) return 0;
    slots[0] = slot;
    slot = candidate_session_find(session, 1, items[1].dictionary, entries[1][0]);
    if (!check(slot >= 0, "internal selection")) return 0;
    slots[1] = slot;
    fault_kind = kind; fault_dictionary = items[1].dictionary; fault_file = items[1].body;
    update_result = candidate_session_commit_with(session, generation, slots, 2, wnn_policy_update, &batch);
    if (!check(update_result == (kind >= 3), "update outcome")) return 0;
    if (!check(batch.update_complete == (kind >= 3) && batch.update_uncertain == (kind == 2), "update classification")) return 0;
    if (kind <= 2 && !check(batch.failed == 1 && batch.updated > 0 && batch.update_error != 0, "partial update recorded")) return 0;
    update_before = update_calls;
    if (!check(!candidate_session_commit_with(session, generation, slots, 2, wnn_policy_update, &batch)
        && !wnn_policy_update(buf, &batch) && update_calls == update_before, "no update retry")) return 0;
    save_result = wnn_policy_save(buf->env, &batch);
    if (!check(save_result == (kind == 1), "save outcome")) return 0;
    if (!check(batch.save_uncertain == (kind == 4) && batch.uncertain == (kind == 2 || kind == 4), "uncertainty classification")) return 0;
    if (kind == 1 && !check(batch.saved == 2 && !batch.save_failed && !batch.save_error, "partial update saved separately")) return 0;
    if (kind == 2 && !check(batch.save_attempted == 0 && !save_calls, "uncertain update not saved")) return 0;
    if (kind >= 3 && !check(batch.save_attempted == 2 && batch.saved == 1 && batch.save_failed == 1 && batch.save_error, "partial save recorded")) return 0;
    save_before = save_calls;
    if (!check(!wnn_policy_save(buf->env, &batch) && save_calls == save_before, "no save retry")) return 0;
    if (kind == 1) expected[1][0] = 0;
    if (!state(buf, items, entries, expected, 1)) return 0;
    printf("FAULT_RESULT kind=%d update_complete=%d update_error=%d update_uncertain=%d save_error=%d save_uncertain=%d confirmed_saves=%u failed_saves=%u\n",
        kind, batch.update_complete, batch.update_error, batch.update_uncertain, batch.save_error, batch.save_uncertain, batch.saved, batch.save_failed);
    return 1;
}
static int peer_case(struct wnn_buf *buf, struct candidate_session *session,
                     struct wnn_policy_dictionary *items, int entries[3][2]) {
    w_char reading[] = {0xa4a2, 0xa4a4, 0};
    struct wnn_policy_batch batch = {0};
    uint32_t generation, slot;
    int selected;
    char command[32];
    batch.dictionaries = items; batch.count = 3;
    if (!check(jl_ren_conv(buf, reading, 0, -1, WNN_NO_USE) == 1, "peer conversion")) return 0;
    generation = candidate_session_snapshot(session);
    selected = candidate_session_find(session, 0, items[0].dictionary, entries[0][0]);
    if (!check(selected >= 0, "peer selection")) return 0;
    slot = selected;
    puts("PEER_READY"); fflush(stdout);
    if (!fgets(command, sizeof(command), stdin) || strcmp(command, "COMMIT\n")) return check(0, "peer barrier");
    if (!check(candidate_session_commit_with(session, generation, &slot, 1, wnn_policy_update, &batch), "peer commit")) return 0;
    if (!check(wnn_policy_save(buf->env, &batch), "peer save")) return 0;
    if (!check(!candidate_session_commit_with(session, generation, &slot, 1, wnn_policy_update, &batch), "peer replay rejected")) return 0;
    puts("PEER_COMMITTED"); fflush(stdout);
    /* 他の接続の確定・保存が終わるまで参照を保持する。 */
    if (!fgets(command, sizeof(command), stdin) || strcmp(command, "CLOSE\n")) return check(0, "peer close barrier");
    return 1;
}
static int metadata_guards(struct wnn_buf *buf, struct candidate_session *session,
                           struct wnn_policy_dictionary *items, int entries[3][2]) {
    w_char reading[] = {0xa4a2, 0xa4a4, 0};
    struct wnn_policy_dictionary original = items[2];
    struct wnn_policy_batch batch;
    uint32_t generation, slot;
    int i, found, expected[3][2] = {{0,0},{0,0},{0,0}};
    if (!check(jl_ren_conv(buf, reading, 0, -1, WNN_NO_USE) == 1, "metadata conversion")) return 0;
    for (i = 0; i < 10; ++i) {
        memset(&batch, 0, sizeof(batch)); batch.dictionaries = items; batch.count = 3;
        items[2] = original;
        switch (i) {
        case 0: ++items[2].source.priority; break;
        case 1: ++items[2].body; break;
        case 2: ++items[2].frequency; break;
        case 3: items[2].dictionary += 10000; break;
        case 4: items[2].body_rw = WNN_DIC_RW; break;
        case 5: items[2].frequency_rw = WNN_DIC_RW; break;
        case 6: items[2].source.body = "/different/private-body"; break;
        case 7: items[2].source.frequency = "/different/private-frequency"; break;
        case 8: items[2] = items[0]; break;
        case 9: batch.count = 2; break;
        }
        if (!check(!wnn_policy_update(buf, &batch) && batch.consumed && !batch.attempted && !batch.update_complete && batch.update_error,
                   "metadata mismatch rejects before any update")) return 0;
        if (!check(!wnn_policy_save(buf->env, &batch) && !batch.save_attempted && !update_calls && !save_calls,
                   "metadata mismatch never saves")) return 0;
    }
    items[2] = original;
    if (!state(buf, items, entries, expected, 0)) return 0;
    memset(&batch, 0, sizeof(batch)); batch.dictionaries = items; batch.count = 3;
    generation = candidate_session_snapshot(session);
    found = candidate_session_find(session, 0, items[0].dictionary, entries[0][0]);
    if (!check(found >= 0, "metadata select external candidate")) return 0;
    slot = (uint32_t)found;
    if (!check(candidate_session_commit_with(session, generation, &slot, 1, wnn_policy_update, &batch), "metadata valid update")) return 0;
    ++items[2].source.priority;
    if (!check(!wnn_policy_save(buf->env, &batch) && batch.save_used && batch.save_error && !batch.save_attempted && !save_calls,
               "changed metadata rejects before any file write")) return 0;
    items[2] = original; expected[0][0] = 1;
    if (!state(buf, items, entries, expected, 0)) return 0;
    puts("POLICY_METADATA_GUARDS_OK update_mismatches=10 save_mismatch=1"); return 1;
}
int main(int argc, char **argv) {
    struct wnn_buf *buf = NULL;
    struct candidate_session *session = NULL;
    struct wnn_policy_dictionary items[3];
    struct wnn_dictionary_policy rows[3];
    char body[3][100], frequency[100], grammar[100], environment[40], *end;
    w_char reading[] = {0xa4a2, 0xa4a4, 0};
    WNN_DIC_INFO *info;
    struct wnn_jdata *words;
    int entries[3][2], expected[3][2] = {{0,0},{0,0},{0,0}};
    int i, j, role[2], entry[2], passed = 0, enabled;
    long offset;
    if (argc == 2 && !strcmp(argv[1], "--self-test")) return flags_test() ? 0 : 1;
    if (argc != 5 || strcmp(argv[1], "--isolated") || strncmp(argv[2], "127.0.0.1:", 10)
        || strncmp(argv[3], "/exp/home/skk/tmp/codex/wnn-learn-", sizeof("/exp/home/skk/tmp/codex/wnn-learn-") - 1) || strlen(argv[3]) > 75
        || strpbrk(argv[3], "\\\r\n") || strstr(argv[3], "..")
        || !supported_mode(argv[4])) return 64;
    offset = strtol(argv[2]+10, &end, 10);
    if (*end || offset < 10000 || offset > 65535-22273) return 64;
    if (wnn_win32_startup()) return 1;
    sprintf(environment, "wnnPolicy-%08lx", (unsigned long)GetCurrentProcessId());
    buf = jl_open_lang(environment, argv[2], "ja_JP", NULL, NULL, NULL, 3);
    if (!check(buf && buf->env && jl_dic_list_e(buf->env, &info) == 0, "empty private environment")) goto done;
    sprintf(grammar, "%s/full.fzk", argv[3]);
    if (!check(jl_fuzokugo_set_e(buf->env, grammar) == 0, "grammar")) goto done;
    sprintf(body[0], "%s/external.dic", argv[3]);
    sprintf(body[1], "%s/internal.dic", argv[3]);
    sprintf(body[2], "%s/locked.dic", argv[3]);
    sprintf(frequency, "%s/external.h", argv[3]);
    enabled = !strncmp(argv[4], "policy-", 7) || !strcmp(argv[4], "run") || mode_fault(argv[4]) || !strncmp(argv[4], "peer-", 5) || !strcmp(argv[4], "metadata-guards");
    for (i = 0; i < 3; ++i) {
        rows[i].body = body[i]; rows[i].frequency = i == 0 ? frequency : NULL;
        rows[i].priority = 10; rows[i].body_writable = i == 1; rows[i].frequency_writable = i != 2;
        if (!check(wnn_policy_open(buf->env, &rows[i], enabled, &items[i]), "open and verify policy")) goto done;
        if (!check(jl_word_search_e(buf->env, items[i].dictionary, reading, &words) == 2, "fixture entries")) goto done;
        for (j = 0; j < 2; ++j) {
            if (words[j].kanji[0] == 0xb9c3) entries[i][0] = words[j].serial; /* 甲 */
            else if (words[j].kanji[0] == 0xb2b5) entries[i][1] = words[j].serial; /* 乙 */
            else goto done;
        }
    }
    if (!strncmp(argv[4], "policy-", 7)) {
        int code;
        if (_setmode(_fileno(stdin), _O_BINARY) < 0 || _setmode(_fileno(stdout), _O_BINARY) < 0) goto done;
        fault_kind = mode_fault(argv[4] + 7);
        fault_dictionary = items[1].dictionary; fault_file = items[1].body;
        code = policy_ime_session_wire(buf, items, 3, items[0].dictionary, items[1].dictionary);
        jl_close(buf); wnn_win32_cleanup(); return code;
    }
    session = candidate_session_new(buf);
    if (!session) goto done;
    if (!strcmp(argv[4], "metadata-guards")) { passed = metadata_guards(buf, session, items, entries); goto done; }
    if (mode_fault(argv[4])) {
        passed = fault_case(buf, session, items, entries, mode_fault(argv[4])); goto done;
    }
    if (!strncmp(argv[4], "peer-", 5)) {
        passed = peer_case(buf, session, items, entries); goto done;
    }
    if (!strncmp(argv[4], "verify-", 7)) {
        if (!strcmp(argv[4], "verify-fault-update") || !strcmp(argv[4], "verify-fault-save")) expected[0][0] = 1;
        else if (!strcmp(argv[4], "verify-lost-save")) expected[0][0] = expected[1][0] = 1;
        else if (!strcmp(argv[4], "verify-peers")) expected[0][0] = 2;
        passed = state(buf, items, entries, expected, 1); goto done;
    }
    if (!strcmp(argv[4], "run")) {
        if (!state(buf, items, entries, expected, 0)) goto done;
        role[0] = 0; entry[0] = entries[0][0];
        if (!commit(buf, session, items, role, entry, 1, 0)) goto done;
        expected[0][0] = 1;
        if (!state(buf, items, entries, expected, 0)) goto done;
        role[0] = 0; entry[0] = entries[0][1];
        if (!commit(buf, session, items, role, entry, 1, 0)) goto done;
        expected[0][1] = 1;
        words = jl_word_info_e(buf->env, items[0].dictionary, entries[0][0]);
        if (!check(words && words->ima == 0, "previous IMA cleared")) goto done;
        role[0] = 1; entry[0] = entries[1][0]; role[1] = 2; entry[1] = entries[2][1];
        if (!commit(buf, session, items, role, entry, 2, 0)) goto done;
        expected[1][0] = 1;
    } else {
        expected[0][0] = expected[0][1] = expected[1][0] = 1;
        if (!strcmp(argv[4], "disabled")) {
            role[0] = 0; entry[0] = entries[0][0];
            if (!commit(buf, session, items, role, entry, 1, 1)) goto done;
        }
    }
    passed = state(buf, items, entries, expected, 1);
done:
    candidate_session_free(session);
    if (buf) jl_close(buf);
    wnn_win32_cleanup();
    if (passed) printf("POLICY_PROBE_OK mode=%s\n", argv[4]);
    return passed ? 0 : 1;
}
