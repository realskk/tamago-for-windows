// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "child_output_pipe.h"
namespace wnn::word_calculator {
// Bounded, private, binary-only IPC to the separate GPL calculator executable.
// No input text is placed in command lines, files, registry entries or logs.
inline bool input_pipe(HANDLE& parent,HANDLE& child){
    broker::Identity who;if(!broker::current_identity(who))return false;
    LPWSTR sid=nullptr;if(!ConvertSidToStringSidW(who.user.data(),&sid))return false;
    const auto acl=L"D:P(A;;GA;;;SY)(A;;GA;;;"+std::wstring(sid)+L")";LocalFree(sid);
    PSECURITY_DESCRIPTOR descriptor=nullptr;
    if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(acl.c_str(),SDDL_REVISION_1,&descriptor,nullptr))return false;
    struct Local{HLOCAL value;~Local(){LocalFree(value);}} local{descriptor};
    static std::atomic<unsigned long long> sequence{0};LARGE_INTEGER tick{};QueryPerformanceCounter(&tick);
    const auto name=L"\\\\.\\pipe\\WnnWordInput-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(tick.QuadPart)+L"-"+std::to_wstring(++sequence);
    SECURITY_ATTRIBUTES security{sizeof(security),descriptor,FALSE};
    broker::Handle server(CreateNamedPipeW(name.c_str(),PIPE_ACCESS_OUTBOUND|FILE_FLAG_OVERLAPPED|FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,1,4096,4096,0,&security));
    if(!server.valid())return false;
    SECURITY_ATTRIBUTES inherited{sizeof(inherited),nullptr,TRUE};
    broker::Handle reader(CreateFileW(name.c_str(),GENERIC_READ|FILE_READ_ATTRIBUTES,0,&inherited,OPEN_EXISTING,0,nullptr));
    if(!reader.valid())return false;
    if(!ConnectNamedPipe(server.value,nullptr)&&GetLastError()!=ERROR_PIPE_CONNECTED)return false;
    parent=server.value;server.value=nullptr;child=reader.value;reader.value=nullptr;return true;
}
inline HRESULT calculate_with(const std::wstring& executable,const std::wstring& text,size_t origin,int direction,size_t& target,DWORD timeout=750){
    if(text.size()>65535||origin>text.size()||(direction!=1&&direction!=-1))return E_INVALIDARG;
    broker::Handle input,output,child_input,child_output,job,child;
    if(!input_pipe(input.value,child_input.value)||!session::open_child_output_pipe(output.value,child_output.value))return E_FAIL;
    SECURITY_ATTRIBUTES inherit{sizeof(inherit),nullptr,TRUE};
    broker::Handle null(CreateFileW(L"NUL",GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&inherit,OPEN_EXISTING,0,nullptr));
    if(!null.valid())return E_FAIL;
    job.value=CreateJobObjectW(nullptr,nullptr);JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if(!job.valid()||!SetInformationJobObject(job.value,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))return E_FAIL;
    SIZE_T count=0;InitializeProcThreadAttributeList(nullptr,1,0,&count);std::vector<BYTE> attributes(count);
    auto list=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributes.data());
    if(!InitializeProcThreadAttributeList(list,1,0,&count))return E_FAIL;
    struct Attributes{LPPROC_THREAD_ATTRIBUTE_LIST value;~Attributes(){DeleteProcThreadAttributeList(value);}} cleanup{list};
    HANDLE handles[]{child_input.value,child_output.value,null.value};
    if(!UpdateProcThreadAttribute(list,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,handles,sizeof(handles),nullptr,nullptr))return E_FAIL;
    STARTUPINFOEXW startup{};startup.StartupInfo.cb=sizeof(startup);startup.lpAttributeList=list;
    startup.StartupInfo.dwFlags=STARTF_USESTDHANDLES;startup.StartupInfo.hStdInput=child_input.value;
    startup.StartupInfo.hStdOutput=child_output.value;startup.StartupInfo.hStdError=null.value;
    PROCESS_INFORMATION info{};auto command=L"\""+executable+L"\"";
    if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,TRUE,
        CREATE_NO_WINDOW|CREATE_SUSPENDED|EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&startup.StartupInfo,&info))return HRESULT_FROM_WIN32(GetLastError());
    child.value=info.hProcess;broker::Handle thread(info.hThread);
    if(!AssignProcessToJobObject(job.value,child.value)||ResumeThread(thread.value)==static_cast<DWORD>(-1)){TerminateProcess(child.value,1);return E_FAIL;}
    child_input.close();child_output.close();
    const auto deadline=GetTickCount64()+timeout;
    std::vector<BYTE> bytes(12+text.size()*2);
    uint32_t header[]{static_cast<uint32_t>(text.size()),static_cast<uint32_t>(origin),direction==1?1u:2u};
    memcpy(bytes.data(),header,12);memcpy(bytes.data()+12,text.data(),text.size()*2);
    if(!broker::transfer(input.value,true,bytes.data(),static_cast<DWORD>(bytes.size()),deadline))return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    input.close(); // EOF completes this one request. Never retry an unknown result.
    uint32_t value=0;
    if(!broker::transfer(output.value,false,&value,sizeof(value),deadline))return E_FAIL;
    const auto now=GetTickCount64();
    if(now>=deadline||WaitForSingleObject(child.value,static_cast<DWORD>(deadline-now))!=WAIT_OBJECT_0)return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    DWORD exit=1;if(!GetExitCodeProcess(child.value,&exit)||exit!=0||value>text.size())return E_FAIL;
    DWORD remaining=0;
    // An exited process may leave a broken pipe; if readable, extra bytes are invalid.
    if(PeekNamedPipe(output.value,nullptr,0,nullptr,&remaining,nullptr)&&remaining)return E_FAIL;
    if(direction>0?value<origin:value>origin)return E_FAIL;
    target=value;return S_OK;
}
inline HRESULT calculate(const std::wstring& text,size_t origin,int direction,size_t& target){
    wchar_t path[32768]{};const auto length=GetModuleFileNameW(nullptr,path,32768);
    if(!length||length>=32768)return E_FAIL;
    std::wstring folder(path,length);const auto slash=folder.find_last_of(L"\\/");if(slash==folder.npos)return E_FAIL;
    return calculate_with(folder.substr(0,slash+1)+L"wnn_word_motion.exe",text,origin,direction,target);
}
}
