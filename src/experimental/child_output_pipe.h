// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "broker_transport.h"
namespace wnn::session {
// 親はoverlapped受信、子は従来どおり同期stdoutへ書く。接続は子の起動前に閉じた組にする。
inline bool open_child_output_pipe(HANDLE& parent, HANDLE& child, const std::atomic<bool>* stop=nullptr) {
    broker::Identity who;
    if(!broker::current_identity(who))return false;
    struct Local { HLOCAL value=nullptr; ~Local(){if(value)LocalFree(value);} } sid, descriptor;
    if(!ConvertSidToStringSidW(who.user.data(),reinterpret_cast<LPWSTR*>(&sid.value)))return false;
    const auto acl=L"D:P(A;;GA;;;SY)(A;;GA;;;"+std::wstring(static_cast<wchar_t*>(sid.value))+L")";
    if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(),SDDL_REVISION_1,
        reinterpret_cast<PSECURITY_DESCRIPTOR*>(&descriptor.value),nullptr))return false;
    static std::atomic<unsigned long long> sequence{0};
    LARGE_INTEGER tick{};QueryPerformanceCounter(&tick);
    const auto name=L"\\\\.\\pipe\\WnnChildOutput-"+std::to_wstring(GetCurrentProcessId())+L"-"
        +std::to_wstring(tick.QuadPart)+L"-"+std::to_wstring(++sequence);
    SECURITY_ATTRIBUTES server_security{sizeof(server_security),descriptor.value,FALSE};
    broker::Handle server(CreateNamedPipeW(name.c_str(),PIPE_ACCESS_INBOUND|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,4096,4096,0,&server_security));
    if(!server.valid())return false;
    SECURITY_ATTRIBUTES child_security{sizeof(child_security),nullptr,TRUE};
    broker::Handle output(CreateFileW(name.c_str(),GENERIC_WRITE|FILE_READ_ATTRIBUTES,0,&child_security,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(!output.valid())return false;
    broker::Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!event.valid())return false;
    OVERLAPPED ov{};ov.hEvent=event.value;DWORD count=0;
    const BOOL connected=ConnectNamedPipe(server.value,&ov);
    const auto error=GetLastError();
    if(!connected&&error!=ERROR_PIPE_CONNECTED) {
        const auto deadline=GetTickCount64()+1000;SetLastError(error);
        if(!broker::finish_io(server.value,ov,FALSE,count,deadline,stop))return false;
    }
    ULONG server_pid=0,client_pid=0;
    if(!GetNamedPipeServerProcessId(output.value,&server_pid)||server_pid!=GetCurrentProcessId()
        ||!GetNamedPipeClientProcessId(server.value,&client_pid)||client_pid!=GetCurrentProcessId()) {
        SetLastError(ERROR_ACCESS_DENIED);return false;
    }
    parent=server.value;server.value=nullptr;child=output.value;output.value=nullptr;
    return true;
}
}
