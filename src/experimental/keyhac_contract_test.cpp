// SPDX-License-Identifier: LGPL-2.1-or-later
#define WNN_SERVICE_TEST
#define WNN_KEYHAC_CONTRACT_TEST
#include "service.cpp"
#include <cstdio>
#include <stdexcept>

namespace {
struct KeyhacContractProbe {
    struct Result { bool claimed; wnn::Action action; };
    static Result decode_key(Service& service, UINT code, bool control,
                             wnn::Mode mode, bool popup, LPARAM extra = 0, UINT modifiers = 0) {
        service.model_.clear(); service.model_.mode = mode;
        service.model_.reading = L"あい"; service.model_.popup = popup;
        Ime::KeyEvent key(WM_KEYDOWN, code, 1);
        auto state = const_cast<BYTE*>(key.keyStates());
        std::memset(state, 0, 256); if (control) state[VK_CONTROL] = 0x80;
        if (modifiers & 1) state[VK_SHIFT] = 0x80;
        if (modifiers & 2) state[VK_MENU] = 0x80;
        if (modifiers & 4) state[VK_LWIN] = 0x80;
        wnn::Action action{}; int slot = -1;
        const auto previous_extra = service.keyhac_input_extra_;
        service.keyhac_input_extra_ = extra;
        const bool claimed = service.decode(key, action, slot);
        service.keyhac_input_extra_ = previous_extra;
        return {claimed, action};
    }
    static Result decode_message(Service& service,UINT code,LPARAM parameter,wnn::Mode mode,bool popup) {
        service.model_.clear();service.model_.mode=mode;service.model_.reading=L"あい";service.model_.popup=popup;
        Service::InputExtraScope extra(service);
        Ime::KeyEvent key(WM_KEYDOWN,code,parameter);
        wnn::Action action{};int slot=-1;
        return {service.decode(key,action,slot),action};
    }
    static bool observe_capability(Service& service,HWND notice) {
        service.message_window_=notice;service.has_focus_=false;service.keyhac_input_seen_=false;
        service.keyhac_input_extra_=0;service.sync_keyhac_line_capability();
        const bool inactive_absent=!GetPropW(notice,keyhac_navigation_capability)&&!GetPropW(notice,keyhac_line_capability);
        service.has_focus_=true;service.sync_keyhac_line_capability();service.observe_keyhac_input();
        const bool first_key_ready=!GetPropW(notice,keyhac_navigation_capability)
            &&GetPropW(notice,keyhac_line_capability)==reinterpret_cast<HANDLE>(1);
        service.keyhac_input_extra_=keyhac_own_input;service.observe_keyhac_input();
        const bool ready=GetPropW(notice,keyhac_navigation_capability)==reinterpret_cast<HANDLE>(1)
            &&GetPropW(notice,keyhac_line_capability)==reinterpret_cast<HANDLE>(1);
        service.has_focus_=false;service.sync_keyhac_line_capability();
        const bool withdrawn=!GetPropW(notice,keyhac_line_capability)&&!service.keyhac_line_ready_;
        service.has_focus_=true;service.keyhac_input_extra_=0;service.sync_keyhac_line_capability();
        const bool restored=GetPropW(notice,keyhac_line_capability)==reinterpret_cast<HANDLE>(1);
        service.message_window_=nullptr;service.has_focus_=false;service.keyhac_input_seen_=false;
        service.keyhac_line_ready_=false;service.keyhac_input_extra_=0;
        return inactive_absent&&first_key_ready&&ready&&withdrawn&&restored;
    }
    static bool selection_capability(Service& service,HWND notice){
        service.message_window_=notice;service.has_focus_=true;service.selection_focus_epoch_=71;
        service.test_browser_line_submit_=[](const wnn::browser_line::Request&){return std::future<wnn::browser_line::Response>{};};
        service.model_.clear();service.sync_selection_scope();
        bool ok=reinterpret_cast<UINT_PTR>(GetPropW(notice,keyhac_selection_scope))==71;
        service.model_.mode=wnn::Mode::reading;service.sync_selection_scope();ok=ok&&!GetPropW(notice,keyhac_selection_scope);
        service.model_.clear();service.has_focus_=false;service.sync_selection_scope();ok=ok&&!GetPropW(notice,keyhac_selection_scope);
        service.has_focus_=true;service.selection_focus_epoch_=72;service.sync_selection_scope();
        ok=ok&&reinterpret_cast<UINT_PTR>(GetPropW(notice,keyhac_selection_scope))==72;
        Ime::KeyEvent key(WM_SYSKEYDOWN,VK_F19,static_cast<LPARAM>(1ULL<<29));
        auto states=const_cast<BYTE*>(key.keyStates());std::memset(states,0,256);states[VK_MENU]=0x80;
        BOOL eaten=FALSE;service.keyhac_input_extra_=keyhac_own_input;
        ok=ok&&service.selection_alt_claim(key,&eaten,true)&&eaten&&service.alt_claimed_;
        service.alt_claimed_=false;service.keyhac_input_extra_=0;eaten=FALSE;
        ok=ok&&!service.selection_alt_claim(key,&eaten,true)&&!eaten&&!service.alt_claimed_;
        service.keyhac_input_extra_=keyhac_own_input;states[VK_CONTROL]=0x80;
        ok=ok&&!service.selection_alt_claim(key,&eaten,true);
        service.keyhac_input_extra_=0;service.has_focus_=false;service.selection_focus_epoch_=0;
        service.test_browser_line_submit_={};service.sync_selection_scope();service.message_window_=nullptr;return ok;
    }
    static bool captured_input_survives_message_change(Service& service) {
        service.model_.clear(); service.model_.mode = wnn::Mode::reading;
        service.model_.reading = L"あい";
        const auto previous = SetMessageExtraInfo(keyhac_own_input);
        bool matched = false;
        {
            Service::InputExtraScope outer(service);
            SetMessageExtraInfo(0);
            {
                Service::InputExtraScope nested(service);
                if (service.keyhac_input_extra_ != 0) return false;
            }
            Ime::KeyEvent key(WM_KEYDOWN,VK_DOWN,1);
            std::memset(const_cast<BYTE*>(key.keyStates()),0,256);
            wnn::Action action{}; int slot = -1;
            matched = service.decode(key,action,slot) && action == wnn::Action::next;
        }
        SetMessageExtraInfo(previous);
        return matched && service.keyhac_input_extra_ == 0;
    }

};
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
struct DesktopCase { wnn::Mode mode; UINT code; LPARAM extra; bool popup; bool claimed; };
constexpr DesktopCase desktop_cases[] = {
    {wnn::Mode::idle,VK_DOWN,keyhac_own_input,false,false},
    {wnn::Mode::idle,VK_UP,keyhac_own_input,false,false},
    {wnn::Mode::reading,VK_DOWN,keyhac_own_input,false,true},
    {wnn::Mode::reading,VK_UP,keyhac_own_input,false,true},
    {wnn::Mode::converted,VK_DOWN,keyhac_own_input,false,true},
    {wnn::Mode::converted,VK_UP,keyhac_own_input,false,true},
    {wnn::Mode::ascii,VK_DOWN,keyhac_own_input,false,false},
    {wnn::Mode::ascii,VK_UP,keyhac_own_input,false,false},
    {wnn::Mode::reading,VK_DOWN,0,false,false},
    {wnn::Mode::converted,VK_UP,0,false,false},
    {wnn::Mode::converted,VK_DOWN,0,true,true},
    {wnn::Mode::converted,VK_UP,0,true,true},
};
struct DesktopProbe {
    Service* service;
    ULONGLONG deadline;
    unsigned index = 0;
    bool waiting = false, down_received = false;
    int result = 1;
};
bool modifiers_released() {
    for (int key : {VK_CONTROL,VK_SHIFT,VK_MENU,VK_LWIN,VK_RWIN})
        if (GetAsyncKeyState(key) & 0x8000) return false;
    return true;
}
LRESULT CALLBACK navigation_probe_proc(HWND window,UINT message,WPARAM key,LPARAM parameter) {
    auto probe = reinterpret_cast<DesktopProbe*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        probe = static_cast<DesktopProbe*>(reinterpret_cast<CREATESTRUCTW*>(parameter)->lpCreateParams);
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(probe));
    }
    if (!probe) return DefWindowProcW(window,message,key,parameter);
    const auto fail = [&] { probe->result=1; DestroyWindow(window); };
    if (message == WM_TIMER) {
        if (GetTickCount64() > probe->deadline || GetForegroundWindow()!=window || !modifiers_released()) {
            fail(); return 0;
        }
        if (probe->waiting) return 0;
        if (probe->index == _countof(desktop_cases)) {
            probe->result=0; DestroyWindow(window); return 0;
        }
        const auto& item = desktop_cases[probe->index];
        INPUT inputs[2]{};
        for (unsigned i=0;i<2;++i) {
            inputs[i].type=INPUT_KEYBOARD;
            inputs[i].ki.wVk=static_cast<WORD>(item.code);
            inputs[i].ki.wScan=static_cast<WORD>(MapVirtualKeyW(item.code,MAPVK_VK_TO_VSC));
            inputs[i].ki.dwFlags=KEYEVENTF_EXTENDEDKEY | (i ? KEYEVENTF_KEYUP : 0);
            inputs[i].ki.dwExtraInfo=static_cast<ULONG_PTR>(item.extra);
        }
        probe->waiting=true; probe->down_received=false;
        if (SendInput(2,inputs,sizeof(INPUT)) != 2) fail();
        return 0;
    }
    if (message == WM_KEYDOWN || message == WM_KEYUP) {
        if (!probe->waiting || probe->index >= _countof(desktop_cases)
            || GetForegroundWindow()!=window || !modifiers_released()) { fail();return 0; }
        const auto& item=desktop_cases[probe->index];
        if (key!=item.code || GetMessageExtraInfo()!=item.extra) { fail();return 0; }
        if (message == WM_KEYDOWN) {
            const auto value=KeyhacContractProbe::decode_message(*probe->service,item.code,parameter,item.mode,item.popup);
            if (value.claimed!=item.claimed || (value.claimed && value.action !=
                (item.code==VK_DOWN ? wnn::Action::next : wnn::Action::previous))) { fail();return 0; }
            probe->down_received=true;
        } else {
            if (!probe->down_received) { fail();return 0; }
            ++probe->index; probe->waiting=false;
        }
        return 0;
    }
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};const auto dc=BeginPaint(window,&paint);RECT area{};GetClientRect(window,&area);
        DrawTextW(dc,L"Synthetic C-n/C-p input test\nPlease wait without typing.\nNo registration or dictionary changes.",-1,&area,DT_CENTER|DT_WORDBREAK);
        EndPaint(window,&paint);return 0;
    }
    if (message == WM_DESTROY) { KillTimer(window,1);PostQuitMessage(0);return 0; }
    return DefWindowProcW(window,message,key,parameter);
}
int desktop_navigation_probe() {
    Service service(nullptr);
    DesktopProbe probe{&service,GetTickCount64()+8000};
    const auto probe_instance=GetModuleHandleW(nullptr);
    WNDCLASSW type{};type.hInstance=probe_instance;type.lpfnWndProc=navigation_probe_proc;
    type.lpszClassName=L"WnnKeyhacNavigationProbe";
    type.hCursor=LoadCursorW(nullptr,IDC_ARROW);type.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
    if (!RegisterClassW(&type)) return 1;
    const auto window=CreateWindowExW(0,type.lpszClassName,L"Wnn Keyhac navigation test (synthetic only)",
        WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,520,200,nullptr,nullptr,probe_instance,&probe);
    if (!window) { UnregisterClassW(type.lpszClassName,probe_instance);return 1; }
    ShowWindow(window,SW_SHOW);SetForegroundWindow(window);SetFocus(window);
    SetTimer(window,1,40,nullptr);
    MSG message{};int status=0;
    while ((status=GetMessageW(&message,nullptr,0,0))>0) { TranslateMessage(&message);DispatchMessageW(&message); }
    if (IsWindow(window)) DestroyWindow(window);
    UnregisterClassW(type.lpszClassName,probe_instance);
    if (status<0 || probe.result) {
        std::printf("KEYHAC_NAVIGATION_DESKTOP_FAILED completed=%u (focus/input/tag/check)\n",probe.index);
        return 1;
    }
    std::printf("KEYHAC_NAVIGATION_DESKTOP_OK cases=%u no_registration_no_dictionary\n",probe.index);
    return 0;
}
}

