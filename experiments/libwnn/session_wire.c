/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "config.h"
#include "commonhd.h"
#include "session_wire.h"
#include "backend_timing.h"
#include "candidate_session.h"
#include "encoding.h"
#include "learning_report.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#define MAGIC 0x574e5331u
#define VERSION 1u
#define REQUEST_LIMIT 16384u
#define RESPONSE_LIMIT (4u * 1024u * 1024u)
#define CONVERT 1u
#define RESIZE 2u
#define COMMIT 3u
#define CANCEL 4u
#define QUIT 5u
#define INSPECT 6u
#define SAVE 7u
#define READONLY_CONVERT 8u
#define READONLY_RESIZE 9u
#define RESET_SESSION 12u
#define REJECTED 1u
#define WIRE_FAILED 2u
extern int jl_kill(struct wnn_buf *, int, int);
extern int jl_dic_save_e(struct wnn_env *, int);
extern int jl_ren_conv(struct wnn_buf *, w_char *, int, int, int);
extern int jl_nobi_conv(struct wnn_buf *, int, int, int, int, int);
extern int jl_yomi_len(struct wnn_buf *, int, int);
extern struct wnn_jdata *jl_word_info_e(struct wnn_env *, int, int);
extern int jl_word_search_e(struct wnn_env *, int, w_char *, struct wnn_jdata **);
struct output { unsigned char *data; unsigned length; int failed; };
static void append(struct output *out, const void *data, unsigned size) {
    unsigned char *next;
    if (out->failed) return;
    if (size > RESPONSE_LIMIT - out->length) { out->failed = 1; return; }
    next = realloc(out->data, out->length + size);
    if (!next) { out->failed = 1; return; }
    out->data = next; memcpy(next + out->length, data, size); out->length += size;
}
static void number(struct output *out, uint32_t value) { append(out, &value, 4); }
/* CRT の先読みを避け、途中まで届いたフレームにも期限を適用する。 */
static int read_exact(void *data, DWORD size, int idle) {
    unsigned char *next = data;
    ULONGLONG deadline = GetTickCount64() + 10000;
    DWORD available, received, total = 0;
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    /* 準備済み環境の待機中はpollせず、最初の1byteを同期受信する。 */
    if (idle && size) {
        if (!ReadFile(input, next, 1, &received, NULL) || !received)
            return GetLastError() == ERROR_BROKEN_PIPE ? 0 : -1;
        total = 1; deadline = GetTickCount64() + 10000;
    }
    while (total < size) {
        if (!PeekNamedPipe(input, NULL, 0, NULL, &available, NULL))
            return GetLastError() == ERROR_BROKEN_PIPE && !total ? 0 : -1;
        if ((!idle || total) && GetTickCount64() >= deadline) return -1;
        if (!available) { Sleep(1); continue; }
        if (available > size - total) available = size - total;
        if (idle && !total) deadline = GetTickCount64() + 10000;
        if (!ReadFile(input, next + total, available, &received, NULL) || !received) return -1;
        total += received;
    }
    return 1;
}
static int write_exact(const void *data, DWORD size) {
    const unsigned char *next = data;
    DWORD sent, total = 0;
    while (total < size) {
        if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), next + total, size - total, &sent, NULL) || !sent) return 0;
        total += sent;
    }
    return 1;
}
static int text(struct output *out, const w_char *value) {
    char euc[4096]; wchar_t wide[1025];
    unsigned i, size = 0, v, mask;
    int length;
    for (i = 0; value[i]; ++i) {
        if (i >= 1024 || size > sizeof(euc) - 3) return 0;
        v = value[i]; mask = v & 0x8080;
        if (v < 0x80) euc[size++] = (char)v;
        else if (mask == 0x8080) { euc[size++] = (char)(v >> 8); euc[size++] = (char)v; }
        else if (mask == 0x0080) { euc[size++] = (char)0x8e; euc[size++] = (char)v; }
        else if (mask == 0x8000) {
            euc[size++] = (char)0x8f; euc[size++] = (char)((v >> 8) | 0x80); euc[size++] = (char)(v | 0x80);
        } else return 0;
    }
    length = MultiByteToWideChar(20932, 0, euc, size, wide, 1024);
    if (length <= 0) return 0;
    number(out, length); append(out, wide, length * 2);
    return !out->failed;
}
static int snapshot(struct wnn_buf *buf, struct candidate_session *session, struct output *out, int readonly) {
    unsigned i, j, count;
    int dictionary, entry;
    const w_char *value;
    number(out, buf->bun_suu);
    for (i = 0; i < (unsigned)buf->bun_suu; ++i) {
        number(out, jl_yomi_len(buf, i, i + 1));
        count = candidate_session_count(session, i); number(out, count);
        if (readonly) number(out, candidate_session_selected(session, i));
        for (j = 0; j < count; ++j) {
            value = candidate_session_text(session, i, j, &dictionary, &entry);
            if (!value) return 0;
            /* 辞書番号は接続内の照合用。要求では世代・候補番号だけを受け取る。 */
            number(out, dictionary); number(out, entry);
            if (!text(out, value)) return 0;
        }
    }
    return !out->failed;
}
static void policy_report(struct output *out, const struct wnn_policy_batch *batch, unsigned operation) {
    number(out, WNN_POLICY_REPORT_VERSION); number(out, operation);
    number(out, batch->update_complete); number(out, batch->attempted); number(out, batch->updated);
    number(out, batch->skipped); number(out, batch->failed); number(out, batch->update_error);
    number(out, batch->update_uncertain); number(out, batch->save_used); number(out, batch->save_attempted);
    number(out, batch->saved); number(out, batch->save_failed); number(out, batch->save_error);
    number(out, batch->save_uncertain); number(out, batch->consumed);
}
static int session_wire(struct wnn_buf *buf, int external, int internal, int readonly, int modern,
                        struct wnn_policy_dictionary *policy, unsigned policy_count, int (*guard)(void *), void *guard_context) {
    struct candidate_session *session = candidate_session_new(buf);
    struct output out = {0};
    struct wnn_policy_batch batch = {0};
    uint32_t header[7], response[7], input[REQUEST_LIMIT / 4], last_id = 0, generation = 0, status;
    uint32_t entries[2], dictionaries[2], i, j, size;
    int rc, phase = 0, committed = 0, save_used = 0, result = 65, reused = 0;
    w_char reading[257], fixture[] = {0xa4a2, 0xa4a4, 0};
    struct wnn_jdata *words, *word;
    if (!session) return 1;
    batch.dictionaries = policy; batch.count = policy_count;
    dictionaries[0] = external; dictionaries[1] = internal;
    for (i = 0; !readonly && external >= 0 && internal >= 0 && i < 2; ++i) {
        if (jl_word_search_e(buf->env, dictionaries[i], fixture, &words) != 2) goto done;
        entries[i] = words[0].serial < words[1].serial ? words[0].serial : words[1].serial;
        if ((unsigned)(words[0].serial > words[1].serial ? words[0].serial : words[1].serial) != entries[i] + 1) goto done;
    }
    for (;;) {
        rc = read_exact(header, sizeof(header), 1);
        if (!rc) { result = 0; break; } /* 未確定なら取消。受理済み更新は戻さず、追加更新・保存はしない。 */
        if (rc < 0 || header[0] != MAGIC || header[1] != VERSION || header[2] > REQUEST_LIMIT
            || header[2] % 4 || !header[3] || header[6]) break;
        if (header[2] && read_exact(input, header[2], 0) != 1) break;
        size = header[2] / 4; status = REJECTED;
        out.length = 0; out.failed = 0;
        if (header[3] <= last_id) goto respond;
        last_id = header[3];
        if (header[4] == QUIT && !size) status = 0;
        else if (modern && header[4] == RESET_SESSION && !size && header[5] == generation
                 && (!guard || guard(guard_context))
                 && (!committed || save_used)
                 && (!batch.consumed || (batch.update_complete && save_used && batch.saved == batch.save_attempted && !batch.uncertain && !batch.save_uncertain
                     && !batch.failed && !batch.update_error && !batch.save_error && !batch.save_failed))) {
            candidate_session_invalidate(session);
            if (jl_kill(buf, 0, -1) != 0) goto respond;
            phase = committed = save_used = 0;
            memset(&batch, 0, sizeof(batch)); batch.dictionaries = policy; batch.count = policy_count;
            reused = 1; status = 0;
        }
        else if (!readonly && external >= 0 && internal >= 0 && header[4] == INSPECT && !size) {
            status = 0;
            for (i = 0; i < 2; ++i) for (j = 0; j < 2; ++j) {
                word = jl_word_info_e(buf->env, dictionaries[i], entries[i] + j);
                if (!word) { status = WIRE_FAILED; break; }
                number(&out, dictionaries[i]); number(&out, entries[i] + j);
                number(&out, word->hindo); number(&out, word->ima);
            }
        } else if (header[4] == (modern ? READONLY_CONVERT : CONVERT) && !phase && !header[5] && size >= 2
                   && input[0] > 0 && input[0] <= 256 && header[2] == 4 + ((input[0] * 2 + 3) & ~3u)) {
            if (!wnn_encode_reading((wchar_t *)(input + 1), input[0], reading, 257)) goto respond;
            if (reused) { wnn_timing_reuse(); reused = 0; }
            if (guard && !guard(guard_context)) goto respond;
            phase = 1;
            wnn_timing_mark(WT_REQUEST);
            if (jl_ren_conv(buf, reading, 0, -1, WNN_NO_USE) <= 0) { status = WIRE_FAILED; phase = 2; }
            else {
                wnn_timing_mark(WT_CONVERTED);
                generation = candidate_session_snapshot(session);
                wnn_timing_mark(WT_CANDIDATES);
                if (!generation || !snapshot(buf, session, &out, modern)) {
                    status = WIRE_FAILED; phase = 2;
                } else status = 0;
                wnn_timing_mark(WT_SERIALIZED);
            }
        } else if (header[4] == (modern ? READONLY_RESIZE : RESIZE) && phase == 1 && header[5] == generation
                   && (modern ? size >= 4 && input[2] == size - 3 : size == 2)
                   && input[0] < (unsigned)buf->bun_suu && input[1] && input[1] <= 256) {
            if (modern && !candidate_session_ready(session, generation, input + 3, input[2])) goto respond;
            if (modern) {
                generation = candidate_session_resize(session, generation, input + 3, input[2], input[0], input[1]);
                if (!generation || !snapshot(buf, session, &out, 1)) { status = WIRE_FAILED; phase = 2; }
                else status = 0;
                goto respond;
            }
            candidate_session_invalidate(session);
            if (jl_nobi_conv(buf, input[0], input[1], -1, WNN_NO_USE, WNN_SHO) <= 0
                || jl_yomi_len(buf, input[0], input[0] + 1) != (int)input[1]
                || !(generation = candidate_session_snapshot(session)) || !snapshot(buf, session, &out, modern)) {
                status = WIRE_FAILED; phase = 2;
            } else status = 0;
        } else if (policy && header[4] == WNN_POLICY_COMMIT && phase == 1 && size >= 2 && input[0] == size - 1
                   && candidate_session_ready(session, header[5], input + 1, input[0])) {
            phase = 2;
            candidate_session_commit_with(session, header[5], input + 1, input[0], wnn_policy_update, &batch);
            /* 復元失敗では batch 未使用。更新結果を装って報告しない。 */
            if (batch.consumed) { policy_report(&out, &batch, WNN_POLICY_COMMIT); status = 0; }
            else status = WIRE_FAILED;
        } else if (policy && header[4] == WNN_POLICY_SAVE && phase == 2 && batch.consumed
                   && !batch.uncertain && !save_used && !size && header[5] == generation) {
            save_used = 1;
            wnn_policy_save(buf->env, &batch);
            policy_report(&out, &batch, WNN_POLICY_SAVE); status = 0;
        } else if (!policy && !readonly && header[4] == COMMIT && phase == 1 && size >= 2 && input[0] == size - 1
                   && candidate_session_ready(session, header[5], input + 1, input[0])) {
            phase = 2;
            status = candidate_session_commit(session, header[5], input + 1, input[0]) ? 0 : WIRE_FAILED;
            committed = !status;
        } else if (!policy && !readonly && header[4] == SAVE && phase == 2 && committed && !save_used && !size && header[5] == generation) {
            save_used = 1;
            /* 保存の結果が不明な場合も同じ要求は再試行しない。 */
            wnn_errorno = 0;
            status = jl_dic_save_e(buf->env, external) == 0 && !wnn_errorno
                && jl_dic_save_e(buf->env, internal) == 0 && !wnn_errorno ? 0 : WIRE_FAILED;
        } else if (header[4] == CANCEL && phase == 1 && header[5] == generation && !size) {
            candidate_session_invalidate(session); phase = 2; status = 0;
        }
respond:
        if (out.failed) { result = 1; break; }
        response[0] = MAGIC; response[1] = VERSION; response[2] = status ? 0 : out.length;
        response[3] = header[3]; response[4] = header[4]; response[5] = generation; response[6] = status;
        if (!write_exact(response, sizeof(response)) || (response[2] && !write_exact(out.data, response[2]))) break;
        if (header[4] == READONLY_CONVERT && !status) wnn_timing_finish(header[3]);
        if (header[4] == QUIT && !status) { result = 0; break; }
    }
done:
    candidate_session_free(session); free(out.data);
    return result;
}

