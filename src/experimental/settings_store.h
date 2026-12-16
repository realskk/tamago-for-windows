// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#include <string>
#include <stdexcept>
#include <vector>
#include <sstream>
#include "input_settings.h"
#include "runtime_access.h"
#include "shortcut_settings.h"
#include "registration_shortcut.h"
#include "registration_settings.h"
extern "C" {
#include "runtime_catalog.h"
}
namespace wnn::settings {
inline void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
inline std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0);
    check(n > 0, "Invalid UTF-8"); std::wstring out(n, 0);
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), out.data(), n); return out;
}
inline std::string utf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    check(n > 0, "Invalid Unicode"); std::string out(n, 0);
    WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr); return out;
}
inline std::string read(const std::wstring& path, DWORD limit) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(file != INVALID_HANDLE_VALUE, "Cannot open file");
    LARGE_INTEGER size{}; bool ok = GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= limit;
    std::string text(ok ? static_cast<size_t>(size.QuadPart) : 0, 0); DWORD got = 0;
    if (ok) ok = ReadFile(file, text.data(), static_cast<DWORD>(text.size()), &got, nullptr) && got == text.size();
    CloseHandle(file); check(ok, "File is empty, oversized or unreadable"); return text;
}
struct Validated {
    std::string server, root, user, catalog, first_frequency;
    unsigned count;
};
inline Validated validate(const std::string& conf, const std::string& tsv) {
    wnn_runtime_catalog c{}; char error[512]{};
    check(wnn_config_parse(&c, conf.data(), conf.size(), error, sizeof(error)) != 0, error);
    check(wnn_catalog_parse(&c, tsv.data(), tsv.size(), error, sizeof(error)) != 0, error);
    return {c.server, c.root, c.user, c.catalog, c.count && c.rows[0].frequency ? c.rows[0].frequency : "", c.count};
}
// 変更しない行・コメント・付属語・変換パラメータを保持する。
inline std::string edit(const std::string& original, const std::string& server, const std::string& root,
                        const std::string& user, const std::string& catalog) {
    check((server + root + user + catalog).find_first_of("\r\n\0", 0, 3) == std::string::npos, "Newlines are not allowed in settings");
    std::string out; std::istringstream in(original); std::string line;
    while (std::getline(in, line)) {
        std::string key = line.substr(0, line.find('='));
        const auto first = key.find_first_not_of(" \t");
        const auto last = key.find_last_not_of(" \t");
        if (first != key.npos) key = key.substr(first, last - first + 1);
        if (key == "server") line = "server=" + server;
        if (key == "dictionary_root") line = "dictionary_root=" + root;
        if (key == "user") line = "user=" + user;
        if (key == "catalog") line = "catalog=" + catalog;
        out += line + "\n";
    }
    return out;
}
inline void write_new(const std::wstring& path, const std::string& text) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    check(file != INVALID_HANDLE_VALUE, "Cannot create settings file"); DWORD wrote = 0;
    bool ok = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &wrote, nullptr) && wrote == text.size() && FlushFileBuffers(file);
    CloseHandle(file); if (!ok) DeleteFileW(path.c_str()); check(ok, "Cannot write settings file");
}
inline registration_settings::Snapshot save_registration_route(const registration_settings::Snapshot& before,
        registration_settings::Mode mode,const std::wstring& temporary_base) {
    auto bytes=registration_settings::serialize(mode);
    const auto current=registration_settings::load(before.path,before.mode);
    check(current.exists==before.exists&&current.bytes==before.bytes,"Registration settings changed. Reopen the dialog.");
    std::filesystem::create_directories(std::filesystem::path(before.path).parent_path());
    const auto stage=temporary_base+L".tmp",backup=temporary_base+L".registration.conf.bak";
    write_new(stage,bytes);
    const bool ok=before.exists?ReplaceFileW(before.path.c_str(),stage.c_str(),backup.c_str(),0,nullptr,nullptr)!=0
        :MoveFileExW(stage.c_str(),before.path.c_str(),MOVEFILE_WRITE_THROUGH)!=0;
    if(!ok)DeleteFileW(stage.c_str());
    check(ok,"Cannot save registration.conf. Previous registration settings retained.");
    return registration_settings::load(before.path);
}
struct RegistryValue {
    DWORD type = 0; std::vector<BYTE> data; bool exists = false;
    explicit RegistryValue(HKEY key, const wchar_t* name) {
        DWORD size = 0; auto hr = RegQueryValueExW(key, name, nullptr, &type, nullptr, &size);
        if (hr == ERROR_FILE_NOT_FOUND) return;
        check(hr == ERROR_SUCCESS && size <= 65536, "Cannot read previous setting");
        data.resize(size); check(RegQueryValueExW(key, name, nullptr, &type, data.data(), &size) == ERROR_SUCCESS, "Cannot read previous setting"); exists = true;
    }
    void restore(HKEY key, const wchar_t* name) const {
        if (exists) RegSetValueExW(key, name, 0, type, data.data(), static_cast<DWORD>(data.size()));
        else RegDeleteValueW(key, name);
    }
};
inline void save_registration_shortcut(const registration::Shortcut& value,const wchar_t* path=WNN_LEARNING_KEY) {
    check(registration::valid(value),u8"登録キーは C-M-d、C-S-d、C-M-S-d のように指定してください。対象は英字です。");
    HKEY key=nullptr;
    check(RegCreateKeyExW(HKEY_CURRENT_USER,path,0,nullptr,0,KEY_QUERY_VALUE|KEY_SET_VALUE|KEY_WOW64_64KEY,nullptr,&key,nullptr)==ERROR_SUCCESS,"Cannot open registration shortcut settings");
    std::wstring data;
    for(const auto& field:{std::wstring(L"1"),std::wstring(value.enabled?L"1":L"0"),value.key,std::wstring(1,static_cast<wchar_t>(L'A'+value.exclusions.excluded)),value.exclusions.executables}){data+=field;data.push_back(0);}data.push_back(0);
    try {
        RegistryValue before(key,L"RegistrationShortcut");
        if(RegSetValueExW(key,L"RegistrationShortcut",0,REG_MULTI_SZ,reinterpret_cast<const BYTE*>(data.data()),static_cast<DWORD>(data.size()*2))!=ERROR_SUCCESS||allow_runtime_settings_read(path)!=ERROR_SUCCESS) {
            before.restore(key,L"RegistrationShortcut");throw std::runtime_error("Cannot save registration shortcut");
        }
    }catch(...){RegCloseKey(key);throw;}RegCloseKey(key);
}
inline void save_shortcuts(const shortcuts::Settings& settings, const wchar_t* path = WNN_LEARNING_KEY) {
    std::vector<std::wstring> parsed;
    check(settings.excluded<=15 && shortcuts::executable_names(settings.executables,parsed),
          u8"実行ファイル名はパスを含めず、1行に1つ指定してください（例：emacs.exe）。");
    HKEY key=nullptr;
    check(RegCreateKeyExW(HKEY_CURRENT_USER,path,0,nullptr,0,KEY_QUERY_VALUE|KEY_SET_VALUE,nullptr,&key,nullptr)==ERROR_SUCCESS,"Cannot open shortcut settings");
    try {
        RegistryValue flags(key,L"CtrlBackslashExclusions"),names(key,L"CtrlBackslashExecutables");
        if(RegSetValueExW(key,L"CtrlBackslashExclusions",0,REG_DWORD,reinterpret_cast<const BYTE*>(&settings.excluded),sizeof(settings.excluded))!=ERROR_SUCCESS
            || RegSetValueExW(key,L"CtrlBackslashExecutables",0,REG_SZ,reinterpret_cast<const BYTE*>(settings.executables.c_str()),static_cast<DWORD>((settings.executables.size()+1)*sizeof(wchar_t)))!=ERROR_SUCCESS
            || allow_runtime_settings_read(path)!=ERROR_SUCCESS) {
            flags.restore(key,L"CtrlBackslashExclusions");names.restore(key,L"CtrlBackslashExecutables");
            throw std::runtime_error("Cannot save shortcut settings");
        }
    } catch(...) {RegCloseKey(key);throw;}
    RegCloseKey(key);
}
inline void save_input(InputSettings input, bool learning, const wchar_t* path = WNN_LEARNING_KEY) {
    HKEY key = nullptr;
    check(RegCreateKeyExW(HKEY_CURRENT_USER, path, 0, nullptr, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, nullptr, &key, nullptr) == ERROR_SUCCESS, "Cannot open input settings");
    try {
        RegistryValue before(key, L"InputPunctuation"), learn_before(key, L"LearningEnabled");
        DWORD punctuation = (input.period ? 1 : 0) | (input.comma ? 2 : 0), learn = learning ? 1 : 0;
        if (RegSetValueExW(key, L"InputPunctuation", 0, REG_DWORD, reinterpret_cast<BYTE*>(&punctuation), sizeof(punctuation)) != ERROR_SUCCESS ||
            RegSetValueExW(key, L"LearningEnabled", 0, REG_DWORD, reinterpret_cast<BYTE*>(&learn), sizeof(learn)) != ERROR_SUCCESS
            || allow_runtime_settings_read(path)!=ERROR_SUCCESS) {
            before.restore(key, L"InputPunctuation"); learn_before.restore(key, L"LearningEnabled");
            throw std::runtime_error("Cannot save input settings");
        }
    } catch (...) { RegCloseKey(key); throw; }
    RegCloseKey(key);
}
}
