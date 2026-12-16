// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "ids.h"
#include <msctf.h>
#include <wrl/client.h>
namespace wnn {
// 本人が設定画面のボタンを押したときだけ呼ぶ。既定IMEを指定しない。
inline HRESULT enable_user_profile() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return HRESULT_FROM_WIN32(GetLastError());
    TOKEN_ELEVATION elevated{}; DWORD size = 0;
    const BOOL queried = GetTokenInformation(token, TokenElevation, &elevated, sizeof(elevated), &size);
    const DWORD error = queried ? ERROR_SUCCESS : GetLastError(); CloseHandle(token);
    if (!queried) return HRESULT_FROM_WIN32(error);
    if (elevated.TokenIsElevated) return E_ACCESSDENIED;
    Microsoft::WRL::ComPtr<ITfInputProcessorProfiles> profiles;
    HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&profiles));
    if (FAILED(hr)) return hr;
    CLSID before{}; GUID before_profile{};
    const HRESULT had_default = profiles->GetDefaultLanguageProfile(kWnnLang, GUID_TFCAT_TIP_KEYBOARD, &before, &before_profile);
    // 完全修飾されたシステムDLLを使い、カレントディレクトリを探索しない。
    HMODULE library = LoadLibraryExW(L"input.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library) return HRESULT_FROM_WIN32(GetLastError());
    using Install = BOOL (WINAPI*)(LPCWSTR, DWORD);
    auto install = reinterpret_cast<Install>(GetProcAddress(library, "InstallLayoutOrTip"));
    if (!install) { FreeLibrary(library); return E_NOTIMPL; }
    hr = profiles->EnableLanguageProfile(kWnnClsid, kWnnLang, kWnnProfile, TRUE);
    if (SUCCEEDED(hr) && !install(L"0x0411:{AEBDC380-DA2D-4D0D-A970-81824437D2A1}{3E7FE48C-FBBD-427E-B07F-D4F176460122}", 0)) hr = E_FAIL;
    FreeLibrary(library);
    if (FAILED(hr)) return hr;
    CLSID after{}; GUID after_profile{};
    if (SUCCEEDED(had_default)) {
        hr = profiles->GetDefaultLanguageProfile(kWnnLang, GUID_TFCAT_TIP_KEYBOARD, &after, &after_profile);
        if (FAILED(hr)) return hr;
        if (!IsEqualCLSID(before, after) || !IsEqualGUID(before_profile, after_profile)) return E_UNEXPECTED;
    }
    return S_OK;
}
}
