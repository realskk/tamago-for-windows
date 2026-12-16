/* SPDX-License-Identifier: LGPL-2.1-or-later */
#pragma once
#include <windows.h>
#define WNN_LEARNING_KEY L"Software\\wnn-win-ime"
/* 欠落・読取失敗・型や値の不正はいずれも無効。変換開始時にだけ読む。 */
static __inline int wnn_learning_setting_at(const wchar_t *path) {
    HKEY key;
    DWORD value = 0, type = 0, size = sizeof(value);
    LSTATUS result;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return 0;
    result = RegQueryValueExW(key, L"LearningEnabled", NULL, &type, (BYTE *)&value, &size);
    RegCloseKey(key);
    return result == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(value) && value == 1;
}
static __inline int wnn_learning_setting(void) { return wnn_learning_setting_at(WNN_LEARNING_KEY); }
