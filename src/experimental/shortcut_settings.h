// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#include <shobjidl.h>
#include <shellapi.h>
#include <propsys.h>
#include <string>
#include <vector>
#include "learning_setting.h"
namespace wnn::shortcuts {
enum : DWORD { terminal = 1, emacs = 2, x_emacs = 4, all = 8 };
struct Settings { DWORD excluded = 0; std::wstring executables; };
inline bool executable_names(const std::wstring& text, std::vector<std::wstring>& names) {
    names.clear();
    if (text.size() > 4096) return false;
    size_t start = 0;
    while (start < text.size()) {
        const auto end = text.find(L'\n', start);
        auto name = text.substr(start, end == text.npos ? text.npos : end - start);
        const auto first = name.find_first_not_of(L" \t\r");
        if (first != name.npos) {
            name = name.substr(first, name.find_last_not_of(L" \t\r") - first + 1);
            if (name.size() < 5 || name.size() > 128 || names.size() >= 64
                || _wcsicmp(name.c_str() + name.size() - 4, L".exe")
                || name.find_first_of(L"\\/:*?\"<>|\t\r") != name.npos) return false;
            for (wchar_t c : name) if (c < 32) return false;
            names.push_back(name);
        }
        if (end == text.npos) break;
        start = end + 1;
    }
    return true;
}
inline Settings read(const wchar_t* path = WNN_LEARNING_KEY) {
    Settings out; HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return out;
    DWORD value = 0, type = 0, size = sizeof(value);
    if (RegQueryValueExW(key, L"CtrlBackslashExclusions", nullptr, &type,
        reinterpret_cast<BYTE*>(&value), &size) == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(value) && value <= 15)
        out.excluded = value;
    wchar_t names[4097]{}; size = sizeof(names); type = 0;
    if (RegQueryValueExW(key, L"CtrlBackslashExecutables", nullptr, &type,
        reinterpret_cast<BYTE*>(names), &size) == ERROR_SUCCESS && type == REG_SZ
        && size >= sizeof(wchar_t) && size % sizeof(wchar_t) == 0 && names[size / sizeof(wchar_t) - 1] == 0) {
        std::wstring text(names, size / sizeof(wchar_t) - 1); std::vector<std::wstring> parsed;
        if (executable_names(text, parsed)) out.executables = std::move(text);
    }
    RegCloseKey(key); return out;
}
inline std::wstring basename(const std::wstring& path) { return path.substr(path.find_last_of(L"\\/") + 1); }
inline bool same(const std::wstring& a, const wchar_t* b) { return _wcsicmp(a.c_str(), b) == 0; }
inline bool native_emacs(const std::wstring& name) {
    if (same(name, L"emacs.exe") || same(name, L"runemacs.exe")) return true;
    if (name.size() <= 10 || _wcsnicmp(name.c_str(), L"emacs-", 6) || _wcsicmp(name.c_str()+name.size()-4,L".exe")) return false;
    for (size_t i=6; i<name.size()-4; ++i) if ((name[i]<L'0' || name[i]>L'9') && name[i]!=L'.') return false;
    return true;
}
inline bool pass_through(const Settings& s, const std::wstring& process, const std::wstring& app_id = {}) {
    const auto name = basename(process);
    if (s.excluded & all) return true;
    if ((s.excluded & terminal) && (same(name,L"WindowsTerminal.exe") || same(name,L"OpenConsole.exe"))) return true;
    if ((s.excluded & emacs) && native_emacs(name)) return true;
    if ((s.excluded & x_emacs) && (same(name,L"vcxsrv.exe") || same(name,L"XWin.exe"))) {
        // X側のアプリ識別名を区切り単位で一致させる。タイトルには依存しない。
        size_t start=0;
        while(start<app_id.size()) {
            const auto end=app_id.find(L'.',start);
            if (same(app_id.substr(start,end==app_id.npos ? app_id.npos : end-start),L"Emacs")) return true;
            if(end==app_id.npos) break;
            start=end+1;
        }
    }
    std::vector<std::wstring> names;
    if (executable_names(s.executables,names)) for (const auto& custom:names) if(same(name,custom.c_str())) return true;
    return false;
}
inline const std::wstring& process_path() {
    static const std::wstring path=[] {
        wchar_t buffer[32768]{}; const DWORD n=GetModuleFileNameW(nullptr,buffer,32768);
        return n && n<32768 ? std::wstring(buffer,n) : std::wstring();
    }(); return path;
}
inline std::wstring foreground_app_id() {
    const HWND window=GetAncestor(GetForegroundWindow(),GA_ROOT); DWORD process=0;
    if (!window || !GetWindowThreadProcessId(window,&process) || process!=GetCurrentProcessId()) return {};
    IPropertyStore* store=nullptr; std::wstring out;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(window,IID_PPV_ARGS(&store)))) {
        const PROPERTYKEY key={{0x9f4c2855,0x9f79,0x4b39,{0xa8,0xd0,0xe1,0xd4,0x2d,0xe1,0xd5,0xf3}},5};
        PROPVARIANT value{};
        if (SUCCEEDED(store->GetValue(key,&value)) && value.vt==VT_LPWSTR && value.pwszVal) out=value.pwszVal;
        PropVariantClear(&value); store->Release();
    }
    return out;
}
inline bool pass_through_here(const Settings& s) {
    const auto name=basename(process_path());
    const bool x=(s.excluded & x_emacs) && (same(name,L"vcxsrv.exe") || same(name,L"XWin.exe"));
    return pass_through(s,name,x ? foreground_app_id() : std::wstring());
}
}
