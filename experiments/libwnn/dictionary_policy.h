/* SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma once
#include "jllib.h"
#define WNN_POLICY_LIMIT 64
struct wnn_dictionary_policy {
    char *body, *frequency;
    int priority, body_writable, frequency_writable;
};
struct wnn_policy_dictionary {
    struct wnn_dictionary_policy source;
    int dictionary, body, frequency, body_rw, frequency_rw;
};
struct wnn_policy_batch {
    struct wnn_policy_dictionary *dictionaries;
    unsigned count;
    unsigned attempted, updated, skipped, failed;
    unsigned save_attempted, saved, save_failed;
    int update_error, save_error, update_uncertain, save_uncertain, update_complete;
    int error, uncertain, consumed, save_used;
};
int wnn_policy_flags(const struct wnn_dictionary_policy *, int enabled, int *body, int *frequency);
int wnn_policy_open(struct wnn_env *, const struct wnn_dictionary_policy *, int enabled, struct wnn_policy_dictionary *);
/* candidate_session の候補照合・使用済み化の後にだけ呼ぶ。1 batch は1確定だけ。 */
int wnn_policy_update(struct wnn_buf *, void *batch);
/* 部分更新後にも実行可能。成否不明を含め同じ batch は再保存しない。 */
int wnn_policy_save(struct wnn_env *, struct wnn_policy_batch *);
