/* SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma once
#include <stdint.h>
#include "jllib.h"
/* 接続内だけで有効。buf の変換・伸縮前には必ず invalidate する。 */
struct candidate_session;
struct candidate_session *candidate_session_new(struct wnn_buf *buf);
void candidate_session_invalidate(struct candidate_session *session);
void candidate_session_free(struct candidate_session *session);
uint32_t candidate_session_snapshot(struct candidate_session *session);
int candidate_session_selected(struct candidate_session *session, unsigned segment);
/* 候補の識別情報を照合して選択を反映する。頻度更新・保存は行わない。 */
int candidate_session_select(struct candidate_session *session, uint32_t generation,
                            const uint32_t *slots, unsigned count);
int candidate_session_count(struct candidate_session *session, unsigned segment);
int candidate_session_find(struct candidate_session *session, unsigned segment, int dictionary, int entry);
const unsigned short *candidate_session_text(struct candidate_session *session, unsigned segment,
                                             unsigned slot, int *dictionary, int *entry);
int candidate_session_ready(struct candidate_session *session, uint32_t generation,
                            const uint32_t *slots, unsigned count);
/* 成功・失敗にかかわらず、受理した確定要求は再実行しない。 */
int candidate_session_commit(struct candidate_session *session, uint32_t generation,
                             const uint32_t *slots, unsigned count);

uint32_t candidate_session_resize(struct candidate_session *session, uint32_t generation,
    const uint32_t *slots, unsigned count, unsigned target, unsigned length);

/* 候補の照合と再実行拒否を共通化し、権限付き更新処理を差し込む。 */
int candidate_session_commit_with(struct candidate_session *, uint32_t generation,
    const uint32_t *slots, unsigned count, int (*update)(struct wnn_buf *, void *), void *context);