int main(int argc,char** argv) {
    try {
        Service service(nullptr);
        struct Pair { UINT source, target; wnn::Action action; };
        const Pair pairs[] = {{'F', VK_RIGHT, wnn::Action::right},
            {'B', VK_LEFT, wnn::Action::left}, {'H', VK_BACK, wnn::Action::backspace},
            {'M', VK_RETURN, wnn::Action::accept}, {'D', VK_DELETE, wnn::Action::erase}};
        unsigned checked = 0;
        for (const auto mode : {wnn::Mode::idle, wnn::Mode::reading,
                               wnn::Mode::converted, wnn::Mode::ascii}) {
            for (bool popup : {false, true}) for (const auto& pair : pairs) {
                const auto source = KeyhacContractProbe::decode_key(service, pair.source, true, mode, popup);
                const auto target = KeyhacContractProbe::decode_key(service, pair.target, false, mode, popup);
                require(source.claimed == target.claimed, "key claim differs");
                if (source.claimed) require(source.action == pair.action && target.action == pair.action,
                                             "composition action differs");
                ++checked;
            }
        }
        // C-d/Deleteは読み・英数字でerase、変換中は双方ともIMEが処理しない。
        for (bool control : {false, true}) {
            const auto code = control ? static_cast<UINT>('D') : static_cast<UINT>(VK_DELETE);
            for (const auto mode : {wnn::Mode::reading, wnn::Mode::ascii}) {
                const auto value = KeyhacContractProbe::decode_key(service,code,control,mode,false);
                require(value.claimed && value.action == wnn::Action::erase, "reading delete must erase");
            }
            require(!KeyhacContractProbe::decode_key(service,code,control,wnn::Mode::converted,false).claimed,
                    "converted delete is not handled by the IME");
        }
        // C-n/C-pは一覧を開く前に通常の上下矢印と同一ではない。
        for (const auto mode : {wnn::Mode::reading, wnn::Mode::converted}) {
            for (const auto pair : {std::pair<UINT,UINT>{'N',VK_DOWN}, {'P',VK_UP}}) {
                const auto source = KeyhacContractProbe::decode_key(service,pair.first,true,mode,false);
                const auto target = KeyhacContractProbe::decode_key(service,pair.second,false,mode,false);
                require(source.claimed && !target.claimed, "candidate-key difference must remain explicit");
            }
        }
        require(KeyhacContractProbe::captured_input_survives_message_change(service), "input tag must survive nested callback and restore");
        const auto probe_instance=GetModuleHandleW(nullptr);
        WNDCLASSW capability_class{};capability_class.hInstance=probe_instance;
        capability_class.lpfnWndProc=DefWindowProcW;capability_class.lpszClassName=L"WnnExperimentalBackend";
        require(RegisterClassW(&capability_class)!=0,"capability fixture class");
        const auto notice=CreateWindowW(capability_class.lpszClassName,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,probe_instance,nullptr);
        require(notice!=nullptr,"capability fixture window");
        for(auto code:{VK_F20,VK_F21,VK_F22}) {
            for(auto extra:{LPARAM(0),keyhac_own_input,LPARAM(0x4B484302)}) {
                for(auto modifier:{0,VK_SHIFT,VK_CONTROL,VK_MENU,VK_LWIN,VK_RWIN}) {
                    Ime::KeyEvent key(WM_KEYDOWN,code,1);
                    auto states=const_cast<BYTE*>(key.keyStates());std::memset(states,0,256);
                    if(modifier)states[modifier]=0x80;
                    const auto action=keyhac_line_action(key,extra);
                    require(action.has_value()==(extra==keyhac_own_input&&!modifier),"line protocol requires exact own tag and no modifiers");
                    if(action)require(*action==(code==VK_F20?wnn::Action::home:code==VK_F21?wnn::Action::end:wnn::Action::kill_end),"line protocol action");
                }
            }
        }
        require(KeyhacContractProbe::selection_capability(service,notice),"selection scope and own-tag Alt claim");
        require(KeyhacContractProbe::observe_capability(service,notice),"line support is ready before first tagged input, withdrawn on blur and restored on focus; candidate arrows still require observed input");
        require(GetPropW(notice,keyhac_navigation_capability)==reinterpret_cast<HANDLE>(1),"read capability");
        bool discovered=false;HWND previous_notice=nullptr;
        for (unsigned i=0;i<64;++i) {
            previous_notice=FindWindowExW(HWND_MESSAGE,previous_notice,L"WnnExperimentalBackend",nullptr);
            if (!previous_notice) break;
            if (previous_notice==notice) { discovered=true;break; }
        }
        require(discovered,"discover capability window");
        RemovePropW(notice,keyhac_line_capability);
        RemovePropW(notice,keyhac_navigation_capability);
        require(!GetPropW(notice,keyhac_navigation_capability),"remove capability");
        DestroyWindow(notice);UnregisterClassW(capability_class.lpszClassName,probe_instance);
        unsigned navigation_checked = 0;
        for (const auto mode : {wnn::Mode::idle, wnn::Mode::reading, wnn::Mode::converted}) {
            for (bool popup : {false,true}) {
                for (const auto pair : {std::pair<UINT,UINT>{'N',VK_DOWN}, {'P',VK_UP}}) {
                    const auto source = KeyhacContractProbe::decode_key(service,pair.first,true,mode,popup);
                    const auto target = KeyhacContractProbe::decode_key(service,pair.second,false,mode,popup,keyhac_own_input);
                    require(source.claimed == target.claimed, "tagged navigation claim differs");
                    if (source.claimed) require(source.action == target.action, "tagged navigation action differs");
                    ++navigation_checked;
                }
            }
        }
        for (const auto code : {VK_DOWN,VK_UP}) {
            for (const auto mode : {wnn::Mode::reading,wnn::Mode::converted}) {
                for (LPARAM extra : {static_cast<LPARAM>(0),static_cast<LPARAM>(0x4B484302),static_cast<LPARAM>(1)})
                    require(!KeyhacContractProbe::decode_key(service,code,false,mode,false,extra).claimed,
                            "physical/replay/foreign arrow must keep original behavior");
                for (UINT modifiers : {1u,2u,4u})
                    require(!KeyhacContractProbe::decode_key(service,code,false,mode,false,keyhac_own_input,modifiers).claimed,
                            "modified arrow must keep original behavior");
            }
            require(!KeyhacContractProbe::decode_key(service,code,false,wnn::Mode::ascii,false,keyhac_own_input).claimed,
                    "ascii mode must not become a candidate operation");
        }
        std::printf("KEYHAC_NAVIGATION_CONTRACT_OK tagged_cases=%u physical/replay/foreign/modifiers/ascii-preserved\n", navigation_checked);
        std::printf("KEYHAC_CONTRACT_OK pairs=%u states=idle/reading/converted/ascii popup=both no_registration_no_dictionary\n",checked);
        if (argc==2 && std::strcmp(argv[1],"--desktop")==0) return desktop_navigation_probe();
        if (argc!=1) return 2;
        return 0;
    } catch (const std::exception& error) { std::fprintf(stderr,"%s\n",error.what()); return 1; }
}
