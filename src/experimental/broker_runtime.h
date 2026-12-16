// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "broker_transport.h"
#include "learning_setting.h"
namespace wnn::broker {
struct RuntimeBinding {std::wstring executable,generation;};
inline bool valid_generation(const std::wstring& value) {
    if(value.size()!=64)return false;
    for(auto c:value)if(!((c>=L'0'&&c<=L'9')||(c>=L'a'&&c<=L'f')))return false;
    return true;
}
inline bool read_binding(RuntimeBinding& out,const wchar_t* path=WNN_LEARNING_KEY) {
    out={};HKEY key=nullptr;
    auto error=RegOpenKeyExW(HKEY_CURRENT_USER,path,0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&key);
    if(error!=ERROR_SUCCESS){SetLastError(error);return false;}
    DWORD type=0,size=0;
    bool ok=RegQueryValueExW(key,L"BrokerRuntime",nullptr,&type,nullptr,&size)==ERROR_SUCCESS
        &&type==REG_MULTI_SZ&&size>=4*sizeof(wchar_t)&&size<=65536&&size%sizeof(wchar_t)==0;
    std::vector<wchar_t> text(ok?size/sizeof(wchar_t):0);
    if(ok)ok=RegQueryValueExW(key,L"BrokerRuntime",nullptr,&type,reinterpret_cast<BYTE*>(text.data()),&size)==ERROR_SUCCESS
        &&type==REG_MULTI_SZ&&size==text.size()*sizeof(wchar_t)&&text.back()==0;
    RegCloseKey(key);
    if(ok) {
        const std::wstring packed(text.data(),text.size());
        const auto split=packed.find(L'\0');
        const auto end=split==std::wstring::npos?std::wstring::npos:packed.find(L'\0',split+1);
        ok=split!=std::wstring::npos&&end!=std::wstring::npos&&end+2==packed.size();
        if(ok){out.generation=packed.substr(0,split);out.executable=packed.substr(split+1,end-split-1);}
    }
    const auto& exe=out.executable;
    ok=ok&&valid_generation(out.generation)&&exe.size()>3&&exe[1]==L':'&&exe[2]==L'\\'
        &&exe.find_first_of(L"\"\r\n")==std::wstring::npos;
    if(!ok){out={};SetLastError(ERROR_INVALID_DATA);}return ok;
}
inline std::wstring runtime_endpoint(const Identity& who,const RuntimeBinding& binding) {
    return endpoint(who)+L"-runtime-"+binding.generation;
}
inline std::wstring runtime_endpoint(const Identity& who) {
    RuntimeBinding binding;return read_binding(binding)?runtime_endpoint(who,binding):std::wstring{};
}
// 起動直後の待受準備だけを待つ。要求送信後の再試行はしない。
inline bool connect_runtime(Handle& pipe,const Identity& who,ULONGLONG deadline,
    const std::atomic<bool>* stop=nullptr,const wchar_t* path=WNN_LEARNING_KEY) {
    do {
        if(stop&&*stop){SetLastError(ERROR_CANCELLED);return false;}
        RuntimeBinding binding;
        bool ready=read_binding(binding,path);
        if(ready&&connect(pipe,runtime_endpoint(who,binding),who))return true;
        const auto error=GetLastError();
        if(error!=ERROR_FILE_NOT_FOUND&&error!=ERROR_PIPE_BUSY&&error!=ERROR_SEM_TIMEOUT)return false;
        if(GetTickCount64()>=deadline){SetLastError(ERROR_TIMEOUT);return false;}
        Sleep(20);
    }while(true);
}
inline bool same_binding(const RuntimeBinding& first,const RuntimeBinding& second) {
    return first.generation==second.generation&&_wcsicmp(first.executable.c_str(),second.executable.c_str())==0;
}
inline bool normal_runtime_context() {
    Handle token;DWORD size=0,container=0;TOKEN_ELEVATION elevated{};Identity who;
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token.value)||!identity(token.value,who)
       ||!GetTokenInformation(token.value,TokenIsAppContainer,&container,sizeof(container),&size)||container
       ||!GetTokenInformation(token.value,TokenElevation,&elevated,sizeof(elevated),&size)||elevated.TokenIsElevated||!who.session) {
        SetLastError(ERROR_ACCESS_DENIED);return false;
    }
    Handle thread;
    if(OpenThreadToken(GetCurrentThread(),TOKEN_QUERY,TRUE,&thread.value)||GetLastError()!=ERROR_NO_TOKEN) {
        SetLastError(ERROR_ACCESS_DENIED);return false;
    }
    return true;
}
inline bool start_runtime(const wchar_t* path=WNN_LEARNING_KEY,bool test=false) {
    if(!test&&!normal_runtime_context())return false;
    RuntimeBinding binding;Identity who;
    if(!read_binding(binding,path)||!current_identity(who))return false;
    const auto name=runtime_endpoint(who,binding);
    if(WaitNamedPipeW(name.c_str(),1)||GetLastError()==ERROR_SEM_TIMEOUT)return true;
    // 実行対象は本人の導入記録。要求側から起動引数やbackendパスを受け付けない。
    auto command=L"\""+binding.executable+L"\" --serve "+binding.generation;
#ifdef WNN_BROKER_TEST
    if(test)command=L"\""+binding.executable+L"\" --managed-fixture \""+std::wstring(path)+L"\" "+binding.generation;
#else
    if(test){SetLastError(ERROR_ACCESS_DENIED);return false;}
#endif
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION child{};
    const auto folder=binding.executable.substr(0,binding.executable.find_last_of(L'\\'));
    if(!CreateProcessW(binding.executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
        nullptr,folder.c_str(),&si,&child))return false;
    CloseHandle(child.hThread);CloseHandle(child.hProcess);return true;
}
}
