// SPDX-License-Identifier: LGPL-2.1-or-later
#include <windows.h>
#include <tlhelp32.h>
#include <filesystem>
#include <vector>
#include <string>
#include <cstdio>
#include <thread>
#include <future>
namespace {
struct ProbeLock {
    HANDLE value=CreateMutexW(nullptr,FALSE,L"Local\\WnnTerminalThreadProbe-v1");
    bool locked=value && WaitForSingleObject(value,0)==WAIT_OBJECT_0;
    ~ProbeLock(){if(locked)ReleaseMutex(value);if(value)CloseHandle(value);}
};
LRESULT CALLBACK self_window_proc(HWND window,UINT message,WPARAM wparam,LPARAM lparam){
    if(message==WM_DESTROY)PostQuitMessage(0);
    return DefWindowProcW(window,message,wparam,lparam);
}
bool permitted_image(const std::filesystem::path& path) {
    const auto name=path.filename();
    bool permitted=!_wcsicmp(name.c_str(),L"WindowsTerminal.exe");
#ifdef WNN_TEST_TARGET
    // 自作試験アプリだけを追加許可。実行パス・ユーザー・session照合は別途必須。
    permitted=permitted || !_wcsicmp(name.c_str(),L"wnn_terminal_thread_target.exe")
        || !_wcsicmp(name.c_str(),L"wnn_input_host.exe");
#endif
    return permitted;
}
struct Search {DWORD pid;HWND window=nullptr;};
BOOL CALLBACK find_window(HWND window,LPARAM data) {
    auto& found=*reinterpret_cast<Search*>(data);DWORD pid=0;GetWindowThreadProcessId(window,&pid);
    wchar_t name[128]{};GetClassNameW(window,name,128);
    bool allowed=!_wcsicmp(name,L"CASCADIA_HOSTING_WINDOW_CLASS");
    bool visible=IsWindowVisible(window)!=FALSE;
#ifdef WNN_TEST_TARGET
    if(!_wcsicmp(name,L"WnnThreadProbeTarget")){allowed=true;visible=true;}
    if(!_wcsicmp(name,L"WnnInputTestHost"))allowed=true;
#endif
    if(pid==found.pid)std::wprintf(L"TARGET_WINDOW class=%ls visible=%d allowed=%d\n",name,IsWindowVisible(window),allowed);
    if(pid==found.pid && visible && allowed){found.window=window;return FALSE;}
    return TRUE;
}
bool same_user(HANDLE target) {
    HANDLE mine=nullptr,other=nullptr;
    if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&mine))return false;
    if(!OpenProcessToken(target,TOKEN_QUERY,&other)){CloseHandle(mine);return false;}
    DWORD a=0,b=0;GetTokenInformation(mine,TokenUser,nullptr,0,&a);GetTokenInformation(other,TokenUser,nullptr,0,&b);
    std::vector<BYTE> first(a),second(b);
    bool equal=a && b && GetTokenInformation(mine,TokenUser,first.data(),a,&a) && GetTokenInformation(other,TokenUser,second.data(),b,&b)
        && EqualSid(reinterpret_cast<TOKEN_USER*>(first.data())->User.Sid,reinterpret_cast<TOKEN_USER*>(second.data())->User.Sid);
    CloseHandle(mine);CloseHandle(other);return equal;
}
int read_window(HWND window,const wchar_t* output,bool direct_test=false) {
    ProbeLock lock;
    if(!lock.locked)return 16;
    if(!window || GetFileAttributesW(output)!=INVALID_FILE_ATTRIBUTES)return 10;
    DWORD pid=0;const DWORD thread=GetWindowThreadProcessId(window,&pid);
    wchar_t path[32768]{};const DWORD n=GetModuleFileNameW(nullptr,path,32768);
    if(!n||n>=32768)return 11;
    const auto dll=std::filesystem::path(path).parent_path()/L"wnn_terminal_thread_hook.dll";
    HMODULE module=LoadLibraryExW(dll.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
    if(!module){std::printf("HOOK_DLL_LOAD_FAILED error=%lu\n",GetLastError());return 12;}
    using SetTarget=BOOL(WINAPI*)(DWORD,DWORD,const wchar_t*);
    const auto set=reinterpret_cast<SetTarget>(GetProcAddress(module,"WnnSetProbeTarget"));
    const auto callback=reinterpret_cast<HOOKPROC>(GetProcAddress(module,"WnnReadThreadState"));
    if(!set||!callback||!set(pid,thread,output)){FreeLibrary(module);return 13;}
    if(direct_test){
        CWPSTRUCT message{0,0x574e4e0f,RegisterWindowMessageW(L"WnnWinIme.TerminalReadOnlyProbe.v1"),window};
        callback(HC_ACTION,0,reinterpret_cast<LPARAM>(&message));
        FreeLibrary(module);
        return GetFileAttributesW(output)!=INVALID_FILE_ATTRIBUTES?0:17;
    }
    HHOOK hook=SetWindowsHookExW(WH_CALLWNDPROC,callback,pid==GetCurrentProcessId()?nullptr:module,thread);
    if(!hook){std::printf("THREAD_HOOK_FAILED error=%lu\n",GetLastError());FreeLibrary(module);return 14;}
    DWORD_PTR result=0;
    const BOOL sent=SendMessageTimeoutW(window,RegisterWindowMessageW(L"WnnWinIme.TerminalReadOnlyProbe.v1"),0x574e4e0f,0,SMTO_ABORTIFHUNG,5000,&result)!=0;
    const DWORD error=sent?0:GetLastError();
    bool module_seen=false;
    HANDLE modules=CreateToolhelp32Snapshot(TH32CS_SNAPMODULE,pid);
    if(modules!=INVALID_HANDLE_VALUE){
        MODULEENTRY32W entry{};entry.dwSize=sizeof(entry);
        if(Module32FirstW(modules,&entry))do{if(!_wcsicmp(entry.szModule,L"wnn_terminal_thread_hook.dll")){module_seen=true;break;}}while(Module32NextW(modules,&entry));
        CloseHandle(modules);
    }
    std::printf("HOOK_TARGET_MODULE_LOADED=%d\n",module_seen);
    const BOOL removed=UnhookWindowsHookEx(hook);
    using State=void(WINAPI*)(DWORD*);
    auto state=reinterpret_cast<State>(GetProcAddress(module,"WnnProbeState"));
    DWORD values[6]{};if(state)state(values);
    std::printf("HOOK_STATE entries=%lu matched=%lu captured=%lu write_error=%lu target_pid=%lu target_thread=%lu\n",values[0],values[1],values[2],values[3],values[4],values[5]);
    FreeLibrary(module);
    std::printf("THREAD_SNAPSHOT pid=%lu thread=%lu sent=%d removed=%d error=%lu\n",pid,thread,sent,removed,error);
    return sent && removed && GetFileAttributesW(output)!=INVALID_FILE_ATTRIBUTES?0:15;
}
}
int wmain(int argc,wchar_t**argv) {
    if(argc==2 && std::wstring(argv[1])==L"--test-target-names"){
        if(!permitted_image(L"C:\\fixture\\WindowsTerminal.exe")
            || permitted_image(L"C:\\fixture\\random.exe")
            || permitted_image(L"C:\\fixture\\wnn_input_host.exe.other"))return 40;
#ifdef WNN_TEST_TARGET
        if(!permitted_image(L"C:\\fixture\\wnn_input_host.exe")
            || !permitted_image(L"C:\\fixture\\WNN_INPUT_HOST.EXE")
            || !permitted_image(L"C:\\fixture\\wnn_terminal_thread_target.exe"))return 41;
#else
        if(permitted_image(L"C:\\fixture\\wnn_input_host.exe")
            || permitted_image(L"C:\\fixture\\wnn_terminal_thread_target.exe"))return 42;
#endif
        std::puts("THREAD_PROBE_TARGET_NAMES_OK");return 0;
    }

    if(argc==3 && std::wstring(argv[1])==L"--test-callback"){
        WNDCLASSW type{};type.lpfnWndProc=DefWindowProcW;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"WnnCallbackTest";
        if(!RegisterClassW(&type))return 20;
        HWND window=CreateWindowW(type.lpszClassName,L"",0,0,0,0,0,nullptr,nullptr,type.hInstance,nullptr);
        int result=read_window(window,argv[2],true);if(window)DestroyWindow(window);return result;
    }
    if(argc==3 && std::wstring(argv[1])==L"--self-test"){
        std::promise<HWND> ready;auto result_window=ready.get_future();
        std::thread thread([&ready]{
            const HINSTANCE instance=GetModuleHandleW(nullptr);
            WNDCLASSW type{};type.lpfnWndProc=self_window_proc;type.hInstance=instance;type.lpszClassName=L"WnnThreadProbeSelfTest";
            if(!RegisterClassW(&type)){ready.set_value(nullptr);return;}
            HWND window=CreateWindowW(type.lpszClassName,L"",0,0,0,0,0,nullptr,nullptr,instance,nullptr);
            ready.set_value(window);
            if(!window)return;
            MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}
        });
        HWND window=result_window.get();
        int result=window?read_window(window,argv[2]):21;
        if(window)SendMessageW(window,WM_CLOSE,0,0);
        thread.join();return result;
    }
    if(argc!=4)return 64;
    wchar_t* end=nullptr;const unsigned long parsed=wcstoul(argv[1],&end,10);
    if(!parsed||!end||*end)return 64;
    const DWORD pid=parsed;
    if(!permitted_image(argv[2])){
        std::puts("TARGET_IMAGE_NOT_PERMITTED");return 64;
    }
    HANDLE process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if(!process)return 30;
    wchar_t actual[32768]{};DWORD length=32768;
    DWORD own_session=0,target_session=0;
    const bool valid=QueryFullProcessImageNameW(process,0,actual,&length) && !_wcsicmp(actual,argv[2]) && same_user(process)
        && ProcessIdToSessionId(GetCurrentProcessId(),&own_session) && ProcessIdToSessionId(pid,&target_session) && own_session==target_session;
    CloseHandle(process);
    if(!valid){std::wprintf(L"TARGET_GUARD_REJECTED actual=%ls expected=%ls session=%lu/%lu\n",actual,argv[2],own_session,target_session);return 31;}
    Search found{pid};EnumWindows(find_window,reinterpret_cast<LPARAM>(&found));
    if(!found.window){
        HANDLE threads=CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD,0);
        if(threads!=INVALID_HANDLE_VALUE){
            THREADENTRY32 entry{};entry.dwSize=sizeof(entry);
            if(Thread32First(threads,&entry))do{
                if(entry.th32OwnerProcessID==pid)EnumThreadWindows(entry.th32ThreadID,find_window,reinterpret_cast<LPARAM>(&found));
                if(found.window)break;
            }while(Thread32Next(threads,&entry));
            CloseHandle(threads);
        }
    }
    if(!found.window){std::printf("TARGET_WINDOW_NOT_FOUND pid=%lu\n",pid);return 32;}
    SetForegroundWindow(found.window);
    Sleep(150);
    GUITHREADINFO info{};info.cbSize=sizeof(info);
    HWND window=found.window;
    if(GetGUIThreadInfo(GetWindowThreadProcessId(found.window,nullptr),&info) && info.hwndFocus){
        DWORD focused_pid=0;GetWindowThreadProcessId(info.hwndFocus,&focused_pid);
        if(focused_pid==pid)window=info.hwndFocus;
    }
    return read_window(window,argv[3]);
}
