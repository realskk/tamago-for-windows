#include "experimental/runtime_setup.h"
#include "product_version.h"
// SPDX-License-Identifier: LGPL-2.1-or-later
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <commdlg.h>
#include <shlobj.h>
#include <objbase.h>
#include <filesystem>
#include <cstdio>
#include <thread>
#include <mutex>
#include <atomic>
#include "experimental/settings_store.h"
#include "experimental/user_profile.h"
namespace st = wnn::settings;
namespace fs = std::filesystem;
namespace {
enum { period_id=101, comma_id, learning_id, preview_id, input_save_id,
    server_id, root_id, user_id, catalog_id, import_id, validate_id, connect_id, config_save_id, status_id, enable_id, shortcuts_id, registration_keys_id, register_word_id, registration_route_id };
enum { shortcut_terminal=301, shortcut_emacs, shortcut_x_emacs, shortcut_all, shortcut_names, registration_enabled, registration_chord };
struct App {
    bool registration_settings=false;
    HWND route_window=nullptr;wnn::registration_settings::Snapshot route_snapshot;
    HWND window = nullptr, shortcuts_window = nullptr;
    std::wstring config, directory, import_path;
    std::string original, tsv, original_tsv;
    bool config_exists = false, config_valid = false;
    bool testing = false, test_failed = false;
    std::wstring registry = WNN_LEARNING_KEY;
    std::atomic<bool> probing{false}; std::mutex mutex; std::wstring result;
};
// 終了時にDNS待ちのワーカースレッドを待たない。プロセス寿命まで有効にする。
App& app() { static App* value = new App; return *value; }
HWND item(int id) { return GetDlgItem(app().window, id); }
std::wstring text(int id) {
    const int n = GetWindowTextLengthW(item(id)); std::wstring s(n + 1, 0);
    GetWindowTextW(item(id), s.data(), n + 1); s.resize(n); return s;
}
void set(int id, const std::wstring& value) { SetWindowTextW(item(id), value.c_str()); }
void status(const std::wstring& value) { set(status_id, value); }
void error(const std::exception& e) { if (app().testing) { app().test_failed=true; std::fprintf(stderr,"%s\n",e.what()); OutputDebugStringA(e.what()); return; } MessageBoxW(app().window, st::wide(e.what()).c_str(), L"設定を確認してください", MB_OK | MB_ICONERROR); }
std::wstring unique() {
    GUID id{}; st::check(SUCCEEDED(CoCreateGuid(&id)), "Cannot generate file name");
    wchar_t value[40]; StringFromGUID2(id, value, 40); return std::wstring(value + 1, 36);
}
std::wstring work() {
    wchar_t profile[32768]{}; DWORD n = GetEnvironmentVariableW(L"USERPROFILE", profile, 32768);
    st::check(n && n < 32768, "USERPROFILE unavailable");
    auto path = std::wstring(profile) + L"\\tmp\\codex\\wnn-settings";
    fs::create_directories(path); return path;
}
std::string candidate(const std::string& catalog) {
    return st::edit(app().original, st::utf8(text(server_id)), st::utf8(text(root_id)), st::utf8(text(user_id)), catalog);
}
st::Validated checked() {
    st::check(!app().tsv.empty(), u8"辞書一覧TSVが未選択です。「TSVを選択…」でwnn-dictionaries.tsvを選んでから、もう一度操作してください。");
    st::check(app().config_valid, "Existing configuration is invalid. Repair wnn.conf before saving.");
    wnn_runtime_catalog initial{}; char error[512]{};
    st::check(wnn_config_parse(&initial, app().original.data(), app().original.size(), error, sizeof(error)) != 0, error);
    return st::validate(candidate(initial.catalog), app().tsv);
}
void preview() {
    const bool p = SendMessageW(item(period_id), CB_GETCURSEL, 0, 0) == 1;
    const bool c = SendMessageW(item(comma_id), CB_GETCURSEL, 0, 0) == 1;
    set(preview_id, std::wstring(L"入力例：文章です") + (p ? L"．" : L"。") + L"次に" + (c ? L"，" : L"、") + L"説明します" + (p ? L"．" : L"。"));
}
void load() {
    auto& a = app(); wchar_t path[32768]{};
    st::check(wnn_catalog_default_path(path, 32768) != 0, "APPDATA unavailable");
    a.config = path; a.directory = fs::path(path).parent_path().wstring();
    auto input = wnn::read_input_settings(a.registry.c_str());
    SendMessageW(item(period_id), CB_SETCURSEL, input.period ? 1 : 0, 0);
    SendMessageW(item(comma_id), CB_SETCURSEL, input.comma ? 1 : 0, 0);
    SendMessageW(item(learning_id), BM_SETCHECK, wnn_learning_setting_at(a.registry.c_str()) ? BST_CHECKED : BST_UNCHECKED, 0); preview();
    a.config_exists = fs::exists(a.config);
    a.original = a.config_exists ? st::read(a.config, WNN_CONFIG_LIMIT) :
        "version=1\nserver=127.0.0.1:0\ndictionary_root=/usr/share/wnn/ja_JP/dic/\nuser=skk\ncatalog=wnn-dictionaries.tsv\nfuzokugo=pubdic/full.fzk\nparameters=2 10 2 45 100 200 5 1 40 -100 200 -100 200 80 200 200 200\n";
    wnn_runtime_catalog c{}; char message[512]{};
    st::check(wnn_config_parse(&c, a.original.data(), a.original.size(), message, sizeof(message)) != 0, message);
    a.config_valid = true;
    set(server_id, st::wide(c.server)); set(root_id, st::wide(c.root)); set(user_id, st::wide(c.user));
    auto catalog_path = fs::path(a.directory) / st::wide(c.catalog);
    set(catalog_id, a.config_exists ? catalog_path.wstring() : L"未選択（「TSVを選択…」で辞書一覧を選んでください）");
    if (a.config_exists) { a.tsv = st::read(catalog_path.wstring(), WNN_TSV_LIMIT); a.original_tsv = a.tsv; }
    status(a.config_exists ? L"設定を読み込みました。変更は保存ボタンを押すまで反映しません。" : L"初回設定：辞書一覧TSVを選んでください。WSLの辞書本体はコピーしません。");
}
void select_catalog(const std::wstring& path) {
    auto bytes = st::read(path, WNN_TSV_LIMIT);
    wnn_runtime_catalog c{}; char message[512]{};
    st::check(wnn_config_parse(&c, app().original.data(), app().original.size(), message, sizeof(message)) != 0, message);
    st::validate(candidate(c.catalog), bytes);
    app().tsv = std::move(bytes); app().import_path = path; set(catalog_id, path);
    status(L"辞書一覧を検査しました。「接続・辞書を保存」で取り込みます。元ファイルは変更しません。");
}
void import_catalog() {
    wchar_t path[32768]{}; OPENFILENAMEW open{}; open.lStructSize = sizeof(open); open.hwndOwner = app().window;
    open.lpstrFilter = L"辞書一覧 (*.tsv)\0*.tsv\0すべてのファイル\0*.*\0"; open.lpstrFile = path; open.nMaxFile = 32768;
    open.lpstrTitle = L"辞書一覧TSVを選択（WSLのファイルも指定できます）"; open.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&open)) return;
    select_catalog(path);
}
void save_config() {
    auto c = checked(); auto& a = app();
    const bool first_setup=!a.config_exists;
    auto initial_route=first_setup?wnn::registration_settings::load(wnn::registration_settings::default_path(),wnn::registration_settings::Mode::local):wnn::registration_settings::Snapshot{};
    // 読込後に別の設定ツールで変更された場合は、上書きせず開き直してもらう。
    st::check(fs::exists(a.config) == a.config_exists && (!a.config_exists || st::read(a.config, WNN_CONFIG_LIMIT) == a.original), "Configuration changed since opening. Reopen settings.");
    if (a.config_exists) {
        wnn_runtime_catalog old{}; char err[512]{};
        st::check(wnn_config_parse(&old, a.original.data(), a.original.size(), err, sizeof(err)) != 0, err);
        st::check(st::read((fs::path(a.directory) / st::wide(old.catalog)).wstring(), WNN_TSV_LIMIT) == a.original_tsv, "Dictionary list changed since opening. Reopen settings.");
    }
    fs::create_directories(a.directory);
    std::string name = c.catalog;
    if (!a.import_path.empty()) {
        name = "dictionaries-" + st::utf8(unique()) + ".tsv";
        // 新しい一覧は別名で作り、設定ファイルの切替まで現用の組を維持する。
        st::write_new((fs::path(a.directory) / st::wide(name)).wstring(), a.tsv);
    }
    const auto updated = candidate(name); st::validate(updated, a.tsv);
    auto base = work() + L"\\" + unique(); auto stage = base + L".tmp", backup = base + L".wnn.conf.bak";
    st::write_new(stage, updated);
    const bool ok = a.config_exists ? ReplaceFileW(a.config.c_str(), stage.c_str(), backup.c_str(), 0, nullptr, nullptr) != 0
        : MoveFileExW(stage.c_str(), a.config.c_str(), MOVEFILE_WRITE_THROUGH) != 0;
    if (!ok) DeleteFileW(stage.c_str());
    st::check(ok, "Cannot replace configuration file. Previous configuration was retained.");
    a.original = updated; a.original_tsv = a.tsv; a.config_exists = true; a.import_path.clear();
    if(first_setup&&!initial_route.exists)
        st::save_registration_route(initial_route,wnn::registration_settings::Mode::local,work()+L"\\"+unique());
    set(catalog_id, (fs::path(a.directory) / st::wide(name)).wstring());
    status(L"接続・辞書設定を保存しました。次の新しい変換から反映します。");
}
void connect_test() {
    auto c = checked(); if (app().probing.exchange(true)) return;
    EnableWindow(item(connect_id), FALSE); status(L"TCP接続を確認しています。辞書の読み込み・学習・保存は行いません。");
    std::string server = c.server; const HWND target = app().window;
    std::thread([server, target] {
        std::wstring result = L"TCP接続に失敗しました。接続先とjserverの起動状態を確認してください。";
        WSADATA ws{};
        if (WSAStartup(MAKEWORD(2,2), &ws) == 0) {
            auto colon = server.find(':'); const auto host = server.substr(0, colon);
            const auto port = std::to_string(22273 + std::stoi(server.substr(colon+1)));
            addrinfo hints{}, *addresses = nullptr; hints.ai_family=AF_UNSPEC; hints.ai_socktype=SOCK_STREAM;
            if (getaddrinfo(host.c_str(), port.c_str(), &hints, &addresses) == 0) {
                const ULONGLONG deadline = GetTickCount64() + 4000;
                for (auto address=addresses; address && GetTickCount64()<deadline; address=address->ai_next) {
                    SOCKET socket=::socket(address->ai_family, address->ai_socktype, address->ai_protocol);
                    if (socket == INVALID_SOCKET) continue;
                    u_long nonblocking=1; ioctlsocket(socket, FIONBIO, &nonblocking);
                    bool ok=connect(socket, address->ai_addr, static_cast<int>(address->ai_addrlen))==0;
                    if (!ok && WSAGetLastError()==WSAEWOULDBLOCK) {
                        fd_set writes, errors; FD_ZERO(&writes); FD_ZERO(&errors); FD_SET(socket,&writes); FD_SET(socket,&errors);
                        timeval timeout{0,0}; const auto now=GetTickCount64();
                        const auto remaining=now<deadline ? deadline-now : 0;
                        timeout.tv_sec=static_cast<long>(remaining/1000); timeout.tv_usec=static_cast<long>((remaining%1000)*1000);
                        if (select(0,nullptr,&writes,&errors,&timeout)>0) { int error=1, size=sizeof(error); ok=getsockopt(socket,SOL_SOCKET,SO_ERROR,reinterpret_cast<char*>(&error),&size)==0 && error==0; }
                    }
                    closesocket(socket);
                    if (ok) { result=L"TCP接続成功。jserverとしての応答と辞書の利用可否は、実際の変換で確認してください。"; break; }
                }
                freeaddrinfo(addresses);
            }
            WSACleanup();
        }
        { std::lock_guard<std::mutex> guard(app().mutex); app().result=std::move(result); }
        PostMessageW(target, WM_APP+1, 0, 0);
    }).detach();
}
HWND control(const wchar_t* type,const wchar_t* title,DWORD style,int id,int x,int y,int width,int height) {
    HWND h=CreateWindowExW(type==std::wstring(L"EDIT") ? WS_EX_CLIENTEDGE : 0,type,title,WS_CHILD|WS_VISIBLE|style,x,y,width,height,app().window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),nullptr,nullptr);
    SendMessageW(h,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE); return h;
}
HWND shortcut_item(int id) {return GetDlgItem(app().shortcuts_window,id);}
void shortcut_control(const wchar_t* type,const wchar_t* label,DWORD style,int id,int x,int y,int width,int height) {
    HWND h=CreateWindowExW(type==std::wstring(L"EDIT") ? WS_EX_CLIENTEDGE : 0,type,label,WS_CHILD|WS_VISIBLE|style,x,y,width,height,
        app().shortcuts_window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
    SendMessageW(h,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);
}
void load_shortcuts() {
    const auto registration=wnn::registration::read_shortcut(app().registry.c_str());
    const auto settings=app().registration_settings?registration.exclusions:wnn::shortcuts::read(app().registry.c_str());
    if(app().registration_settings){SendMessageW(shortcut_item(registration_enabled),BM_SETCHECK,registration.enabled?BST_CHECKED:BST_UNCHECKED,0);SetWindowTextW(shortcut_item(registration_chord),registration.key.c_str());}
    const DWORD flags[]={wnn::shortcuts::terminal,wnn::shortcuts::emacs,wnn::shortcuts::x_emacs,wnn::shortcuts::all};
    for(int i=0;i<4;++i) SendMessageW(shortcut_item(shortcut_terminal+i),BM_SETCHECK,(settings.excluded&flags[i]) ? BST_CHECKED : BST_UNCHECKED,0);
    std::wstring display;for(wchar_t c:settings.executables) {if(c==L'\n')display+=L'\r';display+=c;}
    SetWindowTextW(shortcut_item(shortcut_names),display.c_str());
}
void save_shortcuts() {
    wnn::shortcuts::Settings settings;
    const DWORD flags[]={wnn::shortcuts::terminal,wnn::shortcuts::emacs,wnn::shortcuts::x_emacs,wnn::shortcuts::all};
    for(int i=0;i<4;++i) if(SendMessageW(shortcut_item(shortcut_terminal+i),BM_GETCHECK,0,0)==BST_CHECKED)settings.excluded|=flags[i];
    HWND edit=shortcut_item(shortcut_names);const int n=GetWindowTextLengthW(edit);std::wstring text(n+1,0);
    GetWindowTextW(edit,text.data(),n+1);text.resize(n);
    for(wchar_t c:text)if(c!=L'\r')settings.executables+=c;
    if(app().registration_settings) {
        wnn::registration::Shortcut value;value.exclusions=settings;
        value.enabled=SendMessageW(shortcut_item(registration_enabled),BM_GETCHECK,0,0)==BST_CHECKED;
        wchar_t chord[32]{};GetWindowTextW(shortcut_item(registration_chord),chord,32);value.key=chord;
        st::save_registration_shortcut(value,app().registry.c_str());
    }else st::save_shortcuts(settings,app().registry.c_str());
    status(L"キー設定を保存しました。対象アプリへ戻ると反映します。半角/全角キーの切替は引き続き使えます。");
}
LRESULT CALLBACK shortcuts_procedure(HWND window,UINT message,WPARAM w,LPARAM l) {
    try {
        if(message==WM_CREATE) {
            app().shortcuts_window=window;
            shortcut_control(L"STATIC",app().registration_settings?L"単語登録キーを使わず、アプリへ渡す対象":L"C-\\ をIME切替に使わず、アプリへ渡す対象",0,0,20,18,580,24);
            const wchar_t* labels[]={L"Windows Terminal（内部のシェルも含む）",L"Windows版Emacs",L"X版Emacs（VcXsrvの識別情報を利用）",L"すべてのアプリ"};
            for(int i=0;i<4;++i)shortcut_control(L"BUTTON",labels[i],BS_AUTOCHECKBOX|WS_TABSTOP,shortcut_terminal+i,25,55+i*33,560,26);
            shortcut_control(L"STATIC",L"追加する実行ファイル名（1行に1つ、例：my-editor.exe）",0,0,25,202,570,24);
            shortcut_control(L"EDIT",L"",ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN|WS_VSCROLL|WS_TABSTOP,shortcut_names,25,232,560,100);
            SendMessageW(shortcut_item(shortcut_names),EM_SETLIMITTEXT,4096,0);
            shortcut_control(L"STATIC",app().registration_settings?L"選択語があり、未確定入力がない時だけ登録画面を開きます。\nキーは配列変換後の英字です。Mは左Altを意味します。":L"チェックのないアプリでは、従来どおりC-\\でIMEを切り替えます。\n半角/全角キーは、この設定に関係なく利用できます。",0,0,25,350,570,48);
            if(app().registration_settings) {
                shortcut_control(L"BUTTON",L"単語登録キーを有効にする",BS_AUTOCHECKBOX|WS_TABSTOP,registration_enabled,25,408,240,28);
                shortcut_control(L"STATIC",L"キー",0,0,285,410,50,24);
                shortcut_control(L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP,registration_chord,340,406,245,28);
                SendMessageW(shortcut_item(registration_chord),EM_SETLIMITTEXT,24,0);
            }
            shortcut_control(L"BUTTON",L"保存",BS_DEFPUSHBUTTON|WS_TABSTOP,IDOK,340,app().registration_settings?458:418,115,30);
            shortcut_control(L"BUTTON",L"キャンセル",WS_TABSTOP,IDCANCEL,470,app().registration_settings?458:418,115,30);
            load_shortcuts();return 0;
        }
        if(message==WM_COMMAND && HIWORD(w)==BN_CLICKED) {
            if(LOWORD(w)==IDOK) {save_shortcuts();DestroyWindow(window);return 0;}
            if(LOWORD(w)==IDCANCEL) {DestroyWindow(window);return 0;}
        }
        if(message==WM_CLOSE) {DestroyWindow(window);return 0;}
        if(message==WM_DESTROY) {app().shortcuts_window=nullptr;EnableWindow(app().window,TRUE);if(!app().testing)SetActiveWindow(app().window);return 0;}
    } catch(const std::exception& e) {
        if(app().testing)error(e);else MessageBoxW(window,st::wide(e.what()).c_str(),L"キー設定を確認してください",MB_OK|MB_ICONERROR);
        return 0;
    }
    return DefWindowProcW(window,message,w,l);
}
void open_shortcuts(bool registration=false) {
    if(app().shortcuts_window) {SetForegroundWindow(app().shortcuts_window);return;}
    app().registration_settings=registration;
    HWND window=CreateWindowExW(WS_EX_DLGMODALFRAME|WS_EX_CONTROLPARENT,L"WnnImeShortcuts",registration?L"Tamago for Windows の単語登録キー":L"Tamago for Windows のキー設定",
        WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU,CW_USEDEFAULT,CW_USEDEFAULT,635,registration?540:500,app().window,nullptr,GetModuleHandleW(nullptr),nullptr);
    st::check(window!=nullptr,"Cannot open shortcut settings");EnableWindow(app().window,FALSE);
    if(!app().testing) {ShowWindow(window,SW_SHOW);SetFocus(shortcut_item(shortcut_terminal));}
}
LRESULT CALLBACK registration_route_procedure(HWND window,UINT message,WPARAM w,LPARAM l) {
    try {
        if(message==WM_COMMAND) {
            if(LOWORD(w)==IDOK) {
                const auto selected=SendMessageW(GetDlgItem(window,401),CB_GETCURSEL,0,0);
                st::check(selected==0||selected==1,"Select a registration method.");
                app().route_snapshot=st::save_registration_route(app().route_snapshot,
                    static_cast<wnn::registration_settings::Mode>(selected),work()+L"\\"+unique());
                status(L"単語登録方法を保存しました。次に開く登録画面から反映します。");
                DestroyWindow(window);return 0;
            }
            if(LOWORD(w)==IDCANCEL){DestroyWindow(window);return 0;}
        }
        if(message==WM_DESTROY){app().route_window=nullptr;EnableWindow(app().window,TRUE);if(!app().testing)SetForegroundWindow(app().window);return 0;}
    }catch(const std::exception& e){error(e);return 0;}
    return DefWindowProcW(window,message,w,l);
}
void open_registration_route() {
    if(app().route_window){SetForegroundWindow(app().route_window);return;}
    app().route_snapshot=wnn::registration_settings::load(wnn::registration_settings::default_path(),
        app().config_exists?wnn::registration_settings::Mode::wnn_sync:wnn::registration_settings::Mode::local);
    auto window=CreateWindowExW(WS_EX_DLGMODALFRAME|WS_EX_CONTROLPARENT,L"WnnImeRegistrationRoute",L"Tamago for Windows の単語登録方法",
        WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU,CW_USEDEFAULT,CW_USEDEFAULT,620,250,app().window,nullptr,GetModuleHandleW(nullptr),nullptr);
    st::check(window!=nullptr,"Cannot open registration settings.");app().route_window=window;
    auto add=[&](const wchar_t* cls,const wchar_t* label,DWORD style,int id,int x,int y,int width,int height){
        auto control=CreateWindowExW(0,cls,label,WS_CHILD|WS_VISIBLE|style,x,y,width,height,window,reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),GetModuleHandleW(nullptr),nullptr);
        st::check(control!=nullptr,"Cannot create registration settings control.");SendMessageW(control,WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);return control;};
    add(L"STATIC",L"udへの単語登録方法",0,0,20,15,550,24);
    auto combo=add(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,401,20,44,560,100);
    SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"設定したjserverへ直接登録・保存する"));
    SendMessageW(combo,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"WnnSync経由で登録する（既存Emacsが必要）"));
    SendMessageW(combo,CB_SETCURSEL,static_cast<unsigned>(app().route_snapshot.mode),0);
    add(L"STATIC",L"ほかの辞書はjserverへ直接登録します。設定は registration.conf に保存します。",0,0,20,85,560,42);
    add(L"STATIC",L"変更は次に開く単語登録画面から反映されます。",0,0,20,122,560,24);
    add(L"BUTTON",L"保存",WS_TABSTOP|BS_DEFPUSHBUTTON,IDOK,300,160,130,30);add(L"BUTTON",L"キャンセル",WS_TABSTOP,IDCANCEL,450,160,130,30);
    EnableWindow(app().window,FALSE);if(!app().testing){ShowWindow(window,SW_SHOW);SetFocus(combo);}
}
void create_controls() {
    control(L"STATIC",L"日本語入力",0,0,20,15,250,24);
    control(L"STATIC",L"バージョン " WNN_PRODUCT_VERSION,0,0,300,15,300,24);
    control(L"STATIC",L"句点（.）",0,0,25,48,100,24);
    auto p=control(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,period_id,125,44,120,100);
    SendMessageW(p,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"。")); SendMessageW(p,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"．"));
    control(L"STATIC",L"読点（,）",0,0,290,48,100,24);
    auto c=control(L"COMBOBOX",L"",CBS_DROPDOWNLIST|WS_TABSTOP,comma_id,390,44,120,100);
    SendMessageW(c,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"、")); SendMessageW(c,CB_ADDSTRING,0,reinterpret_cast<LPARAM>(L"，"));
    control(L"STATIC",L"",0,preview_id,25,83,580,24);
    control(L"BUTTON",L"確定した変換結果を学習する",BS_AUTOCHECKBOX|WS_TABSTOP,learning_id,25,115,470,26);
    control(L"STATIC",L"学習には、辞書一覧での書き込み許可も必要です。",0,0,25,146,570,24);
    control(L"BUTTON",L"キー設定…",WS_TABSTOP,shortcuts_id,25,175,180,30);
    control(L"BUTTON",L"単語登録キー…",WS_TABSTOP,registration_keys_id,220,175,180,30);
    control(L"BUTTON",L"単語登録…",WS_TABSTOP,register_word_id,415,175,180,30);
    control(L"BUTTON",L"入力・学習を保存",WS_TABSTOP,input_save_id,420,175,180,30);
    control(L"STATIC",L"接続・辞書",0,0,20,221,500,24);
    const wchar_t* labels[]={L"jserver",L"辞書ルート",L"Wnn利用者名"}; const int ids[]={server_id,root_id,user_id};
    for(int i=0;i<3;++i) {
        control(L"STATIC",labels[i],0,0,25,255+i*38,125,24);
        auto edit=control(L"EDIT",L"",ES_AUTOHSCROLL|WS_TABSTOP,ids[i],150,250+i*38,450,28);
        SendMessageW(edit,EM_SETLIMITTEXT,i==0 ? 255 : i==1 ? 99 : 63,0);
    }
    control(L"STATIC",L"辞書一覧TSV",0,0,25,371,125,24);
    control(L"EDIT",L"",ES_READONLY|ES_AUTOHSCROLL|WS_TABSTOP,catalog_id,150,366,450,28);
    control(L"BUTTON",L"TSVを選択…",WS_TABSTOP,import_id,25,408,135,30);
    control(L"BUTTON",L"設定を検査",WS_TABSTOP,validate_id,175,408,130,30);
    control(L"BUTTON",L"TCP接続を確認",WS_TABSTOP,connect_id,320,408,135,30);
    control(L"BUTTON",L"単語登録の方法…",WS_TABSTOP,registration_route_id,25,452,250,30);
    control(L"BUTTON",L"接続・辞書を保存",WS_TABSTOP,config_save_id,420,452,180,30);
    control(L"STATIC",L"",0,status_id,25,502,575,65);
    control(L"BUTTON",L"このユーザーでIMEを有効化",WS_TABSTOP,enable_id,25,577,310,30);
    control(L"BUTTON",L"閉じる",WS_TABSTOP,IDCANCEL,470,577,130,30);
}
LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    try {
        if(message==WM_CREATE) { app().window=window; create_controls(); load(); return 0; }
        if(message==WM_COMMAND) {
            const int id=LOWORD(w);
            if ((id==period_id || id==comma_id) && HIWORD(w)==CBN_SELCHANGE) preview();
            if(HIWORD(w)!=BN_CLICKED) return 0;
            if(id==IDCANCEL) { DestroyWindow(window); return 0; }
            if(id==input_save_id) {
                st::save_input({SendMessageW(item(period_id),CB_GETCURSEL,0,0)==1,SendMessageW(item(comma_id),CB_GETCURSEL,0,0)==1},SendMessageW(item(learning_id),BM_GETCHECK,0,0)==BST_CHECKED,app().registry.c_str());
                status(L"入力・学習設定を保存しました。句読点は次の新しい入力、学習は次の新しい変換から反映します。");
            }
            if(id==shortcuts_id) open_shortcuts();
            if(id==registration_keys_id) open_shortcuts(true);
            if(id==registration_route_id) open_registration_route();
            if(id==register_word_id) {
                st::check(wnn::broker::normal_runtime_context(),u8"普段のユーザーの通常権限で開いてください。");
                const auto broker=wnn::broker::installed_broker();st::check(wnn::broker::protected_runtime_path(broker),"Installed IME location could not be verified.");
                const auto executable=(fs::path(broker).parent_path()/L"wnn_word_register.exe").wstring();
                auto command=L"\""+executable+L"\"";STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
                st::check(CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,FALSE,0,nullptr,nullptr,&startup,&child)!=FALSE,"Could not open word registration.");
                CloseHandle(child.hThread);CloseHandle(child.hProcess);
            }
            if(id==import_id) import_catalog();
            if(id==validate_id) { const auto c=checked(); status(L"設定検査成功：辞書数 " + std::to_wstring(c.count) + L"。サーバーへは接続していません。"); }
            if(id==config_save_id) save_config();
            if(id==connect_id) connect_test();
            if(id==enable_id) {
                st::check(app().config_exists, "Save connection and dictionary settings first.");
                st::validate(app().original, app().original_tsv);
                const HRESULT hr = wnn::enable_user_profile();
                if (hr == E_ACCESSDENIED) throw std::runtime_error("Open settings without administrator elevation in your everyday account.");
                st::check(SUCCEEDED(hr), "Could not enable the IME. Check that Setup completed successfully.");
                st::check(wnn::broker::configure_user_runtime(),u8"IMEは有効化されましたが、通信窓口を起動できませんでした。通常権限で設定を開き直し、有効化を再実行してください。");
                status(L"このユーザーでIMEを有効化しました。Win+SpaceでTamago for Windowsを選べます。既定IMEの指定は行いません。");
            }
            return 0;
        }
        if(message==WM_APP+1) {
            { std::lock_guard<std::mutex> guard(app().mutex); status(app().result); }
            app().probing=false; EnableWindow(item(connect_id),TRUE); return 0;
        }
        if(message==WM_DESTROY) { PostQuitMessage(0); return 0; }
    } catch(const std::exception& e) { error(e); }
    return DefWindowProcW(window,message,w,l);
}
}
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,LPWSTR arguments,int show) {
    if(std::wstring(arguments)==L"--test-launch")return 23;
    const bool testing=std::wstring(arguments)==L"--test-ui";
    std::wstring test_folder;
    if(testing) {
        app().testing=true;
        test_folder=work()+L"\\ui-test-"+unique(); fs::create_directories(test_folder);
        SetEnvironmentVariableW(L"APPDATA",test_folder.c_str());
        app().registry=L"Software\\wnn-win-ime-test-ui-"+std::to_wstring(GetCurrentProcessId());
    }
    // 同一ユーザーの同時編集を防ぐ。別ユーザーの設定は別セッションで扱う。
    HANDLE mutex=CreateMutexW(nullptr,FALSE,L"Local\\WnnWinImeSettings");
    if(!mutex || GetLastError()==ERROR_ALREADY_EXISTS) { if(mutex) CloseHandle(mutex);HWND existing=FindWindowW(L"WnnImeSettings",nullptr);if(existing){ShowWindow(existing,SW_RESTORE);SetForegroundWindow(existing);}return 0; }
    CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    WNDCLASSW c{};c.hIcon=LoadIconW(instance,MAKEINTRESOURCEW(101));c.lpfnWndProc=procedure;c.hInstance=instance;c.lpszClassName=L"WnnImeSettings";c.hCursor=LoadCursor(nullptr,IDC_ARROW);c.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_BTNFACE+1);
    RegisterClassW(&c);
    WNDCLASSW route=c;route.lpfnWndProc=registration_route_procedure;route.lpszClassName=L"WnnImeRegistrationRoute";RegisterClassW(&route);
    WNDCLASSW shortcut=c;shortcut.lpfnWndProc=shortcuts_procedure;shortcut.lpszClassName=L"WnnImeShortcuts";RegisterClassW(&shortcut);
    HWND window=CreateWindowExW(WS_EX_CONTROLPARENT,c.lpszClassName,L"Tamago for Windows " WNN_PRODUCT_VERSION L" の設定",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_MINIMIZEBOX,CW_USEDEFAULT,CW_USEDEFAULT,650,670,nullptr,nullptr,instance,nullptr);
    if(testing && window) {
        try {
            st::check(!app().test_failed,"Hidden settings window loads defaults");
            SendMessageW(item(period_id),CB_SETCURSEL,1,0); SendMessageW(item(comma_id),CB_SETCURSEL,1,0);
            SendMessageW(item(learning_id),BM_SETCHECK,BST_CHECKED,0);
            SendMessageW(window,WM_COMMAND,MAKEWPARAM(input_save_id,BN_CLICKED),0);
            auto saved=wnn::read_input_settings(app().registry.c_str());
            st::check(!app().test_failed && saved.period && saved.comma && wnn_learning_setting_at(app().registry.c_str()),"UI saves only private registry");
            open_shortcuts();
            st::check(wnn::shortcuts::read(app().registry.c_str()).excluded==0,"Opening key settings preserves the existing behavior");
            SendMessageW(shortcut_item(shortcut_terminal),BM_SETCHECK,BST_CHECKED,0);
            SendMessageW(shortcut_item(shortcut_emacs),BM_SETCHECK,BST_CHECKED,0);
            SetWindowTextW(shortcut_item(shortcut_names),L"my-editor.exe");
            SendMessageW(app().shortcuts_window,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),0);
            const auto shortcut_saved=wnn::shortcuts::read(app().registry.c_str());
            st::check(!app().test_failed && !app().shortcuts_window && shortcut_saved.excluded==3 && shortcut_saved.executables==L"my-editor.exe","Key settings UI saves exclusions and custom executable names");
            st::check(wnn::read_input_settings(app().registry.c_str()).period && wnn_learning_setting_at(app().registry.c_str()),"Key settings preserve learning and punctuation");
            open_shortcuts();
            st::check(SendMessageW(shortcut_item(shortcut_terminal),BM_GETCHECK,0,0)==BST_CHECKED,"Saved key settings reopen");
            SendMessageW(shortcut_item(shortcut_all),BM_SETCHECK,BST_CHECKED,0);
            SendMessageW(app().shortcuts_window,WM_COMMAND,MAKEWPARAM(IDCANCEL,BN_CLICKED),0);
            st::check(wnn::shortcuts::read(app().registry.c_str()).excluded==3,"Cancel key settings leaves saved exclusions unchanged");
            open_shortcuts(true);
            st::check(SendMessageW(shortcut_item(shortcut_terminal),BM_GETCHECK,0,0)==BST_CHECKED,"Registration excludes Terminal by default");
            SetWindowTextW(shortcut_item(registration_chord),L"C-M-f");
            SendMessageW(app().shortcuts_window,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),0);
            st::check(wnn::registration::read_shortcut(app().registry.c_str()).key==L"C-M-f","Registration shortcut UI saves independently");
            st::check(wnn::shortcuts::read(app().registry.c_str()).excluded==3,"Registration shortcut preserves backslash rules");

            open_registration_route();
            st::check(SendMessageW(GetDlgItem(app().route_window,401),CB_GETCURSEL,0,0)==0,"Fresh setup defaults to direct registration");
            SendMessageW(app().route_window,WM_COMMAND,MAKEWPARAM(IDCANCEL,BN_CLICKED),0);
            st::check(!wnn::registration_settings::load(wnn::registration_settings::default_path()).exists,"Cancel registration method writes nothing");
            bool missing_rejected=false;
            try { checked(); } catch(const std::exception& e) {
                missing_rejected=std::string(e.what()).find(u8"TSVを選択")!=std::string::npos;
            }
            st::check(missing_rejected && !fs::exists(app().config),"Unselected TSV explains the next step without creating configuration");
            st::check(text(catalog_id).find(L"未選択")!=std::wstring::npos,"Fresh window does not display a nonexistent catalog as selected");
            const auto source=work()+L"\\"+unique()+L".tsv";
            const std::string sample=u8"# 日本語コメント\nud\tusr/{user}/ud\t-\t5\t1\t1\nsample\tpubdic/test.dic\t{user}/test.h\t1\t0\t1\n";
            st::write_new(source,sample);select_catalog(source);
            st::check(checked().count==2 && app().tsv==sample,"Real UTF-8 TSV import enables validation");
            const auto invalid=work()+L"\\"+unique()+L".tsv";
            st::write_new(invalid,std::string("\xff\xfe",2)+std::string("x\0",2));
            bool import_rejected=false;try {select_catalog(invalid);}catch(...){import_rejected=true;}
            st::check(import_rejected && app().tsv==sample && app().import_path==source,"Rejected UTF-16 import retains the previous valid TSV");
            save_config();
            st::check(st::read(source,WNN_TSV_LIMIT)==sample,"Import does not modify the original TSV");
            DeleteFileW(source.c_str());DeleteFileW(invalid.c_str());
            st::check(wnn::registration_settings::load(wnn::registration_settings::default_path()).mode==wnn::registration_settings::Mode::local,"First configuration persists direct registration");
            open_registration_route();SendMessageW(GetDlgItem(app().route_window,401),CB_SETCURSEL,1,0);
            SendMessageW(app().route_window,WM_COMMAND,MAKEWPARAM(IDOK,BN_CLICKED),0);
            st::check(!app().test_failed && wnn::registration_settings::load(wnn::registration_settings::default_path()).mode==wnn::registration_settings::Mode::wnn_sync,"Registration method UI saves WnnSync mode");
            auto bytes=st::read(app().config,WNN_CONFIG_LIMIT);
            auto loaded=st::validate(bytes,app().tsv);
            st::check(std::string(loaded.catalog).find("dictionaries-")==0,"UI imported TSV and switched configuration");
            load(); set(server_id,L"localhost:1"); save_config();
            st::check(st::read(app().config,WNN_CONFIG_LIMIT).find("server=localhost:1")!=std::string::npos,"UI saved connection change");
            st::check(wnn::registration_settings::load(wnn::registration_settings::default_path()).mode==wnn::registration_settings::Mode::wnn_sync,"Connection save preserves registration mode");
            auto route_file=wnn::registration_settings::default_path();DeleteFileW(route_file.c_str());
            open_registration_route();st::check(SendMessageW(GetDlgItem(app().route_window,401),CB_GETCURSEL,0,0)==1,"Legacy configuration without registration.conf keeps WnnSync");
            SendMessageW(app().route_window,WM_COMMAND,MAKEWPARAM(IDCANCEL,BN_CLICKED),0);
            auto last=st::read(app().config,WNN_CONFIG_LIMIT);
            set(server_id,L"invalid"); bool rejected=false;
            try { save_config(); } catch(...) { rejected=true; }
            st::check(rejected && st::read(app().config,WNN_CONFIG_LIMIT)==last,"Invalid connection leaves configuration intact");
            set(server_id,L"localhost:1");
            auto changed=last+"# external change\n";
            auto other=work()+L"\\"+unique();st::write_new(other,changed);
            st::check(ReplaceFileW(app().config.c_str(),other.c_str(),nullptr,0,nullptr,nullptr)!=0,"External change fixture");
            rejected=false;try { save_config(); } catch(...) { rejected=true; }
            st::check(rejected && st::read(app().config,WNN_CONFIG_LIMIT)==changed,"Concurrent configuration change rejected");
        } catch(const std::exception& e) { error(e); }
        DestroyWindow(window); RegDeleteTreeW(HKEY_CURRENT_USER,app().registry.c_str()); fs::remove_all(test_folder);
        CoUninitialize();CloseHandle(mutex);return app().test_failed ? 1 : 0;
    }
    if(window) { ShowWindow(window,show);SetForegroundWindow(window); MSG message{};while(GetMessageW(&message,nullptr,0,0)>0) if(!(app().route_window && IsDialogMessageW(app().route_window,&message)) && !(app().shortcuts_window && IsDialogMessageW(app().shortcuts_window,&message)) && !IsDialogMessageW(window,&message)) { TranslateMessage(&message);DispatchMessageW(&message); } }
    CoUninitialize();CloseHandle(mutex);return window ? 0 : 1;
}
