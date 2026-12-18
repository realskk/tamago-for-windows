// SPDX-License-Identifier: LGPL-2.1-or-later
#include "experimental/registration_model.h"
#include "experimental/broker_runtime.h"
#include "experimental/registration_invocation.h"
#include "experimental/registration_bridge.h"
#include <imm.h>
#include <io.h>
#include <fcntl.h>
#include <cstdio>
#include <filesystem>
#include <fstream>
namespace s=wnn::session;
namespace r=wnn::registration;
namespace {
std::wstring module() {wchar_t value[32768];auto n=GetModuleFileNameW(nullptr,value,32768);if(!n||n>=32768)throw std::runtime_error("Module path");return {value,n};}
std::wstring wide(const std::string& value) {const auto n=MultiByteToWideChar(CP_UTF8,0,value.data(),static_cast<int>(value.size()),nullptr,0);std::wstring out(n,0);if(n)MultiByteToWideChar(CP_UTF8,0,value.data(),static_cast<int>(value.size()),out.data(),n);return out;}
struct State {
    HWND window=nullptr,owner=nullptr;bool preview=false,busy=false,done=false,submitted=false,testing=false,test_failed=false;
    ULONGLONG started=0;
    unsigned reading_length=0,surface_length=0,target=0,position=0;
    r::Form form;std::vector<r::Choice> groups,details;std::unique_ptr<s::Client> task;
};
State app;
constexpr int surface_id=101,reading_id=102,pos_id=103,target_id=104,status_id=105,group_id=106;
HWND item(int id){return GetDlgItem(app.window,id);}
std::wstring text(int id) {const auto n=GetWindowTextLengthW(item(id));std::wstring out(n+1,0);GetWindowTextW(item(id),out.data(),n+1);out.resize(n);return out;}
void status(const std::wstring& value){SetWindowTextW(item(status_id),value.c_str());}
void enabled(bool value) {for(int id:{surface_id,reading_id,group_id,pos_id,target_id,IDOK,IDCANCEL})EnableWindow(item(id),value);}
HWND control(const wchar_t* type,const wchar_t* label,DWORD style,int id,int x,int y,int w,int h) {
    auto child=CreateWindowExW(type==std::wstring(L"EDIT")?WS_EX_CLIENTEDGE:0,type,label,
        WS_CHILD|WS_VISIBLE|style,x,y,w,h,app.window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
    if(!child)throw std::runtime_error("Cannot create registration control");
    SendMessageW(child,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);return child;
}
void close() {
    if(app.busy){status(L"登録結果を確認しています。しばらくお待ちください。");return;}
    const auto foreground=GetForegroundWindow();const bool restore=foreground==app.window||IsChild(app.window,foreground);
    DestroyWindow(app.window);if(restore&&IsWindow(app.owner))SetForegroundWindow(app.owner);
}
void fill_details() {
    const auto target=static_cast<unsigned>(SendMessageW(item(target_id),CB_GETCURSEL,0,0));
    const auto group=static_cast<unsigned>(SendMessageW(item(group_id),CB_GETCURSEL,0,0));
    SendMessageW(item(pos_id),CB_RESETCONTENT,0,0);app.details.clear();
    if(target<app.form.dictionaries.size()&&group<app.groups.size()) {
        app.details=r::details(app.form.dictionaries[target],app.groups[group].index);
        for(const auto& value:app.details)SendMessageW(item(pos_id),CB_ADDSTRING,0,reinterpret_cast<LPARAM>(value.label.c_str()));
        SendMessageW(item(pos_id),CB_SETCURSEL,0,0);
    }
}
void fill_groups() {
    const auto target=static_cast<unsigned>(SendMessageW(item(target_id),CB_GETCURSEL,0,0));
    SendMessageW(item(group_id),CB_RESETCONTENT,0,0);app.groups.clear();
    if(target<app.form.dictionaries.size()) {
        app.groups=r::groups(app.form.dictionaries[target]);
        unsigned selected=0;
        for(unsigned i=0;i<app.groups.size();i++) {
            SendMessageW(item(group_id),CB_ADDSTRING,0,reinterpret_cast<LPARAM>(app.groups[i].label.c_str()));
            for(const auto& detail:r::details(app.form.dictionaries[target],app.groups[i].index))if(app.form.dictionaries[target].positions[detail.index].name==L"名詞")selected=i;
        }
        SendMessageW(item(group_id),CB_SETCURSEL,selected,0);fill_details();
        for(unsigned i=0;i<app.details.size();i++)if(app.form.dictionaries[target].positions[app.details[i].index].name==L"名詞")SendMessageW(item(pos_id),CB_SETCURSEL,i,0);
    }
}
void submit() {
    if(app.busy||app.done||!app.task)return;
    auto surface=text(surface_id),reading=text(reading_id);
    auto target=static_cast<unsigned>(SendMessageW(item(target_id),CB_GETCURSEL,0,0));
    auto pos=static_cast<unsigned>(SendMessageW(item(pos_id),CB_GETCURSEL,0,0));
    try {r::storage_surface(surface);}catch(const std::exception&){
        status(L"Unicode文字を含む表記を登録できません。制御文字・不正な文字や、エスケープ後の128文字上限を確認してください。");return;
    }
    auto payload=r::request(target,pos<app.details.size()?app.details[pos].index:WNN_REG_POS_ROOT,reading,surface);
    if(payload.empty()||target>=app.form.dictionaries.size()||pos>=app.details.size()) {
        status(L"表記と読みを128文字以内で入力してください。読みの空白や、改行は使えません。");return;
    }
    if(!app.task->submit(r::apply,0,std::move(payload),60000))return;
    app.busy=app.submitted=true;app.reading_length=static_cast<unsigned>(reading.size());app.surface_length=static_cast<unsigned>(surface.size());app.target=target;app.position=app.details[pos].index;
    enabled(false);status(app.preview?L"画面確認中です。辞書には登録しません。":r::sync_target(app.form,target)?L"WnnSync経由で登録・保存し、共有先への送信を依頼しています…":L"設定したjserverの辞書に直接登録・保存しています…");
}
void poll() {
    if(!app.task)return;auto reply=app.task->take();if(!reply)return;
    if(reply->operation==r::metadata) {
        try {
            if(!reply->ok())throw std::runtime_error("Cannot load dictionary settings.");
            app.form=r::parse(reply->payload);
            for(const auto& value:app.form.dictionaries)SendMessageW(item(target_id),CB_ADDSTRING,0,reinterpret_cast<LPARAM>(value.id.c_str()));
            SendMessageW(item(target_id),CB_SETCURSEL,app.form.target,0);fill_groups();
            EnableWindow(item(IDOK),TRUE);
            status(app.preview?L"画面確認用です。読み・品詞を指定し、Enter / C-m で操作を確認できます。辞書は変更しません。":app.form.mode==r::RegistrationMode::wnn_sync?L"udはWnnSync経由で登録します。ほかの辞書は設定したjserverへ直接登録します。":L"設定したjserverの辞書へ直接登録・保存します。WnnSyncは呼び出しません。");
        }catch(const std::exception& error){status(wide(error.what()));app.task.reset();}
        return;
    }
    app.busy=false;app.done=true;EnableWindow(item(IDCANCEL),TRUE);
    for(int id:{surface_id,reading_id}){EnableWindow(item(id),TRUE);SendMessageW(item(id),EM_SETREADONLY,TRUE,0);}
    if(!reply->ok()||reply->payload.size()!=sizeof(wnn_registration_result)) {
        status(reply->outcome_unknown?L"登録結果を確認できませんでした。自動では再登録しません。内容を控え、辞書を確認してください。":L"登録処理に失敗しました。自動では再登録しません。内容を控えてから閉じてください。");return;
    }
    wnn_registration_result result{};std::memcpy(&result,reply->payload.data(),sizeof(result));
    if(result.status==WNN_REG_SAVED||result.status==WNN_REG_EXISTS){
        if(app.testing&&text(surface_id)!=wnn::unicode_escape::decode(L"<TUE1>榊<U+E0100>原<U+20BB7></TUE1>"))throw std::runtime_error("Registration rewrote original Unicode UI");
        close();return;
    }
    if(result.status==WNN_REG_SYNC_PENDING)status(L"登録・保存済み。共有は未完了です。Emacsのwnn-syncで送信待ちを確認してください。再登録は不要です。");
    else if(result.status==WNN_REG_SYNC_UNAVAILABLE)status(L"登録を受け付けられませんでした。Ubuntu-24.04の常駐Emacs・wnn-sync・ud接続を確認してください。この画面から自動では再登録しません。");
    else if(result.status==WNN_REG_SAVE_FAILED)status(L"単語はサーバーへ登録されましたが、保存に失敗しました。再登録せず、サーバー側を確認してください。");
    else if(result.status==WNN_REG_UNKNOWN)status(L"通信が途切れ、登録または保存の結果が不明です。自動では再登録しません。");
    else status(L"登録されませんでした。文字・品詞・辞書設定を確認してください。Wnn error="+std::to_wstring(result.error));
}
LRESULT CALLBACK procedure(HWND window,UINT message,WPARAM w,LPARAM l) {
    try {
        if(message==DM_GETDEFID)return MAKELRESULT(IDOK,DC_HASDEFID);
        if(message==DM_SETDEFID)return TRUE;
        if(message==WM_CREATE) {
            app.window=window;
            control(L"STATIC",L"表記",0,0,20,20,90,24);control(L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP,surface_id,115,16,390,28);
            control(L"STATIC",L"読み",0,0,20,60,90,24);control(L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP,reading_id,115,56,390,28);
            control(L"STATIC",L"大分類",0,0,20,100,90,24);control(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,group_id,115,96,390,230);
            control(L"STATIC",L"詳細品詞",0,0,20,140,90,24);control(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,pos_id,115,136,390,230);
            control(L"STATIC",L"登録先",0,0,20,180,90,24);control(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,target_id,115,176,390,180);
            control(L"STATIC",L"辞書設定を読み込んでいます…",0,status_id,20,224,485,66);
            control(L"BUTTON",app.preview?L"確認（辞書変更なし）":L"登録",BS_DEFPUSHBUTTON|WS_TABSTOP,IDOK,245,302,150,32);
            control(L"BUTTON",L"キャンセル",WS_TABSTOP,IDCANCEL,405,302,100,32);
            SendMessageW(item(surface_id),EM_SETLIMITTEXT,WNN_REG_TEXT_LIMIT*2,0);
            SendMessageW(item(reading_id),EM_SETLIMITTEXT,WNN_REG_TEXT_LIMIT,0);
            EnableWindow(item(IDOK),FALSE);SetTimer(window,1,30,nullptr);return 0;
        }
        if(message==WM_TIMER){
            poll();
            if(app.testing&&!app.done) {
                if(GetTickCount64()-app.started>4000)throw std::runtime_error("Registration UI test timeout");
                if(!app.submitted&&!app.form.dictionaries.empty()) {
                    if(text(surface_id)!=L"試験単語"||!text(reading_id).empty()
                        ||SendMessageW(item(pos_id),CB_GETCURSEL,0,0)!=0
                        ||app.form.dictionaries[static_cast<size_t>(SendMessageW(item(target_id),CB_GETCURSEL,0,0))].id!=L"ud")throw std::runtime_error("Registration UI defaults");
                    const auto defaultButton=SendMessageW(window,DM_GETDEFID,0,0);
                    if(LOWORD(defaultButton)!=IDOK||HIWORD(defaultButton)!=DC_HASDEFID)throw std::runtime_error("Registration default button");
                    // Changing a category and dictionary must rebuild the detail choices.
                    SendMessageW(item(group_id),CB_SETCURSEL,1,0);SendMessageW(window,WM_COMMAND,MAKEWPARAM(group_id,CBN_SELCHANGE),0);
                    if(app.details.size()!=4||app.details[0].label!=L"人名")throw std::runtime_error("Category details");
                    SendMessageW(item(target_id),CB_SETCURSEL,1,0);SendMessageW(window,WM_COMMAND,MAKEWPARAM(target_id,CBN_SELCHANGE),0);
                    if(app.details.size()!=5||app.details[0].label!=L"名詞")throw std::runtime_error("Dictionary details reset");
                    SendMessageW(item(target_id),CB_SETCURSEL,0,0);SendMessageW(window,WM_COMMAND,MAKEWPARAM(target_id,CBN_SELCHANGE),0);
                    SendMessageW(item(pos_id),CB_SETCURSEL,1,0);
                    if(app.details[1].label!=L"サ行(する)&名詞")throw std::runtime_error("Compound POS selection");
                    const auto unicode=wnn::unicode_escape::decode(L"<TUE1>榊<U+E0100>原<U+20BB7></TUE1>");
                    SetWindowTextW(item(surface_id),unicode.c_str());
                    SetWindowTextW(item(reading_id),L"しけんたんご");
                    SendMessageW(window,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),0);
                    SendMessageW(window,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),0);
                }
            }
            return 0;
        }
        if(message==WM_COMMAND&&HIWORD(w)==CBN_SELCHANGE) {
            if(LOWORD(w)==target_id){fill_groups();return 0;}
            if(LOWORD(w)==group_id){fill_details();return 0;}
        }
        if(message==WM_COMMAND&&HIWORD(w)==BN_CLICKED) {
            if(LOWORD(w)==IDOK){submit();return 0;}if(LOWORD(w)==IDCANCEL){close();return 0;}
        }
        if(message==WM_CLOSE){close();return 0;}
        if(message==WM_DESTROY){KillTimer(window,1);PostQuitMessage(0);return 0;}
    }catch(const std::exception& error){
        if(app.testing){app.test_failed=true;DestroyWindow(window);return 0;}
        app.busy=false;status(wide(error.what()));EnableWindow(item(IDCANCEL),TRUE);
    }
    return DefWindowProcW(window,message,w,l);
}
int worker(bool fixture,bool lost_ack=false) {
    if(_setmode(_fileno(stdin),_O_BINARY)<0||_setmode(_fileno(stdout),_O_BINARY)<0)return 1;
    std::unique_ptr<wnn_registration,decltype(&wnn_registration_close)> context(nullptr,wnn_registration_close);
    uint32_t next=1;bool prepared=false,used=false;r::RegistrationMode registration_mode=r::RegistrationMode::wnn_sync;
    for(;;) {
        uint32_t h[7];if(fread(h,4,7,stdin)!=7)return 0;
        if(h[0]!=s::magic||h[1]!=s::version||h[2]>2048||h[2]%4||h[3]!=next++||h[5]||h[6])return 1;
        s::Bytes data(h[2]);if(fread(data.data(),1,data.size(),stdin)!=data.size())return 1;
        s::Bytes output;uint32_t code=0;
        if(h[4]==r::metadata&&!prepared&&data.empty()) {
            if(fixture)output=r::fixture_metadata();
            else {
                registration_mode=wnn::registration_settings::load(wnn::registration_settings::default_path()).mode;
                char error[512]{};context.reset(wnn_registration_open(error,sizeof(error)));
                if(!context)code=1;
                else {
                    s::number(output,2);s::number(output,static_cast<unsigned>(registration_mode));s::number(output,wnn_registration_dictionary_count(context.get()));
                    for(unsigned i=0;i<wnn_registration_dictionary_count(context.get());i++) {
                        if(!wnn_registration_prepare(context.get(),i)){code=1;output.clear();break;}
                        r::string(output,wide(wnn_registration_dictionary(context.get(),i)));
                        const auto count=wnn_registration_pos_count(context.get(),i);s::number(output,count);
                        for(unsigned j=0;j<count;j++){auto node=wnn_registration_pos(context.get(),i,j);s::number(output,node.parent);r::string(output,node.name);}
                    }
                }
            }
            prepared=code==0;
        }else if(h[4]==r::apply&&prepared&&!used) {
            used=true;r::Reader reader{data};auto target=reader.number(),pos=reader.number();auto reading=reader.string(),surface=reader.string();reader.padding();
            wnn_registration_result result{};std::wstring stored;
            try {stored=r::storage_surface(surface);}catch(const std::exception&){}
            if(stored.empty()||!r::valid_text(reading)) {
                // Rejected before a dictionary write or WnnSync request.
            }else if(fixture) {
                if(lost_ack)return 7;
                const auto form=r::parse(r::fixture_metadata());
                if(target<form.dictionaries.size()&&pos<form.dictionaries[target].positions.size()&&!form.dictionaries[target].positions[pos].category()&&r::valid_text(reading)&&r::valid_text(surface,true))result={WNN_REG_SAVED,0,0,1,0};
            }else {
                const char* dictionary=wnn_registration_dictionary(context.get(),target);
                result=r::dispatch(registration_mode,dictionary,
                    [&]{return wnn_registration_add(context.get(),target,pos,reading.c_str(),stored.c_str());},
                    [&]{return wnn::registration_bridge::submit(context.get(),target,pos,reading,stored);});
            }
            const auto* p=reinterpret_cast<const BYTE*>(&result);output.assign(p,p+sizeof(result));
        }else code=1;
        auto reply=s::numbers({s::magic,s::version,static_cast<uint32_t>(output.size()),h[3],h[4],0,code});reply.insert(reply.end(),output.begin(),output.end());
        if(fwrite(reply.data(),1,reply.size(),stdout)!=reply.size()||fflush(stdout))return 1;
    }
}
bool composing(HWND window) {
    auto context=ImmGetContext(window);if(!context)return false;const bool result=ImmGetCompositionStringW(context,GCS_COMPSTR,nullptr,0)>0;ImmReleaseContext(window,context);return result;
}
int dialog(bool preview,const std::wstring& surface,HWND owner,bool testing=false) {
    wnn::broker::Identity who;if(!wnn::broker::current_identity(who))return 1;
    const auto name=L"Local\\TamagoForWindowsRegistration-"+wnn::broker::endpoint(who).substr(9);
    // Keep one registration dialog per user/session, including during broker updates.
    wnn::broker::Handle singleton(CreateMutexW(nullptr,FALSE,name.c_str()));
    if(!singleton.valid()||GetLastError()==ERROR_ALREADY_EXISTS)return 1;
    app.preview=preview;app.owner=owner;app.testing=testing;app.started=GetTickCount64();
    WNDCLASSW type{};type.hInstance=GetModuleHandleW(nullptr);type.hIcon=LoadIconW(type.hInstance,MAKEINTRESOURCEW(101));type.lpfnWndProc=procedure;type.lpszClassName=L"TamagoWordRegistration";type.hCursor=LoadCursorW(nullptr,IDC_ARROW);type.hbrBackground=GetSysColorBrush(COLOR_BTNFACE);RegisterClassW(&type);
    auto window=CreateWindowExW(WS_EX_CONTROLPARENT|WS_EX_DLGMODALFRAME,type.lpszClassName,
        preview?L"単語登録の画面確認（辞書変更なし）":L"Tamago for Windows の単語登録",
        WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU,CW_USEDEFAULT,CW_USEDEFAULT,550,390,nullptr,nullptr,type.hInstance,nullptr);
    if(!window)return 1;
    SetWindowTextW(item(surface_id),surface.c_str());
    app.task=std::make_unique<s::Client>(module(),preview?L"--worker --fixture":L"--worker",false,true);
    app.task->submit(r::metadata,0);if(!testing){ShowWindow(window,SW_SHOW);SetForegroundWindow(window);SetFocus(item(reading_id));}
    MSG message{};while(GetMessageW(&message,nullptr,0,0)>0) {
        const auto focus=GetFocus();const bool ctrl=(GetKeyState(VK_CONTROL)&0x8000)!=0;
        if(message.message==WM_KEYDOWN&&(message.wParam==VK_RETURN||(ctrl&&message.wParam=='M'))&&composing(focus)) {
            TranslateMessage(&message);DispatchMessageW(&message);continue;
        }
        if(message.message==WM_KEYDOWN&&ctrl&&!composing(focus)) {
            if(message.wParam=='G'){close();continue;}
            if(message.wParam=='M') {
                if(focus==item(IDCANCEL))close();
                else if((focus==item(group_id)||focus==item(pos_id)||focus==item(target_id))&&SendMessageW(focus,CB_GETDROPPEDSTATE,0,0))SendMessageW(focus,CB_SHOWDROPDOWN,FALSE,0);
                else submit();
                continue;
            }
        }
        if(!IsDialogMessageW(window,&message)){TranslateMessage(&message);DispatchMessageW(&message);}
    }
    if(preview&&!testing) {
        const auto report=std::string("{\"preview\":true,\"submitted\":")+(app.submitted?"true":"false")+",\"reading_length\":"+std::to_string(app.reading_length)+",\"surface_length\":"+std::to_string(app.surface_length)+",\"position\":"+std::to_string(app.position)+",\"dictionary_files_opened\":false}\n";
        wchar_t programData[32768];const auto count=GetEnvironmentVariableW(L"ProgramData",programData,32768);if(count&&count<32768) {
            std::ofstream file(std::filesystem::path(programData)/L"wnn-win-ime-dev"/L"state"/L"registration-preview-latest.json",std::ios::binary);file<<report;
        }
    }
    app.task.reset();return app.test_failed||(testing&&!app.done)?1:0;
}
int test() {
    if(wnn::registration_bridge::wsl_user_argument(L"skk")!=L"skk"||wnn::registration_bridge::wsl_user_argument(L"wnn-dev_2")!=L"wnn-dev_2")return 33;
    for(const auto value:{L"",L"-root",L"skk user",L"skk\"",L"skk&x",L"skk\\x",L"登録"}) {
        bool refused=false;try{wnn::registration_bridge::wsl_user_argument(value);}catch(const std::exception&){refused=true;}
        if(!refused)return 34;
    }
    if(wnn::registration_bridge::linux_path(L"C:\\Users\\skk\\登録 試験")!=L"/mnt/c/Users/skk/登録 試験")return 30;
    const wnn_registration_target target{"ud","127.0.0.1:0","/fixture/usr/skk/ud","skk"};
    const auto request=wnn::registration_bridge::request(L"00112233-4455-4677-8899-aabbccddeeff",L"fixture",target,L"名詞",L"しけん",L"試験\"\\");
    if(request.find("\\u8a66\\u9a13\\u0022\\u005c")==std::string::npos||request.find("\"schema_version\":2")==std::string::npos)return 31;
    if(!FindResourceW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(201),RT_RCDATA)||!FindResourceW(GetModuleHandleW(nullptr),MAKEINTRESOURCEW(202),RT_RCDATA))return 32;
    const r::Invocation invocation{reinterpret_cast<HWND>(static_cast<UINT_PTR>(0x1234)),L"試験単語"};
    auto invocation_bytes=r::invocation(invocation);r::Invocation decoded;
    if(!r::parse_invocation(invocation_bytes,decoded)||decoded.owner!=invocation.owner||decoded.surface!=invocation.surface)return 20;
    invocation_bytes.push_back(0);if(r::parse_invocation(invocation_bytes,decoded))return 21;
    wnn::broker::Handle child;
    if(!r::launch_dialog(module(),invocation,child,true))return 22;
    if(WaitForSingleObject(child.value,5000)!=WAIT_OBJECT_0){TerminateProcess(child.value,1);return 23;}
    DWORD exit=1;if(!GetExitCodeProcess(child.value,&exit)||exit)return 24;
    auto form=r::parse(r::fixture_metadata());if(form.dictionaries[form.target].id!=L"ud"||form.dictionaries[0].positions[1].name!=L"名詞")return 1;
    if(!r::sync_target(form,0)||r::sync_target(form,1)||r::parse(r::fixture_metadata(r::RegistrationMode::local)).mode!=r::RegistrationMode::local)return 34;
    int direct_calls=0,sync_calls=0;
    auto direct=[&]{++direct_calls;return wnn_registration_result{WNN_REG_SAVED,0,1,1,0};};
    auto sync=[&]{++sync_calls;return wnn_registration_result{WNN_REG_SYNC_UNAVAILABLE,0,-1,0,0};};
    if(r::dispatch(r::RegistrationMode::local,"ud",direct,sync).status!=WNN_REG_SAVED||direct_calls!=1||sync_calls)return 35;
    if(r::dispatch(r::RegistrationMode::wnn_sync,"ud",direct,sync).status!=WNN_REG_SYNC_UNAVAILABLE||direct_calls!=1||sync_calls!=1)return 36;
    if(r::dispatch(r::RegistrationMode::wnn_sync,"other",direct,sync).status!=WNN_REG_SAVED||direct_calls!=2||sync_calls!=1)return 37;
    bool bad_mode=false;try{auto bytes=r::fixture_metadata(static_cast<r::RegistrationMode>(2));r::parse(bytes);}catch(...){bad_mode=true;}if(!bad_mode)return 38;
    const auto groups=r::groups(form.dictionaries[0]);const auto details=r::details(form.dictionaries[0],groups[0].index);
    if(groups.size()!=9||details.size()!=5||details[1].label!=L"サ行(する)&名詞"||details[1].index!=2)return 13;
    if(r::details(form.dictionaries[1],groups[1].index).size()!=4)return 14;
    auto nested=form.dictionaries[0];const auto parent=static_cast<unsigned>(nested.positions.size());nested.positions.push_back({0,L"下位/"});nested.positions.push_back({parent,L"試験"});
    if(r::details(nested,0).back().label!=L"下位 / 試験")return 15;
    bool invalid=false;try{auto bytes=s::numbers({2,1,1});r::string(bytes,L"ud");s::number(bytes,1);s::number(bytes,0);r::string(bytes,L"名詞");r::parse(bytes);}catch(...){invalid=true;}if(!invalid)return 16;
    if(!r::request(0,2,L"しけん",L"試験").size()||!r::request(0,0,L"bad text",L"試験").empty()||r::valid_text(std::wstring(129,L'a')))return 2;
    if(r::request(0,0,L"わーど",L"Wnn Word").empty()||r::valid_text(L" ",true))return 12;
    bool rejected=false;try{auto bytes=r::fixture_metadata();bytes.push_back(0);r::parse(bytes);}catch(...){rejected=true;}if(!rejected)return 3;
    s::Client task(module(),L"--worker --fixture",false,true);
    auto take=[&](s::Client& source) {const auto until=GetTickCount64()+4000;while(GetTickCount64()<until){if(auto reply=source.take())return std::move(*reply);Sleep(2);}throw std::runtime_error("registration worker timeout");};
    if(!task.submit(r::metadata,0)||!take(task).ok())return 4;
    if(!task.submit(r::apply,0,r::request(0,2,L"しけん",L"試験")))return 5;
    auto reply=take(task);if(!reply.ok()||reply.payload.size()!=sizeof(wnn_registration_result))return 6;
    wnn_registration_result result;std::memcpy(&result,reply.payload.data(),sizeof(result));if(result.status!=WNN_REG_SAVED)return 7;
    if(!task.submit(r::apply,0,r::request(0,2,L"しけん",L"試験"))||take(task).ok())return 8;
    s::Client lost(module(),L"--worker --fixture-lost",false,true);
    if(!lost.submit(r::metadata,0)||!take(lost).ok())return 9;
    if(!lost.submit(r::apply,0,r::request(0,2,L"しけん",L"試験")))return 10;
    reply=take(lost);if(SUCCEEDED(reply.status)||!reply.outcome_unknown)return 11;
    std::puts("REGISTRATION_MODEL_AND_WORKER_OK synthetic_only_no_dictionaries");return 0;
}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int) {
    try {
        if(__argc==2&&std::wstring(__wargv[1])==L"--worker")return wnn::broker::normal_runtime_context()?worker(false):1;
        if(__argc==3&&std::wstring(__wargv[1])==L"--worker"&&std::wstring(__wargv[2])==L"--fixture")return worker(true);
        if(__argc==3&&std::wstring(__wargv[1])==L"--worker"&&std::wstring(__wargv[2])==L"--fixture-lost")return worker(true,true);
        if(__argc==2&&std::wstring(__wargv[1])==L"--test")return test();
        if(__argc==2&&std::wstring(__wargv[1])==L"--test-ui")return dialog(true,L"試験単語",nullptr,true);
        if(__argc==2&&std::wstring(__wargv[1])==L"--test-handoff") {
            r::Invocation request;return r::read_invocation(request)&&request.surface==L"試験単語"?0:1;
        }
        if(!wnn::broker::normal_runtime_context())return 1;
        if(__argc==2&&std::wstring(__wargv[1])==L"--preview")return dialog(true,L"試験単語",GetForegroundWindow());
        if(__argc==2&&(std::wstring(__wargv[1])==L"--from-ime"||std::wstring(__wargv[1])==L"--from-ime-preview")) {
            r::Invocation request;if(!r::read_invocation(request)||GetForegroundWindow()!=request.owner)return 1;
            return dialog(std::wstring(__wargv[1])==L"--from-ime-preview",request.surface,request.owner);
        }
        if(__argc==1)return dialog(false,L"",GetForegroundWindow());
        return 64;
    }catch(...){return 1;}
}
