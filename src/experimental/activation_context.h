// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#include <msctf.h>

namespace wnn {
// AppContainerは専用窓口経由でだけ動作させる。
inline HRESULT text_service_activation_context(DWORD flags,bool& use_broker) {
    use_broker=false;
    if (flags & TF_TMF_SECUREMODE) return E_ACCESSDENIED;
    if (flags & TF_TMF_UIELEMENTENABLEDONLY) return E_NOTIMPL;
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return HRESULT_FROM_WIN32(GetLastError());
    DWORD container = 0, size = 0;
    const BOOL result = GetTokenInformation(token, TokenIsAppContainer, &container, sizeof(container), &size);
    const DWORD error = result ? ERROR_SUCCESS : GetLastError();
    CloseHandle(token);
    if (!result) return HRESULT_FROM_WIN32(error);
    // スレッドが別のtokenを使用中なら、その制約も確認する。
    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &token)) {
        const DWORD thread_error = GetLastError();
        if(thread_error!=ERROR_NO_TOKEN)return HRESULT_FROM_WIN32(thread_error);
        use_broker=container!=0;return S_OK;
    }
    // identityレベルではTokenIsAppContainer=0でも安全とは判定できない。
    // 現段階では偽装中の起動自体を対象外とする。
    CloseHandle(token);
    return E_ACCESSDENIED;
}
// 直接backendを起動する既存の呼出側は、引き続きAppContainerを拒否する。
inline HRESULT desktop_activation_context(DWORD flags) {
    bool broker=false;const auto result=text_service_activation_context(flags,broker);
    return FAILED(result)?result:broker?E_ACCESSDENIED:S_OK;
}
}
