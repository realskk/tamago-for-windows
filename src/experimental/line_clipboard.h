// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#include <string>
namespace wnn::line {
inline bool clipboard(HWND owner,const std::wstring& text) {
    if(text.empty()||text.find(L'\0')!=std::wstring::npos)return false;
    const auto bytes=(text.size()+1)*sizeof(wchar_t);
    auto block=GlobalAlloc(GMEM_MOVEABLE,bytes);if(!block)return false;
    auto data=GlobalLock(block);if(!data){GlobalFree(block);return false;}
    memcpy(data,text.c_str(),bytes);GlobalUnlock(block);
    if(!OpenClipboard(owner)){GlobalFree(block);return false;}
    const bool saved=EmptyClipboard()&&SetClipboardData(CF_UNICODETEXT,block);
    CloseClipboard();if(!saved)GlobalFree(block);return saved;
}
}
