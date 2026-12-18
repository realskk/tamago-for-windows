// SPDX-License-Identifier: LGPL-2.1-or-later
#include <stdexcept>
#define WNN_SERVICE_TEST
#include "service.cpp"
#include "tsf_commit_fixture.h"
#include <fstream>
namespace ws = wnn::session;
namespace wl = wnn::learning;
namespace tf = wnn::test;
using tf::require;
using Ime::ComPtr;
#include "segment_scope_fixture.h"
std::wstring executable(const wchar_t* name) {
    wchar_t path[32768]; require(GetModuleFileNameW(nullptr, path, 32768) != 0, "module path");
    auto folder = std::wstring(path); return folder.substr(0, folder.find_last_of(L"\\") + 1) + name;
}
std::wstring quote(const std::wstring& text) {
    // 試験で渡すパス・ホストは末尾バックスラッシュと引用符を含まない。
    require(text.find(L'"') == text.npos && (text.empty() || text.back() != L'\\'), "test argument quoting");
    return L"\"" + text + L"\"";
}
ws::Reply request(ws::Client& client, uint32_t op, uint32_t generation, ws::Bytes payload = {}) {
    require(client.submit(op, generation, std::move(payload)), "client submit");
    const auto until = GetTickCount64() + 6000;
    while (GetTickCount64() < until) {
        if (auto reply = client.take()) { require(reply->ok(), "client response"); return std::move(*reply); }
        Sleep(2);
    }
    throw std::runtime_error("client deadline");
}
wl::Result await(const std::shared_ptr<wl::Completion>& completion) {
    require(completion != nullptr, "notification receipt");
    const auto until = GetTickCount64() + 6000;
    while (GetTickCount64() < until) { if (auto result = completion->take()) return *result; Sleep(2); }
    throw std::runtime_error("notification deadline");
}
void action(Service& service, ITfContext* context, wnn::Action action) {
    auto edit = ComPtr<Ime::EditSession>::make(ComPtr<ITfContext>(context),
        [&](Ime::EditSession* session, TfEditCookie) { require(service.test_dispatch(action, session, L'k'), "Service dispatch"); });
    edit->DoEditSession(42);
}
std::vector<uint32_t> events(const std::wstring& path) {
    std::ifstream input(path, std::ios::binary); std::vector<uint32_t> result; uint32_t n;
    while (input.read(reinterpret_cast<char*>(&n), 4)) result.push_back(n);
    return result;
}
std::vector<uint32_t> inspect(ws::Client& observer) {
    auto reply = request(observer, ws::inspect, 0); require(reply.payload.size() == 64, "inspection shape");
    std::vector<uint32_t> result(16); std::memcpy(result.data(), reply.payload.data(), 64); return result;
}
void zero(const std::vector<uint32_t>& values) {
    for (size_t i = 0; i < 16; i += 4) require(!values[i + 2] && !values[i + 3], "no unconfirmed learning");
}
const std::vector<std::string> scenarios = {"accept", "ascii", "new-reading", "toggle", "cancel", "external",
    "write", "end", "external-write", "resize-pending", "readonly", "reading", "kill-reading"};
