/* SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma once
#include <wchar.h>
#ifdef __cplusplus
extern "C" {
#endif
#define WNN_REG_TEXT_LIMIT 128
#define WNN_REG_POS_LIMIT 512
#define WNN_REG_POS_ROOT ((unsigned)-1)
struct wnn_registration_pos {unsigned parent;const wchar_t *name;};
struct wnn_registration;
struct wnn_registration_target {const char *id,*server,*body,*user;};
int wnn_registration_target_info(const struct wnn_registration *,unsigned,struct wnn_registration_target *);
enum wnn_registration_status { WNN_REG_REJECTED=0, WNN_REG_SAVED=1, WNN_REG_EXISTS=2, WNN_REG_SAVE_FAILED=3, WNN_REG_UNKNOWN=4, WNN_REG_SYNC_PENDING=5, WNN_REG_SYNC_UNAVAILABLE=6 };
struct wnn_registration_result {unsigned status;int error,entry;unsigned body_saved,frequency_saved;};
struct wnn_registration *wnn_registration_open(char *error,unsigned capacity);
void wnn_registration_close(struct wnn_registration *);
unsigned wnn_registration_dictionary_count(const struct wnn_registration *);
const char *wnn_registration_dictionary(const struct wnn_registration *,unsigned);
int wnn_registration_prepare(struct wnn_registration *,unsigned);
unsigned wnn_registration_pos_count(const struct wnn_registration *,unsigned);
struct wnn_registration_pos wnn_registration_pos(const struct wnn_registration *,unsigned,unsigned);
struct wnn_registration_result wnn_registration_add(struct wnn_registration *,unsigned,unsigned,const wchar_t *,const wchar_t *);
#ifdef WNN_REGISTRATION_TEST
struct wnn_registration *wnn_registration_test_open(const char *,const char *);
#endif
#ifdef __cplusplus
}
#endif
