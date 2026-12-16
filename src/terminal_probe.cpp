// SPDX-License-Identifier: LGPL-2.1-or-later
#include <windows.h>
#include <tlhelp32.h>
#include <msctf.h>
#include <wrl/client.h>
#include <cstdio>
#include <string>
#include <vector>
#include "experimental/ids.h"
using Microsoft::WRL::ComPtr;
namespace {
std::string quoted(const std::wstring& value) {
    const int n=WideCharToMultiByte(CP_UTF8,0,value.data(),static_cast<int>(value.size()),nullptr,0,nullptr,nullptr);
    std::string bytes(n,0),out="\"";
    if(n) WideCharToMultiByte(CP_UTF8,0,value.data(),static_cast<int>(value.size()),bytes.data(),n,nullptr,nullptr);
    for(unsigned char c:bytes) {
        if(c=='"' || c=='\\') {out+='\\';out+=static_cast<char>(c);}
        else if(c<32) {char escaped[7];sprintf_s(escaped,"\\u%04x",c);out+=escaped;}
        else out+=static_cast<char>(c);
    }
    return out+'"';
}
std::string guid(REFGUID value) {wchar_t s[40]{};StringFromGUID2(value,s,40);return quoted(s);}
void token(HANDLE process) {
    HANDLE t=nullptr;
    if(!OpenProcessToken(process,TOKEN_QUERY,&t)) {std::printf("{\"error\":%lu}",GetLastError());return;}
    DWORD got=0,container=0,access=0; TOKEN_ELEVATION elevation{};
    bool c=GetTokenInformation(t,TokenIsAppContainer,&container,sizeof(container),&got)!=0;
    bool e=GetTokenInformation(t,TokenElevation,&elevation,sizeof(elevation),&got)!=0;
    bool a=GetTokenInformation(t,TokenUIAccess,&access,sizeof(access),&got)!=0;
    GetTokenInformation(t,TokenIntegrityLevel,nullptr,0,&got);
    std::vector<BYTE> bytes(got);DWORD integrity=0;
    if(got && GetTokenInformation(t,TokenIntegrityLevel,bytes.data(),got,&got)) {
        auto label=reinterpret_cast<TOKEN_MANDATORY_LABEL*>(bytes.data());
        const auto count=*GetSidSubAuthorityCount(label->Label.Sid);
        if(count) integrity=*GetSidSubAuthority(label->Label.Sid,count-1);
    }
    CloseHandle(t);
    std::printf("{\"app_container\":%s,\"elevated\":%s,\"ui_access\":%s,\"integrity_rid\":%lu}",
        c ? (container ? "true":"false") : "null",e ? (elevation.TokenIsElevated ? "true":"false") : "null",a ? (access ? "true":"false") : "null",integrity);
}
void process(DWORD pid) {
    std::printf("{\"pid\":%lu,\"token\":",pid);
    HANDLE handle=OpenProcess(PROCESS_QUERY_INFORMATION,FALSE,pid);
    if(!handle) handle=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!handle) {std::printf("{\"error\":%lu}}",GetLastError());return;}
    token(handle);
    PROCESS_MITIGATION_BINARY_SIGNATURE_POLICY signature{};
    bool ok=GetProcessMitigationPolicy(handle,ProcessSignaturePolicy,&signature,sizeof(signature))!=0;
    std::printf(",\"microsoft_signed_only\":%s,\"store_signed_only\":%s}",ok ? (signature.MicrosoftSignedOnly ? "true":"false") : "null",ok ? (signature.StoreSignedOnly ? "true":"false") : "null");
    CloseHandle(handle);
}
void profile(const TF_INPUTPROCESSORPROFILE& p) {
    std::printf("{\"clsid\":%s,\"profile\":%s,\"language\":%u,\"type\":%lu,\"caps\":%lu,\"flags\":%lu,\"enabled\":%s,\"immersive\":%s,\"ui_element\":%s,\"systray\":%s}",
        guid(p.clsid).c_str(),guid(p.guidProfile).c_str(),p.langid,p.dwProfileType,p.dwCaps,p.dwFlags,
        (p.dwFlags & TF_IPP_FLAG_ENABLED) ? "true":"false",(p.dwCaps & TF_IPP_CAPS_IMMERSIVESUPPORT) ? "true":"false",
        (p.dwCaps & TF_IPP_CAPS_UIELEMENTENABLED) ? "true":"false",(p.dwCaps & TF_IPP_CAPS_SYSTRAYSUPPORT) ? "true":"false");
}
}
int wmain(int argc,wchar_t** argv) {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    if(argc==2 && std::wstring(argv[1])==L"--self-test") {
        if(quoted(L"a\\b\"\n")!="\"a\\\\b\\\"\\u000a\"") return 1;
        std::puts("TERMINAL_PROBE_SELF_TEST_OK");return 0;
    }
    if(argc!=1) return 64;
    const HRESULT init=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    if(FAILED(init)) return 1;
    std::printf("{\"version\":1,\"self\":");process(GetCurrentProcessId());
    HWND foreground=GetForegroundWindow();DWORD foreground_pid=0;
    const DWORD thread=GetWindowThreadProcessId(foreground,&foreground_pid);
    std::printf(",\"foreground\":{\"pid\":%lu,\"thread\":%lu,\"keyboard_layout\":\"%p\"}",foreground_pid,thread,GetKeyboardLayout(thread));
    ComPtr<ITfInputProcessorProfileMgr> profiles;
    HRESULT hr=CoCreateInstance(CLSID_TF_InputProcessorProfiles,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&profiles));
    TF_INPUTPROCESSORPROFILE p{};
    if(SUCCEEDED(hr)) hr=profiles->GetProfile(TF_PROFILETYPE_INPUTPROCESSOR,kWnnLang,kWnnClsid,kWnnProfile,nullptr,&p);
    std::printf(",\"wnn_profile_hr\":\"0x%08lx\",\"wnn_profile\":",static_cast<unsigned long>(hr));
    if(SUCCEEDED(hr))profile(p);else std::printf("null");
    hr=profiles ? profiles->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD,&p) : E_FAIL;
    std::printf(",\"probe_thread_active_hr\":\"0x%08lx\",\"probe_thread_active\":",static_cast<unsigned long>(hr));
    if(SUCCEEDED(hr))profile(p);else std::printf("null");
    ComPtr<ITfCategoryMgr> categories;ComPtr<IEnumGUID> values;
    hr=CoCreateInstance(CLSID_TF_CategoryMgr,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&categories));
    if(SUCCEEDED(hr))hr=categories->EnumCategoriesInItem(kWnnClsid,&values);
    std::printf(",\"categories_hr\":\"0x%08lx\",\"categories\":[",static_cast<unsigned long>(hr));
    GUID id{};ULONG got=0;bool first=true;
    while(values && values->Next(1,&id,&got)==S_OK && got==1) {std::printf("%s%s",first ? "":",",guid(id).c_str());first=false;}
    // Activate/ActivateProfileを呼ばず、このプロセスでCOMのクラス取得だけを確認する。
    ComPtr<IClassFactory> factory;
    hr=CoGetClassObject(kWnnClsid,CLSCTX_INPROC_SERVER,nullptr,IID_PPV_ARGS(&factory));
    std::printf("],\"class_factory_hr\":\"0x%08lx\",\"terminal_tokens\":[",static_cast<unsigned long>(hr));
    HANDLE snapshot=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);first=true;
    if(snapshot!=INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W entry{};entry.dwSize=sizeof(entry);
        if(Process32FirstW(snapshot,&entry)) do {
            if(_wcsicmp(entry.szExeFile,L"WindowsTerminal.exe") && _wcsicmp(entry.szExeFile,L"OpenConsole.exe"))continue;
            std::printf("%s",first ? "":",");first=false;process(entry.th32ProcessID);
        }while(Process32NextW(snapshot,&entry));
        CloseHandle(snapshot);
    }
    std::puts("],\"profile_activated\":false,\"settings_changed\":false,\"dictionary_files_opened\":false}");
    // DLLのクラス取得のみでModuleが存在し得る。プロセス終了までロードを保持する。
    factory.Reset();values.Reset();categories.Reset();profiles.Reset();CoUninitialize();return 0;
}