bool learns(const std::string& mode) { return mode == "accept" || mode == "ascii" || mode == "new-reading" || mode == "toggle"; }
void scenario(const std::string& mode, const std::wstring& backend, const std::wstring& args,
              const std::wstring& event_path, bool live) {
    auto client = std::make_unique<ws::Client>(backend, args);
    auto converted = request(*client, ws::readonly_convert, 0, ws::reading(L"あい"));
    auto view = ws::make_view(converted.snapshot); require(view.has_value(), "Service candidate view");
    std::vector<uint32_t> before;
    std::unique_ptr<ws::Client> observer;
    if (live) {
        before = inspect(*client); zero(before);
        observer = std::make_unique<ws::Client>(backend, args); zero(inspect(*observer));
    }
    tf::State state; auto context = ComPtr<tf::Context>::make(state);
    auto service = ComPtr<Service>::make(nullptr);
    service->test_load(context, std::move(client), *view, L"あい", mode != "readonly");
    // 実際の Service 操作適用で候補変更と一覧閉鎖を行う。
    action(*service, context, wnn::Action::next);
    const auto selected = view->selection(service->test_model().selected);
    require(selected.has_value(), "map displayed choice to candidate identity");
    const auto chosen = converted.snapshot->segments[0].candidates[(*selected)[0]];
    if (mode == "toggle" || mode == "ascii") {
        // q と無効化は一覧を開いたままでも旧変換全体を確定する。
    } else {
        action(*service, context, wnn::Action::accept);
        require(service->isComposing() && !service->test_model().popup && service->test_connected()
                && !service->test_completion(), "first Enter only closes popup and retains connection");
        if (live) zero(inspect(*observer));
    }
    if (mode == "write" || mode == "end") state.fail = mode;
    if (mode == "external-write") state.on_write = [&] { state.sink->OnCompositionTerminated(42, state.active); };
    if (mode == "kill-reading") {
        action(*service, context, wnn::Action::kill_end);
        require(service->test_model().mode == wnn::Mode::reading && service->test_model().cursor == 0, "converted C-k restores reading at head");
        action(*service, context, wnn::Action::kill_end);
        require(!service->isComposing() && service->test_model().mode == wnn::Mode::idle && state.text.empty(), "second C-k deletes reading without learning or commit text");
    }
    else if (mode == "cancel") action(*service, context, wnn::Action::cancel);
    else if (mode == "external") state.sink->OnCompositionTerminated(42, state.active);
    else if (mode == "ascii") action(*service, context, wnn::Action::ascii);
    else if (mode == "new-reading") action(*service, context, wnn::Action::character);
    else if (mode == "toggle") action(*service, context, wnn::Action::toggle);
    else {
        if (mode == "resize-pending") action(*service, context, wnn::Action::shrink);
        if (mode == "reading") action(*service, context, wnn::Action::cancel);
        action(*service, context, wnn::Action::accept);
    }
    auto completion = service->test_completion();
    if (learns(mode)) {
        require(state.text == wnn::unicode_escape::decode(chosen.text), "TSF confirms the displayed candidate");
        if (mode == "ascii") require(service->test_model().mode == wnn::Mode::ascii, "q arms ASCII after commit");
        if (mode == "new-reading") require(service->test_model().mode == wnn::Mode::reading, "new reading starts after old commit");
        service = nullptr; // UI の寿命が終わっても学習が完了する。
        auto result = await(completion);
        require(result.tsf_confirmed && result.attempted && result.updated && result.saved && !result.outcome_unknown,
                "actual Service hands confirmed ownership to learning and save");
    } else if (mode == "write" || mode == "end" || mode == "external-write") {
        auto result = await(completion); require(!result.tsf_confirmed && !result.attempted, "TSF failure suppresses learning");
        if (mode != "external-write") require(service->isComposing() && service->test_connected()
             && service->test_model().mode == wnn::Mode::converted, "TSF failure restores unconfirmed connection and model");
        else require(!service->isComposing(), "external termination ends composition without learning");
    } else require(!completion, "nonlearning action creates no notification");
    if (live) {
        auto after = inspect(*observer);
        const bool internal = chosen.dictionary == before[8];
        for (size_t i = 0; i < 16; i += 4) {
            const bool expected = learns(mode) && (i >= 8) == internal && after[i + 1] == chosen.entry;
            require(after[i + 2] == (expected ? 1u : 0u) && after[i + 3] == (expected ? 1u : 0u),
                    "only the exact confirmed dictionary item learned");
        }
    } else {
        const auto observed = events(event_path);
        require(observed == (learns(mode) ? std::vector<uint32_t>{ws::commit, ws::save} : std::vector<uint32_t>{}),
                "only a full successful Service commit sends COMMIT and SAVE once");
    }
    std::printf("SERVICE_CASE_OK %s\n", mode.c_str());
}
void local_tests() {
    {
        auto service = ComPtr<Service>::make(nullptr);
        require(service->test_control_k(wnn::Mode::reading, L"にほんご"), "reading C-k belongs to IME");
        require(service->test_control_k(wnn::Mode::ascii, L"abc"), "temporary ASCII C-k belongs to IME");
        require(!service->test_control_k(wnn::Mode::idle, L""), "idle C-k belongs to application");
        require(!service->test_control_k(wnn::Mode::ascii, L""), "empty ASCII mode does not claim app C-k");
        require(service->test_control_k(wnn::Mode::converted, L"にほんご"), "converted C-k belongs to IME");
    }
    {
        auto service=ComPtr<Service>::make(nullptr);
        service->test_shortcut_policy(false);
        require(service->test_backslash_decode(wnn::Mode::idle),"Default C-backslash toggles the IME");
        service->test_shortcut_policy(true);
        for(const auto mode:{wnn::Mode::idle,wnn::Mode::reading,wnn::Mode::converted,wnn::Mode::ascii})
            require(!service->test_backslash_decode(mode),"Excluded C-backslash passes through in every input mode");
        BOOL eaten=TRUE;service->OnPreservedKey(nullptr,kWnnToggleBackslash,&eaten);
        require(!eaten,"Stale primary preserved-key callback also passes through");
        eaten=TRUE;service->OnPreservedKey(nullptr,kWnnToggleBackslash102,&eaten);
        require(!eaten && service->test_kanji_decode(),"Alternate backslash passes through; half/full-width key still toggles");
        service->test_shortcut_policy(false);
        require(service->test_backslash_decode(wnn::Mode::idle),"Disabling the exclusion restores the original toggle");
    }
    segment_test::run();
    wchar_t profile[32768]; require(GetEnvironmentVariableW(L"USERPROFILE", profile, 32768) > 0, "profile");
    auto folder = std::wstring(profile) + L"\\tmp\\codex\\wnn-service-learning-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    require(CreateDirectoryW(folder.c_str(), nullptr) != 0, "private test folder");
    for (const auto& mode : scenarios) {
        const auto event_path = folder + L"\\" + std::wstring(mode.begin(), mode.end()) + L".bin";
        scenario(mode, executable(L"wnn_confirmed_learning_test.exe"), L"--fixture normal " + quote(event_path), event_path, false);
        const auto unicode_events=event_path+L".unicode";
        scenario(mode,executable(L"wnn_confirmed_learning_test.exe"),L"--fixture unicode "+quote(unicode_events),unicode_events,false);
    }
    std::puts("ACTUAL_SERVICE_LEARNING_LOCAL_OK (mock TSF and backend)");
}
void live_tests(const std::wstring& host, const std::wstring& root, bool verify) {
    for (const auto& mode : scenarios) {
        const auto path = root + L"/" + std::wstring(mode.begin(), mode.end());
        const auto args = L"--isolated " + quote(host) + L" " + quote(path) + L" ime-pipe";
        if (!verify) scenario(mode, executable(L"wnn_learning_probe.exe"), args, L"", true);
        else {
            ws::Client client(executable(L"wnn_learning_probe.exe"), args); auto state = inspect(client);
            unsigned changed = 0;
            for (size_t i = 0; i < 16; i += 4) {
                require(state[i + 2] <= 1 && state[i + 2] == state[i + 3], "saved frequency and IMA");
                changed += state[i + 2];
            }
            require(changed == (learns(mode) ? 1u : 0u), "Service learning state persists after server restart");
        }
    }
    std::puts(verify ? "ACTUAL_SERVICE_LEARNING_RESTART_OK" : "ACTUAL_SERVICE_LEARNING_ISOLATED_OK (actual Service, mock TSF, real Windows/libwnn/jserver)");
}
void policy_scenario(const std::wstring& host, const std::wstring& root, const std::wstring& mode, bool packaged = false) {
    const auto prefix = L"--isolated " + quote(host) + L" " + quote(root) + L" ";
    const auto backend = executable(packaged ? L"wnn_learning_probe.exe" : L"wnn_policy_probe.exe");
    const auto base_mode = packaged ? L"policy-ime-pipe" : L"policy-pipe";
    const auto backend_mode = mode == L"success" || mode == L"locked" || mode == L"cancel" || mode == L"write"
        ? std::wstring(base_mode) : L"policy-" + mode;
    auto observer = std::make_unique<ws::Client>(backend, prefix + base_mode);
    auto initial = inspect(*observer); zero(initial);
    auto client = std::make_unique<ws::Client>(backend, prefix + backend_mode, true);
    auto converted = request(*client, ws::readonly_convert, 0, ws::reading(L"あいあい"));
    const auto identities = inspect(*client); // 辞書番号は候補を取得した接続のものを使う。
    auto view = ws::make_view(converted.snapshot);
    require(view && view->choices.size() == 2, "policy Service two segments");
    for (size_t segment = 0; segment < 2; ++segment) {
        const bool locked = mode == L"locked" && segment == 1;
        const auto expected_text = locked ? L"乙" : L"甲";
        const auto desired = segment == 0 ? identities[0] : identities[8];
        bool found = false;
        for (uint32_t slot = 0; slot < converted.snapshot->segments[segment].candidates.size(); ++slot) {
            const auto& item = converted.snapshot->segments[segment].candidates[slot];
            const bool dictionary = locked ? item.dictionary != identities[0] && item.dictionary != identities[8] : item.dictionary == desired;
            if (!dictionary || item.text != expected_text) continue;
            const auto at = std::find(view->choices[segment].begin(), view->choices[segment].end(), item.text);
            require(at != view->choices[segment].end(), "displayed candidate present");
            const auto index = static_cast<size_t>(at - view->choices[segment].begin());
            // 実際の snapshot の中から、表示候補に対応する辞書項目を指定する。
            view->slots[segment][index] = slot; view->selected[segment] = index; found = true; break;
        }
        require(found, "policy exact dictionary choice");
    }
    tf::State state; auto context = ComPtr<tf::Context>::make(state);
    auto service = ComPtr<Service>::make(nullptr);
    service->test_load(context, std::move(client), *view, L"あいあい");
    if (mode == L"write") state.fail = "write";
    if (mode == L"cancel") {
        action(*service, context, wnn::Action::cancel);
        action(*service, context, wnn::Action::cancel);
        require(!service->test_completion(), "policy cancel has no notification");
    } else {
        action(*service, context, wnn::Action::accept);
        auto completion = service->test_completion();
        service = nullptr;
        auto result = await(completion);
        if (mode == L"write") require(!result.tsf_confirmed && !result.attempted && !result.detail, "TSF failure prevents policy update");
        else {
            require(result.tsf_confirmed && state.text == (mode == L"locked" ? L"甲乙" : L"甲甲"), "policy failure preserves confirmed text");
            require(result.detail.has_value(), "policy report reaches actual Service completion");
            if (mode == L"success" || mode == L"locked") require(result.updated && result.saved && result.status == S_OK && !result.outcome_unknown, "policy Service save success");
            if (mode == L"fault-update") require(!result.updated && result.partial_update && result.saved && !result.outcome_unknown
                && result.detail->update_error && !result.detail->save_error && FAILED(result.status), "partial update remains failure after successful save");
            if (mode == L"lost-update") require(!result.updated && !result.saved && result.outcome_unknown
                && !result.detail->save_attempted, "unknown update is not saved or retried");
            if (mode == L"fault-save") require(result.updated && !result.saved && result.partial_save && !result.outcome_unknown
                && result.detail->saved == 1 && result.detail->save_failed == 1, "partial save reported");
            if (mode == L"lost-save") require(result.updated && !result.saved && result.partial_save && result.outcome_unknown
                && result.detail->save_unknown, "save acknowledgement loss reported");
        }
    }
    const auto after = inspect(*observer);
    unsigned external = 0, internal = 0;
    for (size_t i = 0; i < 16; i += 4) {
        if (i < 8) external += after[i + 2]; else internal += after[i + 2];
    }
    require(external == (mode == L"cancel" || mode == L"write" ? 0u : 1u), "policy external frequency");
    require(internal == (mode == L"locked" || mode == L"cancel" || mode == L"write" || mode == L"fault-update" ? 0u : 1u), "policy internal frequency");
    std::printf("POLICY_SERVICE_CASE_OK %ls\n", mode.c_str());
}
void notification_tests() {
    auto pump = [] {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message); DispatchMessageW(&message);
        }
    };
    for (bool fallback : {false, true}) {
        tf::State state; auto context = ComPtr<tf::Context>::make(state);
        auto service = ComPtr<Service>::make(nullptr);
        service->test_notice_prepare(context);
        auto stale = service->test_notice_callback();
        HANDLE published = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        require(published != nullptr, "published event");
        auto client = std::make_unique<ws::Client>(executable(L"wnn_session_client_test.exe"), L"--fixture-normal", false, false,
            [stale, published] { stale(); SetEvent(published); });
        auto raw = client.get(); service->test_notice_client(std::move(client));
        require(raw->submit(ws::convert, 0, ws::reading(L"あい")), "notified Service submit");
        require(WaitForSingleObject(published, 5000) == WAIT_OBJECT_0, "reply ready without timer pump");
        auto current = service->test_notice_callback();
        pump();
        require(service->test_model().mode == wnn::Mode::reading, "stale queued notice cannot apply response");
        if (fallback) service->test_notice_timer();
        else { current(); pump(); }
        require(service->test_model().mode == wnn::Mode::converted && service->test_connected(), "notice or fallback timer applies actual response");
        service->test_notice_stop(); current(); pump();
        require(!service->test_connected(), "late notice does not restore stopped session");
        service = nullptr; // 通知先を破棄した後でもService/COMへ触れない。
        current(); pump(); CloseHandle(published);
    }
    puts("SERVICE_NOTIFICATION_OK stale_notice_ignored_timerless_delivery_fallback_stop_destroy");
}
void katakana_tests() {
    {
        auto service=ComPtr<Service>::make(nullptr);
        require(service->test_alt_k(wnn::Mode::reading)&&service->test_alt_k(wnn::Mode::converted),"logical Alt-k belongs to active Japanese input");
        require(!service->test_alt_k(wnn::Mode::idle)&&!service->test_alt_k(wnn::Mode::ascii)
            &&!service->test_alt_k(wnn::Mode::reading,true),"idle ASCII and Ctrl-Alt-k pass through");
    }
    tf::State state;auto context=ComPtr<tf::Context>::make(state);auto service=ComPtr<Service>::make(nullptr);
    service->test_reading(context,L"にほんご");action(*service,context,wnn::Action::katakana);
    require(service->test_model().text()==L"ニホンゴ"&&service->isComposing()&&!service->test_completion(),"reading katakana stays uncommitted");
    action(*service,context,wnn::Action::cancel);
    auto client=std::make_unique<ws::Client>(executable(L"wnn_session_client_test.exe"),L"--fixture-katakana");
    auto reply=request(*client,ws::convert,0,ws::reading(L"あい"));auto view=ws::make_view(reply.snapshot);
    require(view.has_value()&&view->choices[0].size()==2,"duplicate katakana surface fixture");
    service->test_load(context,std::move(client),*view,L"あい",false);action(*service,context,wnn::Action::katakana);
    require(service->test_model().text()==L"アイ"&&service->test_connected()&&service->isComposing(),"converted katakana retains connection and composition");
    auto slots=service->test_view().selection(service->test_model().selected);
    require(slots&&reply.snapshot->segments[0].candidates[(*slots)[0]].dictionary==UINT32_MAX,"literal candidate identity preferred over same-spelling dictionary word");
    action(*service,context,wnn::Action::cancel);
    require(service->test_model().text()==L"あい"&&!service->test_connected(),"cancel restores reading after katakana");
    puts("KATAKANA_SERVICE_OK reading_converted_identity_cancel_key_scope");
}
int wmain(int argc, wchar_t** argv) {
    setvbuf(stdout,nullptr,_IONBF,0);
    try {
        if (argc == 5 && !wcscmp(argv[1], L"--policy-pair-isolated") && !wcscmp(argv[4], L"success")) {
            policy_scenario(argv[2], argv[3], argv[4], true); return 0;
        }
        if (argc == 5 && !wcscmp(argv[1], L"--policy-isolated")) {
            policy_scenario(argv[2], argv[3], argv[4]); return 0;
        }
        if (argc == 4 && (!wcscmp(argv[1], L"--isolated") || !wcscmp(argv[1], L"--verify-isolated"))) {
            live_tests(argv[2], argv[3], !wcscmp(argv[1], L"--verify-isolated")); return 0;
        }
        if (argc != 1) return 64;
        notification_tests(); katakana_tests(); local_tests(); return 0;
    } catch (const std::exception& e) { std::printf("FAIL %s\n", e.what()); return 1; }
}
