/* SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma once
#include <stdint.h>
#define WNN_POLICY_COMMIT 10u
#define WNN_POLICY_SAVE 11u
#define WNN_POLICY_REPORT_VERSION 1u
#define WNN_POLICY_REPORT_WORDS 16u
/* 更新と保存の結果を分ける。失敗情報を wire の成功/失敗1ビットへ潰さない。 */
struct wnn_policy_report {
    uint32_t version, operation, update_complete, attempted, updated, skipped, failed, update_error;
    uint32_t update_unknown, save_used, save_attempted, saved, save_failed, save_error, save_unknown, consumed;
};
