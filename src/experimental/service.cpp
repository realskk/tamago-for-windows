// SPDX-License-Identifier: LGPL-2.1-or-later
#include "ids.h"
#include "model.h"
#include "composition_action.h"
#include "key_input.h"
#include "popup.h"
#include "popup_layout.h"
#include "session_view.h"
#include "confirmed_learning.h"
#include "isolated_config.h"
#include "learning_setting.h"
#include "input_settings.h"
#include "shortcut_settings.h"
#include "registration_shortcut.h"
#include "registration_selection.h"
#include "registration_invocation.h"
#include "settings_invocation.h"
#include "mode_button.h"
#include "logical_line.h"
#include "browser_line_request.h"
#include "native_line.h"
#include "latency.h"
#include <future>
#include <deque>
#include "ImeModule.h"
#include "TextService.h"
#include "DisplayAttributeInfo.h"
#include <ime.h>
#include "activation_context.h"
#include <mutex>
#include <new>

namespace {
HINSTANCE instance = nullptr;
constexpr UINT backend_ready_message = WM_APP + 67;
// 固定Keyhac 2.10.1のSendInput識別値。未確定状態はキー到着時にこのスレッドで判定する。
constexpr LPARAM keyhac_own_input = 0x4B484301;
constexpr wchar_t keyhac_navigation_capability[] = L"Wnn.KeyhacCandidateArrows.1";
constexpr wchar_t keyhac_selection_scope[]=L"Wnn.KeyhacSelectionScope.1";
constexpr wchar_t keyhac_word_capability[] = L"Wnn.KeyhacWordMotion.1";
constexpr wchar_t keyhac_line_capability[] = L"Wnn.KeyhacLogicalLines.1";
std::optional<wnn::Action> keyhac_line_action(Ime::KeyEvent& key, LPARAM extra) {
    if(extra!=keyhac_own_input||key.isKeyDown(VK_CONTROL)||key.isKeyDown(VK_SHIFT)
        ||key.isKeyDown(VK_LWIN)||key.isKeyDown(VK_RWIN))return {};
    const bool alt=wnn::alt_down(key.keyStates(),key.lParam());
    if(key.keyCode()==VK_F23||key.keyCode()==VK_F24){
        if(!alt)return {};
        return key.keyCode()==VK_F23?wnn::Action::segment_next:wnn::Action::segment_previous;
    }
    if(alt)return {};
    switch(key.keyCode()) {
    case VK_F20:return wnn::Action::home;
    case VK_F21:return wnn::Action::end;
    case VK_F22:return wnn::Action::kill_end;
    default:return {};
    }
}
std::atomic<UINT_PTR> backend_notice_sequence{0};
using Ime::ComPtr;
void trace(const char* event, HRESULT status = S_OK) {
    wchar_t data[32768];
    const DWORD length = GetEnvironmentVariableW(L"ProgramData", data, 32768);
    if (!length || length >= 32768) return;
    const auto path = std::wstring(data) + L"\\wnn-win-ime-dev\\state\\experimental-runtime-" + std::to_wstring(GetCurrentProcessId()) + L".log";
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME now{}; GetSystemTime(&now);
    char line[220];
    const int size = sprintf_s(line, "%04u-%02u-%02uT%02u:%02u:%02uZ %s hr=0x%08lx\n",
        now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond,
        event, static_cast<unsigned long>(status));
    if (size > 0) { DWORD written = 0; WriteFile(file, line, static_cast<DWORD>(size), &written, nullptr); }
    CloseHandle(file);
}

std::vector<ComPtr<Ime::DisplayAttributeInfo>> attributes() {
    std::vector<ComPtr<Ime::DisplayAttributeInfo>> result;
    auto reading = ComPtr<Ime::DisplayAttributeInfo>::make(kWnnReadingAttr);
    reading->setDescription(L"Wnn reading"); reading->setLineStyle(TF_LS_DOT);
    reading->setAttrInfo(TF_ATTR_INPUT); result.push_back(std::move(reading));
    auto converted = ComPtr<Ime::DisplayAttributeInfo>::make(kWnnConvertedAttr);
    converted->setDescription(L"Wnn converted"); converted->setLineStyle(TF_LS_SOLID);
    converted->setAttrInfo(TF_ATTR_CONVERTED); result.push_back(std::move(converted));
    auto target = ComPtr<Ime::DisplayAttributeInfo>::make(kWnnTargetAttr);
    target->setDescription(L"Wnn target segment"); target->setLineStyle(TF_LS_SOLID);
    target->setLineBold(true); target->setBackgroundSysColor(COLOR_HIGHLIGHT);
    target->setTextSysColor(COLOR_HIGHLIGHTTEXT); target->setAttrInfo(TF_ATTR_TARGET_CONVERTED);
    result.push_back(std::move(target));
    return result;
}

class Service final : public Ime::TextService {
    LPARAM keyhac_input_extra_ = 0;
    bool keyhac_input_seen_ = false;
    bool keyhac_line_ready_ = false;
    UINT_PTR selection_focus_epoch_=0;
    unsigned line_trace_remaining_ = 256;
    void trace_line(const char* event,HRESULT result=S_OK) {
        // 行操作の専用キーだけを上限付きで診断し、通常キーや本文は記録しない。
        if(line_trace_remaining_) { --line_trace_remaining_;trace(event,result); }
    }
    std::future<wnn::browser_line::Response> browser_line_request_;
    uint32_t browser_line_token_=0;
    uint64_t browser_line_input_epoch_=0;
    struct QueuedBrowserLine {wnn::line::Command command;ULONGLONG received;};
    std::deque<QueuedBrowserLine> browser_line_queue_;
#ifdef WNN_KEYHAC_CONTRACT_TEST
    std::function<std::future<wnn::browser_line::Response>(const wnn::browser_line::Request&)> test_browser_line_submit_;
#endif
    uint64_t browser_line_generation_=0;
    ULONGLONG browser_line_started_=0;
    ComPtr<ITfContext> browser_line_context_;
    HWND browser_line_owner_=nullptr,browser_line_focus_=nullptr;
    bool browser_line_permitted(UINT_PTR token){
        return token&&token==browser_line_token_&&has_focus_&&model_.mode==wnn::Mode::idle&&!isComposing()
            &&browser_line_started_&&GetTickCount64()>=browser_line_started_&&GetTickCount64()-browser_line_started_<=3000
            &&generation_==browser_line_generation_&&browser_line_context_
            &&currentContext()==static_cast<ITfContext*>(browser_line_context_)
            &&GetForegroundWindow()==browser_line_owner_&&GetFocus()==browser_line_focus_;
    }
    void cancel_browser_lines() {
        ++browser_line_token_;++browser_line_input_epoch_;browser_line_queue_.clear();
    }
    void invalidate_browser_line_key(WPARAM key){
        if(key!=VK_CONTROL&&key!=VK_LCONTROL&&key!=VK_RCONTROL&&key!=VK_SHIFT&&key!=VK_LSHIFT&&key!=VK_RSHIFT
            &&key!=VK_MENU&&key!=VK_LMENU&&key!=VK_RMENU&&key!=VK_LWIN&&key!=VK_RWIN)cancel_browser_lines();
    }
    void observe_browser_line_key(ITfContext* context,Ime::KeyEvent& key){
        // Explicit own-tagged line commands on this context form one ordered
        // sequence. Any ordinary key still cancels old asynchronous operations.
        if(keyhac_line_action(key,keyhac_input_extra_)&&context&&has_focus_
            &&model_.mode==wnn::Mode::idle&&!isComposing()&&currentContext()==context
            &&(!browser_line_request_.valid()||
                (browser_line_context_==context&&browser_line_permitted(browser_line_token_))))return;
        invalidate_browser_line_key(key.keyCode());
    }
    bool filter_browser_delete(ITfContext* context,Ime::KeyEvent& key,BOOL* eaten){
        if(!wnn::browser_line::delete_tag(keyhac_input_extra_))return false;
        *eaten=TRUE;
        const auto token=static_cast<ULONG_PTR>(keyhac_input_extra_)&0xFFFFu;
        if(key.keyCode()==VK_DELETE&&token==(browser_line_token_&0xFFFFu)
            &&context==static_cast<ITfContext*>(browser_line_context_)&&browser_line_permitted(browser_line_token_)
            &&!key.isKeyDown(VK_SHIFT)&&!wnn::alt_down(key.keyStates(),key.lParam())
            &&!key.isKeyDown(VK_LWIN)&&!key.isKeyDown(VK_RWIN))*eaten=FALSE;
        return true;
    }
    bool browser_line_process_supported(){
#ifdef WNN_KEYHAC_CONTRACT_TEST
        if(test_browser_line_submit_)return true; // synthetic promise transport only
#endif
        wchar_t path[32768]{};const auto length=GetModuleFileNameW(nullptr,path,32768);
        if(!length||length>=32768)return false;
        std::wstring name(path,length);name=name.substr(name.find_last_of(L"\\/")+1);
        return !_wcsicmp(name.c_str(),L"chrome.exe")||!_wcsicmp(name.c_str(),L"msedge.exe");
    }
    bool launch_browser_line(ITfContext* context,wnn::line::Command command,HWND owner,HWND focus,ULONGLONG received){
        if(!++browser_line_token_)++browser_line_token_;
        browser_line_context_=context;browser_line_generation_=generation_;
        browser_line_owner_=owner;browser_line_focus_=focus;browser_line_started_=received;
        const wnn::browser_line::Request request{GetCurrentProcessId(),GetCurrentThreadId(),browser_line_token_,owner,focus,message_window_,command,received};
        try{
#ifdef WNN_KEYHAC_CONTRACT_TEST
            if(test_browser_line_submit_)browser_line_request_=test_browser_line_submit_(request);
            else
#endif
            browser_line_request_=std::async(std::launch::async,[request]{return wnn::browser_line::request(request);});
            if(!browser_line_request_.valid())throw std::runtime_error("invalid browser line future");
        }catch(...){
            cancel_browser_lines();browser_line_context_=nullptr;trace_line("keyhac-line-browser-submit-failed",E_FAIL);return false;
        }
        trace_line("keyhac-line-browser-submitted");return true;
    }
    void poll_browser_line() {
        if(!browser_line_request_.valid()||browser_line_request_.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
        const bool permitted=browser_line_permitted(browser_line_token_);
        wnn::browser_line::Response result;
        try{result=browser_line_request_.get();}
        catch(...){cancel_browser_lines();browser_line_context_=nullptr;trace_line("keyhac-line-browser-result-failed",E_FAIL);return;}
        trace_line(SUCCEEDED(result.status)?"keyhac-line-browser-completed":"keyhac-line-browser-failed",result.status);
        trace_line("keyhac-line-browser-stage",static_cast<HRESULT>(result.stage));
        if(SUCCEEDED(result.status)&&permitted&&!browser_line_queue_.empty()){
            const auto next=browser_line_queue_.front();browser_line_queue_.pop_front();
            const auto now=GetTickCount64();
            if(next.received&&now>=next.received&&now-next.received<=3000){
                auto context=browser_line_context_;
                launch_browser_line(context,next.command,browser_line_owner_,browser_line_focus_,next.received);return;
            }
            trace_line("keyhac-line-browser-queue-expired");
        }
        browser_line_queue_.clear();browser_line_context_=nullptr;
    }
    bool start_browser_line(ITfContext* context,wnn::line::Command command,HWND owner,HWND focus,ULONGLONG received) {
        poll_browser_line();
        const auto now=GetTickCount64();
        if(!message_window_||!received||now<received||now-received>3000||!browser_line_process_supported())return false;
        if(browser_line_request_.valid()){
            if(!browser_line_permitted(browser_line_token_)||browser_line_context_!=context
                ||browser_line_owner_!=owner||browser_line_focus_!=focus)return false;
            if(browser_line_queue_.size()>=8){trace_line("keyhac-line-browser-queue-full");return false;}
            browser_line_queue_.push_back({command,received});trace_line("keyhac-line-browser-queued");return true;
        }
        return launch_browser_line(context,command,owner,focus,received);
    }
    struct InputExtraScope {
        Service& service;
        LPARAM previous;
        explicit InputExtraScope(Service& target) : service(target), previous(target.keyhac_input_extra_) {
            service.keyhac_input_extra_ = GetMessageExtraInfo();
        }
        ~InputExtraScope() { service.keyhac_input_extra_ = previous; }
    };
#ifdef WNN_KEYHAC_CONTRACT_TEST
    friend struct KeyhacContractProbe;
#endif
public:
    explicit Service(Ime::ImeModule* module) : Ime::TextService(module), popup_(instance) {
        // Chromium may consume system-key messages before the ordinary TSF
        // key sink. Register the protocol keys as we do the composing Alt keys.
        // Only our own-tagged input is accepted by the preserved-key callback.
        if(browser_line_process_supported()) {
            addPreservedKey(VK_F19, TF_MOD_ALT, kWnnSelectionAltClaim);
            addPreservedKey(VK_F23, TF_MOD_ALT, kWnnKeyhacWordNext);
            addPreservedKey(VK_F24, TF_MOD_ALT, kWnnKeyhacWordPrevious);
        }
        addPreservedKey(VK_KANJI, TF_MOD_IGNORE_ALL_MODIFIER, kWnnToggleJapanese);
        addPreservedKey(VK_DBE_SBCSCHAR, TF_MOD_IGNORE_ALL_MODIFIER, kWnnToggleSbcs);
        addPreservedKey(VK_DBE_DBCSCHAR, TF_MOD_IGNORE_ALL_MODIFIER, kWnnToggleDbcs);
    }
#ifdef WNN_SERVICE_TEST
    void test_load(ITfContext* context, std::unique_ptr<wnn::session::Client> client,
                   wnn::session::View view, const std::wstring& reading, bool learn = true) {
        stop_backend(); model_.reading = reading;
        if (!model_.load(view.choices, view.selected, view.reading_lengths)) throw std::runtime_error("test model load");
        start_composition(context); task_ = std::move(client); displayed_ = std::move(view); test_learning_ = learn;
    }
    bool test_dispatch(wnn::Action action, Ime::EditSession* edit, wchar_t character = L'a') {
        return dispatch(action, -1, character, false, edit);
    }
    const wnn::Model& test_model() const { return model_; }
    const wnn::session::View& test_view() const { return displayed_; }
    void test_reading(ITfContext* context,const std::wstring& text) {
        stop_backend();model_.clear();model_.mode=wnn::Mode::reading;model_.reading=text;model_.cursor=text.size();start_composition(context);
    }
    bool test_alt_k(wnn::Mode mode,bool ctrl=false) {
        model_.mode=mode;const auto layout=GetKeyboardLayout(0);const auto mapped=VkKeyScanExW(L'k',layout);
        if(mapped==-1)return false;
        Ime::KeyEvent key(WM_KEYDOWN,mapped&255,static_cast<LPARAM>(MapVirtualKeyExW(mapped&255,MAPVK_VK_TO_VSC,layout))<<16);
        auto state=const_cast<BYTE*>(key.keyStates());std::memset(state,0,256);state[VK_MENU]=state[VK_LMENU]=0x80;
        if(ctrl)state[VK_CONTROL]=0x80;
        wnn::Action action{};int slot=-1;return decode(key,action,slot)&&action==wnn::Action::katakana;
    }
    bool test_connected() const { return task_ && task_->current_snapshot() == displayed_.snapshot; }
    std::shared_ptr<wnn::learning::Completion> test_completion() const { return completions_.empty() ? nullptr : completions_.back(); }
#endif
#ifdef WNN_SERVICE_TEST
    void test_shortcut_policy(bool pass) {test_shortcut_pass_=pass;sync_backslash_keys();}
    bool test_backslash_decode(wnn::Mode mode) {
        model_.mode=mode;
        BYTE before[256]{},state[256]{};GetKeyboardState(before);
        const SHORT mapped=VkKeyScanExW(L'\\',GetKeyboardLayout(0));
        if(mapped==-1) throw std::runtime_error("backslash test layout unavailable");
        state[VK_CONTROL]=0x80;if((mapped>>8)&1)state[VK_SHIFT]=0x80;
        SetKeyboardState(state);Ime::KeyEvent key(WM_KEYDOWN,mapped&0xff,1);SetKeyboardState(before);
        wnn::Action action{};int slot=-1;return decode(key,action,slot) && action==wnn::Action::toggle;
    }
    bool test_kanji_decode() {
        Ime::KeyEvent key(WM_KEYDOWN,VK_KANJI,1);wnn::Action action{};int slot=-1;
        return decode(key,action,slot) && action==wnn::Action::toggle;
    }
    void test_segment_manager(ITfKeystrokeMgr* manager) { test_segment_keys_ = manager; }
    void test_segment_state(ITfContext* context, wnn::Mode mode) {
        if (context && !isComposing()) start_composition(context);
        model_.mode = mode; sync_segment_keys();
    }
    bool test_control_k(wnn::Mode mode, const std::wstring& reading) {
        model_.mode = mode; model_.reading = reading;
        Ime::KeyEvent key(WM_KEYDOWN, 'K', 1);
        auto state = const_cast<BYTE*>(key.keyStates());
        std::memset(state, 0, 256); state[VK_CONTROL] = 0x80;
        wnn::Action action{}; int slot = -1;
        return decode(key, action, slot) && action == wnn::Action::kill_end;
    }
    ComPtr<ITfContext> currentContext() const {
        // 模擬TSFの通知試験だけ、focus先を明示する。
        return test_notice_context_ ? test_notice_context_ : Ime::TextService::currentContext();
    }
    void test_notice_prepare(ITfContext* context) {
        test_notice_context_ = context;
        WNDCLASSW type{}; type.hInstance = instance; type.lpfnWndProc = message_proc;
        type.lpszClassName = L"WnnReplyNoticeTest"; RegisterClassW(&type);
        message_window_ = CreateWindowW(type.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, instance, this);
        if (!message_window_) throw std::runtime_error("notice test window");
        shortcut_poll_ = ~ULONGLONG{0}; // この試験は本人設定を読まない。
        stop_backend(); model_.reading = L"あい"; model_.mode = wnn::Mode::reading;
        start_composition(context); pending_context_ = context; backend_pending_ = true;
    }
    std::function<void()> test_notice_callback() { return backend_notice(); }
    void test_notice_client(std::unique_ptr<wnn::session::Client> client) { task_ = std::move(client); }
    void test_notice_timer() { SendMessageW(message_window_, WM_TIMER, 1, 0); }
    void test_notice_stop() { stop_backend(); }
    void test_segment_sync() { sync_segment_keys(); }
    void test_segment_open(bool opened) { test_segment_open_ = opened; onKeyboardStatusChanged(opened); }
#endif
#ifdef WNN_SANDBOX_TEST
    bool sandbox_window_ready() const {return message_window_!=nullptr;}
    bool sandbox_broker_route() const {return brokered_;}
#endif
    ~Service() override { composition_.invalidate(); unregister_segment_keys(); stop_backend(); if (message_window_) { RemovePropW(message_window_, keyhac_navigation_capability); RemovePropW(message_window_, keyhac_line_capability); RemovePropW(message_window_, keyhac_word_capability); RemovePropW(message_window_,keyhac_selection_scope); DestroyWindow(message_window_); } }
    STDMETHODIMP Activate(ITfThreadMgr* manager, TfClientId client) override {
        return activate_desktop(manager, client, 0);
    }
    STDMETHODIMP ActivateEx(ITfThreadMgr* manager, TfClientId client, DWORD flags) override {
        // libIME2のActivateExはActivateの失敗を返さないため、ここで処理する。
        return activate_desktop(manager, client, flags);
    }
    HRESULT activate_desktop(ITfThreadMgr* manager, TfClientId client, DWORD flags) {
        if (!manager || client == TF_CLIENTID_NULL) return E_INVALIDARG;
        ComPtr<ITfThreadMgrEx> extended;
        if (SUCCEEDED(manager->QueryInterface(IID_PPV_ARGS(&extended)))) {
            DWORD active = 0;
            const HRESULT status = extended->GetActiveFlags(&active);
            if (FAILED(status)) return status;
            flags |= active;
        }
        const HRESULT allowed = wnn::text_service_activation_context(flags,brokered_);
        if (FAILED(allowed)) return allowed;
        return Ime::TextService::Activate(manager, client);
    }
    void onActivate() override {
        char event[100];
        sprintf_s(event, "activation-context flags=0x%08lx immersive=%d console=%d",
                  static_cast<unsigned long>(activateFlags()), isImmersive(), isConsole());
        trace(event);
        setKeyboardOpen(true);
        static std::once_flag registered;
        std::call_once(registered, [] {
            WNDCLASSW type{}; type.hInstance = instance; type.lpfnWndProc = message_proc;
            type.lpszClassName = L"WnnExperimentalBackend"; RegisterClassW(&type);
        });
        message_window_ = CreateWindowW(L"WnnExperimentalBackend", L"", 0, 0, 0, 0, 0,
                                        HWND_MESSAGE, nullptr, instance, this);
        if (message_window_) {
            SetTimer(message_window_, 1, 30, nullptr);

        }
        else trace("backend-window-failed", HRESULT_FROM_WIN32(GetLastError()));
        has_focus_ = true;
        sync_keyhac_line_capability();
        latency_.refresh();
        sync_backslash_keys();sync_registration_key();
        if(imeModule())try { mode_button_=ComPtr<wnn::tray::ModeButton>::make(ComPtr<Ime::TextService>(this),message_window_);addButton(mode_button_);mode_button_->set_open(isKeyboardOpened()); }
        catch(...){trace("mode-button-failed",E_FAIL);}
        prewarm_broker();
        trace("activated");
    }
    void onDeactivate() override { cancel_browser_lines(); keyhac_input_seen_=keyhac_line_ready_=false; mode_button_=nullptr;has_focus_ = false; composition_.invalidate(); unregister_segment_keys(); alt_claimed_ = false; stop_backend(); if (message_window_) { RemovePropW(message_window_, keyhac_navigation_capability); RemovePropW(message_window_, keyhac_line_capability); RemovePropW(message_window_, keyhac_word_capability); RemovePropW(message_window_,keyhac_selection_scope); DestroyWindow(message_window_); message_window_ = nullptr; } popup_.hide(); model_.clear(); trace("deactivated"); }
    void onSetFocus() override { prewarm_broker(); has_focus_ = true; selection_focus_epoch_=++backend_notice_sequence; sync_keyhac_line_capability(); sync_backslash_keys();sync_registration_key(); sync_segment_keys(); }
    void onKeyboardStatusChanged(bool opened) override { if(mode_button_)mode_button_->set_open(opened); if (!opened) { popup_layout_.stop(); popup_.hide(); unregister_segment_keys(); alt_claimed_ = false; } else sync_segment_keys(); }
    void onKillFocus() override { cancel_browser_lines(); has_focus_ = false; sync_keyhac_line_capability(); unregister_segment_keys(); composition_.invalidate(); alt_claimed_ = false; stop_backend(); popup_.hide(); model_.popup = false; if (!isComposing()) model_.clear(); }
    void onCompositionTerminated(bool forced) override { composition_.invalidate(); stop_backend(); popup_.hide(); model_.clear();sync_selection_scope(); trace(forced ? "composition-forced" : "composition-ended"); }
    STDMETHODIMP OnPreservedKey(ITfContext* context, REFGUID guid, BOOL* eaten) override {
        if (!eaten) return E_INVALIDARG;
        *eaten = FALSE;
        if(IsEqualGUID(guid,kWnnSelectionAltClaim)) {
            InputExtraScope extra(*this);Ime::KeyEvent key(WM_SYSKEYDOWN,VK_F19,static_cast<LPARAM>(1ULL<<29));
            selection_alt_claim(key,eaten,true);return S_OK;
        }
        if(IsEqualGUID(guid,kWnnKeyhacWordNext)||IsEqualGUID(guid,kWnnKeyhacWordPrevious)) {
            InputExtraScope input_extra(*this);
            const auto code=IsEqualGUID(guid,kWnnKeyhacWordNext)?VK_F23:VK_F24;
            Ime::KeyEvent key(WM_SYSKEYDOWN,code,static_cast<LPARAM>(1ULL<<29));
            trace_line("keyhac-word-preserved-arrived");
            observe_browser_line_key(context,key);
            line_key(context,key,eaten,true);
            return S_OK;
        }
        if(IsEqualGUID(guid,kWnnRegisterWord)) {
            if(registration_virtual_) {Ime::KeyEvent key(WM_KEYDOWN,registration_virtual_,0);return registration_key(context,key,eaten,true);}
            return S_OK;
        }
        if (IsEqualGUID(guid, kWnnSegmentNext) || IsEqualGUID(guid, kWnnSegmentPrevious)
            || IsEqualGUID(guid, kWnnSegmentAltDown) || IsEqualGUID(guid, kWnnSegmentAltUp) || IsEqualGUID(guid,kWnnKatakana)) {
            return preserved_segment(context, guid, eaten);
        }
        if (!IsEqualGUID(guid, kWnnToggleBackslash) && !IsEqualGUID(guid, kWnnToggleBackslash102)
            && !IsEqualGUID(guid, kWnnToggleJapanese) && !IsEqualGUID(guid, kWnnToggleSbcs)
            && !IsEqualGUID(guid, kWnnToggleDbcs)) return S_OK;
        if ((IsEqualGUID(guid,kWnnToggleBackslash) || IsEqualGUID(guid,kWnnToggleBackslash102)) && pass_backslash()) return S_OK;
        if (!context || isKeyboardDisabled(context)) return S_OK;
        *eaten = TRUE;
        if (IsEqualGUID(guid, kWnnToggleJapanese)) trace("toggle-kanji");
        if (IsEqualGUID(guid, kWnnToggleSbcs)) trace("toggle-sbcs");
        if (IsEqualGUID(guid, kWnnToggleDbcs)) trace("toggle-dbcs");
        if (!isKeyboardOpened()) { setKeyboardOpen(true); trace("keyboard-opened"); return S_OK; }
        if (!isComposing()) { stop_backend(); model_.clear(); setKeyboardOpen(false); trace("keyboard-closed"); return S_OK; }
        const auto generation = generation_;
        ComPtr<Service> self(this);
        ComPtr<ITfContext> target(context);
        auto edit = ComPtr<Ime::EditSession>::make(context,
            [self, target, generation](Ime::EditSession* session, TfEditCookie) {
                if (self->generation_ != generation || self->currentContext() != static_cast<ITfContext*>(target)) return;
                self->close_keyboard(session);
            });
        HRESULT outcome = E_FAIL;
        const HRESULT request = context->RequestEditSession(clientId(), edit, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &outcome);
        if (FAILED(request) || FAILED(outcome)) trace("toggle-edit-failed", FAILED(request) ? request : outcome);
        return S_OK;
    }
    void sync_selection_scope(){
        if(!message_window_)return;
        if(has_focus_&&selection_focus_epoch_&&browser_line_process_supported()
            &&model_.mode==wnn::Mode::idle&&!isComposing())
            SetPropW(message_window_,keyhac_selection_scope,reinterpret_cast<HANDLE>(selection_focus_epoch_));
        else RemovePropW(message_window_,keyhac_selection_scope);
    }
    void sync_keyhac_line_capability() {
        sync_selection_scope();
        // Publish protocol support before the first key. Waiting for an observed
        // own-tagged input makes the first C-a fall back to native Select All.
        // Dispatch still requires the exact own tag and an editable context.
        keyhac_line_ready_=false;
        if(!message_window_)return;
        if(has_focus_)keyhac_line_ready_=SetPropW(message_window_,keyhac_line_capability,reinterpret_cast<HANDLE>(1))!=FALSE;
        else RemovePropW(message_window_,keyhac_line_capability);
        if(has_focus_&&browser_line_process_supported())SetPropW(message_window_,keyhac_word_capability,reinterpret_cast<HANDLE>(1));
        else RemovePropW(message_window_,keyhac_word_capability);
    }
    void observe_keyhac_input() {
        // Candidate arrows retain the existing observed-input requirement.
        if (!keyhac_input_seen_ && message_window_ && has_focus_ && keyhac_input_extra_ == keyhac_own_input)
            keyhac_input_seen_ = SetPropW(message_window_, keyhac_navigation_capability,
                                         reinterpret_cast<HANDLE>(1)) != FALSE;
    }
    STDMETHODIMP OnTestKeyDown(ITfContext* context,WPARAM key,LPARAM parameter,BOOL* eaten) override {
        if(!eaten)return E_INVALIDARG;
        InputExtraScope input_extra(*this);
        observe_keyhac_input();
        Ime::KeyEvent event(WM_KEYDOWN,key,parameter);*eaten=FALSE;
        if(selection_alt_claim(event,eaten,false))return S_OK;
        if(filter_browser_delete(context,event,eaten))return *eaten?S_OK:Ime::TextService::OnTestKeyDown(context,key,parameter,eaten);
        // Unclaimed application keys receive no OnKeyDown from TSF.
        observe_browser_line_key(context,event);
        line_key(context,event,eaten,false);
        if(!*eaten)registration_key(context,event,eaten,false);
        return *eaten?S_OK:Ime::TextService::OnTestKeyDown(context,key,parameter,eaten);
    }
    STDMETHODIMP OnKeyDown(ITfContext* context,WPARAM key,LPARAM parameter,BOOL* eaten) override {
        if(!eaten)return E_INVALIDARG;
        InputExtraScope input_extra(*this);
        observe_keyhac_input();
        Ime::KeyEvent event(WM_KEYDOWN,key,parameter);*eaten=FALSE;
        if(selection_alt_claim(event,eaten,true))return S_OK;
        if(filter_browser_delete(context,event,eaten))return *eaten?S_OK:Ime::TextService::OnKeyDown(context,key,parameter,eaten);
        observe_browser_line_key(context,event);
        line_key(context,event,eaten,true);
        if(!*eaten)registration_key(context,event,eaten,true);
        return *eaten?S_OK:Ime::TextService::OnKeyDown(context,key,parameter,eaten);
    }
    bool filterKeyUp(Ime::KeyEvent& key) override {
        return wnn::alt_key(key.keyCode()) && alt_claimed_;
    }
    bool onKeyUp(Ime::KeyEvent& key, Ime::EditSession*) override {
        if (!filterKeyUp(key)) return false;
        alt_claimed_ = false; trace("segment-alt-released"); return true;
    }
    bool filterKeyDown(Ime::KeyEvent& key) override {
        if (claim_alt(key)) return true;
        wnn::Action action{}; int slot = -1;
        const bool handled = decode(key, action, slot);
        if (model_.mode == wnn::Mode::converted && !wnn::alt_key(key.keyCode())
            && (alt_claimed_ || wnn::alt_down(key.keyStates(), key.lParam())))
            trace(handled ? "segment-alt-filter-claimed" : "segment-alt-filter-rejected");
        return handled;
    }
    bool onKeyDown(Ime::KeyEvent& key, Ime::EditSession* session) override {
        if (claim_alt(key)) { alt_claimed_ = true; trace("segment-alt-pressed"); return true; }
        wnn::Action action{}; int slot = -1;
        if (!decode(key, action, slot)) return false;
        return dispatch(action, slot, key.keyCode() == VK_SPACE ? L' ' : static_cast<wchar_t>(key.charCode()),
                        (key.lParam() & (1LL << 30)) != 0, session);
    }
private:
    bool selection_alt_claim(Ime::KeyEvent& key,BOOL* eaten,bool invoke){
        if(key.keyCode()!=VK_F19||keyhac_input_extra_!=keyhac_own_input||!has_focus_
            ||model_.mode!=wnn::Mode::idle||isComposing()||!browser_line_process_supported()
            ||!wnn::alt_down(key.keyStates(),key.lParam())||key.isKeyDown(VK_CONTROL)||key.isKeyDown(VK_SHIFT)
            ||key.isKeyDown(VK_LWIN)||key.isKeyDown(VK_RWIN))return false;
        *eaten=TRUE;if(invoke)alt_claimed_=true;return true;
    }
    void line_key(ITfContext* context,Ime::KeyEvent& key,BOOL* eaten,bool invoke) {
        const auto action=keyhac_line_action(key,keyhac_input_extra_);
        if(!action) {
            if(key.keyCode()>=VK_F20&&key.keyCode()<=VK_F24&&keyhac_line_ready_)
                trace_line(keyhac_input_extra_==keyhac_own_input?"keyhac-line-modifier-rejected":"keyhac-line-tag-rejected");
            return;
        }
        trace_line(invoke?"keyhac-line-keydown":"keyhac-line-test");
        if(invoke&&(*action==wnn::Action::segment_next||*action==wnn::Action::segment_previous))
            trace_line("keyhac-word-dispatched");
        if(!context) {trace_line("keyhac-line-no-context");return;}
        if(!has_focus_) {trace_line("keyhac-line-no-focus");return;}
        if(isKeyboardDisabled(context)) {trace_line("keyhac-line-disabled");return;}
        *eaten=TRUE;if(!invoke)return;
        // Preserve physically held Alt, but consume its release after a word key
        // so Chromium does not open a menu following the completed command.
        if(*action==wnn::Action::segment_next||*action==wnn::Action::segment_previous)alt_claimed_=true;
        ComPtr<Service> self(this);ComPtr<ITfContext> target(context);
        const auto generation=generation_;
        const auto input_epoch=browser_line_input_epoch_;
        const auto received=GetTickCount64();
        const HWND original_focus=GetFocus();
        const HWND original_owner=original_focus?GetAncestor(original_focus,GA_ROOT):nullptr;
        auto edit=ComPtr<Ime::EditSession>::make(context,
            [self,target,generation,input_epoch,received,original_focus,original_owner,action=*action](Ime::EditSession* session,TfEditCookie cookie) {
                self->trace_line("keyhac-line-session-entered");
                if(!self->has_focus_||self->generation_!=generation||self->currentContext()!=static_cast<ITfContext*>(target)) {
                    self->trace_line("keyhac-line-stale-session");return;
                }
                // 未確定入力の判定も、先行キーと同じ入力スレッド/編集セッションで行う。
                if(self->model_.mode!=wnn::Mode::idle) {
                    self->dispatch(action,-1,0,false,session);self->trace_line("keyhac-line-composition");return;
                }
                if(self->isComposing()) {self->trace_line("keyhac-line-unexpected-composition");return;}
                const auto command=action==wnn::Action::home?wnn::line::Command::home:
                    action==wnn::Action::end?wnn::line::Command::end:
                    action==wnn::Action::segment_next?wnn::line::Command::word_forward:
                    action==wnn::Action::segment_previous?wnn::line::Command::word_backward:wnn::line::Command::kill;
                const auto owner=GetForegroundWindow();DWORD process=0;
                if(!owner||!GetWindowThreadProcessId(owner,&process)||process!=GetCurrentProcessId()) {
                    self->trace_line("keyhac-line-foreground-mismatch");return;
                }
                auto save=[owner](const std::wstring& text){
                    return GetForegroundWindow()==owner&&wnn::line::clipboard(owner,text);
                };
                TF_STATUS status{};
                const auto status_hr=target->GetStatus(&status);
                if(FAILED(status_hr)){self->trace_line("keyhac-line-edit-failed",status_hr);return;}
                HRESULT hr=E_FAIL;
                if(wnn::line::word(command)){
                    if(!original_focus||GetFocus()!=original_focus||owner!=original_owner||self->browser_line_input_epoch_!=input_epoch)return;
                    if(!self->start_browser_line(target,command,owner,original_focus,received))self->trace_line("keyhac-line-browser-unavailable",E_NOTIMPL);
                    return;
                }
                if(status.dwStaticFlags&TS_SS_TRANSITORY){
                    if(!original_focus||GetFocus()!=original_focus||owner!=original_owner){
                        self->trace_line("keyhac-line-foreground-mismatch");return;
                    }
                    bool rich=false;
                    if(!wnn::native_line::kind(original_focus,rich)){
                        if(self->browser_line_input_epoch_!=input_epoch){self->trace_line("keyhac-line-browser-interrupted-session");return;}
                        if(!self->start_browser_line(target,command,owner,original_focus,received))self->trace_line("keyhac-line-browser-unavailable",E_NOTIMPL);
                        return;
                    }
                    self->trace_line("keyhac-line-native-entered");
                    ComPtr<ITfContextView> view;HWND window=nullptr;
                    hr=target->GetActiveView(&view);
                    if(SUCCEEDED(hr)&&view)hr=view->GetWnd(&window);
                    if(SUCCEEDED(hr))hr=wnn::native_line::apply(owner,window,command,save);
                }else hr=wnn::line::apply(target,cookie,command,save);
                self->trace_line(FAILED(hr)?"keyhac-line-edit-failed":"keyhac-line-edit-completed",hr);
            });
        HRESULT outcome=E_FAIL;
        const auto requested=context->RequestEditSession(clientId(),edit,TF_ES_ASYNCDONTCARE|TF_ES_READWRITE,&outcome);
        if(FAILED(requested)||FAILED(outcome))trace_line("keyhac-line-session-failed",FAILED(requested)?requested:outcome);
        else if(outcome==TF_S_ASYNC)trace_line("keyhac-line-session-queued",outcome);
    }
    HRESULT registration_key(ITfContext* context,Ime::KeyEvent& key,BOOL* eaten,bool invoke) {
        try {
        if(!key.isKeyDown(VK_CONTROL)||(!key.isKeyDown(VK_SHIFT)&&!wnn::alt_down(key.keyStates(),key.lParam())))return S_OK;
        if(!context||!has_focus_||isComposing()||isKeyboardDisabled(context))return S_OK;
        const auto settings=wnn::registration::read_shortcut();
        if(wnn::shortcuts::pass_through_here(settings.exclusions)
            ||!wnn::registration::matches(settings,key.keyCode(),key.lParam(),key.keyStates(),GetKeyboardLayout(0)))return S_OK;
        const auto owner=GetAncestor(GetForegroundWindow(),GA_ROOT);DWORD process=0;
        if(!owner||!GetWindowThreadProcessId(owner,&process)||process!=GetCurrentProcessId())return S_OK;
        std::wstring surface;HRESULT captured=E_FAIL;
        auto edit=ComPtr<Ime::EditSession>::make(context,[&](Ime::EditSession*,TfEditCookie cookie){captured=wnn::registration::selected_surface(context,cookie,surface);});
        HRESULT outcome=E_FAIL;
        const auto requested=context->RequestEditSession(clientId(),edit,TF_ES_SYNC|TF_ES_READ,&outcome);
        if(requested!=S_OK||outcome!=S_OK||captured!=S_OK||GetForegroundWindow()!=owner)return S_OK;
        *eaten=TRUE;
        if(!invoke||(key.lParam()&(1LL<<30))||GetTickCount64()<registration_debounce_)return S_OK;
        if(registration_request_.valid()&&registration_request_.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return S_OK;
        if(registration_request_.valid())registration_request_.get();
        prewarm_broker();registration_debounce_=GetTickCount64()+700;
        registration_request_=std::async(std::launch::async,[request=wnn::registration::Invocation{owner,std::move(surface)}]{
            return wnn::registration::request_dialog(request);
        });
        trace("registration-requested");return S_OK;
        }catch(...){*eaten=FALSE;trace("registration-request-failed",E_FAIL);return S_OK;}
    }
    void sync_registration_key() {
        const auto settings=wnn::registration::read_shortcut();wchar_t letter;UINT modifiers=0;
        const bool enabled=settings.enabled&&!wnn::shortcuts::pass_through_here(settings.exclusions)
            &&wnn::registration::chord(settings.key,letter,modifiers);
        UINT code=0;
        if(enabled) {const auto mapped=VkKeyScanExW(letter,GetKeyboardLayout(0));if(mapped!=-1&&(mapped>>8)==0)code=mapped&0xff;}
        if(code==registration_virtual_&&modifiers==registration_modifiers_)return;
        removePreservedKey(kWnnRegisterWord);registration_virtual_=code;registration_modifiers_=modifiers;
        if(code)addPreservedKey(code,modifiers,kWnnRegisterWord);
    }
    bool dispatch(wnn::Action action, int slot, wchar_t character, bool repeat, Ime::EditSession* session) {
        struct ScopeRefresh {Service& self;~ScopeRefresh(){self.sync_selection_scope();}} refresh{*this};
        if (action == wnn::Action::segment_next) trace("segment-next");
        if (action == wnn::Action::segment_previous) trace("segment-previous");
        if (action == wnn::Action::toggle) {
            if (!repeat) close_keyboard(session);
            return true;
        }
        if (backend_pending_ && model_.mode == wnn::Mode::converted
            && (action == wnn::Action::grow || action == wnn::Action::shrink || action == wnn::Action::next
                || action == wnn::Action::previous || action == wnn::Action::left || action == wnn::Action::right
                || action == wnn::Action::home || action == wnn::Action::end
                || action == wnn::Action::segment_next || action == wnn::Action::segment_previous || action == wnn::Action::katakana)) {
            if (deferred_.size() < 64) deferred_.push_back(action); else MessageBeep(MB_ICONWARNING);
            return true;
        }
        if(action==wnn::Action::katakana) {
            if(model_.mode==wnn::Mode::reading)stop_backend(true);
            auto previous=model_;
            if(!model_.katakana()){MessageBeep(MB_ICONWARNING);return true;}
            const auto snapshot=displayed_.snapshot;
            size_t segment=0,index=0;std::optional<uint32_t> literal;
            if(model_.mode==wnn::Mode::converted) {
                segment=model_.active();index=model_.selected[segment];
                literal=displayed_.literal_slot(segment,model_.choices[segment][index]);
                if(!literal){model_=std::move(previous);MessageBeep(MB_ICONWARNING);return true;}
            }
            if(!render(session))model_=std::move(previous);
            else if(literal&&displayed_.snapshot==snapshot&&model_.mode==wnn::Mode::converted
                &&segment<displayed_.slots.size()&&index<displayed_.slots[segment].size())
                displayed_.slots[segment][index]=*literal;
            return true;
        }
        if (action == wnn::Action::grow || action == wnn::Action::shrink) {
            start_resize(session, action); return true;
        }
        if ((action == wnn::Action::character || action == wnn::Action::ascii || action == wnn::Action::wide_ascii) && model_.mode == wnn::Mode::converted) {
            if (!commit_for_new_reading(session, action == wnn::Action::character ? wnn::learning::Reason::new_reading : wnn::learning::Reason::ascii)) { trace("restart-reading-failed", E_FAIL); return true; }
        }
        // 空の composition を確定直後の同じ編集セッションに作らない。
        // 英数字モードだけを保持し、最初の文字から TSF の入力を開始する。
        if (!isComposing() && (action == wnn::Action::ascii || action == wnn::Action::wide_ascii)) {
            stop_backend(); model_.apply(action); trace("ascii-armed"); return true;
        }
        if (!isComposing() && model_.mode == wnn::Mode::ascii
            && action != wnn::Action::character && action != wnn::Action::begin) {
            model_.apply(action); return true;
        }
        if (!isComposing()) {
            start_composition(session->context());
            if (!isComposing()) { trace("start-composition-failed", E_FAIL); return false; }
        }
        if (slot < 0 && model_.mode == wnn::Mode::reading
            && (action == wnn::Action::next || action == wnn::Action::previous)) {
            if (backend_pending_) {
                if (deferred_.size() < 64) deferred_.push_back(action);
            } else if (message_window_) {
                model_.finish_reading();
                if (model_.reading.empty() || !render(session)) return true;
                start_backend(session);
            }
            return true;
        }
        if (slot < 0 && action == wnn::Action::accept && model_.mode == wnn::Mode::converted && !model_.popup) {
            const auto text = model_.text();
            const HRESULT hr = commit_current(session, text, wnn::learning::Reason::accept);
            trace(hr == S_OK ? "commit-confirmed" : "commit-failed", hr);
            if (hr != S_OK && isComposing()) render(session);
            return true;
        }
        if (slot < 0 && action == wnn::Action::character) stop_backend(model_.mode==wnn::Mode::reading);
        auto previous = model_;
        std::wstring committed;
        if (action == wnn::Action::character) {
            if (model_.mode == wnn::Mode::idle || (model_.mode == wnn::Mode::ascii && model_.reading.empty())) {
                const auto settings = wnn::read_input_settings();
                model_.period = settings.period; model_.comma = settings.comma;
            }
            if (!model_.input(character)) { MessageBeep(MB_ICONWARNING); return true; }
        } else if (slot < 0) committed = wnn::apply_composition_action(model_, action, [this] { stop_backend(); });
        if (slot >= 0 && !model_.choose_slot(static_cast<size_t>(slot))) return true;
        if (model_.mode != wnn::Mode::converted && model_.mode!=wnn::Mode::reading) unregister_segment_keys();
        if (previous.popup && !model_.popup && model_.mode == wnn::Mode::converted
            && (action == wnn::Action::accept || action == wnn::Action::cancel || action == wnn::Action::kill_end))
            trace(action == wnn::Action::accept ? "candidate-popup-accepted" : "candidate-popup-closed");
        if (model_.mode == wnn::Mode::idle) {
            popup_.hide();
            const HRESULT hr = commitCompositionChecked(session, committed.c_str(), static_cast<int>(committed.size()));
            if (action == wnn::Action::accept) trace(hr == S_OK ? "commit-confirmed" : "commit-failed", hr);
            else trace(hr == S_OK ? "cancel-confirmed" : "cancel-failed", hr);
            if (hr != S_OK && isComposing()) { model_ = std::move(previous); render(session); }
        } else if (model_.mode == wnn::Mode::ascii && model_.reading.empty()) {
            // 全文字を削除した場合も、空の composition とモードを分離する。
            const auto empty_ascii = model_;
            const HRESULT hr = commitCompositionChecked(session, L"", 0);
            if (hr == S_OK) { model_ = empty_ascii; trace("ascii-armed"); }
            else if (isComposing()) { model_ = std::move(previous); render(session); trace("empty-commit-failed", hr); }
        } else if (!render(session)) {
            trace("render-failed", E_FAIL);
            model_ = std::move(previous);
            popup_.hide();
        }
        return true;
    }
private:
    void start_composition(ITfContext* context) {
        startComposition(context);
        if (isComposing()) composition_.begin(*this, context);
    }
    bool learning_enabled() const {
#ifdef WNN_SERVICE_TEST
        return test_learning_;
#else
        return isolation_ ? isolation_->valid(wnn::isolated::now()) : normal_learning_;
#endif
    }
    HRESULT commit_current(Ime::EditSession* session, const std::wstring& text, wnn::learning::Reason reason) {
        wnn::session::View displayed;
        auto composition = composition_.current();
        std::unique_ptr<wnn::learning::Ticket> ticket;
        try {
            if (learning_enabled() && model_.mode == wnn::Mode::converted && !backend_pending_
                && completions_.size() < 64) {
                if (auto selected = displayed_.selection(model_.selected))
                    ticket = wnn::learning::Ticket::prepare(task_, displayed_.snapshot, *selected, text, reason, composition);
            }
            if (ticket) {
                // 確定前に受信先を確保する。候補一覧全体をコピーしない。
                completions_.push_back(ticket->completion());
                displayed = std::move(displayed_);
            }
        } catch (...) {
            // 学習側の準備失敗は、本文の確定を妨げない。
            ticket.reset();
        }
        stop_backend(); popup_.hide();
        if (!ticket) {
            if (learning_enabled()) trace("learning-skipped");
            return commitCompositionChecked(session, text.c_str(), static_cast<int>(text.size()));
        }
        const HRESULT hr = ticket->commit(*this, session);
        if (hr != S_OK && isComposing() && composition_.current() == composition) {
            task_ = ticket->reclaim();
            if (task_) displayed_ = std::move(displayed);
        }
        return hr;
    }
    void poll_learning() {
        for (auto it = completions_.begin(); it != completions_.end();) {
            if (auto result = (*it)->take()) {
                trace(result->outcome_unknown ? "learning-unknown" : result->partial_update ? "learning-partial-update"
                    : result->partial_save ? "learning-partial-save" : result->saved ? "learning-saved" : "learning-not-saved", result->status);
                if (result->detail) {
                    const auto& d = *result->detail; char message[180];
                    sprintf_s(message, "learning-detail update=%u/%u failed=%u update_error=%u save=%u/%u save_failed=%u save_error=%u",
                        d.updated, d.attempted, d.failed, d.update_error, d.saved, d.save_attempted, d.save_failed, d.save_error);
                    trace(message, result->status);
                }
                it = completions_.erase(it);
            } else ++it;
        }
    }
    void prewarm_broker() {
#if !defined(WNN_SERVICE_TEST) && !defined(WNN_SANDBOX_TEST)
        const auto now=GetTickCount64();
        if(brokered_||wnn::isolated::environment().present||(broker_prewarm_&&now-broker_prewarm_<2000))return;
        broker_prewarm_=now;
        if(!wnn::broker::start_runtime())trace("broker-prewarm-unavailable",HRESULT_FROM_WIN32(GetLastError()));
#endif
    }
    std::function<void()> backend_notice() {
        // HWND再利用時にも古い通知を受理しない。識別子はprocess内で共有する。
        do { backend_notice_ = ++backend_notice_sequence; } while (!backend_notice_);
        const auto token = backend_notice_;
        const auto window = message_window_;
        return [window, token] { PostMessageW(window, backend_ready_message, token, 0); };
    }
    bool start_backend(Ime::EditSession* session) {
        wchar_t filename[32768];
        const DWORD length = GetModuleFileNameW(instance, filename, 32768);
        if (!message_window_ || !length || length >= 32768) return false;
        auto folder = std::wstring(filename);
        folder = folder.substr(0, folder.find_last_of(L"\\") + 1);
        stop_backend();latency_.begin();
        if(brokered_) {
            isolation_.reset();normal_learning_=false;
            try {
                wnn::session::BrokerConnection connection;
#ifdef WNN_SANDBOX_TEST
                wchar_t endpoint[512]{};
                const auto count=GetEnvironmentVariableW(L"WNN_SANDBOX_BROKER",endpoint,512);
                wnn::broker::Identity identity;
                if(!count||count>=512||!wnn::broker::current_identity(identity)
                    ||std::wstring(endpoint).find(wnn::broker::endpoint(identity)+L"-test-")!=0)return false;
                connection.endpoint=endpoint;
#endif
                task_=std::make_unique<wnn::session::Client>(std::move(connection), backend_notice());
                if(!task_->submit(wnn::session::readonly_convert,0,wnn::session::reading(model_.reading))){stop_backend();return false;}
                pending_context_=session->context();backend_pending_=true;
                trace("broker-session-started");return true;
            }catch(...){stop_backend();trace("broker-start-failed",E_OUTOFMEMORY);return false;}
        }
        auto isolated = wnn::isolated::environment();
        isolation_ = isolated.config;
        if (isolated.present && !isolation_) { trace("isolated-config-rejected", E_ACCESSDENIED); return false; }
        const auto path = folder + (isolation_ ? L"wnn_learning_probe.exe" : L"wnn_backend.exe");
        normal_learning_ = !isolation_ && wnn_learning_setting();
        const auto arguments = isolation_ ? isolation_->arguments()
            : normal_learning_ ? L"--session-learning" : L"--session-readonly";
        try {
            task_ = std::make_unique<wnn::session::Client>(path, arguments, isolation_.has_value() || normal_learning_, false, backend_notice(),
                isolation_ ? std::function<std::string()>{} : wnn::session::backend_reuse_key);
            if (!task_->submit(wnn::session::readonly_convert, 0, wnn::session::reading(model_.reading))) {
                stop_backend(); return false;
            }
            pending_context_ = session->context(); backend_pending_ = true;
            trace(isolation_ ? "isolated-session-started" : normal_learning_ ? "learning-session-started" : "backend-session-started"); return true;
        } catch (...) { stop_backend(); trace("backend-start-failed", E_OUTOFMEMORY); return false; }
    }
    bool start_resize(Ime::EditSession* session, wnn::Action action) {
        wnn::ResizeRequest request;
        if (!model_.resize_request(action == wnn::Action::grow ? 1 : -1, request)) {
            MessageBeep(MB_ICONWARNING); return false;
        }
        if (!task_ || backend_pending_ || !displayed_.snapshot
            || task_->current_snapshot() != displayed_.snapshot) {
            MessageBeep(MB_ICONWARNING); return false;
        }
        auto payload = wnn::session::resize_request(displayed_, model_.selected,
            static_cast<uint32_t>(request.prefix.size()), request.target_length);
        if (payload.empty() || !task_->submit(wnn::session::readonly_resize,
            displayed_.snapshot->generation, std::move(payload))) return false;
        model_.popup = false; popup_layout_.stop(); popup_.hide();
        pending_context_ = session->context(); backend_pending_ = pending_resize_ = true;
        resize_target_ = request.prefix.size(); ++generation_;
        trace("resize-started"); return true;
    }
    void close_keyboard(Ime::EditSession* session) {
        popup_.hide();
        if (isComposing()) {
            auto final = model_;
            const auto text = final.commit_all();
            const HRESULT hr = commit_current(session, text, wnn::learning::Reason::toggle);
            if (hr != S_OK) {
                trace("toggle-commit-failed", hr); if (isComposing()) render(session); return;
            }
            trace("toggle-commit-confirmed");
        }
        stop_backend(); model_.clear(); setKeyboardOpen(false); trace("keyboard-closed");
    }
    bool commit_for_new_reading(Ime::EditSession* session, wnn::learning::Reason reason) {
        popup_.hide();
        const auto text = model_.text();
        const HRESULT hr = commit_current(session, text, reason);
        trace(hr == S_OK ? "restart-commit-confirmed" : "restart-commit-failed", hr);
        return hr == S_OK;
    }
    static LRESULT CALLBACK message_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
        if (message == WM_NCCREATE) {
            auto create = reinterpret_cast<CREATESTRUCTW*>(lp);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
        }
        auto self = reinterpret_cast<Service*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if(message==wnn::browser_line::permit_message&&self){
            return lp==wnn::browser_line::permit_signature&&self->browser_line_permitted(wp);
        }
        if (message == backend_ready_message && self) {
            if (wp && wp == self->backend_notice_) {
                try { self->poll_backend(); }
                catch (...) { self->stop_backend(); trace("backend-notice-failed", E_OUTOFMEMORY); }
            }
            return 0;
        }
        if (message == WM_TIMER && self) {
            self->sync_selection_scope();
            try {
                if (GetTickCount64() >= self->shortcut_poll_) {
                    self->shortcut_poll_ = GetTickCount64()+1000;
                    self->latency_.refresh();
                    self->sync_backslash_keys();self->sync_registration_key();
                }
                if(self->settings_request_.valid()&&self->settings_request_.wait_for(std::chrono::milliseconds(0))==std::future_status::ready) {
                    const auto result=self->settings_request_.get();trace(result==ERROR_SUCCESS?"settings-opened":"settings-open-failed",HRESULT_FROM_WIN32(result));
                    if(result!=ERROR_SUCCESS)MessageBeep(MB_ICONWARNING);
                }
                if(self->registration_request_.valid()&&self->registration_request_.wait_for(std::chrono::milliseconds(0))==std::future_status::ready) {
                    auto result=self->registration_request_.get();trace(result==ERROR_SUCCESS?"registration-opened":"registration-open-failed",HRESULT_FROM_WIN32(result));
                }
                self->poll_browser_line();self->poll_learning(); self->poll_backend();
            } catch (...) { self->stop_backend(); trace("backend-callback-failed", E_OUTOFMEMORY); }
            return 0;
        }
        if (message == WM_NCDESTROY) SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        return DefWindowProcW(window, message, wp, lp);
    }
    void stop_backend(bool keep_reading_keys=false) {
        latency_.clear();
        popup_layout_.stop();
        if(!keep_reading_keys){unregister_segment_keys(); alt_claimed_ = false;}
        backend_notice_ = 0;
        ++generation_; task_.reset(); displayed_ = {}; backend_pending_ = false;
        pending_context_ = nullptr; deferred_.clear(); pending_resize_ = false; resize_target_ = 0;
    }
    void poll_backend() {
        if (!task_ || !backend_pending_ || !pending_context_) return;
        auto result = task_->take();
        if (!result) return;
        if(task_->via_broker())normal_learning_=task_->policy_learning();
        const bool resized = pending_resize_;
        if(!resized)latency_.response(*result,task_->via_broker());
        const size_t target = resize_target_;
        pending_resize_ = false; resize_target_ = 0;
        ComPtr<ITfContext> context = pending_context_;
        pending_context_ = nullptr;
        auto deferred = std::move(deferred_); deferred_.clear();
        auto view = result->ok() ? wnn::session::make_view(result->snapshot) : std::nullopt;
        if (!view) { trace("backend-failed", result->status); stop_backend(); MessageBeep(MB_ICONWARNING); return; }
        if (!context || !isComposing() || model_.mode != (resized ? wnn::Mode::converted : wnn::Mode::reading)) {
            stop_backend(); return;
        }
        const auto generation = generation_;
        ComPtr<Service> self(this);
        auto edit = ComPtr<Ime::EditSession>::make(context,
            [self, context, generation, resized, target, data = std::move(*view), deferred = std::move(deferred)](Ime::EditSession* session, TfEditCookie) mutable {
                if (self->generation_ != generation || !self->isComposing()
                    || self->model_.mode != (resized ? wnn::Mode::converted : wnn::Mode::reading)
                    || self->currentContext() != static_cast<ITfContext*>(context)) {
                    if (self->generation_ == generation) self->stop_backend();
                    return;
                }
                self->backend_pending_ = false;
                auto previous = self->model_;
                if (!self->model_.load(data.choices, data.selected, data.reading_lengths)) { self->stop_backend(); return; }
                if (resized) {
                    if (target >= self->model_.choices.size()) { self->model_ = std::move(previous); self->stop_backend(); return; }
                    self->model_.cursor = self->model_.span(target).first;
                }
                size_t next = deferred.size();
                for (size_t i = 0; i < deferred.size(); ++i) {
                    if (deferred[i] == wnn::Action::grow || deferred[i] == wnn::Action::shrink || deferred[i]==wnn::Action::katakana) { next = i; break; }
                    self->model_.apply(deferred[i]);
                }
                if (!self->render(session)) { self->model_ = std::move(previous); self->popup_.hide(); self->stop_backend(); trace("backend-render-failed", E_FAIL); }
                else {
                    if (self->generation_ != generation || !self->isComposing()
                        || !self->task_ || self->task_->current_snapshot() != data.snapshot) return;
                    self->displayed_ = std::move(data);
                    if(!resized)self->latency_.applied();
                    trace(resized ? "resize-applied" : "backend-applied");
                    for (size_t i = next; i < deferred.size(); ++i) {
                        const auto action = deferred[i];
                        if(action==wnn::Action::katakana){self->dispatch(action,-1,0,false,session);}
                        else if (action == wnn::Action::grow || action == wnn::Action::shrink) {
                            if (self->start_resize(session, action)) {
                                self->deferred_.assign(deferred.begin() + i + 1, deferred.end()); break;
                            }
                        } else { self->model_.apply(action); self->render(session); }
                    }
                }
            });
        HRESULT outcome = E_FAIL;
        const HRESULT request = context->RequestEditSession(clientId(), edit, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &outcome);
        if (FAILED(request) || FAILED(outcome)) { stop_backend(); trace("backend-edit-failed", FAILED(request) ? request : outcome); }
    }
    void sync_segment_keys() {
        sync_selection_scope();
        // 変換していないアプリのAlt/MetaをTSFの予約キーにしない。
        bool opened = isKeyboardOpened();
#ifdef WNN_SERVICE_TEST
        opened = test_segment_open_;
#endif
        if(segment_keys_&&segment_mode_!=model_.mode)unregister_segment_keys();
        if (has_focus_ && opened && isComposing() && (model_.mode == wnn::Mode::converted || model_.mode==wnn::Mode::reading))
            register_segment_keys();
        else { unregister_segment_keys(); alt_claimed_ = false; }
    }
    void register_segment_keys() {
        if (segment_keys_) return;
#ifdef WNN_SERVICE_TEST
        segment_keys_ = test_segment_keys_;
#else
        segment_keys_ = threadMgr().query<ITfKeystrokeMgr>();
#endif
        if (!segment_keys_) { trace("segment-preserve-manager-failed", E_NOINTERFACE); return; }
        segment_mode_=model_.mode;
        for(auto& binding:segment_bindings_)binding={};
        const wchar_t letters[] = {L'f', L'b'};
        for (size_t i = 0; i < 2 && model_.mode==wnn::Mode::converted; ++i) {
            const SHORT mapped = VkKeyScanExW(letters[i], GetKeyboardLayout(0));
            if (mapped == -1 || (mapped >> 8) != 0) {
                trace("segment-preserve-layout-failed", E_FAIL); continue;
            }
            segment_bindings_[i] = {static_cast<UINT>(mapped & 0xff), TF_MOD_ALT};
        }
        segment_bindings_[2] = {VK_MENU, TF_MOD_IGNORE_ALL_MODIFIER};
        segment_bindings_[3] = {VK_MENU, TF_MOD_IGNORE_ALL_MODIFIER | TF_MOD_ON_KEYUP};
        const SHORT kata=VkKeyScanExW(L'k',GetKeyboardLayout(0));
        if(kata!=-1&&(kata>>8)==0)segment_bindings_[4]={static_cast<UINT>(kata&0xff),TF_MOD_ALT};
        const char* events[] = {"segment-preserve-next", "segment-preserve-previous",
                                "segment-preserve-alt-down", "segment-preserve-alt-up", "katakana-preserve"};
        for (size_t i = 0; i < 5; ++i) {
            if (!segment_bindings_[i].uVKey) continue;
            const HRESULT hr = segment_keys_->PreserveKey(clientId(), *segment_guids_[i], &segment_bindings_[i], nullptr, 0);
            segment_registered_[i] = SUCCEEDED(hr);
            trace(events[i], hr);
        }
    }
    void unregister_segment_keys() {
        if (segment_keys_) {
            for (size_t i = 0; i < 5; ++i) {
                if (segment_registered_[i]) trace("segment-unpreserve", segment_keys_->UnpreserveKey(*segment_guids_[i], &segment_bindings_[i]));
                segment_registered_[i] = false;
            }
        }
        segment_keys_ = nullptr;
    }
    HRESULT preserved_segment(ITfContext* context, REFGUID guid, BOOL* eaten) {
        trace("segment-preserved-arrived");
        if (!context || !has_focus_ || !isComposing() || !isKeyboardOpened() || isKeyboardDisabled(context)) return S_OK;
        if (IsEqualGUID(guid, kWnnSegmentAltUp)) {
            if (alt_claimed_) { *eaten = TRUE; alt_claimed_ = false; trace("segment-preserved-alt-up"); }
            return S_OK;
        }
        if (model_.mode != wnn::Mode::converted && model_.mode!=wnn::Mode::reading) { trace("segment-preserved-inactive"); return S_OK; }
        if(model_.mode==wnn::Mode::reading&&(IsEqualGUID(guid,kWnnSegmentNext)||IsEqualGUID(guid,kWnnSegmentPrevious)))return S_OK;
        Ime::KeyState control(VK_CONTROL), shift(VK_SHIFT), left_win(VK_LWIN), right_win(VK_RWIN);
        if (control.isDown() || shift.isDown() || left_win.isDown() || right_win.isDown()) return S_OK;
        *eaten = TRUE;
        if (IsEqualGUID(guid, kWnnSegmentAltDown)) {
            alt_claimed_ = true; trace("segment-preserved-alt-down"); return S_OK;
        }
        const auto action = IsEqualGUID(guid,kWnnKatakana)?wnn::Action::katakana:
            IsEqualGUID(guid, kWnnSegmentNext) ? wnn::Action::segment_next : wnn::Action::segment_previous;
        trace(action == wnn::Action::segment_next ? "segment-preserved-next" : "segment-preserved-previous");
        const auto generation = generation_;
        ComPtr<Service> self(this);
        ComPtr<ITfContext> target(context);
        auto edit = ComPtr<Ime::EditSession>::make(context,
            [self, target, generation, action](Ime::EditSession* session, TfEditCookie) {
                if (self->generation_ != generation || (self->model_.mode != wnn::Mode::converted && !(action==wnn::Action::katakana&&self->model_.mode==wnn::Mode::reading))
                    || self->currentContext() != static_cast<ITfContext*>(target)) {
                    trace("segment-preserved-stale"); return;
                }
                if(action==wnn::Action::katakana){self->dispatch(action,-1,0,false,session);return;}
                if (self->backend_pending_) {
                    if (self->deferred_.size() < 64) self->deferred_.push_back(action); else MessageBeep(MB_ICONWARNING);
                    trace("segment-preserved-deferred"); return;
                }
                auto previous = self->model_;
                self->model_.apply(action);
                if (!self->render(session)) {
                    self->model_ = std::move(previous); trace("segment-preserved-render-failed", E_FAIL);
                } else trace("segment-preserved-applied");
            });
        HRESULT outcome = E_FAIL;
        const HRESULT request = context->RequestEditSession(clientId(), edit, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &outcome);
        trace("segment-preserved-edit-request", request);
        trace("segment-preserved-edit-outcome", outcome);
        return S_OK;
    }
    bool onCommand(UINT command,CommandType type) override {
        if(command==wnn::tray::settings&&type==COMMAND_MENU) {
            if(settings_request_.valid()&&settings_request_.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return true;
            if(settings_request_.valid())settings_request_.get();
            settings_request_=std::async(std::launch::async,[]{return wnn::settings_ui::request();});return true;
        }
        if(command==wnn::tray::toggle&&type==COMMAND_LEFT_CLICK) {
            BOOL eaten=FALSE;OnPreservedKey(currentContext(),kWnnToggleJapanese,&eaten);return true;
        }
        return false;
    }
    bool pass_backslash() const {
#ifdef WNN_SERVICE_TEST
        if (test_shortcut_pass_.has_value()) return *test_shortcut_pass_;
#endif
        return wnn::shortcuts::pass_through_here(wnn::shortcuts::read());
    }
    void sync_backslash_keys() {
        const bool enabled=!pass_backslash(); const HKL layout=GetKeyboardLayout(0);
        if(backslash_ready_ && backslash_enabled_==enabled && backslash_layout_==layout) return;
        removePreservedKey(kWnnToggleBackslash); removePreservedKey(kWnnToggleBackslash102);
        backslash_ready_=true; backslash_enabled_=enabled; backslash_layout_=layout;
        if(!enabled) { trace("backslash-pass-through"); return; }
        const SHORT mapped = VkKeyScanExW(L'\\', GetKeyboardLayout(0));
        if (mapped != -1) {
            UINT modifiers = TF_MOD_CONTROL;
            if ((mapped >> 8) & 1) modifiers |= TF_MOD_SHIFT;
            if ((mapped >> 8) & 4) modifiers |= TF_MOD_ALT;
            addPreservedKey(mapped & 0xff, modifiers, kWnnToggleBackslash);
        }
        // 日本語配列の別のバックスラッシュキーも、文字を確認してから登録する。
        BYTE state[256]{}; wchar_t text[4]{};
        if ((mapped == -1 || (mapped & 0xff) != VK_OEM_102)
            && ToUnicodeEx(VK_OEM_102, MapVirtualKeyW(VK_OEM_102, MAPVK_VK_TO_VSC), state,
                           text, 4, 4, GetKeyboardLayout(0)) == 1 && text[0] == L'\\')
            addPreservedKey(VK_OEM_102, TF_MOD_CONTROL, kWnnToggleBackslash102);
        trace("backslash-ime-toggle");
    }
    bool claim_alt(const Ime::KeyEvent& key) const {
        return wnn::alt_key(key.keyCode()) && has_focus_ && isComposing() && (model_.mode == wnn::Mode::converted || model_.mode==wnn::Mode::reading)
            && !key.isKeyDown(VK_CONTROL) && !key.isKeyDown(VK_SHIFT)
            && !key.isKeyDown(VK_LWIN) && !key.isKeyDown(VK_RWIN);
    }
    bool decode(Ime::KeyEvent& key, wnn::Action& action, int& slot) const {
        const UINT code = key.keyCode();
        if (code == VK_KANJI || code == VK_DBE_SBCSCHAR || code == VK_DBE_DBCSCHAR) {
            action = wnn::Action::toggle; return true;
        }
        if (key.isKeyDown(VK_LWIN) || key.isKeyDown(VK_RWIN)) return false;
        const bool control = key.isKeyDown(VK_CONTROL);
        if (alt_claimed_ || wnn::alt_down(key.keyStates(), key.lParam())) {
            if (control) { trace("segment-alt-rejected-control"); return false; }
            if (key.isKeyDown(VK_SHIFT)) { trace("segment-alt-rejected-shift"); return false; }
            if (model_.mode != wnn::Mode::converted && model_.mode!=wnn::Mode::reading) return false;
            const UINT logical = wnn::shortcut_character(code, key.lParam(), key.keyStates(), GetKeyboardLayout(0));
            if(logical=='k'){action=wnn::Action::katakana;return true;}
            if(model_.mode!=wnn::Mode::converted)return false;
            if (logical == 'f') { action = wnn::Action::segment_next; return true; }
            if (logical == 'b') { action = wnn::Action::segment_previous; return true; }
            trace(logical ? "segment-alt-letter-other" : "segment-alt-letter-unavailable");
            return false;
        }
        if (control && key.charCode() == L'\\') { if (pass_backslash()) return false; action = wnn::Action::toggle; return true; }
        if (code == VK_F6 && !control) { action = wnn::Action::begin; return true; }
        if (control) {
            if (model_.mode == wnn::Mode::idle) return false;
            UINT logical = key.charCode() ? key.charCode() : code;
            if (logical >= 'a' && logical <= 'z') logical -= 'a' - 'A';
            switch (logical) {
            case 'F': action = wnn::Action::right; break;
            case 'B': action = wnn::Action::left; break;
            case 'A': action = wnn::Action::home; break;
            case 'E': action = wnn::Action::end; break;
            case 'N': if (model_.mode == wnn::Mode::ascii) return false; action = wnn::Action::next; break;
            case 'P': if (model_.mode == wnn::Mode::ascii) return false; action = wnn::Action::previous; break;
            case 'M': action = wnn::Action::accept; break;
            case 'G': action = wnn::Action::cancel; break;
            case 'H': action = wnn::Action::backspace; break;
            case 'O': if (model_.mode != wnn::Mode::converted) return false; action = wnn::Action::grow; break;
            case 'I': if (model_.mode != wnn::Mode::converted) return false; action = wnn::Action::shrink; break;
            case 'K': if (model_.reading.empty()) return false; action = wnn::Action::kill_end; break;
            case 'D': if (model_.mode != wnn::Mode::reading && model_.mode != wnn::Mode::ascii) return false; action = wnn::Action::erase; break;
            default: return false;
            }
            return true;
        }
        if ((code == VK_DOWN || code == VK_UP) && keyhac_input_extra_ == keyhac_own_input
            && !key.isKeyDown(VK_SHIFT)
            && (model_.mode == wnn::Mode::reading || model_.mode == wnn::Mode::converted)) {
            // この試作でKeyhacが送る上下キーはC-n/C-p由来。物理矢印の規則は変えない。
            action = code == VK_DOWN ? wnn::Action::next : wnn::Action::previous;
            return true;
        }
        if (key.charCode() == L'q' && model_.mode != wnn::Mode::ascii && !model_.literal_continuation(L'q')) { action = wnn::Action::ascii; return true; }
        if (key.charCode() == L'Q' && model_.mode != wnn::Mode::ascii && !model_.literal_continuation(L'Q')) { action = wnn::Action::wide_ascii; return true; }
        if ((model_.mode == wnn::Mode::ascii || model_.literal_continuation(L' ')) && code == VK_SPACE) { action = wnn::Action::character; return true; }
        if (model_.popup && code >= '1' && code <= '9') { slot = static_cast<int>(code - '1'); return true; }
        if (key.charCode() >= 0x21 && key.charCode() <= 0x7e) { action = wnn::Action::character; return true; }
        if (model_.mode == wnn::Mode::idle) return false;
        switch (code) {
        case VK_LEFT: action = wnn::Action::left; break;
        case VK_RIGHT: action = wnn::Action::right; break;
        case VK_BACK: action = wnn::Action::backspace; break;
        case VK_DELETE: if (model_.mode != wnn::Mode::reading && model_.mode != wnn::Mode::ascii) return false; action = wnn::Action::erase; break;
        case VK_RETURN: action = wnn::Action::accept; break;
        case VK_SPACE: action = wnn::Action::next; break;
        case VK_DOWN: if (!model_.popup) return false; action = wnn::Action::next; break;
        case VK_UP: if (!model_.popup) return false; action = wnn::Action::previous; break;
        default: return false;
        }
        return true;
    }
    bool apply_attributes(Ime::EditSession* session) {
        const auto cookie = session->editCookie();
        auto context = session->context();
        TF_SELECTION selection{};
        ULONG count = 0;
        if (FAILED(context->GetSelection(cookie, TF_DEFAULT_SELECTION, 1, &selection, &count)) || count != 1) return false;
        auto range = ComPtr<ITfRange>::takeover(std::move(selection.range));
        if (FAILED(range->Collapse(cookie, TF_ANCHOR_START))) return false;
        LONG moved = 0;
        const auto offset = static_cast<LONG>(model_.cursor);
        if (FAILED(range->ShiftStart(cookie, -offset, &moved, nullptr)) || moved != -offset) return false;
        if (FAILED(range->Collapse(cookie, TF_ANCHOR_START))) return false;
        const LONG length = static_cast<LONG>(model_.text().size());
        if (FAILED(range->ShiftEnd(cookie, length, &moved, nullptr)) || moved != length) return false;
        ComPtr<ITfProperty> property;
        if (FAILED(context->GetProperty(GUID_PROP_ATTRIBUTE, &property))) return false;
        if (model_.mode == wnn::Mode::converted) {
            for (size_t i = 0; i < model_.choices.size(); ++i) {
                ComPtr<ITfRange> part;
                if (FAILED(range->Clone(&part))) return false;
                auto span = model_.span(i);
                if (FAILED(part->ShiftStart(cookie, static_cast<LONG>(span.first), &moved, nullptr))) return false;
                if (FAILED(part->ShiftEnd(cookie, static_cast<LONG>(span.second) - length, &moved, nullptr))) return false;
                VARIANT value{}; value.vt = VT_I4;
                value.lVal = imeModule()->displayAttrInfos()[i == model_.active() ? 2 : 1]->atom();
                if (FAILED(property->SetValue(cookie, part, &value))) return false;
            }
        }
        return true;
    }
    bool render(Ime::EditSession* session) {
#ifdef WNN_SERVICE_TEST
        if (test_render_) { sync_segment_keys(); return true; } // 描画だけを模擬。
#endif
        const auto value = model_.text();
        setCompositionString(session, value.c_str(), static_cast<int>(value.size()));
        setCompositionCursor(session, static_cast<int>(model_.cursor));
        if (!apply_attributes(session)) return false;
        sync_segment_keys();
        if (!model_.popup) { popup_layout_.stop(); popup_.hide(); return true; }
        ComPtr<ITfContext> context = session->context();
        latency_.popup_request();
        popup_layout_.update(context, clientId(),
            [this, context] { return has_focus_ && isComposing() && isKeyboardOpened()
                && model_.mode == wnn::Mode::converted && model_.popup
                && currentContext() == context; },
            [this, context](HWND owner, RECT caret) {
                latency_.popup_begin();
                const auto hr = popup_.show(owner, caret, model_.page(), model_.selected[model_.active()] % 9,
                    [this, context](size_t slot) { select_from_mouse(context, slot); });
                latency_.popup_end(hr);
                trace(hr == S_OK ? "popup-shown" : "popup-show-failed", hr);
            }, [this](const char* event, HRESULT hr) {
                if (hr != S_OK) popup_.hide();
                trace(event, hr);
            });
        return true;
    }
    void select_from_mouse(ComPtr<ITfContext> context, size_t slot) {
        // マウス通知内では TSF の編集権限がないため、編集セッションを依頼する。
        ComPtr<Service> self(this);
        auto edit = ComPtr<Ime::EditSession>::make(context,
            [self, context, slot](Ime::EditSession* session, TfEditCookie) {
                auto focused = self->currentContext();
                if (focused != static_cast<ITfContext*>(context) || !self->isComposing() || !self->model_.popup) return;
                if (self->model_.choose_slot(slot)) self->render(session);
            });
        HRESULT outcome = E_FAIL;
        context->RequestEditSession(clientId(), edit, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE, &outcome);
    }
    std::optional<wnn::isolated::Config> isolation_;
    bool normal_learning_ = false;
    bool brokered_=false;
    ULONGLONG broker_prewarm_=0;
    wnn::learning::CompositionOwner composition_;
    std::vector<std::shared_ptr<wnn::learning::Completion>> completions_;
#ifdef WNN_SERVICE_TEST
    std::optional<bool> test_shortcut_pass_;
    bool test_learning_ = false, test_render_ = true, test_segment_open_ = true;
    ComPtr<ITfKeystrokeMgr> test_segment_keys_;
    ComPtr<ITfContext> test_notice_context_;
#endif
    std::future<DWORD> settings_request_;
    ComPtr<wnn::tray::ModeButton> mode_button_;
    std::future<DWORD> registration_request_;
    UINT registration_virtual_=0,registration_modifiers_=0;ULONGLONG registration_debounce_=0;
    bool backslash_ready_=false, backslash_enabled_=false;
    HKL backslash_layout_=nullptr; ULONGLONG shortcut_poll_=0;
    wnn::latency::Capture latency_;
    HWND message_window_ = nullptr;
    UINT_PTR backend_notice_ = 0;
    unsigned long long generation_ = 0;
    ComPtr<ITfKeystrokeMgr> segment_keys_;
    TF_PRESERVEDKEY segment_bindings_[5]{};
    wnn::Mode segment_mode_=wnn::Mode::idle;
    bool segment_registered_[5]{};
    const GUID* segment_guids_[5] = {&kWnnSegmentNext, &kWnnSegmentPrevious, &kWnnSegmentAltDown, &kWnnSegmentAltUp, &kWnnKatakana};
    bool has_focus_ = true;
    bool alt_claimed_ = false;
    bool pending_resize_ = false;
    size_t resize_target_ = 0;
    bool backend_pending_ = false;
    std::unique_ptr<wnn::session::Client> task_;
    wnn::session::View displayed_;
    ComPtr<ITfContext> pending_context_;
    std::vector<wnn::Action> deferred_;
    wnn::Model model_;
    wnn::PopupLayout popup_layout_;
    wnn::Popup popup_;
};

class Module final : public Ime::ImeModule {
public:
    Module() : Ime::ImeModule(instance, kWnnClsid, attributes()) {}
    Ime::TextService* createTextService() override { return new Service(this); }
    bool onConfigure(HWND,LANGID language,REFGUID profile) override {return language==kWnnLang&&IsEqualGUID(profile,kWnnProfile)&&wnn::settings_ui::request()==ERROR_SUCCESS;}
};
std::mutex module_mutex;
Module* module = nullptr;
}

#ifndef WNN_SERVICE_TEST
extern "C" BOOL WINAPI DllMain(HINSTANCE handle, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) instance = handle;
    return TRUE;
}
STDAPI DllGetClassObject(REFCLSID clsid, REFIID iid, void** object) {
    if (!object) return E_POINTER;
    *object = nullptr;
    if (clsid != kWnnClsid) return CLASS_E_CLASSNOTAVAILABLE;
    try {
        std::lock_guard<std::mutex> lock(module_mutex);
        if (!module) module = new Module();
        return module->getClassObject(clsid, iid, object);
    } catch (const std::bad_alloc&) { return E_OUTOFMEMORY; }
    catch (...) { return E_FAIL; }
}
STDAPI DllCanUnloadNow() {
    // 試作では登録済みウィンドウクラスの関数が残るため、ロード後はプロセス終了まで保持。
    std::lock_guard<std::mutex> lock(module_mutex);
    return module ? S_FALSE : S_OK;
}

#endif

#ifdef WNN_SANDBOX_TEST
// 私有診断DLLだけの入口。実辞書には接続せず、指定時だけ合成窓口を往復する。
extern "C" __declspec(dllexport) HRESULT WINAPI WnnSandboxProbe(DWORD* stages,DWORD count) {
    if(!stages||count!=9)return E_INVALIDARG;
    for(DWORD i=0;i<count;++i)stages[i]=static_cast<DWORD>(E_PENDING);
    ComPtr<ITfThreadMgrEx> manager;
    HRESULT hr=CoCreateInstance(CLSID_TF_ThreadMgr,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&manager));
    stages[0]=static_cast<DWORD>(hr);if(FAILED(hr))return hr;
    TfClientId client=TF_CLIENTID_NULL;
    hr=manager->ActivateEx(&client,0);stages[1]=static_cast<DWORD>(hr);if(FAILED(hr))return hr;
    DWORD flags=0;if(SUCCEEDED(manager->GetActiveFlags(&flags)))stages[6]=flags;
    ComPtr<IClassFactory> factory;ComPtr<ITfTextInputProcessorEx> tip;
    hr=DllGetClassObject(kWnnClsid,IID_PPV_ARGS(&factory));
    if(SUCCEEDED(hr))hr=factory->CreateInstance(nullptr,IID_PPV_ARGS(&tip));
    if(SUCCEEDED(hr))hr=tip->ActivateEx(manager,client,0);
    stages[2]=static_cast<DWORD>(hr);
    if(SUCCEEDED(hr)) {
        auto service=dynamic_cast<Service*>(static_cast<ITfTextInputProcessorEx*>(tip));
        stages[3]=service&&service->sandbox_window_ready()?1u:0u;
        stages[5]=service&&service->sandbox_broker_route()?1u:0u;
        std::vector<std::wstring> choices{L"甲",L"乙"};
        wchar_t endpoint[512]{};
        const auto endpointLength=GetEnvironmentVariableW(L"WNN_SANDBOX_BROKER",endpoint,512);
        if(endpointLength) {
            stages[7]=static_cast<DWORD>(E_FAIL);stages[8]=static_cast<DWORD>(E_PENDING);
            wnn::broker::Identity identity;
            if(endpointLength<512&&wnn::broker::current_identity(identity)
                &&std::wstring(endpoint).find(wnn::broker::endpoint(identity)+L"-test-")==0) {
                wnn::session::Client task(wnn::session::BrokerConnection{endpoint});
                auto await=[&]()->std::optional<wnn::session::Reply> {
                    const auto until=GetTickCount64()+5000;
                    while(GetTickCount64()<until) {
                        if(auto reply=task.take())return reply;
                        MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}Sleep(5);
                    }
                    return {};
                };
                if(task.submit(wnn::session::readonly_convert,0,wnn::session::reading(L"あい"))) {
                    auto reply=await();
                    if(reply&&reply->ok()&&reply->snapshot&&reply->snapshot->segments.size()==1
                        &&reply->snapshot->segments[0].candidates.size()==1&&reply->snapshot->segments[0].candidates[0].text==L"甲") {
                        choices={reply->snapshot->segments[0].candidates[0].text};stages[7]=S_OK;
                        if(task.submit(wnn::session::cancel,reply->generation)) {
                            reply=await();
                            if(reply&&reply->ok()&&task.submit(wnn::session::quit,reply->generation)) {
                                reply=await();stages[8]=static_cast<DWORD>(reply?reply->status:E_FAIL);
                            }
                        }
                    }else if(reply)stages[7]=static_cast<DWORD>(FAILED(reply->status)?reply->status:E_FAIL);
                }
            }
        }
        HWND owner=CreateWindowExW(0,L"STATIC",L"Wnn private candidate owner",WS_OVERLAPPED,40,40,400,120,nullptr,nullptr,instance,nullptr);
        if(owner) {
            {
                wnn::Popup candidates(instance);
                RECT caret{60,60,61,80};
                hr=candidates.show(owner,caret,choices,0,[](size_t){});
                stages[4]=static_cast<DWORD>(hr);
                if(SUCCEEDED(hr)){
                    const auto until=GetTickCount64()+200;MSG message{};
                    while(GetTickCount64()<until){while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){TranslateMessage(&message);DispatchMessageW(&message);}Sleep(5);}
                    candidates.hide();
                }
            }
            DestroyWindow(owner);
        }else {hr=HRESULT_FROM_WIN32(GetLastError());stages[4]=static_cast<DWORD>(hr);}
        tip->Deactivate();
        if(!stages[3]||!stages[5]||(endpointLength&&(FAILED(static_cast<HRESULT>(stages[7]))||FAILED(static_cast<HRESULT>(stages[8])))))hr=E_FAIL;
    }
    manager->Deactivate();return hr;
}
#endif
