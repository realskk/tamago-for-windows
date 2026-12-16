// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "session_client.h"
#include <cstdio>
namespace wnn::latency {
inline bool enabled() {
    DWORD value=0,size=sizeof(value);
    return RegGetValueW(HKEY_CURRENT_USER,L"Software\\wnn-win-ime",L"LatencyDiagnostics",
        RRF_RT_REG_DWORD|RRF_SUBKEY_WOW6464KEY,nullptr,&value,&size)==ERROR_SUCCESS&&value==1;
}
// 数値と固定した項目名だけ。本文/読み/候補/登録語を受け取らない。
inline void append(const Sample& sample) noexcept {
    try {
        wchar_t local[32768];auto n=GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768);
        if(!n||n>=32768)return;
        auto folder=std::wstring(local)+L"\\wnn-win-ime";CreateDirectoryW(folder.c_str(),nullptr);
        folder+=L"\\diagnostics";CreateDirectoryW(folder.c_str(),nullptr);
        auto path=folder+L"\\latency-"+std::to_wstring(GetCurrentProcessId())+L".jsonl";
        HANDLE file=CreateFileW(path.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)return;
        // 長期有効のままでも1processの記録を1MiBまでに制限する。
        LARGE_INTEGER size{};
        if(GetFileSizeEx(file,&size)&&size.QuadPart<1024*1024) {
            const auto line=sample.line();DWORD written=0;WriteFile(file,line.data(),static_cast<DWORD>(line.size()),&written,nullptr);
        }
        CloseHandle(file);
    }catch(...){}
}
class Capture {
    bool enabled_=false;uint64_t sequence_=0;
    Sample sample_;
public:
    void refresh(){enabled_=enabled();if(!enabled_)sample_={};}
    void begin(){sample_={};if(enabled_){sample_.id=++sequence_;LARGE_INTEGER frequency{};QueryPerformanceFrequency(&frequency);sample_.frequency=static_cast<uint64_t>(frequency.QuadPart);sample_.begin=session::clock_tick();}}
    void response(const session::Reply& reply,bool broker){if(!sample_.begin)return;sample_.worker=reply.timing;sample_.broker=broker;sample_.observed=session::clock_tick();}
    void applied(){if(sample_.begin&&!sample_.applied)sample_.applied=session::clock_tick();}
    void popup_request(){if(sample_.begin&&!sample_.emitted&&!sample_.popup_requested)sample_.popup_requested=session::clock_tick();}
    void popup_begin(){if(sample_.popup_requested&&!sample_.emitted)sample_.popup_draw=session::clock_tick();}
    void popup_end(HRESULT hr){if(hr!=S_OK||!sample_.popup_draw||sample_.emitted)return;sample_.popup_done=session::clock_tick();emit();}
    void emit(){if(enabled_&&sample_.begin&&!sample_.emitted&&sample_.applied){sample_.emitted=true;append(sample_);}}
    void clear(){emit();sample_={};}
};
}