int learning_session_wire(struct wnn_buf *buf, int external, int internal) {
    return session_wire(buf, external, internal, 0, 0, NULL, 0, NULL, NULL);
}
int readonly_session_wire(struct wnn_buf *buf) {
    return session_wire(buf, -1, -1, 1, 1, NULL, 0, NULL, NULL);
}

int isolated_ime_session_wire(struct wnn_buf *buf, int external, int internal) {
    return session_wire(buf, external, internal, 0, 1, NULL, 0, NULL, NULL);
}

int policy_ime_session_wire(struct wnn_buf *buf, struct wnn_policy_dictionary *policy,
                             unsigned count, int external, int internal) {
    if (!policy || !count || count > WNN_POLICY_LIMIT) return 64;
    return session_wire(buf, external, internal, 0, 1, policy, count, NULL, NULL);
}

int configured_policy_session_wire(struct wnn_buf *buf, struct wnn_policy_dictionary *policy, unsigned count) {
    if (!policy || !count || count > WNN_POLICY_LIMIT) return 64;
    return session_wire(buf, -1, -1, 0, 1, policy, count, NULL, NULL);
}

int reusable_configured_session_wire(struct wnn_buf *buf, struct wnn_policy_dictionary *policy,
    unsigned count, int learning, int (*guard)(void *), void *context) {
    if (!policy || !count || count > WNN_POLICY_LIMIT || !guard) return 64;
    return session_wire(buf, -1, -1, !learning, 1, learning ? policy : NULL, learning ? count : 0, guard, context);
}
