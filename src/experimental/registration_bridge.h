// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "registration_model.h"
#include "broker_transport.h"
#include <objbase.h>
#include <cstdio>
#include <filesystem>
#include <stdexcept>
namespace wnn::registration_bridge {
inline std::wstring utf16(const char* value) {
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value,-1,nullptr,0);
    if(n<=1)throw std::runtime_error("Invalid bridge text");
    std::wstring out(n,0);MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,value,-1,out.data(),n);out.pop_back();return out;
}
inline std::string json_string(const std::wstring& value) {
    std::string out="\"";
    // JSONのASCII表現。Elisp式やコマンド文字列へ登録内容を埋め込まない。
    for(wchar_t c:value){char escaped[7];sprintf_s(escaped,"\\u%04x",static_cast<unsigned>(c));out+=escaped;}
    return out+'"';
}
inline std::wstring linux_path(std::wstring value) {
    if(value.size()<4||value[1]!=L':'||value[2]!=L'\\'||!((value[0]>=L'A'&&value[0]<=L'Z')||(value[0]>=L'a'&&value[0]<=L'z')))
        throw std::runtime_error("Bridge requires a local drive");
    wchar_t drive=value[0];if(drive>=L'A'&&drive<=L'Z')drive+=L'a'-L'A';
    std::wstring out=L"/mnt/";out+=drive;out+=value.substr(2);
    for(auto& c:out){if(c==L'\\')c=L'/';if(c<L' '||c==127)throw std::runtime_error("Invalid bridge path");}return out;
}
inline std::wstring argument(const std::wstring& value) {
    if(value.empty()||value.back()==L'\\'||value.find_first_of(L"\"\r\n")!=std::wstring::npos)throw std::runtime_error("Invalid bridge argument");
    return L"\""+value+L"\"";
}
inline std::wstring wsl_user_argument(const std::wstring& value) {
    // WSLの--user値は引用符なしで渡す。先頭のオプション記号や空白等を拒否。
    if(value.empty()||value.front()==L'-')throw std::runtime_error("Invalid WSL user");
    for(auto c:value)if(!((c>=L'a'&&c<=L'z')||(c>=L'A'&&c<=L'Z')||(c>=L'0'&&c<=L'9')||c==L'_'||c==L'-'))
        throw std::runtime_error("Invalid WSL user");
    return value;
}
inline std::wstring uuid() {
    GUID id{};if(FAILED(CoCreateGuid(&id)))throw std::runtime_error("Request ID");
    wchar_t value[39];if(StringFromGUID2(id,value,39)!=39)throw std::runtime_error("Request ID");
    std::wstring out(value+1,36);for(auto& c:out)if(c>=L'A'&&c<=L'F')c+=L'a'-L'A';return out;
}
inline std::string request(const std::wstring& id,const std::wstring& host,const wnn_registration_target& target,
                           const std::wstring& pos,const std::wstring& reading,const std::wstring& surface) {
    if(!registration::valid_text(reading)||!registration::valid_text(surface,true)||pos.empty()||pos.size()>127||pos.back()==L'/')throw std::runtime_error("Invalid bridge word");
    // A storage-only boundary: reject raw Unicode rather than double-encode it.
    for(auto c:surface)if(!WNN_EUC_LOOKUP(unicode,static_cast<unsigned>(c)))throw std::runtime_error("Bridge requires EUC storage surface");
    return "{\"schema_version\":2,\"surface_format\":\"tue1-storage\",\"request_id\":"+json_string(id)+",\"operation\":\"add\",\"host\":"+json_string(host)
        +",\"dictionary\":\"ud\",\"dictionary_path\":"+json_string(utf16(target.body))+",\"jserver\":"+json_string(utf16(target.server))
        +",\"reading\":"+json_string(reading)+",\"surface\":"+json_string(surface)+",\"part_of_speech\":"+json_string(pos)+"}\n";
}
inline void write_new(const std::filesystem::path& path,const void* data,DWORD size) {
    broker::Handle file(CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(!file.valid())throw std::runtime_error("Cannot create bridge request");
    DWORD wrote=0;if(!WriteFile(file.value,data,size,&wrote,nullptr)||wrote!=size||!FlushFileBuffers(file.value))throw std::runtime_error("Cannot save bridge request");
}
inline void extract(unsigned id,const std::filesystem::path& path) {
    HMODULE module=GetModuleHandleW(nullptr);auto resource=FindResourceW(module,MAKEINTRESOURCEW(id),RT_RCDATA);
    if(!resource)throw std::runtime_error("Bridge resource missing");
    auto handle=LoadResource(module,resource);auto data=LockResource(handle);auto size=SizeofResource(module,resource);
    if(!data||!size)throw std::runtime_error("Bridge resource empty");write_new(path,data,size);
}
inline wnn_registration_result submit(struct wnn_registration* context,unsigned target,unsigned pos,
                                      const std::wstring& reading,const std::wstring& surface) {
    wnn_registration_result result{WNN_REG_SYNC_UNAVAILABLE,0,-1,0,0};
    try {
        wnn_registration_target info{};
        if(!wnn_registration_target_info(context,target,&info)||strcmp(info.id,"ud")||strncmp(info.server,"127.0.0.1:",10)
            ||pos>=wnn_registration_pos_count(context,target))return result;
        const auto position=wnn_registration_pos(context,target,pos);
        if(!position.name)return result;
        const auto user=wsl_user_argument(utf16(info.user));
        wchar_t appdata[32768],profile[32768],windows[32768],computer[256];DWORD chars=256;
        if(!GetEnvironmentVariableW(L"APPDATA",appdata,32768)||!GetEnvironmentVariableW(L"USERPROFILE",profile,32768)
            ||!GetWindowsDirectoryW(windows,32768)||!GetComputerNameW(computer,&chars))return result;
        const auto id=uuid();auto folder=std::filesystem::path(appdata)/L"wnn-win-ime"/L"registration-requests"/id;
        std::filesystem::create_directories(folder.parent_path());if(!std::filesystem::create_directory(folder))return result;
        auto path=folder/L"request.json";auto json=request(id,computer,info,position.name,reading,surface);
        write_new(path,json.data(),static_cast<DWORD>(json.size()));
        extract(201,folder/L"run-registration.py");extract(202,folder/L"wnn-ime-register.el");
        auto wsl=std::filesystem::path(windows)/L"System32"/L"wsl.exe";BOOL wow=FALSE;
        if(IsWow64Process(GetCurrentProcess(),&wow)&&wow)wsl=std::filesystem::path(windows)/L"Sysnative"/L"wsl.exe";
        auto server_file=std::filesystem::path(profile)/L"emacsserver"/L"server";
        const auto args=argument(wsl.wstring())+L" --distribution Ubuntu-24.04 --user "+user
            +L" --exec python3 -I -B "+argument(linux_path((folder/L"run-registration.py").wstring()))
            +L" "+argument(linux_path(path.wstring()))+L" "+argument(linux_path(server_file.wstring()));
        SECURITY_ATTRIBUTES attributes{sizeof(attributes),nullptr,TRUE};
        broker::Handle null(CreateFileW(L"NUL",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,&attributes,OPEN_EXISTING,0,nullptr));
        if(!null.valid())return result;
        STARTUPINFOEXW start{};start.StartupInfo.cb=sizeof(start);
        start.StartupInfo.dwFlags=STARTF_USESTDHANDLES;
        start.StartupInfo.hStdInput=start.StartupInfo.hStdOutput=start.StartupInfo.hStdError=null.value;
        SIZE_T bytes=0;InitializeProcThreadAttributeList(nullptr,1,0,&bytes);
        std::vector<BYTE> storage(bytes);start.lpAttributeList=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if(!InitializeProcThreadAttributeList(start.lpAttributeList,1,0,&bytes))return result;
        const BOOL restricted=UpdateProcThreadAttribute(start.lpAttributeList,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,&null.value,sizeof(HANDLE),nullptr,nullptr);
        PROCESS_INFORMATION process{};std::wstring command=args;
        const BOOL launched=restricted&&CreateProcessW(wsl.c_str(),command.data(),nullptr,nullptr,TRUE,
            CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&start.StartupInfo,&process);
        DeleteProcThreadAttributeList(start.lpAttributeList);
        if(!launched)return result;
        broker::Handle child(process.hProcess),thread(process.hThread);
        result.status=WNN_REG_UNKNOWN;
        if(WaitForSingleObject(child.value,45000)!=WAIT_OBJECT_0){TerminateProcess(child.value,1);return result;}
        DWORD exit=99;if(!GetExitCodeProcess(child.value,&exit))return result;
        if(exit==0){result.status=WNN_REG_SAVED;result.body_saved=1;}
        else if(exit==10){result.status=WNN_REG_SYNC_PENDING;result.body_saved=1;}
        else if(exit==12||exit==13)result.status=WNN_REG_SYNC_UNAVAILABLE;
        return result;
    }catch(...){return result;}
}
}
