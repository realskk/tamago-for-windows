/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "config.h"
#include "jslib.h"
#include "jllib.h"
#include "commonhd.h"
#include "dictionary_policy.h"
#include <stdlib.h>
#include <string.h>
extern int jl_dic_add_e(struct wnn_env *, char *, char *, int, int, int, int, char *, char *, int (*)(), int (*)());
extern int js_dic_info(struct wnn_env *, int, WNN_DIC_INFO *);
extern int js_dic_list(struct wnn_env *, struct wnn_ret_buf *);
extern int js_file_write(struct wnn_env *, int, char *);
extern int js_hindo_set(struct wnn_env *, int, int, int, int);
/* 故障注入は隔離試験 EXE のビルド時だけ有効。通常部品に実行時スイッチを持たせない。 */
#ifdef WNN_POLICY_TEST
extern int wnn_policy_test_hindo_set(struct wnn_env *, int, int, int, int);
extern int wnn_policy_test_file_write(struct wnn_env *, int, char *);
#define policy_hindo_set wnn_policy_test_hindo_set
#define policy_file_write wnn_policy_test_file_write
#else
#define policy_hindo_set js_hindo_set
#define policy_file_write js_file_write
#endif
static int refuse_create(char *message) { (void)message; return 0; }
int wnn_policy_flags(const struct wnn_dictionary_policy *row, int enabled, int *body, int *frequency) {
    if (!row || !body || !frequency || !row->body || !row->body[0]
        || (row->frequency && !row->frequency[0]) || (enabled != 0 && enabled != 1)
        || (row->body_writable != 0 && row->body_writable != 1)
        || (row->frequency_writable != 0 && row->frequency_writable != 1)
        || (!row->frequency && row->frequency_writable && !row->body_writable)) return 0;
    *body = enabled && row->body_writable ? WNN_DIC_RW : WNN_DIC_RDONLY;
    *frequency = enabled && row->frequency_writable ? WNN_DIC_RW : WNN_DIC_RDONLY;
    return 1;
}
static int matches(const struct wnn_policy_dictionary *item, const WNN_DIC_INFO *info) {
    return info->dic_no == item->dictionary && info->body == item->body && info->hindo == item->frequency
        && info->rw == item->body_rw && info->hindo_rw == item->frequency_rw
        && info->nice == item->source.priority && info->enablef && !info->rev
        && !strcmp(info->fname, item->source.body)
        && (item->source.frequency ? !strcmp(info->hfname, item->source.frequency) : info->hindo == -1);
}
static int verified_all(struct wnn_env *env, const struct wnn_policy_batch *batch) {
    struct wnn_ret_buf listing = {0};
    WNN_DIC_INFO *info;
    unsigned i, k;
    int count, j, result = 0;
    wnn_errorno = 0;
    /* 同じ項目を照合しつつ、辞書ごとの往復を一覧取得1回にまとめる。 */
    count = js_dic_list(env, &listing);
    if (count != (int)batch->count || wnn_errorno || !listing.buf) goto done;
    info = (WNN_DIC_INFO *)listing.buf;
    for (i = 0; i < batch->count; ++i) {
        for (k = 0; k < i; ++k)
            if (batch->dictionaries[k].dictionary == batch->dictionaries[i].dictionary) goto done;
        for (j = 0; j < count; ++j)
            if (info[j].dic_no == batch->dictionaries[i].dictionary) break;
        if (j == count || !matches(&batch->dictionaries[i], &info[j])) goto done;
    }
    result = 1;
done:
    if (!result && !wnn_errorno) wnn_errorno = WNN_BAD_ENV;
    free(listing.buf); return result;
}
int wnn_policy_open(struct wnn_env *env, const struct wnn_dictionary_policy *row, int enabled, struct wnn_policy_dictionary *item) {
    WNN_DIC_INFO info;
    int body, frequency, dictionary;
    if (!env || !item || !wnn_policy_flags(row, enabled, &body, &frequency)) return 0;
    wnn_errorno = 0;
    dictionary = jl_dic_add_e(env, row->body, row->frequency, 0, row->priority, body, frequency,
                             NULL, NULL, refuse_create, NULL);
    if (dictionary < 0 || wnn_errorno || js_dic_info(env, dictionary, &info) < 0 || wnn_errorno) return 0;
    item->source = *row; item->dictionary = dictionary;
    item->body = info.body; item->frequency = info.hindo;
    item->body_rw = body; item->frequency_rw = frequency;
    /* 取得した情報をその場で照合し、同じ辞書への再問い合わせを省く。 */
    return matches(item, &info);
}
struct update { int dictionary, entry, ima, frequency; };
#define UPDATE_LIMIT 65536u
static int permitted(const struct wnn_policy_batch *batch, int dictionary) {
    unsigned i;
    if (dictionary == -1) return 0; /* 擬似品詞の共有状態はこの保存方針に含めない。 */
    for (i = 0; i < batch->count; ++i)
        if (batch->dictionaries[i].dictionary == dictionary)
            return batch->dictionaries[i].frequency_rw == WNN_DIC_RW ? 1 : 0;
    return -1;
}
static int add_update(struct wnn_policy_batch *batch, struct update *operations, unsigned *count,
                      WNN_BUN *word, int ima, int frequency) {
    int allowed = permitted(batch, word->dic_no);
    if (allowed < 0 || *count == UPDATE_LIMIT) return 0;
    if (!allowed) { ++batch->skipped; return 1; }
    operations[*count].dictionary = word->dic_no; operations[*count].entry = word->entry;
    operations[*count].ima = ima; operations[*count].frequency = frequency;
    ++*count; return 1;
}
int wnn_policy_update(struct wnn_buf *buf, void *opaque) {
    struct wnn_policy_batch *batch = opaque;
    struct update *operations = NULL;
    WNN_BUN **seen = NULL, *word;
    unsigned i, j, count = 0, seen_count = 0;
    int k, result = 0;
    if (!batch || batch->consumed || !batch->dictionaries || !batch->count || batch->count > WNN_POLICY_LIMIT
        || !buf || !buf->env || buf->bun_suu < 1 || buf->bun_suu > 64) return 0;
    batch->consumed = 1;
    if (!verified_all(buf->env, batch)) { batch->update_error = batch->error = wnn_errorno; goto done; }
    operations = calloc(UPDATE_LIMIT, sizeof(*operations));
    seen = calloc(UPDATE_LIMIT, sizeof(*seen));
    if (!operations || !seen) goto done;
    /* jl_update_hindo と同じ IMA 解除→選択語加算の順序。全対象を検査してから送信する。 */
    for (k = 0; k < buf->bun_suu; ++k) {
        if (buf->bun[k]->hindo_updated) continue;
        for (word = buf->down_bnst[k]; word; word = word->down) {
            if (word->bug) break;
            for (j = 0; j < seen_count && seen[j] != word; ++j) {}
            if (j != seen_count) break;
            if (seen_count == UPDATE_LIMIT) goto done;
            seen[seen_count++] = word;
            if (!add_update(batch, operations, &count, word, WNN_IMA_OFF, WNN_HINDO_NOP)) goto done;
        }
    }
    for (k = 0; k < buf->bun_suu; ++k)
        if (!buf->bun[k]->hindo_updated
            && !add_update(batch, operations, &count, buf->bun[k], WNN_IMA_ON, WNN_HINDO_INC)) goto done;
    /* 失敗後も、この変換バッファを別 batch で二重更新しない。 */
    for (k = 0; k < buf->bun_suu; ++k) buf->bun[k]->hindo_updated = 1;
    for (j = 0; j < seen_count; ++j) seen[j]->bug = 1;
    for (i = 0; i < count; ++i) {
        ++batch->attempted; wnn_errorno = 0;
        if (policy_hindo_set(buf->env, operations[i].dictionary, operations[i].entry,
                         operations[i].ima, operations[i].frequency) < 0 || wnn_errorno) {
            ++batch->failed; batch->update_error = batch->error = wnn_errorno;
            batch->update_uncertain = batch->uncertain = wnn_errorno == WNN_JSERVER_DEAD;
            goto done; /* 部分更新の可能性を保持し、再更新しない。 */
        }
        ++batch->updated;
    }
    /* down リストの解放は所有元の次の変換または破棄に任せる。 */
    batch->update_complete = result = 1;
done:
    free(operations); free(seen); return result;
}
int wnn_policy_save(struct wnn_env *env, struct wnn_policy_batch *batch) {
    int ids[WNN_POLICY_LIMIT], count = 0, fid, result = 1;
    unsigned i;
    int j;
    if (!batch || !batch->consumed || batch->save_used || !batch->dictionaries
        || !batch->count || batch->count > WNN_POLICY_LIMIT || batch->uncertain || !env) return 0;
    batch->save_used = 1;
    /* 未送信の検査失敗から他クライアントの変更を保存しない。全件除外の正常終了は何もしない。 */
    if (!batch->attempted) return batch->update_complete;
    /* 全登録を再照合し、本文と外部頻度を取り違えない。 */
    if (!verified_all(env, batch)) { batch->save_error = batch->error = wnn_errorno; return 0; }
    for (i = 0; i < batch->count; ++i) {
        const struct wnn_policy_dictionary *item = &batch->dictionaries[i];
        if (item->frequency_rw != WNN_DIC_RW) continue;
        fid = item->frequency >= 0 ? item->frequency : item->body;
        for (j = 0; j < count && ids[j] != fid; ++j) {}
        if (j == count) ids[count++] = fid;
    }
    for (j = 0; j < count; ++j) {
        ++batch->save_attempted; wnn_errorno = 0;
        if (policy_file_write(env, ids[j], "") < 0 || wnn_errorno) {
            ++batch->save_failed; result = 0; batch->save_error = batch->error = wnn_errorno;
            if (wnn_errorno == WNN_JSERVER_DEAD) { batch->save_uncertain = batch->uncertain = 1; break; }
        } else ++batch->saved;
    }
    return result;
}
