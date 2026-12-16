#include <windows.h>
#include <msctf.h>
#include <ime.h>
#include <richedit.h>
#include "experimental/ids.h"
#include "experimental/isolated_config.h"
#include <cstdio>
#include <string>
#include <wrl/client.h>

namespace {
HWND edits[2]{};
HWND labels[2]{};
HWND experimental_button = nullptr;
HWND isolated_button = nullptr;
using Microsoft::WRL::ComPtr;
ITfThreadMgr* diagnostic_manager = nullptr;
TfClientId diagnostic_client = TF_CLIENTID_NULL;
unsigned long raw_key_count = 0;
long compartment_value(IUnknown* object, REFGUID key) {
    if (!object) return -1;
    ComPtr<ITfCompartmentMgr> manager;
    ComPtr<ITfCompartment> compartment;
    VARIANT value{};
    if (FAILED(object->QueryInterface(IID_PPV_ARGS(&manager)))
        || FAILED(manager->GetCompartment(key, &compartment))
        || FAILED(compartment->GetValue(&value))) return -1;
    const long result = value.vt == VT_I4 ? value.lVal : -1;
    VariantClear(&value); return result;
}
void diagnose(const char* event) {
    if (!diagnostic_manager) return;
    ComPtr<ITfDocumentMgr> document;
    ComPtr<ITfContext> context;
    const HRESULT focus_result = diagnostic_manager->GetFocus(&document);
    if (document) document->GetTop(&context);
    ComPtr<ITfInputProcessorProfileMgr> profiles;
    TF_INPUTPROCESSORPROFILE profile{};
    HRESULT profile_result = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&profiles));
    if (SUCCEEDED(profile_result)) profile_result = profiles->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD, &profile);
    DWORD session = 0; ProcessIdToSessionId(GetCurrentProcessId(), &session);
    char state[640];
    sprintf_s(state, "session=%lu remote=%d open=%ld focus_hr=%08lx document=%d context=%d disabled=%ld empty=%ld profile_hr=%08lx wnn=%d focus_edit=%d raw_keys=%lu",
        session, GetSystemMetrics(SM_REMOTESESSION), compartment_value(diagnostic_manager, GUID_COMPARTMENT_KEYBOARD_OPENCLOSE),
        static_cast<unsigned long>(focus_result), document ? 1 : 0, context ? 1 : 0,
        compartment_value(context.Get(), GUID_COMPARTMENT_KEYBOARD_DISABLED), compartment_value(context.Get(), GUID_COMPARTMENT_EMPTYCONTEXT),
        static_cast<unsigned long>(profile_result), SUCCEEDED(profile_result) && IsEqualGUID(profile.clsid, kWnnClsid),
        GetFocus() == edits[0] || GetFocus() == edits[1], raw_key_count);
    static std::string previous;
    if (!strcmp(event, "timer") && previous == state) return;
    previous = state;
    wchar_t data[32768];
    DWORD length = GetEnvironmentVariableW(L"ProgramData", data, 32768);
    if (!length || length >= 32768) return;
    const auto path = std::wstring(data) + L"\\wnn-win-ime-dev\\state\\input-host-" + std::to_wstring(GetCurrentProcessId()) + L".log";
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    char line[800]; const int size = sprintf_s(line, "%llu %s %s\n", GetTickCount64(), event, state);
    DWORD written = 0; if (size > 0) WriteFile(file, line, static_cast<DWORD>(size), &written, nullptr);
    CloseHandle(file);
}
HRESULT open_test_keyboard() {
    if (!diagnostic_manager) return E_UNEXPECTED;
    ComPtr<ITfCompartmentMgr> manager;
    ComPtr<ITfCompartment> compartment;
    HRESULT hr = diagnostic_manager->QueryInterface(IID_PPV_ARGS(&manager));
    if (SUCCEEDED(hr)) hr = manager->GetCompartment(GUID_COMPARTMENT_KEYBOARD_OPENCLOSE, &compartment);
    VARIANT value{}; value.vt = VT_I4; value.lVal = 1;
    if (SUCCEEDED(hr)) hr = compartment->SetValue(diagnostic_client, &value);
    return hr;
}
void activate_experimental(HWND window) {
    diagnose("before-profile");
    ITfInputProcessorProfileMgr* profiles = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_ITfInputProcessorProfileMgr, reinterpret_cast<void**>(&profiles));
    if (SUCCEEDED(hr)) {
        hr = profiles->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, kWnnLang, kWnnClsid,
                                       kWnnProfile, nullptr, TF_IPPMF_FORPROCESS);
        profiles->Release();
    }
    if (hr != S_OK) {
        wchar_t message[180];
        swprintf_s(message, L"Experimental IME activation failed: 0x%08lx. Select Japanese input first and check registration.", static_cast<unsigned long>(hr));
        MessageBoxW(window, message, L"Wnn test host", MB_OK | MB_ICONERROR);
    } else {
        SetWindowTextW(window, wnn::isolated::environment().config
            ? L"Wnn: 合成辞書の学習テスト（あい → 甲 / 乙）"
            : L"Wnn experimental IME: TSF preserved-key test (Alt+f/b)");
    }
    SetFocus(edits[0]);
    diagnose("after-profile");
    if (hr == S_OK) {
        const HRESULT opened = open_test_keyboard();
        if (FAILED(opened)) MessageBoxW(window, L"Could not open the test IME. See diagnostic log.", L"Wnn test host", MB_OK | MB_ICONERROR);
        diagnose("after-open");
    }
}

