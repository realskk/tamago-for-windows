// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#include "learning_setting.h"
namespace wnn {
struct InputSettings {
    bool period = false;
    bool comma = false;
};
inline InputSettings read_input_settings(const wchar_t* path = WNN_LEARNING_KEY) {
    DWORD value = 0, size = sizeof(value), type = 0; HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return {};
    const auto result = RegQueryValueExW(key, L"InputPunctuation", nullptr, &type, reinterpret_cast<BYTE*>(&value), &size);
    RegCloseKey(key);
    if (result != ERROR_SUCCESS || type != REG_DWORD || size != sizeof(value) || value > 3) return {};
    return {(value & 1) != 0, (value & 2) != 0};
}
}
