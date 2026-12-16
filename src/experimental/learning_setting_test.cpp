// SPDX-License-Identifier: LGPL-2.1-or-later
#include "learning_setting.h"
#include <cstdio>
#include <string>
#include <stdexcept>
static void require(bool ok) { if (!ok) throw std::runtime_error("learning setting test"); }
int main() {
    auto path = std::wstring(L"Software\\wnn-win-ime\\Tests\\Setting-") + std::to_wstring(GetCurrentProcessId());
    HKEY key = nullptr;
    try {
        require(!wnn_learning_setting_at(path.c_str()));
        DWORD disposition;
        require(RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, &disposition) == ERROR_SUCCESS);
        require(disposition == REG_CREATED_NEW_KEY && !wnn_learning_setting_at(path.c_str()));
        for (DWORD value : {0u, 1u, 2u, 0xffffffffu, 0u}) {
            require(RegSetValueExW(key, L"LearningEnabled", 0, REG_DWORD, reinterpret_cast<BYTE*>(&value), sizeof(value)) == ERROR_SUCCESS);
            require(wnn_learning_setting_at(path.c_str()) == (value == 1));
        }
        for (DWORD type : {REG_SZ, REG_BINARY, REG_QWORD}) {
            ULONGLONG value = 1;
            require(RegSetValueExW(key, L"LearningEnabled", 0, type, reinterpret_cast<BYTE*>(&value), sizeof(value)) == ERROR_SUCCESS);
            require(!wnn_learning_setting_at(path.c_str()));
        }
        DWORD value = 1;
        require(RegSetValueExW(key, L"LearningEnabled", 0, REG_DWORD, reinterpret_cast<BYTE*>(&value), 1) == ERROR_SUCCESS);
        require(!wnn_learning_setting_at(path.c_str()));
        RegCloseKey(key); key = nullptr;
        require(RegDeleteKeyW(HKEY_CURRENT_USER, path.c_str()) == ERROR_SUCCESS);
        require(!wnn_learning_setting_at(path.c_str()));
        puts("LEARNING_SETTING_DEFAULT_OFF_STRICT_TYPE_AND_TOGGLE_OK"); return 0;
    } catch (...) {
        if (key) RegCloseKey(key);
        RegDeleteKeyW(HKEY_CURRENT_USER, path.c_str());
        puts("FAIL learning setting"); return 1;
    }
}
