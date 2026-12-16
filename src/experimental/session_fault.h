// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#include <sstream>
#include <string>
#include <cstdint>
#include <cstring>
#include "learning_report.h"
namespace wnn::session {
// 文字列のpayloadは扱わない。wire識別が正しい場合だけ数値headerを記録する。
inline std::string validation_fault_json(unsigned stage,DWORD child,uint32_t operation,uint32_t id,
                                        uint32_t generation,const uint32_t* h,const void* payload,size_t size) {
    const bool wire=h&&h[0]==0x574e5331u&&h[1]==1;
    std::ostringstream out;
    out<<"{\"version\":1,\"pid\":"<<GetCurrentProcessId()<<",\"child_pid\":"<<child
       <<",\"stage\":"<<stage<<",\"operation\":"<<operation<<",\"request_id\":"<<id
       <<",\"generation\":"<<generation<<",\"wire_identity_valid\":"<<(wire?1:0)<<",\"header\":[";
    if(wire)for(unsigned i=2;i<7;++i){if(i!=2)out<<',';out<<h[i];}
    out<<"],\"report\":[";
    uint32_t words[WNN_POLICY_REPORT_WORDS]{};
    if(payload&&size==sizeof(words)&&(operation==WNN_POLICY_COMMIT||operation==WNN_POLICY_SAVE)) {
        std::memcpy(words,payload,sizeof(words));
        if(words[0]==WNN_POLICY_REPORT_VERSION&&words[1]==operation)
            for(unsigned i=0;i<WNN_POLICY_REPORT_WORDS;++i){if(i)out<<',';out<<words[i];}
    }
    out<<"]}\n";return out.str();
}
inline void record_validation_fault(unsigned stage,DWORD child,uint32_t operation,uint32_t id,
                                     uint32_t generation,const uint32_t* header,const void* payload=nullptr,size_t size=0) noexcept {
    if(operation!=WNN_POLICY_COMMIT&&operation!=WNN_POLICY_SAVE)return;
    try {
        DWORD value=0,bytes=sizeof(value);
        if(RegGetValueW(HKEY_CURRENT_USER,L"Software\\wnn-win-ime",L"LatencyDiagnostics",RRF_RT_REG_DWORD|RRF_SUBKEY_WOW6464KEY,
                        nullptr,&value,&bytes)!=ERROR_SUCCESS||value!=1)return;
        wchar_t folder[32768];const auto n=GetEnvironmentVariableW(L"ProgramData",folder,32768);
        if(!n||n>32000)return;
        const auto path=std::wstring(folder)+L"\\wnn-win-ime-dev\\state\\session-validation-"+std::to_wstring(GetCurrentProcessId())+L".jsonl";
        const auto row=validation_fault_json(stage,child,operation,id,generation,header,payload,size);
        HANDLE file=CreateFileW(path.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)return;
        LARGE_INTEGER length{};DWORD written=0;
        if(GetFileSizeEx(file,&length)&&length.QuadPart<1024*1024)WriteFile(file,row.data(),static_cast<DWORD>(row.size()),&written,nullptr);
        CloseHandle(file);
    }catch(...){} // 診断の失敗で、本来の応答/学習結果を変更しない。
}
}
