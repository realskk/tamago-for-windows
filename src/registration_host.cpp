// SPDX-License-Identifier: LGPL-2.1-or-later
#include "experimental/registration_invocation.h"
#include "experimental/registration_shortcut.h"
#include <future>
#include <cstdio>
namespace b=wnn::broker;
namespace r=wnn::registration;
namespace {
HWND window=nullptr,edit=nullptr,label=nullptr;
b::Handle job,broker;
std::wstring endpoint;
std::future<DWORD> task;
std::wstring module() {wchar_t value[32768];auto count=GetModuleFileNameW(nullptr,value,32768);if(!count||count>=32768)throw std::runtime_error("Module path");return {value,count};}
bool begin_broker() {
    b::Identity who;if(!b::current_identity(who))return false;
    endpoint=b::endpoint(who)+L"-test-registration-preview-"+std::to_wstring(GetCurrentProcessId());
    job.value=CreateJobObjectW(nullptr,nullptr);if(!job.valid())return false;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};limits.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if(!SetInformationJobObject(job.value,JobObjectExtendedLimitInformation,&limits,sizeof(limits)))return false;
    const auto path=module();const auto executable=path.substr(0,path.find_last_of(L'\\')+1)+L"wnn_broker_test.exe";
    auto command=L"\""+executable+L"\" --serve-registration-preview \""+endpoint+L"\"";
    STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
    if(!CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW|CREATE_SUSPENDED,nullptr,nullptr,&startup,&child))return false;
    b::Handle thread(child.hThread);broker.value=child.hProcess;
    if(!AssignProcessToJobObject(job.value,broker.value)||ResumeThread(thread.value)==static_cast<DWORD>(-1)){TerminateProcess(broker.value,1);return false;}
    return true;
}
void invoke() {
    if(task.valid()&&task.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
    if(task.valid())task.get();
    DWORD start=0,end=0;SendMessageW(edit,EM_GETSEL,reinterpret_cast<WPARAM>(&start),reinterpret_cast<LPARAM>(&end));
    const auto length=GetWindowTextLengthW(edit);std::wstring text(length+1,0);GetWindowTextW(edit,text.data(),length+1);text.resize(length);
    if(start>=end||end>text.size()||!r::valid_text(text.substr(start,end-start),true)){SetWindowTextW(label,L"登録したい文字列を選択してください。");return;}
    r::Invocation request{window,text.substr(start,end-start)};
    SetWindowTextW(label,L"通常権限の窓口から、画面確認用の登録ダイアログを開きます…");
    task=std::async(std::launch::async,[request]{
        b::Identity who;if(!b::current_identity(who))return static_cast<DWORD>(ERROR_INVALID_DATA);
        b::Handle pipe;const auto deadline=GetTickCount64()+5000;
        while(!b::connect(pipe,endpoint,who)) {
            if(GetTickCount64()>=deadline)return static_cast<DWORD>(ERROR_TIMEOUT);Sleep(20);
        }
        return r::send_dialog(pipe,request,deadline);
    });
}
LRESULT CALLBACK procedure(HWND target,UINT message,WPARAM w,LPARAM l) {
    try {
        if(message==WM_CREATE) {
            window=target;
            auto control=[&](const wchar_t* type,const wchar_t* text,DWORD style,int y,int height) {
                auto child=CreateWindowExW(type==std::wstring(L"EDIT")?WS_EX_CLIENTEDGE:0,type,text,WS_CHILD|WS_VISIBLE|style,20,y,600,height,target,nullptr,GetModuleHandleW(nullptr),nullptr);
                SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);return child;
            };
            control(L"STATIC",L"選択語 → C-M-d → 単語登録画面 → 元の入力へ戻る、の確認です。\n実辞書・IME設定は変更しません。これは単独の試験アプリです。",0,18,56);
            edit=control(L"EDIT",L"試験単語",ES_AUTOHSCROLL|WS_TABSTOP,90,30);SendMessageW(edit,EM_SETLIMITTEXT,WNN_REG_TEXT_LIMIT,0);
            label=control(L"STATIC",L"選択済みの「試験単語」に対し、左Ctrl + 左Alt + 配列変換後の d を押してください。",0,145,80);
            SetTimer(target,1,30,nullptr);return 0;
        }
        if(message==WM_TIMER&&task.valid()&&task.wait_for(std::chrono::milliseconds(0))==std::future_status::ready) {
            const auto result=task.get();const auto text=result==ERROR_SUCCESS?L"登録画面へ渡しました。画面確認後、ここへ戻れるか確認してください。":L"画面を開けませんでした。error="+std::to_wstring(result);
            SetWindowTextW(label,text.c_str());return 0;
        }
        if(message==WM_DESTROY){KillTimer(target,1);PostQuitMessage(0);return 0;}
    }catch(...){if(label)SetWindowTextW(label,L"確認処理に失敗しました。この画面を閉じてください。");}
    return DefWindowProcW(target,message,w,l);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int show) {
    if(__argc==2&&std::wstring(__wargv[1])==L"--test") {
        r::Invocation request{reinterpret_cast<HWND>(static_cast<UINT_PTR>(0x1234)),L"日本語"},parsed;
        auto bytes=r::invocation(request);
        return bytes.size()%4==0&&r::parse_invocation(bytes,parsed)&&parsed.surface==request.surface?0:1;
    }
    if(__argc!=2||std::wstring(__wargv[1])!=L"--preview"||!b::normal_runtime_context())return 1;
    if(!begin_broker())return 1;
    WNDCLASSW type{};type.lpfnWndProc=procedure;type.hInstance=instance;type.lpszClassName=L"TamagoRegistrationPreviewHost";type.hCursor=LoadCursorW(nullptr,IDC_ARROW);type.hbrBackground=GetSysColorBrush(COLOR_BTNFACE);RegisterClassW(&type);
    auto host=CreateWindowExW(WS_EX_CONTROLPARENT,type.lpszClassName,L"単語登録の呼び出し確認（辞書変更なし）",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU,CW_USEDEFAULT,CW_USEDEFAULT,660,290,nullptr,nullptr,instance,nullptr);
    if(!host)return 1;ShowWindow(host,show);SetForegroundWindow(host);SetFocus(edit);SendMessageW(edit,EM_SETSEL,0,-1);
    MSG message{};
    while(GetMessageW(&message,nullptr,0,0)>0) {
        if(message.message==WM_KEYDOWN||message.message==WM_SYSKEYDOWN) {
            BYTE keys[256]{};GetKeyboardState(keys);
            if(r::matches({},static_cast<UINT>(message.wParam),message.lParam,keys,GetKeyboardLayout(0))) {
                if(!(message.lParam&(1LL<<30)))invoke();continue;
            }
        }
        if(!IsDialogMessageW(host,&message)){TranslateMessage(&message);DispatchMessageW(&message);}
    }
    if(task.valid())task.wait();job.close();return 0;
}