void activate_isolated(HWND window) {
    wchar_t data[32768];
    DWORD size = GetEnvironmentVariableW(L"ProgramData", data, 32768);
    if (!size || size >= 32768) return;
    const auto path = std::wstring(data) + L"\\wnn-win-ime-dev\\artifacts\\isolated-learning.token";
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    char bytes[256]; DWORD received = 0;
    bool read = file != INVALID_HANDLE_VALUE && ReadFile(file, bytes, sizeof(bytes), &received, nullptr);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    std::wstring token;
    if (read && received && received < sizeof(bytes)) {
        for (DWORD i = 0; i < received; ++i) {
            if (static_cast<unsigned char>(bytes[i]) > 127) { token.clear(); break; }
            token.push_back(bytes[i]);
        }
    }
    while (!token.empty() && (token.back() == L'\n' || token.back() == L'\r')) token.pop_back();
    if (!wnn::isolated::parse(token, wnn::isolated::now())) {
        MessageBoxW(window, L"隔離した合成辞書の準備が必要です。試験先設定が無いか、有効期限が切れています。",
                    L"Wnn 合成辞書テスト", MB_OK | MB_ICONERROR); return;
    }
    if (!SetEnvironmentVariableW(wnn::isolated::variable, token.c_str())) return;
    activate_experimental(window);
}
void layout(HWND window) {
    RECT rect{};
    GetClientRect(window, &rect);
    const int width = (rect.right > 48) ? rect.right - 24 : 24;
    const int height = (rect.bottom > 160) ? (rect.bottom - 128) / 2 : 36;
    if (experimental_button) MoveWindow(experimental_button, 12, rect.bottom - 38, 340, 28, TRUE);
    if (isolated_button) MoveWindow(isolated_button, 364, rect.bottom - 38, 370, 28, TRUE);
    for (int i = 0; i < 2; ++i) {
        const int top = 12 + i * (height + 32);
        MoveWindow(labels[i], 12, top, width, 20, TRUE);
        MoveWindow(edits[i], 12, top + 22, width, height, TRUE);
    }
}

LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_SIZE: layout(window); return 0;
    case WM_TIMER: diagnose("timer"); return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == 110 && HIWORD(wp) == BN_CLICKED) {
            SetEnvironmentVariableW(wnn::isolated::variable, nullptr); activate_experimental(window); return 0;
        }
        if (LOWORD(wp) == 111 && HIWORD(wp) == BN_CLICKED) { activate_isolated(window); return 0; }
        break;
    case WM_SETFOCUS:
        if (edits[0]) SetFocus(edits[0]);
        return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    default: break;
    }
    return DefWindowProcW(window, message, wp, lp);
}

