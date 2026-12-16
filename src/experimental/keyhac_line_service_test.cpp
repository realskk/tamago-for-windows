// SPDX-License-Identifier: LGPL-2.1-or-later
#define WNN_SERVICE_TEST
#define WNN_KEYHAC_CONTRACT_TEST
#include <windows.h>
namespace {
HWND fixture_foreground=nullptr;
HWND synthetic_foreground() {return fixture_foreground;}
}
// session 0には前景画面がない。前景窓だけを固定し、PID確認と編集処理は製品コードを通す。
#define GetForegroundWindow synthetic_foreground
#include "service.cpp"
#undef GetForegroundWindow
#include "logical_line_fixture.h"
#include <filesystem>

namespace {
class DocumentManager:public Ime::ComObject<Ime::ComInterface<ITfDocumentMgr>> {
public:
    ComPtr<ITfContext> context;
    STDMETHODIMP CreateContext(TfClientId,DWORD,IUnknown*,ITfContext**,TfEditCookie*) override {return E_NOTIMPL;}
    STDMETHODIMP Push(ITfContext*) override {return E_NOTIMPL;}
    STDMETHODIMP Pop(DWORD) override {return E_NOTIMPL;}
    STDMETHODIMP GetTop(ITfContext** result) override {*result=context;if(*result)(*result)->AddRef();return S_OK;}
    STDMETHODIMP GetBase(ITfContext** result) override {return GetTop(result);}
    STDMETHODIMP EnumContexts(IEnumTfContexts**) override {return E_NOTIMPL;}
};
class ThreadManager:public Ime::ComObject<Ime::ComInterface<ITfThreadMgr>> {
public:
    ComPtr<DocumentManager> document=ComPtr<DocumentManager>::make();
    STDMETHODIMP Activate(TfClientId*) override {return E_NOTIMPL;}
    STDMETHODIMP Deactivate() override {return E_NOTIMPL;}
    STDMETHODIMP CreateDocumentMgr(ITfDocumentMgr**) override {return E_NOTIMPL;}
    STDMETHODIMP EnumDocumentMgrs(IEnumTfDocumentMgrs**) override {return E_NOTIMPL;}
    STDMETHODIMP GetFocus(ITfDocumentMgr** result) override {*result=document;(*result)->AddRef();return S_OK;}
    STDMETHODIMP SetFocus(ITfDocumentMgr*) override {return E_NOTIMPL;}
    STDMETHODIMP AssociateFocus(HWND,ITfDocumentMgr*,ITfDocumentMgr**) override {return E_NOTIMPL;}
    STDMETHODIMP IsThreadFocus(BOOL* value) override {*value=TRUE;return S_OK;}
    STDMETHODIMP GetFunctionProvider(REFCLSID,ITfFunctionProvider**) override {return E_NOTIMPL;}
    STDMETHODIMP EnumFunctionProviders(IEnumTfFunctionProviders**) override {return E_NOTIMPL;}
    STDMETHODIMP GetGlobalCompartment(ITfCompartmentMgr**) override {return E_NOTIMPL;}
};
class ControlView:public Ime::ComObject<Ime::ComInterface<ITfContextView>> {
public:
    HWND window=nullptr;
    STDMETHODIMP GetRangeFromPoint(TfEditCookie,const POINT*,DWORD,ITfRange**) override {return E_NOTIMPL;}
    STDMETHODIMP GetTextExt(TfEditCookie,ITfRange*,RECT*,BOOL*) override {return E_NOTIMPL;}
    STDMETHODIMP GetScreenExt(RECT*) override {return E_NOTIMPL;}
    STDMETHODIMP GetWnd(HWND* out) override {*out=window;return S_OK;}
};
class RequestContext:public LineContext {
public:
    RequestContext(State& state,Document& doc):LineContext(state,doc){}
    ComPtr<ControlView> view=ComPtr<ControlView>::make();
    STDMETHODIMP GetActiveView(ITfContextView** out) override {*out=view;(*out)->AddRef();return S_OK;}
    bool deferred=false;
    unsigned requests=0;
    HRESULT request_hr=S_OK;
    ComPtr<ITfEditSession> pending;
    STDMETHODIMP RequestEditSession(TfClientId,ITfEditSession* session,DWORD flags,HRESULT* result) override {
        require((flags&TF_ES_READWRITE)!=0,"line requests write access");++requests;
        if(FAILED(request_hr)){*result=E_FAIL;return request_hr;}
        if(deferred){pending=session;*result=TF_S_ASYNC;return S_OK;}
        *result=session->DoEditSession(42);return S_OK;
    }
    void finish() {auto session=std::move(pending);require(!!session,"queued edit exists");session->DoEditSession(42);}
};
struct KeyhacContractProbe {
    static void connect(::Service& service,ThreadManager* manager) {
        const_cast<ComPtr<ITfThreadMgr>&>(service.threadMgr())=manager;
        service.has_focus_=true;
    }
    static void invalidate(::Service& service) {++service.generation_;}
    static void focus(::Service& service,bool value) {service.has_focus_=value;}
    static void arm(::Service& service,ITfContext* context,HWND owner,HWND focus){
        service.browser_line_context_=context;service.browser_line_generation_=service.generation_;
        service.browser_line_owner_=owner;service.browser_line_focus_=focus;service.browser_line_token_=37;service.browser_line_started_=GetTickCount64();
    }
    static bool permit(::Service& service,HWND window,UINT_PTR token=37,LPARAM signature=wnn::browser_line::permit_signature){
        const auto old=SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(&service));
        const auto result=::Service::message_proc(window,wnn::browser_line::permit_message,token,signature);
        SetWindowLongPtrW(window,GWLP_USERDATA,old);return result==1;
    }
    static void sequence(::Service& service,HWND notice,
        std::function<std::future<wnn::browser_line::Response>(const wnn::browser_line::Request&)> submit){
        service.message_window_=notice;service.test_browser_line_submit_=std::move(submit);
    }
    static void poll(::Service& service){service.poll_browser_line();}
    static size_t queued(::Service& service){return service.browser_line_queue_.size();}
    static void cancel(::Service& service){service.cancel_browser_lines();}
    static bool pending(::Service& service){return service.browser_line_request_.valid();}
    static void expire_queued(::Service& service){service.browser_line_queue_.front().received=GetTickCount64()-3001;}
    static void reading(::Service& service,bool value){service.model_.mode=value?wnn::Mode::reading:wnn::Mode::idle;}
};
void keyboard(bool control=false,bool shift=false,bool alt=false,bool win=false) {
    BYTE states[256]{};if(control)states[VK_CONTROL]=states[VK_LCONTROL]=0x80;
    if(shift)states[VK_SHIFT]=states[VK_LSHIFT]=0x80;
    if(alt)states[VK_MENU]=states[VK_LMENU]=0x80;
    if(win)states[VK_LWIN]=0x80;
    require(SetKeyboardState(states)!=FALSE,"private thread keyboard state");
}
bool key(::Service& service,ITfContext* context,UINT code,bool invoke,LPARAM extra=keyhac_own_input) {
    const auto before=SetMessageExtraInfo(extra);BOOL eaten=FALSE;
    auto hr=invoke?service.OnKeyDown(context,code,1,&eaten):service.OnTestKeyDown(context,code,1,&eaten);
    SetMessageExtraInfo(before);require(hr==S_OK,"key sink returned success");return eaten!=FALSE;
}
}
int main() {
    // 実ユーザーの入力/クリップボードへ触れない。SSHの非対話session 0だけで実行する。
    DWORD session=~DWORD(0);ProcessIdToSessionId(GetCurrentProcessId(),&session);
    if(session!=0) {std::puts("KEYHAC_LINE_SERVICE_SKIPPED requires noninteractive session 0");return 77;}
    try {
        wchar_t profile[32768],previous_data[32768];
        require(GetEnvironmentVariableW(L"USERPROFILE",profile,32768)>0,"private log root");
        const DWORD previous_length=GetEnvironmentVariableW(L"ProgramData",previous_data,32768);
        require(previous_length<32768,"environment length");
        const auto private_data=std::filesystem::path(profile)/L"tmp"/L"codex"/
            (L"wnn-line-service-"+std::to_wstring(GetCurrentProcessId()));
        std::filesystem::create_directories(private_data/L"wnn-win-ime-dev"/L"state");
        require(SetEnvironmentVariableW(L"ProgramData",private_data.c_str())!=FALSE,"private log isolation");
        struct Environment {const wchar_t* value;~Environment(){SetEnvironmentVariableW(L"ProgramData",value);}}
            environment{previous_length?previous_data:nullptr};
        BYTE original[256];require(GetKeyboardState(original)!=FALSE,"save thread keyboard state");
        struct Restore {BYTE* state;~Restore(){SetKeyboardState(state);}} restore{original};
        const auto window=CreateWindowExW(0,L"STATIC",L"Private line service test",WS_OVERLAPPEDWINDOW,
            0,0,300,100,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        require(window!=nullptr,"private window created");fixture_foreground=window;
        struct Close {HWND window;~Close(){DestroyWindow(window);}} close{window};
        State state;Document doc;doc.text=L"abcde\r\nnext";doc.start=doc.end=5;
        auto context=ComPtr<RequestContext>::make(state,doc);
        auto manager=ComPtr<ThreadManager>::make();manager->document->context=context;
        auto service=ComPtr<::Service>::make(nullptr);KeyhacContractProbe::connect(*service,manager);
        keyboard();
        require(key(*service,context,VK_F20,false),"test claims home");
        require(doc.start==5&&context->requests==0,"test never edits");
        require(key(*service,context,VK_F20,true)&&doc.start==0,"keydown moves to line start while keyboard closed");
        require(key(*service,context,VK_F21,true)&&doc.start==5,"keydown moves to logical end");
        doc.start=doc.end=2;
        require(key(*service,context,VK_F22,true)&&doc.text==L"ab\r\nnext","keydown cuts suffix");
        require(key(*service,context,VK_F22,true)&&doc.text==L"abnext","keydown cuts complete CRLF");
        require(OpenClipboard(window)!=FALSE,"open private session clipboard");
        auto block=GetClipboardData(CF_UNICODETEXT);auto text=static_cast<const wchar_t*>(GlobalLock(block));
        const bool copied=text&&std::wstring(text)==L"\r\n";if(text)GlobalUnlock(block);CloseClipboard();
        require(copied,"cut text reached private clipboard");
        const auto requests=context->requests;
        require(!key(*service,context,VK_F20,true,0)&&context->requests==requests,"physical F20 passes through");
        keyboard(true);
        require(!key(*service,context,VK_F20,true)&&context->requests==requests,"modified protocol passes through");
        keyboard();context->deferred=true;doc.start=doc.end=2;
        require(key(*service,context,VK_F20,true)&&doc.start==2,"deferred callback does not edit early");
        context->finish();require(doc.start==0,"deferred callback moves caret");
        doc.start=doc.end=2;key(*service,context,VK_F20,true);KeyhacContractProbe::invalidate(*service);
        context->finish();require(doc.start==2,"stale generation never edits");
        key(*service,context,VK_F20,true);manager->document->context=nullptr;context->finish();
        require(doc.start==2,"changed context never edits");manager->document->context=context;
        key(*service,context,VK_F20,true);KeyhacContractProbe::focus(*service,false);context->finish();
        require(doc.start==2,"lost focus never edits");KeyhacContractProbe::focus(*service,true);
        key(*service,context,VK_F20,true);fixture_foreground=nullptr;context->finish();
        require(doc.start==2,"missing foreground never edits");fixture_foreground=window;
        context->deferred=false;context->request_hr=TF_E_READONLY;
        require(key(*service,context,VK_F20,true)&&doc.start==2,"denied write does not edit");
        // 実機で見つかった一時文書は空でも、実EDITに本文がある状態を再現する。
        context->request_hr=S_OK;doc.static_flags=TS_SS_TRANSITORY;state.fail="get-selection";
        const auto edit=CreateWindowExW(0,L"EDIT",L"abcde",WS_CHILD|WS_VISIBLE|ES_MULTILINE,
            0,0,240,80,window,nullptr,GetModuleHandleW(nullptr),nullptr);
        require(edit!=nullptr,"native fixture control");ShowWindow(window,SW_SHOWNOACTIVATE);SetFocus(edit);
        context->view->window=edit;SendMessageW(edit,EM_SETSEL,5,5);
        require(key(*service,context,VK_F20,true)&&wnn::native_line::selected(edit,0,0),"transitory empty store uses native selection for home");
        require(key(*service,context,VK_F21,true)&&wnn::native_line::selected(edit,5,5),"transitory native end");
        SendMessageW(edit,EM_SETSEL,2,2);
        require(key(*service,context,VK_F22,true)&&GetWindowTextLengthW(edit)==2,"transitory native kill edits real control");
        require(SendMessageW(edit,EM_UNDO,0,0)&&GetWindowTextLengthW(edit)==5,"transitory native kill is undoable");
        const auto other=CreateWindowExW(0,L"EDIT",L"keep",WS_CHILD|WS_VISIBLE|ES_MULTILINE,
            0,0,240,80,window,nullptr,GetModuleHandleW(nullptr),nullptr);
        require(other!=nullptr,"second native control");SetFocus(edit);SendMessageW(edit,EM_SETSEL,2,2);
        context->view->window=window;context->deferred=true;
        require(key(*service,context,VK_F22,true),"queued native kill claimed");
        SetFocus(other);context->finish();
        require(GetWindowTextLengthW(other)==4&&GetWindowTextLengthW(edit)==5,"shared transitory context cannot redirect kill after focus changes");
        context->deferred=false;state.fail.clear();SetFocus(edit);
        KeyhacContractProbe::arm(*service,context,window,edit);
        require(KeyhacContractProbe::permit(*service,window),"browser permit accepts original context and focus");
        require(!KeyhacContractProbe::permit(*service,window,0)&&!KeyhacContractProbe::permit(*service,window,37,0),"browser permit refuses unknown token and signature");
        SetFocus(other);require(!KeyhacContractProbe::permit(*service,window),"browser permit refuses changed control");SetFocus(edit);
        KeyhacContractProbe::reading(*service,true);require(!KeyhacContractProbe::permit(*service,window),"browser permit refuses composition model");KeyhacContractProbe::reading(*service,false);
        KeyhacContractProbe::invalidate(*service);require(!KeyhacContractProbe::permit(*service,window),"browser permit refuses changed generation");
        KeyhacContractProbe::arm(*service,context,window,edit);manager->document->context=nullptr;
        require(!KeyhacContractProbe::permit(*service,window),"browser permit refuses changed document");manager->document->context=context;
        KeyhacContractProbe::arm(*service,context,window,edit);key(*service,context,VK_RIGHT,true);
        require(!KeyhacContractProbe::permit(*service,window),"browser permit refuses intervening input");
        KeyhacContractProbe::arm(*service,context,window,edit);
        require(!key(*service,context,VK_DELETE,false,wnn::browser_line::delete_extra(37)),"current broker delete test passes to the application");
        require(!key(*service,context,VK_DELETE,true,wnn::browser_line::delete_extra(37)),"current broker delete reaches the application");
        require(KeyhacContractProbe::permit(*service,window),"current broker delete does not invalidate its own completion check");
        require(key(*service,context,VK_DELETE,true,wnn::browser_line::delete_extra(36)),"old broker delete is swallowed");
        keyboard(true);
        require(!key(*service,context,VK_DELETE,false,wnn::browser_line::delete_extra(37)),"current broker selection delete test permits held Ctrl");
        require(!key(*service,context,VK_DELETE,true,wnn::browser_line::delete_extra(37)),"current broker selection delete permits held Ctrl");
        require(KeyhacContractProbe::permit(*service,window),"held Ctrl does not invalidate current selection delete");
        keyboard(true,true);require(key(*service,context,VK_DELETE,true,wnn::browser_line::delete_extra(37)),"broker delete with Shift is swallowed");
        keyboard(true,false,true);require(key(*service,context,VK_DELETE,true,wnn::browser_line::delete_extra(37)),"broker delete with Alt is swallowed");
        keyboard(true,false,false,true);require(key(*service,context,VK_DELETE,true,wnn::browser_line::delete_extra(37)),"broker delete with Win is swallowed");
        keyboard();
        key(*service,context,VK_RIGHT,false);
        require(key(*service,context,VK_DELETE,false,wnn::browser_line::delete_extra(37)),"broker delete after unclaimed application key is swallowed in test sink");
        require(key(*service,context,VK_DELETE,true,wnn::browser_line::delete_extra(37)),"broker delete after intervening input is swallowed");
        KeyhacContractProbe::arm(*service,context,window,edit);key(*service,context,VK_DELETE,true);
        require(!KeyhacContractProbe::permit(*service,window),"ordinary own-tag Delete invalidates the old broker request");
        // Promise transport exercises the production key sinks and sequencing
        // without loading a browser, querying real text, or sending input.
        const auto browser=CreateWindowExW(0,L"STATIC",L"Private browser focus",WS_CHILD|WS_VISIBLE,
            0,0,100,30,window,nullptr,GetModuleHandleW(nullptr),nullptr);
        require(browser!=nullptr,"synthetic browser control");SetFocus(browser);keyboard();
        context->deferred=false;state.fail.clear();doc.static_flags=TS_SS_TRANSITORY;
        std::vector<wnn::browser_line::Request> browser_requests;
        std::vector<std::shared_ptr<std::promise<wnn::browser_line::Response>>> replies;
        KeyhacContractProbe::sequence(*service,window,[&](const auto& request){
            browser_requests.push_back(request);auto reply=std::make_shared<std::promise<wnn::browser_line::Response>>();
            replies.push_back(reply);return reply->get_future();
        });
        size_t settled=0;
        auto finish=[&](HRESULT result){
            require(settled<replies.size(),"one outstanding promise exists");
            replies[settled++]->set_value({result,24});KeyhacContractProbe::poll(*service);
        };
        require(key(*service,context,VK_F20,false)&&key(*service,context,VK_F20,true),"first browser home accepted");
        require(browser_requests.size()==1&&browser_requests[0].command==wnn::line::Command::home,"home dispatched once");
        require(key(*service,context,VK_F21,false)&&browser_requests.size()==1,"test sink does not enqueue");
        require(key(*service,context,VK_F21,true)&&key(*service,context,VK_F22,true),"end and kill accepted while home pending");
        require(browser_requests.size()==1&&KeyhacContractProbe::queued(*service)==2,"later line commands wait instead of cancelling earlier command");
        finish(S_OK);require(browser_requests.size()==2&&browser_requests[1].command==wnn::line::Command::end,"end follows verified home");
        finish(S_OK);require(browser_requests.size()==3&&browser_requests[2].command==wnn::line::Command::kill,"kill follows verified end");
        require(browser_requests[0].token!=browser_requests[1].token&&browser_requests[1].token!=browser_requests[2].token,"each explicit command has its own token");
        finish(S_OK);require(!KeyhacContractProbe::pending(*service)&&!KeyhacContractProbe::queued(*service),"completed queue is empty");
        for(int interruption=0;interruption<8;++interruption){
            const auto before=browser_requests.size();
            key(*service,context,VK_F20,true);key(*service,context,VK_F22,true);
            require(browser_requests.size()==before+1&&KeyhacContractProbe::queued(*service)==1,"kill waits for preceding home");
            if(interruption==0)key(*service,context,VK_RIGHT,false); // unclaimed application key
            if(interruption==1)SetFocus(other);
            if(interruption==2)KeyhacContractProbe::invalidate(*service);
            if(interruption==3)KeyhacContractProbe::expire_queued(*service);
            if(interruption==5)key(*service,context,VK_F21,false,0); // physical/foreign F21
            if(interruption==6)KeyhacContractProbe::reading(*service,true);
            if(interruption==7)manager->document->context=nullptr;
            finish(interruption==4?E_FAIL:S_OK);
            require(browser_requests.size()==before+1&&!KeyhacContractProbe::queued(*service),"input/focus/generation/expiry/failure discards queued kill without replay");
            SetFocus(browser);KeyhacContractProbe::reading(*service,false);manager->document->context=context;
        }
        auto before_exception=browser_requests.size();
        key(*service,context,VK_F20,true);key(*service,context,VK_F22,true);
        replies[settled++]->set_exception(std::make_exception_ptr(std::runtime_error("synthetic broken transport")));
        KeyhacContractProbe::poll(*service);
        require(browser_requests.size()==before_exception+1&&!KeyhacContractProbe::queued(*service)
            &&!KeyhacContractProbe::pending(*service),"transport exception drops queued kill without replay");
        const auto before=browser_requests.size();
        key(*service,context,VK_F20,true);
        for(int repeat=0;repeat<10;++repeat)key(*service,context,VK_F22,true);
        require(browser_requests.size()==before+1&&KeyhacContractProbe::queued(*service)==8,"held-key backlog is bounded");
        KeyhacContractProbe::cancel(*service);finish(S_OK);
        require(browser_requests.size()==before+1&&!KeyhacContractProbe::queued(*service),"cancel clears bounded backlog");
        // Logical Alt-f/b arrive as own-tag Alt-F23/F24; they share the ordered
        // request path, and release of Alt must not open the browser menu.
        keyboard(false,false,true);
        const auto before_words=browser_requests.size();
        require(key(*service,context,VK_F23,false)&&browser_requests.size()==before_words,"word test sink is read-only");
        require(key(*service,context,VK_F23,true),"word forward accepted with Alt");
        require(key(*service,context,VK_F24,true),"word backward queues");
        require(browser_requests.size()==before_words+1&&browser_requests.back().command==wnn::line::Command::word_forward,"word forward metadata");
        finish(S_OK);require(browser_requests.back().command==wnn::line::Command::word_backward,"word backward follows forward");finish(S_OK);
        const auto before_preserved=browser_requests.size();
        BOOL word_eaten=FALSE;const auto previous_extra=GetMessageExtraInfo();
        SetMessageExtraInfo(keyhac_own_input);
        require(service->OnPreservedKey(context,kWnnKeyhacWordNext,&word_eaten)==S_OK&&word_eaten,
            "preserved word forward accepted with own tag");
        require(browser_requests.size()==before_preserved+1&&browser_requests.back().command==wnn::line::Command::word_forward,
            "preserved word uses same guarded broker path");finish(S_OK);
        word_eaten=FALSE;service->OnPreservedKey(context,kWnnKeyhacWordPrevious,&word_eaten);
        require(word_eaten&&browser_requests.back().command==wnn::line::Command::word_backward,
            "preserved word backward metadata");finish(S_OK);
        SetMessageExtraInfo(0);word_eaten=TRUE;
        service->OnPreservedKey(context,kWnnKeyhacWordNext,&word_eaten);
        require(!word_eaten&&browser_requests.size()==before_preserved+2,"physical preserved word is not claimed");
        SetMessageExtraInfo(keyhac_own_input);keyboard(true,false,true);word_eaten=TRUE;
        service->OnPreservedKey(context,kWnnKeyhacWordNext,&word_eaten);
        require(!word_eaten&&browser_requests.size()==before_preserved+2,"preserved Ctrl-Alt word is not claimed");
        SetMessageExtraInfo(previous_extra);keyboard(false,false,true);
        Ime::KeyEvent word_alt_release(WM_KEYUP,VK_MENU,static_cast<LPARAM>(1ULL<<31));
        require(service->filterKeyUp(word_alt_release)&&service->onKeyUp(word_alt_release,nullptr)
            &&!service->filterKeyUp(word_alt_release),"word command consumes Alt release exactly once");
        require(!key(*service,context,VK_F23,false,0),"physical F23 is not a word command");
        keyboard(true,false,true);require(!key(*service,context,VK_F23,false),"Ctrl-Alt-F23 not accepted");
        keyboard();require(!key(*service,context,VK_F23,false),"unmodified F23 not accepted");
        KeyhacContractProbe::reading(*service,true);keyboard(false,false,true);
        const auto before_reading=browser_requests.size();
        require(key(*service,context,VK_F23,true)&&browser_requests.size()==before_reading,"reading uses existing model action, not confirmed text calculation");
        KeyhacContractProbe::reading(*service,false);keyboard();
        const auto before_deferred=browser_requests.size();
        context->deferred=true;
        key(*service,context,VK_F20,true);key(*service,context,VK_RIGHT,false);context->finish();
        require(browser_requests.size()==before_deferred,"ordinary key also cancels a not-yet-started asynchronous browser edit session");
        context->deferred=false;
        KeyhacContractProbe::sequence(*service,nullptr,{});
        DestroyWindow(browser);DestroyWindow(other);DestroyWindow(edit);context->deferred=false;state.fail.clear();doc.static_flags=0;
        const_cast<ComPtr<ITfThreadMgr>&>(service->threadMgr())=nullptr;
        std::puts("KEYHAC_LINE_SERVICE_OK sink/session/edit/clipboard/stale-focus synthetic_only mock_context mock_foreground session=0");return 0;
    } catch(const std::exception& error){std::printf("KEYHAC_LINE_SERVICE_FAILED %s\n",error.what());return 1;}
}
