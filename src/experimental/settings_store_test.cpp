// SPDX-License-Identifier: LGPL-2.1-or-later
#include "settings_store.h"
#include <cstdio>
namespace st=wnn::settings;
int main() {
    const auto key=std::wstring(L"Software\\wnn-win-ime-test-settings-")+std::to_wstring(GetCurrentProcessId());
    try {
        st::check(!wnn::read_input_settings(key.c_str()).period, "Missing setting defaults");
        for(bool p:{false,true}) for(bool c:{false,true}) for(bool learning:{false,true}) {
            st::save_input({p,c},learning,key.c_str());
            auto input=wnn::read_input_settings(key.c_str());
            st::check(input.period==p && input.comma==c && (wnn_learning_setting_at(key.c_str())!=0)==learning,"Registry round trip");
        }
        HKEY test=nullptr; st::check(RegOpenKeyExW(HKEY_CURRENT_USER,key.c_str(),0,KEY_SET_VALUE,&test)==ERROR_SUCCESS,"Open fixture");
        DWORD bad=4; RegSetValueExW(test,L"InputPunctuation",0,REG_DWORD,reinterpret_cast<BYTE*>(&bad),sizeof(bad));
        auto value=wnn::read_input_settings(key.c_str());st::check(!value.period && !value.comma,"Invalid punctuation defaults");
        RegSetValueExW(test,L"InputPunctuation",0,REG_SZ,reinterpret_cast<const BYTE*>(L"3"),4);RegCloseKey(test);
        value=wnn::read_input_settings(key.c_str());st::check(!value.period && !value.comma,"Wrong registry type defaults");
        namespace sk=wnn::shortcuts;
        st::check(sk::read(key.c_str()).excluded==0,"Missing shortcut settings retain IME toggle");
        for(DWORD flags=0;flags<16;++flags) {
            st::save_shortcuts({flags,L"my-editor.exe\nAnother.EXE"},key.c_str());
            const auto v=sk::read(key.c_str());
            st::check(v.excluded==flags && v.executables==L"my-editor.exe\nAnother.EXE","Shortcut registry round trip");
        }
        st::save_shortcuts({sk::terminal|sk::emacs|sk::x_emacs,L"my-editor.exe"},key.c_str());
        const auto rules=sk::read(key.c_str());
        st::check(sk::pass_through(rules,L"C:\\Apps\\WINDOWSTERMINAL.EXE") && sk::pass_through(rules,L"OpenConsole.exe"),"Terminal frontend and console host");
        st::check(sk::pass_through(rules,L"emacs.exe") && sk::pass_through(rules,L"emacs-30.2.exe") && !sk::pass_through(rules,L"emacsclient.exe"),"Native Emacs with versioned executable");
        st::check(sk::pass_through(rules,L"vcxsrv.exe",L"VcXsrv.xwin.Emacs.0") && !sk::pass_through(rules,L"vcxsrv.exe",L"VcXsrv.xwin.XTerm.0"),"X Emacs excludes only an identified Emacs window");
        st::check(!sk::pass_through(rules,L"vcxsrv.exe") && !sk::pass_through(rules,L"vcxsrv.exe",L"VcXsrv.xwin.NotEmacs.0") && !sk::pass_through(rules,L"chrome.exe",L"Emacs"),"Unknown X window and unrelated app are not excluded");
        st::check(sk::pass_through(rules,L"C:\\Apps\\MY-EDITOR.EXE") && !sk::pass_through(rules,L"chrome.exe"),"Custom names compare whole executable names");
        st::check(sk::pass_through({sk::all,{}},L"chrome.exe") && !sk::pass_through({},L"emacs.exe"),"All-app pass-through and old default");
        for(const auto& invalid:{L"C:\\editor.exe",L"*.exe",L"editor",L"editor.exe\n../bad.exe"}) {
            bool bad_name=false;try {st::save_shortcuts({sk::all,invalid},key.c_str());}catch(...){bad_name=true;}
            st::check(bad_name && sk::read(key.c_str()).excluded==rules.excluded,"Invalid executable list leaves shortcuts unchanged");
        }
        st::check(wnn_learning_setting_at(key.c_str()),"Shortcut changes preserve learning");
        namespace reg=wnn::registration;
        auto registration=reg::read_shortcut(key.c_str());
        st::check(registration.enabled&&registration.key==L"C-M-d"&&registration.exclusions.excluded==7,"Default registration chord and exclusions");
        registration.key=L"C-M-S-f";registration.exclusions={sk::x_emacs,L"custom.exe"};registration.enabled=false;
        st::save_registration_shortcut(registration,key.c_str());
        const auto saved=reg::read_shortcut(key.c_str());
        st::check(!saved.enabled&&saved.key==registration.key&&saved.exclusions.excluded==4&&saved.exclusions.executables==L"custom.exe","Registration shortcut atomic round trip");
        for(auto keyname:{L"C-c",L"M-d",L"C-M-1",L"C-C-M-d",L"C-M-dd"}) {
            auto invalid=registration;invalid.key=keyname;bool rejected=false;
            try{st::save_registration_shortcut(invalid,key.c_str());}catch(...){rejected=true;}
            st::check(rejected&&reg::read_shortcut(key.c_str()).key==registration.key,"Invalid registration shortcut leaves settings unchanged");
        }
        st::check(sk::read(key.c_str()).excluded==rules.excluded&&wnn_learning_setting_at(key.c_str()),"Registration setting preserves backslash and learning");
        namespace route=wnn::registration_settings;
        wchar_t profile[32768]{};st::check(GetEnvironmentVariableW(L"USERPROFILE",profile,32768)>0,"Test profile exists");
        const auto folder=std::filesystem::path(profile)/L"tmp"/L"codex"/(L"registration-route-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
        std::filesystem::create_directories(folder);
        struct Cleanup {std::filesystem::path folder;~Cleanup(){std::error_code error;std::filesystem::remove_all(folder,error);}} cleanup{folder};
        const auto route_path=(folder/L"registration.conf").wstring();
        auto missing=route::load(route_path);
        st::check(!missing.exists&&missing.mode==route::Mode::wnn_sync,"Missing route preserves legacy WnnSync");
        auto local=st::save_registration_route(missing,route::Mode::local,(folder/L"save-1").wstring());
        st::check(local.exists&&route::load(route_path).mode==route::Mode::local,"Direct route round trip");
        auto synced=st::save_registration_route(local,route::Mode::wnn_sync,(folder/L"save-2").wstring());
        bool stale=false;try{st::save_registration_route(local,route::Mode::local,(folder/L"save-stale").wstring());}catch(...){stale=true;}
        st::check(stale&&route::load(route_path).mode==route::Mode::wnn_sync,"Stale route settings cannot overwrite a newer choice");
        bool write_failed=false;try{st::save_registration_route(synced,route::Mode::local,(folder/L"missing"/L"stage").wstring());}catch(...){write_failed=true;}
        st::check(write_failed&&route::load(route_path).mode==route::Mode::wnn_sync,"Failed route write retains previous settings");
        st::check(route::parse("\xef\xbb\xbf# comment\r\nversion = 1\r\nword_registration = local\r\n")==route::Mode::local,"Route supports BOM, comments and CRLF");
        for(const auto& bytes:{std::string("version=1\nword_registration=invalid\n"),std::string("version=1\nword_registration=local\nword_registration=wnn-sync\n"),std::string("version=2\nword_registration=local\n"),std::string("version=1\n"),std::string("version=1\nword_registration=local\nextra=yes\n"),std::string("version=1\nword_registration=local\n\0",35),std::string(4097,'x')}) {
            bool invalid=false;try{route::parse(bytes);}catch(...){invalid=true;}st::check(invalid,"Invalid route does not silently choose a registration path");
        }
        st::check(sk::read(key.c_str()).excluded==rules.excluded&&wnn_learning_setting_at(key.c_str()),"Registration method leaves keyboard and learning settings intact");
        const std::string config="# comment\nversion=1\nserver=localhost:0\ndictionary_root=/dic/\nuser=alice\ncatalog=wnn.tsv\nfuzokugo=full.fzk\nparameters=2 10 2 45 100 200 5 1 40 -100 200 -100 200 80 200 200 200\n";
        const std::string tsv="sample\tpubdic/test.dic\t{user}/test.h\t1\t0\t1\n";
        auto edited=st::edit(config,"127.0.0.1:0","/new/","bob","new.tsv");
        auto parsed=st::validate(edited,tsv);
        st::check(std::string(parsed.server)=="127.0.0.1:0" && std::string(parsed.user)=="bob" && parsed.first_frequency=="/new/bob/test.h", "Edited connection and user expansion");
        const std::string user_dictionary="ud\tusr/{user}/ud\t-\t5\t1\t1\n";
        const auto no_external=st::validate(edited,user_dictionary+tsv);
        st::check(no_external.count==2 && no_external.first_frequency.empty(),"User dictionary first without external frequency");
        st::check(edited.find("# comment\n")!=edited.npos && edited.find("parameters=2 10")!=edited.npos,"Preserve comments and advanced fields");
        bool rejected=false;try { st::edit(config,"localhost:0\nuser=evil","/dic/","alice","wnn.tsv"); } catch(...) { rejected=true; }
        st::check(rejected,"Reject injected configuration line");
        rejected=false;try { st::validate(edited,"invalid"); } catch(...) { rejected=true; }
        st::check(rejected,"Reject invalid catalog before save");
        st::check(st::wide(st::utf8(L"日本語の設定"))==L"日本語の設定","Unicode path/text round trip");
        RegDeleteTreeW(HKEY_CURRENT_USER,key.c_str());puts("SETTINGS_STORE_OK (private registry; no connection)");return 0;
    } catch(const std::exception& error) { RegDeleteTreeW(HKEY_CURRENT_USER,key.c_str());printf("FAIL %s\n",error.what());return 1; }
}