std::wstring text(HWND edit) {
    const int length = GetWindowTextLengthW(edit);
    std::wstring value(static_cast<size_t>(length) + 1, L'\0');
    const int copied = GetWindowTextW(edit, value.data(), length + 1);
    value.resize(static_cast<size_t>(copied));
    return value;
}

bool test_control(HWND edit, const char* name) {
    // 選択範囲の置換と undo を、キー送信やクリップボードに頼らず確認する。
    const std::wstring original = L"abc日本xyz";
    SetWindowTextW(edit, original.c_str());
    SendMessageW(edit, EM_SETSEL, 3, 5);
    SendMessageW(edit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"にほん"));
    if (text(edit) != L"abcにほんxyz") {
        std::printf("FAIL %s Unicode replacement\n", name);
        return false;
    }
    DWORD start = 0, end = 0;
    SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end));
    if (start != 6 || end != 6) {
        std::printf("FAIL %s caret %lu %lu\n", name, start, end);
        return false;
    }
    SendMessageW(edit, EM_UNDO, 0, 0);
    if (text(edit) != original) {
        std::printf("FAIL %s undo\n", name);
        return false;
    }
    const int length = GetWindowTextLengthW(edit);
    SendMessageW(edit, EM_SETSEL, length, length);
    SendMessageW(edit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(L"語"));
    if (text(edit) != original + L"語") {
        std::printf("FAIL %s insertion\n", name);
        return false;
    }
    std::printf("PASS %s Unicode replacement, caret, undo, insertion\n", name);
    return true;
}

class TsfSession {
public:
    bool start() {
        HRESULT hr = CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_ITfThreadMgr, reinterpret_cast<void**>(&manager_));
        if (FAILED(hr)) {
            std::printf("FAIL TSF create HRESULT=0x%08lx\n", static_cast<unsigned long>(hr));
            return false;
        }
        TfClientId client = TF_CLIENTID_NULL;
        hr = manager_->Activate(&client);
        active_ = SUCCEEDED(hr);
        if (active_) { diagnostic_manager = manager_; diagnostic_client = client; }
        std::printf("TSF Activate HRESULT=0x%08lx client=%lu\n", static_cast<unsigned long>(hr), client);
        return active_;
    }
    ~TsfSession() {
        diagnostic_manager = nullptr; diagnostic_client = TF_CLIENTID_NULL;
        if (active_) manager_->Deactivate();
        if (manager_) manager_->Release();
    }
private:
    ITfThreadMgr* manager_ = nullptr;
    bool active_ = false;
};

