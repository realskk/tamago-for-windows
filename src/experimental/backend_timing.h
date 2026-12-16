/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef WNN_BACKEND_TIMING_H
#define WNN_BACKEND_TIMING_H
#include <stddef.h>
#include <stdint.h>
#include <wchar.h>
#ifdef __cplusplus
extern "C" {
#endif
enum wnn_timing_point { WT_MAIN, WT_CONFIG, WT_CONNECTED, WT_PARAMETERS, WT_DICTIONARIES,
    WT_VERIFIED, WT_REQUEST, WT_CONVERTED, WT_CANDIDATES, WT_SERIALIZED, WT_SENT, WT_COUNT };
void wnn_timing_start(const wchar_t *settings);
void wnn_timing_reuse(void);
void wnn_timing_mark(enum wnn_timing_point point);
void wnn_timing_finish(uint32_t request_id);
/* Pure numeric formatter, also used by the isolated unit test. */
int wnn_timing_format(char *output, size_t capacity, const uint64_t *points,
                     uint64_t frequency, uint32_t pid, uint32_t request_id);
#ifdef __cplusplus
}
#endif
#endif
