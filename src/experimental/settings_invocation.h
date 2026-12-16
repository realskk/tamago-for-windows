// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "registration_invocation.h"
#include <filesystem>
namespace wnn::settings_ui {
inline bool launch(const std::wstring& executable,broker::Handle& process,bool fixture=false) {
    const std::filesystem::path path(executable);
    if(!path.is_absolute()||_wcsicmp(path.filename().c_str(),L"wnn_settings.exe")||executable.find_first_of(L"\"\r\n")!=executable.npos){SetLastError(ERROR_INVALID_PARAMETER);return false;}
    auto command=L"\""+executable+L"\""+(fixture?L" --test-launch":L"");
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
    // backendやIPCのhandleは引き継がず、通常権限の設定画面だけを起動する。
    if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&child))return false;
    broker::Handle thread(child.hThread);process.close();process.value=child.hProcess;
    registration::grant_foreground(child.dwProcessId);return true;
}
inline DWORD request(const wchar_t* registry=WNN_LEARNING_KEY) {
    broker::Identity who;broker::Handle pipe;
    if(!broker::current_identity(who))return ERROR_INVALID_DATA;
    const auto deadline=GetTickCount64()+5000;
    if(!broker::connect_runtime(pipe,who,deadline,nullptr,registry))return GetLastError();
    ULONG server=0;if(!GetNamedPipeServerProcessId(pipe.value,&server))return GetLastError();
    registration::grant_foreground(server);
    if(!broker::write(pipe.value,{broker::settings_open,1,{}},deadline))return GetLastError();
    broker::Frame response;
    if(!broker::read(pipe.value,response,true,deadline)||response.operation!=(broker::settings_open|broker::response)||response.id!=1||response.data.size()!=4)return ERROR_INVALID_DATA;
    DWORD result=ERROR_GEN_FAILURE;std::memcpy(&result,response.data.data(),4);
    if(!broker::write(pipe.value,{broker::goodbye,2,{}},deadline))return ERROR_WRITE_FAULT;
    return result;
}
}
