/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "config.h"
#include "jslib.h"
#include "jllib.h"
#include "commonhd.h"
#include "wnn_string.h"
#include "candidate_session.h"
#include "session_wire.h"
extern struct wnn_buf *jl_open_lang(char *, char *, char *, char *, int (*)(), int (*)(), int);
extern void jl_close(struct wnn_buf *);
extern int jl_dic_add_e(struct wnn_env *, char *, char *, int, int, int, int, char *, char *, int (*)(), int (*)());
extern int jl_fuzokugo_set_e(struct wnn_env *, char *);
extern int jl_dic_list_e(struct wnn_env *, WNN_DIC_INFO **);
extern int jl_dic_delete_e(struct wnn_env *, int);
extern int jl_ren_conv(struct wnn_buf *, w_char *, int, int, int);
extern int jl_nobi_conv(struct wnn_buf *, int, int, int, int, int);
extern int jl_zenkouho(struct wnn_buf *, int, int, int);
extern int jl_set_jikouho(struct wnn_buf *, int);
extern int jl_update_hindo(struct wnn_buf *, int, int);
extern int jl_dic_save_e(struct wnn_env *, int);
extern int jl_word_search_e(struct wnn_env *, int, w_char *, struct wnn_jdata **);
extern struct wnn_jdata *jl_word_info_e(struct wnn_env *, int, int);
static int allow_create(char *message) { (void)message; return 1; }
static int check(int condition, const char *label) {
    if (!condition) fprintf(stderr, "FAIL %s wnn_errorno=%d\n", label, wnn_errorno);
    return condition;
}
static int state(struct wnn_env *env, int dic, int entry, int frequency, int ima) {
    struct wnn_jdata *word = jl_word_info_e(env, dic, entry);
    if (word && (word->hindo != frequency || word->ima != ima))
        fprintf(stderr, "STATE dic=%d entry=%d expected=%d/%d actual=%d/%d internal=%d/%d\n", dic, entry, frequency, ima, word->hindo, word->ima, word->int_hindo, word->int_ima);
    return word && word->hindo == frequency && word->ima == ima;
}
static int select_entry(struct wnn_buf *buf, int dic, w_char *reading, int entry) {
    int slot;
    if (jl_ren_conv(buf, reading, 0, -1, WNN_NO_USE) != 1
        || jl_zenkouho(buf, 0, WNN_USE_ZENGO, WNN_UNIQ_KNJ) < 0) return 0;
    /* libwnn 内の辞書番号と単語番号で照合し、表示文字列だけでは選ばない。 */
    for (slot = 0; slot < jl_zenkouho_suu(buf); ++slot) {
        if (buf->zenkouho[slot]->dic_no == dic && buf->zenkouho[slot]->entry == entry)
            return jl_set_jikouho(buf, slot) == slot;
    }
    return 0;
}
static int exercise(struct wnn_buf *buf, int dic, w_char *reading, const char *mode) {
    struct wnn_jdata *words;
    int first, second, rc;
    if (!check(jl_word_search_e(buf->env, dic, reading, &words) == 2, "two synthetic words")) return 0;
    printf("FIXTURE_CASE dic=%d mode=%s\n", dic, mode);
    first = words[0].serial < words[1].serial ? words[0].serial : words[1].serial;
    second = words[0].serial > words[1].serial ? words[0].serial : words[1].serial;
    if (!strcmp(mode, "verify"))
        return check(state(buf->env, dic, first, 1, 0) && state(buf->env, dic, second, 1, 1), "persisted frequency and IMA");
    if (!check(state(buf->env, dic, first, 0, 0) && state(buf->env, dic, second, 0, 0), "initial frequency")) return 0;
    if (!strcmp(mode, "init")) return check(jl_dic_save_e(buf->env, dic) == 0, "initial save");
    if (!check(select_entry(buf, dic, reading, first), "select first synthetic entry")) return 0;
    if (!check(state(buf->env, dic, first, 0, 0) && state(buf->env, dic, second, 0, 0), "selection does not learn")) return 0;
    if (!strcmp(mode, "cancel")) return 1;
    if (!strcmp(mode, "readonly")) {
        rc = jl_update_hindo(buf, 0, -1);
        printf("READONLY_UPDATE_RETURN=%d error=%d\n", rc, wnn_errorno);
        return check(state(buf->env, dic, first, 0, 0) && state(buf->env, dic, second, 0, 0), "readonly does not learn");
    }
    if (!check(jl_update_hindo(buf, 0, -1) == 0 && state(buf->env, dic, first, 1, 1), "first commit learns")) return 0;
    if (!check(jl_update_hindo(buf, 0, -1) == 0 && state(buf->env, dic, first, 1, 1), "same conversion is not learned twice")) return 0;
    if (!check(select_entry(buf, dic, reading, second), "select alternative entry")) return 0;
    if (!check(state(buf->env, dic, first, 1, 1) && state(buf->env, dic, second, 0, 0), "browsing preserves previous learning")) return 0;
    if (!check(jl_update_hindo(buf, 0, -1) == 0, "second commit")) return 0;
    if (!check(state(buf->env, dic, first, 1, 0) && state(buf->env, dic, second, 1, 1), "previous IMA cleared and selected entry learned")) return 0;
    return check(jl_dic_save_e(buf->env, dic) == 0, "save learned frequency");
}
static int session_exercise(struct wnn_buf *buf, int external, int internal, w_char *reading) {
    struct candidate_session *session = candidate_session_new(buf);
    struct wnn_jdata *words;
    int first, second, slot, passed = 0;
    w_char pair[] = {0xa4a2, 0xa4a4, 0xa4a2, 0xa4a4, 0};
    uint32_t pair_selected[2];
    uint32_t old_generation, generation, selected, invalid;
    if (!session) return 0;
    if (!check(jl_word_search_e(buf->env, internal, reading, &words) == 2, "session synthetic words")) goto done;
    first = words[0].serial < words[1].serial ? words[0].serial : words[1].serial;
    second = words[0].serial > words[1].serial ? words[0].serial : words[1].serial;
    if (!check(jl_ren_conv(buf, reading, 0, -1, WNN_NO_USE) == 1, "session conversion")) goto done;
    old_generation = candidate_session_snapshot(session);
    if (!check(old_generation != 0, "session initial snapshot")) goto done;
    slot = candidate_session_find(session, 0, internal, first);
    if (!check(slot >= 0 && candidate_session_find(session, 0, external, first) >= 0,
               "same surface in different dictionaries has distinct handles")) goto done;
    selected = slot;
    invalid = candidate_session_count(session, 0);
    if (!check(!candidate_session_commit(session, old_generation, &invalid, 1), "invalid handle rejected")) goto done;
    candidate_session_invalidate(session);
    if (!check(!candidate_session_commit(session, old_generation, &selected, 1), "cancelled handle rejected")) goto done;
    if (!check(state(buf->env, external, first, 0, 0) && state(buf->env, internal, first, 0, 0), "rejected requests do not learn")) goto done;
    /* 再変換・文節伸縮の前には旧世代を破棄する。ここでは同じ読みで再変換する。 */
    if (!check(jl_ren_conv(buf, reading, 0, -1, WNN_NO_USE) == 1, "session replacement conversion")) goto done;
    generation = candidate_session_snapshot(session);
    if (!check(generation && generation != old_generation, "new conversion has new generation")) goto done;
    if (!check(!candidate_session_commit(session, old_generation, &selected, 1), "stale generation rejected")) goto done;
    slot = candidate_session_find(session, 0, internal, first);
    if (!check(slot >= 0, "find selected entry in new snapshot")) goto done;
    selected = slot;
    if (!check(candidate_session_commit(session, generation, &selected, 1), "session commit")) goto done;
    if (!check(!candidate_session_commit(session, generation, &selected, 1), "replayed commit rejected")) goto done;
    if (!check(state(buf->env, internal, first, 1, 1) && state(buf->env, external, first, 0, 0),
               "identical surface learns only the selected dictionary entry")) goto done;
    candidate_session_invalidate(session);
    if (!check(jl_ren_conv(buf, pair, 0, -1, WNN_NO_USE) == 2, "two segment conversion")) goto done;
    old_generation = candidate_session_snapshot(session);
    if (!check(old_generation != 0, "two segment snapshot")) goto done;
    slot = candidate_session_find(session, 0, external, first);
    if (!check(slot >= 0, "first segment external entry")) goto done;
    pair_selected[0] = slot;
    slot = candidate_session_find(session, 1, internal, second);
    if (!check(slot >= 0, "second segment internal entry")) goto done;
    pair_selected[1] = slot;
    if (!check(candidate_session_commit(session, old_generation, pair_selected, 2), "two segment commit after candidate cache changes")) goto done;
    if (!check(state(buf->env, external, first, 1, 1) && state(buf->env, internal, second, 1, 1), "each segment learns its own dictionary entry")) goto done;
    candidate_session_invalidate(session);
    if (!check(jl_ren_conv(buf, pair, 0, -1, WNN_NO_USE) == 2, "conversion before resize")) goto done;
    old_generation = candidate_session_snapshot(session);
    candidate_session_invalidate(session);
    if (!check(jl_nobi_conv(buf, 0, 1, -1, WNN_NO_USE, WNN_SHO) > 0, "resize retained buffer")) goto done;
    generation = candidate_session_snapshot(session);
    if (!check(generation && generation != old_generation, "resize creates new snapshot")) goto done;
    if (!check(!candidate_session_commit(session, old_generation, pair_selected, 2), "pre-resize commit rejected")) goto done;
    if (!check(state(buf->env, external, first, 1, 1) && state(buf->env, internal, second, 1, 1), "resize and stale commit do not learn")) goto done;
    passed = 1;
done:
    candidate_session_free(session);
    if (passed) puts("CANDIDATE_SESSION_OK collision=1 stale=1 cancel=1 replay=1 multi_segment=1 resize=1");
    return passed;
}
int main(int argc, char **argv) {
    struct wnn_buf *buf = NULL;
    WNN_DIC_INFO *info;
    int external, internal, writable, passed = 0;
    struct wnn_policy_dictionary policy[2];
    struct wnn_dictionary_policy rows[2];
    char environment[32], body[100], frequency[100], local[100], grammar[100], *end;
    long offset;
    w_char reading[] = {0xa4a2, 0xa4a4, 0}; /* synthetic reading */
    if (argc != 5 || strcmp(argv[1], "--isolated") || strncmp(argv[2], "127.0.0.1:", 10)
        || strncmp(argv[3], "/exp/home/skk/tmp/codex/wnn-learn-", sizeof("/exp/home/skk/tmp/codex/wnn-learn-") - 1) || strlen(argv[3]) > 75
        || strpbrk(argv[3], "\\\r\n") || strstr(argv[3], "..")
        || (strcmp(argv[4], "init") && strcmp(argv[4], "cancel") && strcmp(argv[4], "commit")
            && strcmp(argv[4], "verify") && strcmp(argv[4], "readonly") && strcmp(argv[4], "session") && strcmp(argv[4], "pipe") && strcmp(argv[4], "readonly-pipe") && strcmp(argv[4], "ime-pipe") && strcmp(argv[4], "policy-ime-pipe"))) {
        fputs("Usage: wnn_learning_probe --isolated 127.0.0.1:HIGH_OFFSET PRIVATE_FIXTURE_ROOT init|cancel|readonly|commit|verify|session|pipe|readonly-pipe\n", stderr); return 64;
    }
    offset = strtol(argv[2] + 10, &end, 10);
    if (*end || offset < 10000 || offset > 65535 - 22273) return 64;
    sprintf(body, "%s/external.dic", argv[3]); sprintf(frequency, "%s/external.h", argv[3]);
    sprintf(local, "%s/internal.dic", argv[3]); sprintf(grammar, "%s/full.fzk", argv[3]);
    if (wnn_win32_startup()) return 1;
    sprintf(environment, "wnnLearn-%08lx", (unsigned long)GetCurrentProcessId());
    buf = jl_open_lang(environment, argv[2], "ja_JP", NULL, NULL, NULL, 3);
    if (!check(buf && buf->env, "open isolated server")) goto done;
    if (!check(jl_dic_list_e(buf->env, &info) == 0, "isolated environment starts empty")) goto done;
    if (!check(jl_fuzokugo_set_e(buf->env, grammar) == 0, "private grammar")) goto done;
    if (!strcmp(argv[4], "policy-ime-pipe")) {
        int code;
        rows[0].body = body; rows[0].frequency = frequency; rows[0].priority = 10;
        rows[0].body_writable = 0; rows[0].frequency_writable = 1;
        rows[1].body = local; rows[1].frequency = NULL; rows[1].priority = 10;
        rows[1].body_writable = rows[1].frequency_writable = 1;
        if (!wnn_policy_open(buf->env, &rows[0], 1, &policy[0])
            || !wnn_policy_open(buf->env, &rows[1], 1, &policy[1])) goto done;
        code = policy_ime_session_wire(buf, policy, 2, policy[0].dictionary, policy[1].dictionary);
        jl_close(buf); wnn_win32_cleanup(); return code;
    }
    writable = strcmp(argv[4], "readonly") && strcmp(argv[4], "verify") && strcmp(argv[4], "readonly-pipe");
    external = jl_dic_add_e(buf->env, body, frequency, 0, 10, WNN_DIC_RDONLY,
        writable ? WNN_DIC_RW : WNN_DIC_RDONLY, NULL, NULL, allow_create, NULL);
    if (!check(external >= 0, "open synthetic external frequency")) goto done;
    if (strcmp(argv[4], "session") && strcmp(argv[4], "pipe") && strcmp(argv[4], "readonly-pipe") && strcmp(argv[4], "ime-pipe") && !exercise(buf, external, reading, argv[4])) goto done;
    /* 内部頻度の試験では、合成辞書本体だけを書き込み可能にする。 */
    internal = jl_dic_add_e(buf->env, local, NULL, 0, 10,
        writable ? WNN_DIC_RW : WNN_DIC_RDONLY, writable ? WNN_DIC_RW : WNN_DIC_RDONLY, NULL, NULL, NULL, NULL);
    if (!check(internal >= 0, "open synthetic internal frequency")) goto done;
    if (!strcmp(argv[4], "readonly-pipe")) {
        int code = readonly_session_wire(buf);
        jl_close(buf); wnn_win32_cleanup(); return code;
    }
    if (!strcmp(argv[4], "ime-pipe")) {
        int code = isolated_ime_session_wire(buf, external, internal);
        jl_close(buf); wnn_win32_cleanup(); return code;
    }
    if (!strcmp(argv[4], "pipe")) {
        int code = learning_session_wire(buf, external, internal);
        jl_close(buf); wnn_win32_cleanup(); return code;
    }
    if (!strcmp(argv[4], "session")) {
        passed = session_exercise(buf, external, internal, reading); goto done;
    }
    if (!check(jl_dic_delete_e(buf->env, external) == 0, "detach external fixture for independent conversion")) goto done;
    if (!exercise(buf, internal, reading, argv[4])) goto done;
    passed = 1;
done:
    if (buf) jl_close(buf);
    wnn_win32_cleanup();
    if (passed) printf("LEARNING_PROBE_OK mode=%s external_and_internal=1\n", argv[4]);
    return passed ? 0 : 1;
}