int run(bool controls_test, bool tsf_test) {
    TsfSession tsf;
    if (!controls_test && !tsf.start()) {
        DWORD session = 0;
        if (tsf_test && ProcessIdToSessionId(GetCurrentProcessId(), &session) && session == 0) {
            std::puts("SKIP TSF unavailable in session 0; interactive desktop test required");
            return 77;
        }
        return 1;
    }
    if (tsf_test) {
        std::puts("PASS TSF thread activation (not an IME input test)");
        return 0;
    }
    HMODULE rich = LoadLibraryW(L"Msftedit.dll");
    if (!rich) return 2;
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.lpfnWndProc = window_proc;
    wc.hInstance = instance;
    wc.lpszClassName = L"WnnInputTestHost";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    if (!RegisterClassW(&wc)) { FreeLibrary(rich); return 3; }
    HWND window = CreateWindowExW(0, wc.lpszClassName, L"Wnn IME input test host",
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 800, 560,
        nullptr, nullptr, instance, nullptr);
    if (!window) { FreeLibrary(rich); return 4; }
    const wchar_t* names[] = {L"Standard EDIT", L"RichEdit (Msftedit.dll)"};
    const wchar_t* classes[] = {L"EDIT", MSFTEDIT_CLASS};
    bool ready = true;
    for (int i = 0; i < 2; ++i) {
        labels[i] = CreateWindowExW(0, L"STATIC", names[i], WS_CHILD | WS_VISIBLE,
            0, 0, 0, 0, window, nullptr, instance, nullptr);
        edits[i] = CreateWindowExW(WS_EX_CLIENTEDGE, classes[i], L"",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN,
            0, 0, 0, 0, window, nullptr, instance, nullptr);
        ready = ready && labels[i] && edits[i];
        SendMessageW(edits[i], WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
    }
    if (!controls_test) {
        experimental_button = CreateWindowExW(0, L"BUTTON", L"Use experimental IME in this app",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, window,
            reinterpret_cast<HMENU>(110), instance, nullptr);
        isolated_button = CreateWindowExW(0, L"BUTTON", L"合成辞書の学習テスト（このアプリだけ）",
            WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 0, 0, window,
            reinterpret_cast<HMENU>(111), instance, nullptr);
    }
    int result = 0;
    if (!ready) result = 5;
    else if (controls_test) {
        // 両方を実行し、片方の失敗で他方の検証を省略しない。
        const bool plain = test_control(edits[0], "EDIT");
        const bool formatted = test_control(edits[1], "RichEdit");
        result = (plain && formatted) ? 0 : 6;
    } else {
        layout(window);
        ShowWindow(window, SW_SHOW);
        SetFocus(edits[0]);
        SetTimer(window, 1, 1000, nullptr);
        diagnose("started");
        MSG message{};
        BOOL status;
        while ((status = GetMessageW(&message, nullptr, 0, 0)) > 0) {
            if (message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN) {
                ++raw_key_count;
                // 半角/全角の候補だけを診断する。通常の文字キーは記録しない。
                if (message.wParam == VK_KANJI) diagnose("raw-kanji");
                else if (message.wParam == VK_DBE_SBCSCHAR) diagnose("raw-sbcs");
                else if (message.wParam == VK_DBE_DBCSCHAR) diagnose("raw-dbcs");
                else if (((message.lParam >> 16) & 0xff) == 0x29) diagnose("raw-scan29");
            }
            if (!IsDialogMessageW(window, &message)) {
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
        }
        if (status == -1) result = 7;
    }
    if (IsWindow(window)) DestroyWindow(window);
    UnregisterClassW(wc.lpszClassName, instance);
    FreeLibrary(rich);
    return result;
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring(argv[1]) == L"--test-isolated-config") {
        SetEnvironmentVariableW(wnn::isolated::variable, nullptr);
        if (wnn::isolated::environment().present) return 1;
        const auto token = L"127.0.0.1:21007|/exp/home/skk/tmp/codex/wnn-learn-ab12_cd3/gui|" + std::to_wstring(wnn::isolated::now() + 60);
        if (!SetEnvironmentVariableW(wnn::isolated::variable, token.c_str())) return 1;
        auto env = wnn::isolated::environment();
        SetEnvironmentVariableW(wnn::isolated::variable, nullptr);
        if (!env.present || !env.config || wnn::isolated::environment().present) return 1;
        std::puts("HOST_PROCESS_ISOLATED_CONFIG_OK"); return 0;
    }
    const bool controls_test = argc == 2 && std::wstring(argv[1]) == L"--test-controls";
    const bool tsf_test = argc == 2 && std::wstring(argv[1]) == L"--test-tsf";
    if (argc > 1 && !controls_test && !tsf_test) {
        std::puts("Usage: wnn_input_host [--test-controls|--test-tsf]");
        return 64;
    }
    SetEnvironmentVariableW(wnn::isolated::variable, nullptr);
    const HRESULT hr = OleInitialize(nullptr);
    if (FAILED(hr)) return 8;
    const int result = run(controls_test, tsf_test);
    OleUninitialize();
    return result;
}
