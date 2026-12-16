// SPDX-License-Identifier: LGPL-2.1-or-later
#include <windows.h>
#include <msctf.h>
#include <wrl/client.h>
#include <sstream>
#include <iomanip>
#include <string>
#include "experimental/ids.h"
#include "experimental/shortcut_settings.h"
using Microsoft::WRL::ComPtr;
#pragma data_seg(".wnn")
DWORD requested_pid=0;
DWORD requested_thread=0;
UINT requested_message=0;
wchar_t requested_file[MAX_PATH]=L"";
volatile LONG captured=0;
volatile LONG hook_entries=0,hook_matches=0,save_error=0;
#pragma data_seg()
#pragma comment(linker,"/SECTION:.wnn,RWS")
namespace {
constexpr WPARAM request_marker=0x574e4e0f;
void status(std::ostream& out,const char* name,HRESULT hr) {
    out<<",\""<<name<<"\":\"0x"<<std::hex<<std::setw(8)<<std::setfill('0')<<static_cast<unsigned long>(hr)<<std::dec<<'"';
}
std::string guid(REFGUID id) {
    wchar_t text[40]{};StringFromGUID2(id,text,40);
    std::string value;for(wchar_t c:text){if(!c)break;value+=static_cast<char>(c);}return value;
}
void compartment(std::ostream& out,IUnknown* object,REFGUID id,const char* name) {
    ComPtr<ITfCompartmentMgr> manager;ComPtr<IEnumGUID> items;
    HRESULT hr=object?object->QueryInterface(IID_PPV_ARGS(&manager)):E_FAIL;
    if(SUCCEEDED(hr))hr=manager->EnumCompartments(&items);
    bool exists=false;GUID item{};ULONG count=0;
    while(items && items->Next(1,&item,&count)==S_OK){if(IsEqualGUID(item,id)){exists=true;break;}}
    out<<",\""<<name<<"\":{\"present\":"<<(exists?"true":"false");
    if(exists){
        ComPtr<ITfCompartment> value;
        hr=manager->GetCompartment(id,&value);
        VARIANT data{};VariantInit(&data);
        if(SUCCEEDED(hr))hr=value->GetValue(&data);
        status(out,"hr",hr);
        if(SUCCEEDED(hr) && data.vt==VT_I4)out<<",\"value\":"<<data.lVal;
        else if(SUCCEEDED(hr) && data.vt==VT_BOOL)out<<",\"value\":"<<(data.boolVal?1:0);
        else out<<",\"value\":null";
        VariantClear(&data);
    }else status(out,"enumeration_hr",hr);
    out<<'}';
}
std::string snapshot() {
    std::ostringstream out;
    out<<"{\"version\":1,\"pid\":"<<GetCurrentProcessId()<<",\"thread\":"<<GetCurrentThreadId();
    out<<",\"wnn_module_loaded\":"<<(GetModuleHandleW(L"wnn_experimental_ime.dll")?"true":"false");
    const auto shortcuts=wnn::shortcuts::read();
    const auto process=wnn::shortcuts::basename(wnn::shortcuts::process_path());
    const bool terminal=wnn::shortcuts::same(process,L"WindowsTerminal.exe")||wnn::shortcuts::same(process,L"OpenConsole.exe");
    HKEY settings=nullptr;DWORD raw=0,type=0,size=sizeof(raw);
    const auto opened=RegOpenKeyExW(HKEY_CURRENT_USER,WNN_LEARNING_KEY,0,KEY_QUERY_VALUE,&settings);
    const auto queried=settings?RegQueryValueExW(settings,L"CtrlBackslashExclusions",nullptr,&type,reinterpret_cast<BYTE*>(&raw),&size):opened;
    if(settings)RegCloseKey(settings);
    out<<",\"backslash\":{\"terminal_process\":"<<(terminal?"true":"false")
       <<",\"open_error\":"<<opened<<",\"query_error\":"<<queried
       <<",\"type\":"<<type<<",\"size\":"<<size<<",\"raw_exclusions\":"<<raw
       <<",\"effective_exclusions\":"<<shortcuts.excluded
       <<",\"pass_through_here\":"<<(wnn::shortcuts::pass_through_here(shortcuts)?"true":"false")<<'}';
    // 自作試験アプリの編集欄だけ。本文を読まず、長さと選択位置を比較用に採る。
    HWND focus=GetFocus();wchar_t host_class[64]{},edit_class[64]{};
    GetClassNameW(GetAncestor(focus,GA_ROOT),host_class,64);
    GetClassNameW(focus,edit_class,64);
    const bool plain=!_wcsicmp(edit_class,L"Edit");
    const bool rich=!_wcsicmp(edit_class,L"RichEdit50W");
    if(!_wcsicmp(host_class,L"WnnInputTestHost")&&(plain||rich)){
        DWORD first=0,last=0;
        SendMessageW(focus,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));
        out<<",\"native_edit\":{\"kind\":\""<<(plain?"edit":"richedit")
           <<"\",\"length\":"<<SendMessageW(focus,WM_GETTEXTLENGTH,0,0)
           <<",\"selection_start\":"<<first<<",\"selection_end\":"<<last
           <<",\"text_recorded\":false}";
    }
    const HMODULE msctf=GetModuleHandleW(L"msctf.dll");
    using GetManager=HRESULT(WINAPI*)(ITfThreadMgr**);
    const auto get=msctf?reinterpret_cast<GetManager>(GetProcAddress(msctf,"TF_GetThreadMgr")):nullptr;
    ComPtr<ITfThreadMgr> manager;
    const HRESULT manager_hr=get?get(&manager):HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
    status(out,"existing_manager_hr",manager_hr);
    out<<",\"manager_present\":"<<(manager?"true":"false");
    if(manager){
        ComPtr<ITfThreadMgrEx> extended;
        HRESULT hr=manager.As(&extended);DWORD flags=0;
        if(SUCCEEDED(hr))hr=extended->GetActiveFlags(&flags);
        status(out,"active_flags_hr",hr);out<<",\"active_flags\":"<<flags;
        BOOL focused=FALSE;hr=manager->IsThreadFocus(&focused);
        status(out,"is_thread_focus_hr",hr);out<<",\"is_thread_focus\":"<<(focused?"true":"false");
        ComPtr<ITfInputProcessorProfileMgr> profiles;
        hr=CoCreateInstance(CLSID_TF_InputProcessorProfiles,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&profiles));
        TF_INPUTPROCESSORPROFILE active{};
        if(SUCCEEDED(hr))hr=profiles->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD,&active);
        status(out,"active_profile_hr",hr);
        if(SUCCEEDED(hr)){
            out<<",\"active_profile\":{\"clsid\":\""<<guid(active.clsid)<<"\",\"profile\":\""<<guid(active.guidProfile)
                <<"\",\"language\":"<<active.langid<<",\"caps\":"<<active.dwCaps<<",\"flags\":"<<active.dwFlags
                <<",\"is_wnn\":"<<(IsEqualGUID(active.clsid,kWnnClsid)?"true":"false")<<'}';
        }
        compartment(out,manager.Get(),GUID_COMPARTMENT_KEYBOARD_OPENCLOSE,"keyboard_open");
        compartment(out,manager.Get(),GUID_COMPARTMENT_KEYBOARD_INPUTMODE_CONVERSION,"conversion_mode");
        ComPtr<ITfDocumentMgr> document;ComPtr<ITfContext> context;
        hr=manager->GetFocus(&document);status(out,"focused_document_hr",hr);
        out<<",\"focused_document_present\":"<<(document?"true":"false");
        hr=document?document->GetTop(&context):E_FAIL;status(out,"context_hr",hr);
        out<<",\"context_present\":"<<(context?"true":"false");
        if(context){
            TF_STATUS document_status{};hr=context->GetStatus(&document_status);
            status(out,"context_status_hr",hr);
            out<<",\"context_static\":"<<document_status.dwStaticFlags<<",\"context_dynamic\":"<<document_status.dwDynamicFlags;
            compartment(out,context.Get(),GUID_COMPARTMENT_KEYBOARD_DISABLED,"keyboard_disabled");
            compartment(out,context.Get(),GUID_COMPARTMENT_EMPTYCONTEXT,"empty_context");
            ComPtr<ITfContextView> view;HWND window=nullptr;
            hr=context->GetActiveView(&view);if(SUCCEEDED(hr))hr=view->GetWnd(&window);
            status(out,"context_window_hr",hr);out<<",\"context_window\":\""<<window<<'"';
        }
    }
    out<<",\"profile_activated\":false,\"registration_changed\":false,\"keys_recorded\":false}";
    return out.str();
}
void save(const std::string& value) {
    HANDLE file=CreateFileW(requested_file,GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE){save_error=GetLastError();return;}
    DWORD written=0;WriteFile(file,value.data(),static_cast<DWORD>(value.size()),&written,nullptr);CloseHandle(file);
}
}
extern "C" __declspec(dllexport) BOOL WINAPI WnnSetProbeTarget(DWORD pid,DWORD thread,const wchar_t* file) {
    if(!pid||!thread||!file||wcslen(file)>=MAX_PATH)return FALSE;
    requested_message=RegisterWindowMessageW(L"WnnWinIme.TerminalReadOnlyProbe.v1");
    if(!requested_message)return FALSE;
    hook_entries=0;hook_matches=0;save_error=0;
    requested_pid=pid;requested_thread=thread;wcscpy_s(requested_file,file);InterlockedExchange(&captured,0);return TRUE;
}
extern "C" __declspec(dllexport) LRESULT CALLBACK WnnReadThreadState(int code,WPARAM wparam,LPARAM lparam) {
    InterlockedIncrement(&hook_entries);
    if(code==HC_ACTION && requested_pid==GetCurrentProcessId() && requested_thread==GetCurrentThreadId()){
        const auto message=reinterpret_cast<const CWPSTRUCT*>(lparam);
        if(message && message->message==requested_message && message->wParam==request_marker && InterlockedCompareExchange(&captured,1,0)==0){
            InterlockedIncrement(&hook_matches);
            try{save(snapshot());}catch(...){save("{\"error\":\"capture-exception\"}");}
        }
    }
    return CallNextHookEx(nullptr,code,wparam,lparam);
}

extern "C" __declspec(dllexport) void WINAPI WnnProbeState(DWORD* values) {
    values[0]=hook_entries;values[1]=hook_matches;values[2]=captured;values[3]=save_error;values[4]=requested_pid;values[5]=requested_thread;
}
