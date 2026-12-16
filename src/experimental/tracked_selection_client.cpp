// SPDX-License-Identifier: LGPL-2.1-or-later
#include <cstdio>
#include <iostream>
#include <sstream>
#define WNN_TRACKED_SELECTION_CLIENT
#include "browser_line_worker.cpp"
#include "selection_state.h"
namespace {
using namespace wnn::browser_line;
constexpr wchar_t scope_property[]=L"Wnn.KeyhacSelectionScope.1";
struct Target {Request request;UINT_PTR epoch=0;};
bool target(Target& out){
    out={};auto& r=out.request;r.owner=GetForegroundWindow();r.thread=GetWindowThreadProcessId(r.owner,&r.process);
    GUITHREADINFO gui{sizeof(gui)};
    if(!r.owner||!r.thread||!browser_process(r.process)||!GetGUIThreadInfo(r.thread,&gui)||!gui.hwndFocus)return false;
    r.focus=gui.hwndFocus;r.started=GetTickCount64();
    HWND previous=nullptr;
    for(int index=0;index<64;++index){
        auto window=FindWindowExW(HWND_MESSAGE,previous,L"WnnExperimentalBackend",nullptr);if(!window)return false;
        DWORD process=0;const auto thread=GetWindowThreadProcessId(window,&process);
        const auto epoch=reinterpret_cast<UINT_PTR>(GetPropW(window,scope_property));
        if(thread==r.thread&&process==r.process&&epoch){r.notice=window;out.epoch=epoch;return true;}
        previous=window;
    }
    return false;
}
#ifdef WNN_BROWSER_WORD_FIXTURE
DWORD fixture_process=0;
bool fixture_target(Target& out){
    struct Search{DWORD process;HWND found=nullptr;} search{fixture_process};
    EnumWindows([](HWND window,LPARAM value)->BOOL{
        auto& s=*reinterpret_cast<Search*>(value);DWORD pid=0;wchar_t type[64]{};
        GetWindowThreadProcessId(window,&pid);GetClassNameW(window,type,64);
        if(pid==s.process&&!wcscmp(type,L"Chrome_WidgetWin_1")){s.found=window;return FALSE;}return TRUE;
    },reinterpret_cast<LPARAM>(&search));
    out={};out.request.owner=out.request.focus=search.found;out.request.process=fixture_process;
    out.request.thread=GetWindowThreadProcessId(search.found,nullptr);out.request.started=GetTickCount64();out.epoch=1;
    return search.found!=nullptr;
}
#endif
bool current(Target& out){
#ifdef WNN_BROWSER_WORD_FIXTURE
    if(fixture_process)return fixture_target(out);
#endif
    return target(out);
}
bool same_target(const Target& a,const Target& b){
    return a.epoch==b.epoch&&a.request.owner==b.request.owner&&a.request.focus==b.request.focus
        &&a.request.notice==b.request.notice&&a.request.process==b.request.process&&a.request.thread==b.request.thread;
}
struct Session {
    Target held{};wnn::selection::State state;wnn::selection::Plan plan;
    std::unique_ptr<UiaEditor> editor;uint32_t stage=0;bool pending=false,visual=false;unsigned sequence=0;
    bool field(UiaEditor& edit){
#ifdef WNN_BROWSER_WORD_FIXTURE
        if(fixture_process){
            using Microsoft::WRL::ComPtr;
            ComPtr<IUIAutomation> automation;ComPtr<IUIAutomationElement> root,element;ComPtr<IUIAutomationCondition> condition;
            VARIANT value{};value.vt=VT_BSTR;value.bstrVal=SysAllocString(L"WnnWordFixture");
            const bool ok=SUCCEEDED(CoCreateInstance(CLSID_CUIAutomation8,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&automation)))
                &&automation->ElementFromHandle(held.request.owner,&root)==S_OK&&root
                &&automation->CreatePropertyCondition(UIA_NamePropertyId,value,&condition)==S_OK&&condition
                &&root->FindFirst(TreeScope_Descendants,condition.Get(),&element)==S_OK&&element;
            VariantClear(&value);if(!ok)return false;edit.test_element(element.Get());
        }
#endif
        return true;
    }
    bool valid(){Target now;return current(now)&&same_target(held,now);}
    void reset(){pending=false;state.reset();editor.reset();}
    bool prepare(const std::string& command,int& key,int& modifiers,int& count){
        if(pending){reset();return false;}
        Target now;if(!current(now)){reset();return false;}
        const bool continuing=editor&&same_target(held,now);held=now;
        auto next=std::make_unique<UiaEditor>(held.request,[this]{return valid();},stage);
        if(!field(*next)||next->initialize()!=S_OK){reset();return false;}
        if(!continuing||!next->same_element(*editor))state.reset();
        Snapshot before;
        if(next->read(before,false)!=S_OK||!valid()){reset();return false;}
        editor=std::move(next);key=modifiers=count=0;visual=false;
        if(command=="begin"){
            // A fresh mark starts from a real caret, never an unknown mouse end.
            if(before.first!=before.last){
                if(!state.recover_owned(held.epoch,before)){reset();return false;}
                key=before.active==before.first?VK_LEFT:VK_RIGHT;count=1;
            }
            if(!state.begin(held.epoch,before,plan)){reset();return false;}
        }else if(command=="all"){
            // Ctrl+A's before-end is irrelevant; its native endpoint is tested
            // independently against the browser DOM in the private fixture.
            before.active=before.last;before.active_known=true;
            if(!state.all(held.epoch,before,plan)){reset();return false;}
            key='A';modifiers=2;count=1;
        }else{
            if(!state.recover_owned(held.epoch,before)){reset();return false;}
            if(command=="cancel"){
                if(!state.cancel(held.epoch,before,plan)){reset();return false;}
                if(before.first!=before.last){key=before.active==before.first?VK_LEFT:VK_RIGHT;count=1;}
            }else{
                size_t destination=before.active;
                if(command=="n"||command=="p"){
                    if(!state.move(held.epoch,before,destination,plan)){reset();return false;}
                    visual=true;key=command=="n"?VK_DOWN:VK_UP;modifiers=1;count=1;
                    pending=true;++sequence;return valid();
                }
                if(command=="f"||command=="b"){
                    if(!editor->character_target(before.active,command=="b",destination)){reset();return false;}
                }else if(command=="a"||command=="e"){
                    if(command=="a")while(destination&&!wnn::native_line::hard_break(before.text[destination-1]))--destination;
                    else while(destination<before.text.size()&&!wnn::native_line::hard_break(before.text[destination]))++destination;
                }else if(command=="word-f"||command=="word-b"){
                    if(wnn::word_calculator::calculate(before.text,before.active,command=="word-f"?1:-1,destination)!=S_OK){reset();return false;}
                }else {reset();return false;}
                if(!state.move(held.epoch,before,destination,plan)||!editor->movement_from(before.active,destination,count)){reset();return false;}
                key=destination<before.active?VK_LEFT:VK_RIGHT;modifiers=1;
            }
        }
        pending=true;++sequence;return valid();
    }
    bool confirm(unsigned token){
        if(!pending||token!=sequence||!valid()||!editor){reset();return false;}
        const auto deadline=GetTickCount64()+(visual?150:600);
        do{
            Snapshot actual;
            if(editor->read(actual,false)!=S_OK||!valid()||actual.text!=plan.before.text){reset();return false;}
            if(visual){
                // Native Shift+Up/Down owns the fixed anchor. Only the other
                // endpoint can be the moving point; no API direction guessed.
                if(actual.first!=plan.anchor&&actual.last!=plan.anchor){reset();return false;}
                const auto point=actual.first==plan.anchor?actual.last:actual.first;
                if(!same_span(actual,plan.before)||GetTickCount64()>=deadline){
                    if(!state.move(held.epoch,plan.before,point,plan)){reset();return false;}
                    visual=false;
                }
            }
            if(!visual&&same_span(actual,plan.after)){
                actual.active=plan.after.active;actual.active_known=true;
                pending=false;return state.commit(plan,held.epoch,actual);
            }
            if(!visual&&!same_span(actual,plan.before)){
                // Several native arrow events may already have been queued.
                // An intermediate range must keep our anchor and stay inside
                // this one planned movement. It is never committed early.
                if(actual.first!=plan.anchor&&actual.last!=plan.anchor){reset();return false;}
                const auto point=actual.first==plan.anchor?actual.last:actual.first;
                if(point<std::min(plan.before.active,plan.after.active)||point>std::max(plan.before.active,plan.after.active)){reset();return false;}
            }
            Sleep(5);
        }while(GetTickCount64()<=deadline+5);
        reset();return false;
    }
};
}
int wmain(int argc,wchar_t** argv){
    DWORD session=0;ProcessIdToSessionId(GetCurrentProcessId(),&session);
#ifdef WNN_BROWSER_WORD_FIXTURE
    if(argc!=3||session||wcscmp(argv[1],L"--fixture"))return 77;
    fixture_process=wcstoul(argv[2],nullptr,10);if(!fixture_process)return 77;
    DWORD peer=~DWORD(0);if(!ProcessIdToSessionId(fixture_process,&peer)||peer)return 77;
#else
    if(argc!=1||!session)return 77;
#endif
    if(FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)))return 66;
    {
        Session state;char line[128];
        while(std::cin.getline(line,sizeof(line))){
            std::istringstream input(line);std::string operation,command,extra;unsigned token=0;
            input>>operation;
            if(operation=="reset"&&!(input>>extra)){state.reset();std::cout<<"RESET\n";}
            else if(operation=="prepare"&&(input>>command)&&!(input>>extra)){
                int key=0,modifiers=0,count=0;
                if(state.prepare(command,key,modifiers,count))std::cout<<"READY "<<state.sequence<<' '<<key<<' '<<modifiers<<' '<<count<<'\n';
                else std::cout<<"REFUSED\n";
            }else if(operation=="confirm"&&(input>>token)&&!(input>>extra)){
                if(state.confirm(token))std::cout<<"OK "<<(state.state.marked()?1:0)<<'\n';else std::cout<<"REFUSED\n";
            }else {state.reset();std::cout<<"REFUSED\n";}
            std::cout.flush();
        }
    }
    CoUninitialize();return 0;
}
