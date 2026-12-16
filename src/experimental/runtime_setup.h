// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "broker_runtime.h"
#include "runtime_access.h"
#include "ids.h"
#include <bcrypt.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
namespace wnn::broker {
inline void setup_require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
struct RegistryKey {
    HKEY value=nullptr;
    ~RegistryKey(){if(value)RegCloseKey(value);}
    RegistryKey()=default;RegistryKey(const RegistryKey&)=delete;
    void open(const std::wstring& path,bool create) {
        auto error=create?RegCreateKeyExW(HKEY_CURRENT_USER,path.c_str(),0,nullptr,0,KEY_QUERY_VALUE|KEY_SET_VALUE|KEY_WOW64_64KEY,nullptr,&value,nullptr)
            :RegOpenKeyExW(HKEY_CURRENT_USER,path.c_str(),0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&value);
        setup_require(error==ERROR_SUCCESS,"Runtime registry unavailable");
    }
};
struct RegistryBackup {
    bool exists=false;DWORD type=0;std::vector<BYTE> data;
    RegistryBackup(HKEY key,const wchar_t* name) {
        DWORD size=0;auto error=RegQueryValueExW(key,name,nullptr,&type,nullptr,&size);
        if(error==ERROR_FILE_NOT_FOUND)return;
        setup_require(error==ERROR_SUCCESS&&size<=65536,"Cannot snapshot runtime setting");data.resize(size);
        setup_require(RegQueryValueExW(key,name,nullptr,&type,data.data(),&size)==ERROR_SUCCESS&&size==data.size(),"Cannot snapshot runtime data");exists=true;
    }
    bool restore(HKEY key,const wchar_t* name)const {
        const auto error=exists?RegSetValueExW(key,name,0,type,data.data(),static_cast<DWORD>(data.size())):RegDeleteValueW(key,name);
        return error==ERROR_SUCCESS||(!exists&&error==ERROR_FILE_NOT_FOUND);
    }
};
inline std::wstring runtime_hash(const std::wstring& path) {
    BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE context=nullptr;
    setup_require(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0,"Runtime SHA256 provider");
    try {
        setup_require(BCryptCreateHash(algorithm,&context,nullptr,0,nullptr,0,0)>=0,"Runtime SHA256 context");
        std::ifstream file(std::filesystem::path(path),std::ios::binary);setup_require(file.good(),"Runtime file missing");char buffer[65536];
        while(file.read(buffer,sizeof(buffer))||file.gcount())setup_require(BCryptHashData(context,reinterpret_cast<PUCHAR>(buffer),static_cast<ULONG>(file.gcount()),0)>=0,"Runtime hash failed");
        setup_require(file.eof(),"Runtime file read failed");BYTE digest[32];
        setup_require(BCryptFinishHash(context,digest,sizeof(digest),0)>=0,"Runtime hash finish failed");
        std::wstring result;for(auto c:digest){result+=L"0123456789abcdef"[c>>4];result+=L"0123456789abcdef"[c&15];}
        BCryptDestroyHash(context);BCryptCloseAlgorithmProvider(algorithm,0);return result;
    }catch(...){if(context)BCryptDestroyHash(context);BCryptCloseAlgorithmProvider(algorithm,0);throw;}
}
inline std::wstring machine_tip_path() {
    HKEY key=nullptr;const auto error=RegOpenKeyExW(HKEY_LOCAL_MACHINE,L"Software\\Classes\\CLSID\\{AEBDC380-DA2D-4D0D-A970-81824437D2A1}\\InprocServer32",0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&key);
    if(error!=ERROR_SUCCESS)return {};
    wchar_t value[32768]{};DWORD type=0,size=sizeof(value);
    const auto read=RegQueryValueExW(key,nullptr,nullptr,&type,reinterpret_cast<BYTE*>(value),&size);RegCloseKey(key);
    if(read!=ERROR_SUCCESS||type!=REG_SZ||size<2||size%2||value[size/2-1])return {};
    return std::wstring(value,size/2-1);
}
inline std::wstring installed_broker() {
    const auto tip=std::filesystem::path(machine_tip_path());
    if(_wcsicmp(tip.filename().c_str(),L"wnn_experimental_ime.dll"))return {};
    return (tip.parent_path()/L"wnn_broker.exe").wstring();
}
inline bool protected_runtime_path(const std::wstring& executable) {
    wchar_t programFiles[32768]{};const auto length=GetEnvironmentVariableW(L"ProgramFiles",programFiles,32768);
    if(!length||length>=32768)return false;
    const std::filesystem::path file(executable),folder=file.parent_path();
    if(file.filename()!=L"wnn_broker.exe"||!file.is_absolute()||executable.find_first_of(L"\"\r\n")!=executable.npos)return false;
    const auto development=std::filesystem::path(programFiles)/L"WnnWinImeExperimental";
    const auto product=std::filesystem::path(programFiles)/L"TamagoForWindows"/L"versions";
    const bool dev=valid_generation(folder.filename().wstring())&&_wcsicmp(folder.parent_path().c_str(),development.c_str())==0;
    const bool normal=folder.filename()==L"x64"&&valid_generation(folder.parent_path().filename().wstring())&&_wcsicmp(folder.parent_path().parent_path().c_str(),product.c_str())==0;
    if(!dev&&!normal)return false;
    // The executable and every directory below Program Files must be real files.
    auto path=file;
    while(path!=path.root_path()) {
        const auto attributes=GetFileAttributesW(path.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES||(attributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
        if(_wcsicmp(path.c_str(),programFiles)==0)return true;
        path=path.parent_path();
    }
    return false;
}
inline RuntimeBinding binding_for(const std::wstring& executable) {
    const auto folder=std::filesystem::path(executable).parent_path();
    const auto broker=runtime_hash(executable),backend=runtime_hash((folder/L"wnn_backend.exe").wstring()),registration=runtime_hash((folder/L"wnn_word_register.exe").wstring());
    // Hash an in-memory identity; no temporary file or user input is involved.
    auto identity=executable;for(auto& c:identity)c=static_cast<wchar_t>(towlower(c));identity+=L"\n"+broker+L"\n"+backend+L"\n"+registration;
    BCRYPT_ALG_HANDLE algorithm=nullptr;BYTE digest[32];
    setup_require(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0,"Generation provider");
    const auto result=BCryptHash(algorithm,nullptr,0,reinterpret_cast<PUCHAR>(identity.data()),static_cast<ULONG>(identity.size()*2),digest,sizeof(digest));BCryptCloseAlgorithmProvider(algorithm,0);
    setup_require(result>=0,"Generation hash failed");std::wstring generation;
    for(auto c:digest){generation+=L"0123456789abcdef"[c>>4];generation+=L"0123456789abcdef"[c&15];}
    return {executable,std::move(generation)};
}
inline void commit_runtime(const RuntimeBinding& binding,const std::wstring& settingsPath,const std::wstring& runPath,
                           const std::function<bool()>& start,bool test=false) {
    if(test)setup_require(settingsPath.find(L"Software\\wnn-win-ime-test\\native-setup\\")==0&&runPath==settingsPath+L"\\Run","Private runtime test key required");
    else setup_require(settingsPath==WNN_LEARNING_KEY&&runPath==L"Software\\Microsoft\\Windows\\CurrentVersion\\Run","Invalid runtime setup key");
    setup_require(valid_generation(binding.generation),"Invalid runtime generation");
    RegistryKey settings,run;settings.open(settingsPath,true);run.open(runPath,true);
    RegistryBackup previous(settings.value,L"BrokerRuntime"),previousRun(run.value,L"TamagoForWindowsBroker");
    auto packed=binding.generation;packed.push_back(0);packed+=binding.executable;packed.push_back(0);packed.push_back(0);
    const auto command=L"\""+binding.executable+L"\" --start";
    try {
        setup_require(RegSetValueExW(settings.value,L"BrokerRuntime",0,REG_MULTI_SZ,reinterpret_cast<const BYTE*>(packed.data()),static_cast<DWORD>(packed.size()*2))==ERROR_SUCCESS,"Cannot bind runtime");
        setup_require(RegSetValueExW(run.value,L"TamagoForWindowsBroker",0,REG_SZ,reinterpret_cast<const BYTE*>(command.c_str()),static_cast<DWORD>((command.size()+1)*2))==ERROR_SUCCESS,"Cannot save runtime startup");
        if(!test)setup_require(allow_runtime_settings_read()==ERROR_SUCCESS,"Cannot grant input settings read access");
        setup_require(start(),"Runtime startup/readiness failed");
    }catch(...) {
        const bool bindingRestored=previous.restore(settings.value,L"BrokerRuntime");
        const bool runRestored=previousRun.restore(run.value,L"TamagoForWindowsBroker");
        const bool restored=bindingRestored&&runRestored;
        if(!restored)throw std::runtime_error("Runtime setup failed and settings rollback failed");throw;
    }
}
inline void configure_installed_runtime(const std::wstring& executable) {
    setup_require(normal_runtime_context(),"Use the ordinary desktop account without elevation");
    setup_require(protected_runtime_path(executable)&&_wcsicmp(installed_broker().c_str(),executable.c_str())==0,"Runtime must match the installed x64 IME");
    const auto binding=binding_for(executable);
    commit_runtime(binding,WNN_LEARNING_KEY,L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",[&] {
        if(!start_runtime())return false;
        Identity who;Handle pipe;return current_identity(who)&&connect_runtime(pipe,who,GetTickCount64()+5000);
    });
}
inline bool configure_user_runtime() {
    if(!normal_runtime_context())return false;
    const auto executable=installed_broker();if(!protected_runtime_path(executable))return false;
    auto command=L"\""+executable+L"\" --configure";STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
    if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child))return false;
    Handle process(child.hProcess),thread(child.hThread);DWORD exit=1;
    if(WaitForSingleObject(process.value,10000)!=WAIT_OBJECT_0){TerminateProcess(process.value,ERROR_TIMEOUT);return false;}
    return GetExitCodeProcess(process.value,&exit)&&exit==0;
}
}
