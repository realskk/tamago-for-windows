/* SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma once
#include "jllib.h"
/* 読み取り専用モードは更新・保存・INSPECT を拒否する。 */
int readonly_session_wire(struct wnn_buf *buf);
int learning_session_wire(struct wnn_buf *buf, int external, int internal);

/* 合成辞書だけの隔離試験用。現用 backend からは呼ばない。 */
int isolated_ime_session_wire(struct wnn_buf *buf, int external, int internal);

#include "dictionary_policy.h"
/* 権限付きの隔離学習。通常 backend からは呼ばない。 */
int policy_ime_session_wire(struct wnn_buf *, struct wnn_policy_dictionary *, unsigned count, int external, int internal);

/* 登録済みの権限で学習・保存。合成語の検索や INSPECT は実行しない。 */
int configured_policy_session_wire(struct wnn_buf *, struct wnn_policy_dictionary *, unsigned count);

/* 変換間の再利用では、環境と現在の設定を各変換/リセットで照合する。 */
int reusable_configured_session_wire(struct wnn_buf *, struct wnn_policy_dictionary *, unsigned count,
                                    int learning, int (*guard)(void *), void *context);
