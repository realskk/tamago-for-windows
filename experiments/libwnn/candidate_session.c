/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "config.h"
#include "commonhd.h"
#include "candidate_session.h"
#include "wnn_string.h"
#include <stdlib.h>
#include <string.h>
extern int jl_zenkouho(struct wnn_buf *, int, int, int);
extern int jl_set_jikouho(struct wnn_buf *, int);
extern int jl_nobi_conv(struct wnn_buf *, int, int, int, int, int);
extern int jl_yomi_len(struct wnn_buf *, int, int);
extern int jl_update_hindo(struct wnn_buf *, int, int);
extern void jl_get_zenkouho_kanji(struct wnn_buf *, int, w_char *);
struct candidate_key {
    int dictionary, entry, hinsi, jirilen, kangovect;
    short yomilen, kanjilen;
    w_char reading[257], text[1025];
};
struct candidate_segment { unsigned selected; unsigned count; struct candidate_key *keys; };
struct candidate_session {
    struct wnn_buf *buf;
    uint32_t generation;
    unsigned count;
    int active;
    struct candidate_segment segments[64];
};
static int key(struct wnn_buf *buf, int slot, struct candidate_key *result) {
    WNN_BUN *bun = slot >= 0 ? buf->zenkouho[slot] : buf->bun[buf->zenkouho_bun];
    if (bun->yomilen <= 0 || bun->yomilen > 256 || bun->kanjilen <= 0 || bun->kanjilen > 1024) return 0;
    memset(result, 0, sizeof(*result));
    result->dictionary = bun->dic_no; result->entry = bun->entry;
    result->hinsi = bun->hinsi; result->jirilen = bun->jirilen; result->kangovect = bun->kangovect;
    result->yomilen = bun->yomilen; result->kanjilen = bun->kanjilen;
    jl_get_yomi(buf, buf->zenkouho_bun, buf->zenkouho_bun + 1, result->reading);
    if (slot >= 0) jl_get_zenkouho_kanji(buf, slot, result->text);
    else jl_get_kanji(buf, buf->zenkouho_bun, buf->zenkouho_bun + 1, result->text);
    return 1;
}
static int equal(const struct candidate_key *a, const struct candidate_key *b) {
    return a->dictionary == b->dictionary && a->entry == b->entry && a->hinsi == b->hinsi
        && a->jirilen == b->jirilen && a->kangovect == b->kangovect
        && a->yomilen == b->yomilen && a->kanjilen == b->kanjilen
        && !wnn_Strcmp(a->reading, b->reading) && !wnn_Strcmp(a->text, b->text);
}
struct candidate_session *candidate_session_new(struct wnn_buf *buf) {
    struct candidate_session *session = calloc(1, sizeof(*session));
    if (session) session->buf = buf;
    return session;
}
void candidate_session_invalidate(struct candidate_session *session) {
    unsigned i;
    if (!session) return;
    session->active = 0;
    for (i = 0; i < 64; ++i) {
        free(session->segments[i].keys);
        session->segments[i].keys = NULL; session->segments[i].count = 0;
    }
    session->count = 0;
}
void candidate_session_free(struct candidate_session *session) {
    candidate_session_invalidate(session); free(session);
}
uint32_t candidate_session_snapshot(struct candidate_session *session) {
    unsigned i, j, total = 0;
    struct wnn_buf *buf = session->buf;
    candidate_session_invalidate(session);
    /* 世代を再利用しない。上限到達時は接続ごと作り直す。 */
    if (session->generation == UINT32_MAX || buf->bun_suu < 1 || buf->bun_suu > 64) return 0;
    ++session->generation;
    session->count = buf->bun_suu;
    for (i = 0; i < session->count; ++i) {
        struct candidate_segment *segment = &session->segments[i];
        struct candidate_key current;
        if (jl_zenkouho(buf, i, WNN_USE_ZENGO, WNN_NO_UNIQ) < 0
            || buf->zenkouho_suu < 1 || (unsigned)buf->zenkouho_suu > 4096 - total) goto failed;
        segment->count = buf->zenkouho_suu; total += segment->count;
        segment->keys = calloc(segment->count, sizeof(*segment->keys));
        if (!segment->keys) goto failed;
        if (!key(buf, -1, &current)) goto failed;
        segment->selected = UINT32_MAX;
        for (j = 0; j < segment->count; ++j) {
            if (!key(buf, j, &segment->keys[j])) goto failed;
            if (segment->selected == UINT32_MAX && equal(&current, &segment->keys[j])) segment->selected = j;
        }
        if (segment->selected == UINT32_MAX) goto failed;
    }
    session->active = 1;
    return session->generation;
failed:
    candidate_session_invalidate(session); return 0;
}
int candidate_session_count(struct candidate_session *session, unsigned segment) {
    return session->active && segment < session->count ? (int)session->segments[segment].count : 0;
}
int candidate_session_selected(struct candidate_session *session, unsigned segment) {
    return session->active && segment < session->count ? (int)session->segments[segment].selected : -1;
}
int candidate_session_find(struct candidate_session *session, unsigned segment, int dictionary, int entry) {
    unsigned j;
    if (!session->active || segment >= session->count) return -1;
    for (j = 0; j < session->segments[segment].count; ++j) {
        struct candidate_key *item = &session->segments[segment].keys[j];
        if (item->dictionary == dictionary && item->entry == entry) return (int)j;
    }
    return -1;
}
const unsigned short *candidate_session_text(struct candidate_session *session, unsigned segment,
                                             unsigned slot, int *dictionary, int *entry) {
    struct candidate_key *item;
    if (!session->active || segment >= session->count || slot >= session->segments[segment].count) return NULL;
    item = &session->segments[segment].keys[slot];
    *dictionary = item->dictionary; *entry = item->entry;
    return item->text;
}
int candidate_session_ready(struct candidate_session *session, uint32_t generation,
                            const uint32_t *slots, unsigned count) {
    unsigned i;
    if (!session->active || !slots || generation != session->generation || count != session->count) return 0;
    for (i = 0; i < count; ++i) if (slots[i] >= session->segments[i].count) return 0;
    return 1;
}
static int restore_selection(struct candidate_session *session, const uint32_t *slots, unsigned count) {
    unsigned i;
    int j, found;
    struct candidate_key actual;
    struct wnn_buf *buf = session->buf;
    if ((unsigned)buf->bun_suu != count) return 0;
    for (i = 0; i < count; ++i) {
        if (jl_zenkouho(buf, i, WNN_USE_ZENGO, WNN_NO_UNIQ) < 0) return 0;
        found = -1;
        for (j = 0; j < buf->zenkouho_suu; ++j) {
            if (!key(buf, j, &actual)) return 0;
            if (equal(&actual, &session->segments[i].keys[slots[i]])) {
                if (found >= 0) return 0; /* 識別情報まで同じ候補は曖昧として拒否する。 */
                found = j;
            }
        }
        if (found < 0 || jl_set_jikouho(buf, found) != found) return 0;
    }
    return 1;
}
int candidate_session_select(struct candidate_session *session, uint32_t generation,
                             const uint32_t *slots, unsigned count) {
    return candidate_session_ready(session, generation, slots, count) && restore_selection(session, slots, count);
}
static int update_all(struct wnn_buf *buf, void *context) {
    (void)context; wnn_errorno = 0;
    return jl_update_hindo(buf, 0, -1) == 0 && wnn_errorno == 0;
}
int candidate_session_commit_with(struct candidate_session *session, uint32_t generation,
    const uint32_t *slots, unsigned count, int (*update)(struct wnn_buf *, void *), void *context) {
    if (!update || !candidate_session_ready(session, generation, slots, count)) return 0;
    /* 通信や候補復元に進む前に、受理した確定を使用済みにする。 */
    session->active = 0;
    if (!restore_selection(session, slots, count)) return 0;
    return update(session->buf, context);
}
int candidate_session_commit(struct candidate_session *session, uint32_t generation,
                             const uint32_t *slots, unsigned count) {
    return candidate_session_commit_with(session, generation, slots, count, update_all, NULL);
}

uint32_t candidate_session_resize(struct candidate_session *session, uint32_t generation,
    const uint32_t *slots, unsigned count, unsigned target, unsigned length) {
    struct candidate_key *prefix;
    unsigned i;
    uint32_t next = 0;
    struct wnn_buf *buf = session->buf;
    if (!length || length > 256 || target >= count || !candidate_session_ready(session, generation, slots, count)) return 0;
    prefix = calloc(target ? target : 1, sizeof(*prefix));
    if (!prefix) return 0;
    for (i = 0; i < target; ++i) prefix[i] = session->segments[i].keys[slots[i]];
    if (!candidate_session_select(session, generation, slots, count)) goto done;
    candidate_session_invalidate(session);
    if (jl_nobi_conv(buf, target, length, -1, WNN_NO_USE, WNN_SHO) <= 0
        || jl_yomi_len(buf, target, target + 1) != (int)length) goto done;
    next = candidate_session_snapshot(session);
    if (!next || target >= session->count) { next = 0; goto done; }
    for (i = 0; i < target; ++i)
        if (!equal(&prefix[i], &session->segments[i].keys[session->segments[i].selected])) { next = 0; break; }
done:
    if (!next) candidate_session_invalidate(session);
    free(prefix); return next;
}
