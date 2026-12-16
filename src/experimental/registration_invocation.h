// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "registration_model.h"
#include "broker_runtime.h"
namespace wnn::registration {
constexpr uint32_t invoke_magic=0x574e5231;
constexpr uint32_t broker_open=broker::registration_open;
struct Invocation {HWND owner=nullptr;std::wstring surface;};
inline session::Bytes invocation(const Invocation& request) {
    if(!request.owner||!valid_text(request.surface,true))return {};
    const auto owner=static_cast<uint64_t>(reinterpret_cast<UINT_PTR>(request.owner));
    auto out=session::numbers({invoke_magic,1,static_cast<uint32_t>(owner),static_cast<uint32_t>(owner>>32)});
    string(out,request.surface);while(out.size()%4)out.push_back(0);return out;
}
inline bool parse_invocation(const session::Bytes& bytes,Invocation& out) {
    out={};if(bytes.size()%4)return false;try {
        Reader reader{bytes};if(reader.number()!=invoke_magic||reader.number()!=1)return false;
        const auto low=reader.number(),high=reader.number();const auto owner=static_cast<uint64_t>(low)|(static_cast<uint64_t>(high)<<32);
        auto surface=reader.string();reader.padding();
        if(!owner||owner>static_cast<uint64_t>(UINTPTR_MAX)||!valid_text(surface,true))return false;
        out={reinterpret_cast<HWND>(static_cast<UINT_PTR>(owner)),std::move(surface)};return true;
    }catch(...){return false;}
}
// Load desktop APIs only on the UI route. Conversion-only AppContainer probes
// must remain able to start on a noninteractive SSH desktop.
struct WindowApi {
    HMODULE module=LoadLibraryExW(L"user32.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    decltype(&IsWindow) is_window=module?reinterpret_cast<decltype(&IsWindow)>(GetProcAddress(module,"IsWindow")):nullptr;
    decltype(&GetAncestor) ancestor=module?reinterpret_cast<decltype(&GetAncestor)>(GetProcAddress(module,"GetAncestor")):nullptr;
    decltype(&GetWindowThreadProcessId) process=module?reinterpret_cast<decltype(&GetWindowThreadProcessId)>(GetProcAddress(module,"GetWindowThreadProcessId")):nullptr;
    decltype(&GetForegroundWindow) foreground=module?reinterpret_cast<decltype(&GetForegroundWindow)>(GetProcAddress(module,"GetForegroundWindow")):nullptr;
    decltype(&AllowSetForegroundWindow) allow=module?reinterpret_cast<decltype(&AllowSetForegroundWindow)>(GetProcAddress(module,"AllowSetForegroundWindow")):nullptr;
    decltype(&FindWindowW) find=module?reinterpret_cast<decltype(&FindWindowW)>(GetProcAddress(module,"FindWindowW")):nullptr;
    decltype(&ShowWindow) show=module?reinterpret_cast<decltype(&ShowWindow)>(GetProcAddress(module,"ShowWindow")):nullptr;
    decltype(&SetForegroundWindow) set_foreground=module?reinterpret_cast<decltype(&SetForegroundWindow)>(GetProcAddress(module,"SetForegroundWindow")):nullptr;
    ~WindowApi(){if(module)FreeLibrary(module);}
};
inline WindowApi& windows(){static WindowApi value;return value;}
inline void grant_foreground(DWORD process){auto& api=windows();if(api.allow)api.allow(process);}
inline bool invocation_owner(const Invocation& request,DWORD process) {
    DWORD actual=0;auto& api=windows();
    return api.is_window&&api.ancestor&&api.process&&api.foreground
        &&request.owner&&api.is_window(request.owner)&&api.ancestor(request.owner,GA_ROOT)==request.owner
        &&api.process(request.owner,&actual)&&actual==process&&api.foreground()==request.owner;
}
// Only the input pipe is inherited. Selected text never appears in arguments/files.
inline bool launch_dialog(const std::wstring& executable,const Invocation& request,broker::Handle& process,unsigned fixture=0) {
    auto payload=invocation(request);if(payload.empty())return false;
    broker::Handle input,output;SECURITY_ATTRIBUTES security{sizeof(security),nullptr,TRUE};
    if(!CreatePipe(&input.value,&output.value,&security,0)||!SetHandleInformation(output.value,HANDLE_FLAG_INHERIT,0))return false;
    SIZE_T size=0;InitializeProcThreadAttributeList(nullptr,1,0,&size);std::vector<BYTE> storage(size);
    auto list=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    if(!InitializeProcThreadAttributeList(list,1,0,&size))return false;
    HANDLE inherited[]={input.value};
    const bool updated=UpdateProcThreadAttribute(list,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,inherited,sizeof(inherited),nullptr,nullptr)!=FALSE;
    STARTUPINFOEXW startup{};startup.StartupInfo.cb=sizeof(startup);startup.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput=input.value;startup.lpAttributeList=list;
    auto command=L"\""+executable+L"\" "+(fixture==1?L"--test-handoff":fixture==2?L"--from-ime-preview":L"--from-ime");PROCESS_INFORMATION child{};
    const bool created=updated&&CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,TRUE,
        EXTENDED_STARTUPINFO_PRESENT|CREATE_SUSPENDED,nullptr,nullptr,&startup.StartupInfo,&child);
    DeleteProcThreadAttributeList(list);if(!created)return false;
    broker::Handle thread(child.hThread);process.close();process.value=child.hProcess;input.close();
    grant_foreground(child.dwProcessId);
    DWORD written=0;
    const bool sent=WriteFile(output.value,payload.data(),static_cast<DWORD>(payload.size()),&written,nullptr)&&written==payload.size();output.close();
    if(!sent||ResumeThread(thread.value)==static_cast<DWORD>(-1)){TerminateProcess(process.value,1);process.close();return false;}
    return true;
}
inline bool read_invocation(Invocation& request) {
    auto input=GetStdHandle(STD_INPUT_HANDLE);if(!input||GetFileType(input)!=FILE_TYPE_PIPE)return false;
    session::Bytes data;const auto deadline=GetTickCount64()+3000;
    while(GetTickCount64()<deadline) {
        DWORD ready=0;
        if(!PeekNamedPipe(input,nullptr,0,nullptr,&ready,nullptr)) {
            return GetLastError()==ERROR_BROKEN_PIPE&&parse_invocation(data,request);
        }
        if(ready) {
            if(ready>20+WNN_REG_TEXT_LIMIT*2-data.size())return false;
            const auto offset=data.size();data.resize(offset+ready);DWORD read=0;
            if(!ReadFile(input,data.data()+offset,ready,&read,nullptr)||read!=ready)return false;
        }else Sleep(2);
    }
    return false;
}
inline DWORD send_dialog(broker::Handle& pipe,const Invocation& request,ULONGLONG deadline) {
    auto payload=invocation(request);if(payload.empty())return ERROR_INVALID_DATA;
    ULONG server=0;if(!GetNamedPipeServerProcessId(pipe.value,&server))return GetLastError();
    grant_foreground(server);
    if(!broker::write(pipe.value,{broker_open,1,std::move(payload)},deadline))return GetLastError();
    broker::Frame response;
    if(!broker::read(pipe.value,response,true,deadline)||response.operation!=(broker_open|broker::response)||response.id!=1||response.data.size()!=4)return ERROR_INVALID_DATA;
    DWORD result;std::memcpy(&result,response.data.data(),4);
    if(!broker::write(pipe.value,{broker::goodbye,2,{}},deadline))return ERROR_WRITE_FAULT;return result;
}
inline DWORD request_dialog(const Invocation& request,const wchar_t* registry=WNN_LEARNING_KEY) {
    broker::Identity who;broker::Handle pipe;
    if(!broker::current_identity(who))return ERROR_INVALID_DATA;
    const auto deadline=GetTickCount64()+5000;
    if(!broker::connect_runtime(pipe,who,deadline,nullptr,registry))return GetLastError();
    return send_dialog(pipe,request,deadline);
}
}
