// SPDX-License-Identifier: LGPL-2.1-or-later
#include "session_view.h"
#include "model.h"
#include "composition_action.h"
#include <cstdio>
#include <chrono>
#include <stdexcept>
using namespace wnn::session;
void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
Reply await(Client& client) {
    auto deadline = GetTickCount64() + 5000;
    while (GetTickCount64() < deadline) { if (auto reply = client.take()) return std::move(*reply); Sleep(2); }
    throw std::runtime_error("client reply deadline");
}
void closed(Client& client) {
    auto deadline = GetTickCount64() + 2000;
    while (!client.closed() && GetTickCount64() < deadline) Sleep(2);
    require(client.closed(), "worker closes within deadline");
}
Reply request(Client& client, uint32_t op, uint32_t generation, Bytes data = {}, uint32_t code = 0) {
    require(client.submit(op, generation, std::move(data)), "submit request");
    auto reply = await(client);
    require(reply.timing.submitted&&reply.timing.worker>=reply.timing.submitted
        &&reply.timing.connected>=reply.timing.worker&&reply.timing.ready>=reply.timing.connected
        &&clock_tick()>=reply.timing.ready,"request timing includes worker startup and reply publication");
    if (FAILED(reply.status) || reply.code != code)
        fprintf(stderr, "REQUEST_FAILED operation=%u status=0x%08lx code=%u expected=%u\n", op, (unsigned long)reply.status, reply.code, code);
    if(FAILED(reply.status)&&(op==policy_commit||op==policy_save)&&reply.payload.size()==64) {
        uint32_t words[16];std::memcpy(words,reply.payload.data(),64);
        if(words[0]==WNN_POLICY_REPORT_VERSION&&words[1]==op) {
            std::printf("REJECTED_REPORT generation=%u",reply.generation);
            for(auto value:words)std::printf(" %u",value);std::puts("");
        }
    }
    require(SUCCEEDED(reply.status) && reply.code == code, "expected operation response");
    return reply;
}
std::wstring self() { wchar_t path[32768]; require(GetModuleFileNameW(nullptr, path, 32768) != 0, "module path"); return path; }
bool exact(void* data, DWORD size) {
    DWORD done = 0, count;
    while (done < size) {
        if (!ReadFile(GetStdHandle(STD_INPUT_HANDLE), static_cast<unsigned char*>(data) + done, size - done, &count, nullptr) || !count) return false;
        done += count;
    }
    return true;
}
void output(const Bytes& data, bool fragment) {
    DWORD count;
    if (fragment) {
        for (auto value : data) { require(WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), &value, 1, &count, nullptr) && count == 1, "fixture byte"); Sleep(1); }
    } else require(WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), data.data(), static_cast<DWORD>(data.size()), &count, nullptr)
                   && count == data.size(), "fixture response");
}
Bytes snapshot_fixture() {
    Bytes bytes = numbers({1, 2, 2});
    for (uint32_t dictionary : {0u, 1u}) {
        for (auto value : {dictionary, 0u, 1u}) number(bytes, value);
        bytes.push_back(0x32); bytes.push_back(0x75); // 甲
    }
    return bytes;
}
int fixture(const std::wstring& mode) {
    if (mode == L"unread") { Sleep(10000); return 0; }
    uint32_t header[7], generation = 0, counter = 0;
    for (;;) {
        if (!exact(header, sizeof(header)) || header[2] > request_limit) return 0;
        Bytes input(header[2]); if (!exact(input.data(), header[2])) return 1;
        if (mode == L"stall" || mode == L"lostack") { Sleep(10000); return 0; }
        Bytes body; uint32_t code = 0;
        const bool fail_second=mode==L"reuse-fail-second"&&header[4]==readonly_convert&&generation>0;
        if (header[4] == convert) { generation = 1; body = snapshot_fixture(); }
        if(mode.rfind(L"reuse",0)==0&&header[4]==readonly_convert){++generation;body=snapshot_fixture();body.insert(body.begin()+12,4,0);}
        if(mode==L"reuse-reject"&&header[4]==reset_session)code=1;
        if(mode==L"katakana"&&header[4]==convert) {
            body=numbers({1,2,3});
            for(auto id:{0u,7u,UINT32_MAX}) {
                const auto text=id==0?std::wstring(L"甲"):std::wstring(L"アイ");
                number(body,id);number(body,0);number(body,static_cast<uint32_t>(text.size()));
                for(auto c:text){body.push_back(static_cast<unsigned char>(c&255));body.push_back(static_cast<unsigned char>(c>>8));}
            }
        }
        if (header[4] == inspect) {
            body = numbers({GetCurrentProcessId(), ++counter}); while (body.size() < 64) number(body, 0);
        }
        if(fail_second){code=2;body.clear();}
        if (mode == L"learn_failure" && header[4] == commit) { code = 2; body.clear(); }
        if (mode == L"reject" && header[4] == convert) { code = 1; generation = 0; body.clear(); }
        if (mode == L"bad_snapshot" && !body.empty()) body[0] = 0;
        if (mode == L"bad_utf16" && body.size() > 27) { body[24] = 0; body[25] = 0xd8; }
        Bytes response = numbers({magic, version, static_cast<uint32_t>(body.size()), header[3], header[4], generation, code});
        if (mode == L"bad_id") response[12] ^= 0x01;
        if (mode == L"bad_operation") response[16] ^= 0x01;
        if (mode == L"bad_generation") response[20] = 0;
        if (mode == L"oversized") { const uint32_t length = static_cast<uint32_t>(response_limit + 1); std::memcpy(response.data() + 8, &length, 4); }
        response.insert(response.end(), body.begin(), body.end());
        if (mode == L"truncated") response.resize(9);
        output(response, mode == L"fragment");
        if (mode == L"truncated" || header[4] == quit) return 0;
    }
}
void validation_diagnostic_test() {
    uint32_t header[]={magic,version,64,2,policy_commit,1,0};
    wnn_policy_report report{};report.version=WNN_POLICY_REPORT_VERSION;report.operation=policy_commit;
    const auto row=validation_fault_json(3,123,policy_commit,2,1,header,&report,sizeof(report));
    require(row.find("\"stage\":3")!=std::string::npos&&row.find("\"report\":[1,10,")!=std::string::npos,"numeric report validation diagnostic");
    const wchar_t secret[]=L"入力本文を含めない";
    header[0]=0;
    const auto invalid=validation_fault_json(1,123,policy_commit,2,1,header,secret,sizeof(secret));
    require(invalid.find("\"header\":[]")!=std::string::npos&&invalid.find("\"report\":[]")!=std::string::npos,"unrecognized data never logged as payload");
}
void reuse_tests() {
    auto key=[] {return std::string("private-reuse-A");};
    DWORD pid=0;uint32_t generation=0;
    auto finish=[](Client& client){client.stop();closed(client);};
    {
        Client first(self(),L"--fixture-reuse",false,false,{},key);
        auto reply=request(first,readonly_convert,0,reading(L"あい"));
        pid=first.process_id();generation=reply.generation;finish(first);
    }
    {
        Client second(self(),L"--fixture-reuse",false,false,{},key);
        auto reply=request(second,readonly_convert,0,reading(L"あい"));
        require(second.process_id()==pid&&reply.generation>generation,"same prepared process, new candidate generation");
        finish(second);
    }
    {
        Client changed(self(),L"--fixture-reuse",false,false,{},[]{return std::string("private-reuse-B");});
        request(changed,readonly_convert,0,reading(L"あい"));
        require(changed.process_id()!=pid,"changed configuration discards cached process");finish(changed);
    }
    for(unsigned i=0;i<2;++i) {
        Client denied(self(),L"--fixture-reuse-reject",false,false,{},key);
        request(denied,convert,0,reading(L"あい"));
        if(i)require(denied.process_id()!=pid,"failed reset never cached");
        pid=denied.process_id();finish(denied);
    }
    {
        Client first(self(),L"--fixture-reuse-fail-second",false,false,{},key);
        request(first,readonly_convert,0,reading(L"あい"));pid=first.process_id();finish(first);
    }
    {
        Client recovered(self(),L"--fixture-reuse-fail-second",false,false,{},key);
        request(recovered,readonly_convert,0,reading(L"あい"));
        require(recovered.process_id()!=pid,"failed first reused conversion reconnects once without learning replay");finish(recovered);
    }
    puts("SESSION_REUSE_OK handoff/config/reset-rejection/readonly-reconnect");
}
void notification_tests() {
    // callbackからtakeできることも検査し、mutex内通知によるdeadlockを防ぐ。
    for (const auto& mode : {L"normal", L"bad_id"}) {
        HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        require(event != nullptr, "notification event");
        std::optional<Reply> received;
        Client* target = nullptr;
        auto client = std::make_unique<Client>(self(), L"--fixture-" + std::wstring(mode), false, false, [&] {
            received = target->take();
            SetEvent(event);
        });
        target = client.get();
        require(client->submit(convert, 0, reading(L"あい")), "notified submit");
        require(WaitForSingleObject(event, 5000) == WAIT_OBJECT_0 && received.has_value(), "reply published before unlocked notification");
        require(received->ok() == (std::wstring(mode) == L"normal"), "success and failure both notify");
        client->stop(); closed(*client); CloseHandle(event);
    }
    Client throwing(self(), L"--fixture-normal", false, false, [] { throw std::runtime_error("ignored notice failure"); });
    request(throwing, convert, 0, reading(L"あい"));
    request(throwing, inspect, 1);
    throwing.stop(); closed(throwing);
    puts("CLIENT_NOTIFICATION_OK unlocked_publication_success_failure_throwing_fallback");
}
void event_io_tests() {
    wnn::broker::Handle parent,child;
    require(open_child_output_pipe(parent.value,child.value),"private overlapped stdout pair");
    DWORD parent_flags=0,child_flags=0;
    require(GetHandleInformation(parent.value,&parent_flags)&&!(parent_flags&HANDLE_FLAG_INHERIT)
        &&GetHandleInformation(child.value,&child_flags)&&(child_flags&HANDLE_FLAG_INHERIT),"only child writer is inherited");
    DWORD count=0;uint32_t sent=123,received=0;
    require(WriteFile(child.value,&sent,4,&count,nullptr)&&count==4,"private pipe write");
    require(wnn::broker::transfer(parent.value,false,&received,4,GetTickCount64()+1000)&&received==sent,"overlapped pipe read");
    Client timeout(self(),L"--fixture-stall");
    require(timeout.submit(inspect,0,{},80),"short deadline submit");
    auto result=timeout.wait_reply(3000);
    require(result&&result->status==HRESULT_FROM_WIN32(ERROR_TIMEOUT),"pending overlapped read respects deadline");closed(timeout);
    Client stopped(self(),L"--fixture-stall");
    require(stopped.submit(inspect,0,{},5000),"cancel wait submit");
    std::atomic<bool> returned{false};
    std::thread waiter([&]{stopped.wait_reply(5000);returned=true;});
    stopped.stop();waiter.join();require(returned,"condition wait wakes on stop");closed(stopped);
    puts("EVENT_IO_OK private_pair_inheritance_transfer_deadline_cancel");
}
void cleanup_test(const std::wstring& path, const std::wstring& mode, bool destructor) {
    auto client = std::make_unique<Client>(path, L"--fixture-" + mode);
    require(client->submit(inspect, 0, {}, 5000), "pending request");
    auto deadline = GetTickCount64() + 1000;
    while (!client->process_id() && GetTickCount64() < deadline) Sleep(1);
    require(client->process_id() != 0, "child started");
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, client->process_id());
    require(process != nullptr, "open own child for cleanup check");
    auto started = GetTickCount64();
    if (destructor) client.reset(); else client->stop();
    require(GetTickCount64() - started < 100, "UI cancellation does not wait");
    const auto ended = WaitForSingleObject(process, 2000); CloseHandle(process);
    require(ended == WAIT_OBJECT_0, "cancel kills owned child");
    if (client) closed(*client);
}
void report_tests() {
    Reply reply; reply.status = S_OK; reply.operation = policy_commit;
    wnn_policy_report data{};
    data.version = WNN_POLICY_REPORT_VERSION; data.operation = policy_commit;
    data.consumed = data.update_complete = 1; data.attempted = data.updated = 2;
    auto pack = [&] { reply.payload.resize(sizeof(data)); std::memcpy(reply.payload.data(), &data, sizeof(data)); };
    pack(); require(parse_learning_report(reply).has_value(), "valid policy report");
    data.updated = 3; pack(); require(!parse_learning_report(reply), "inconsistent update counts rejected"); data.updated = 2;
    data.version = 9; pack(); require(!parse_learning_report(reply), "unknown report schema rejected"); data.version = 1;
    data.save_used = 1; pack(); require(!parse_learning_report(reply), "commit cannot contain save result"); data.save_used = 0;
    pack(); reply.payload.pop_back(); require(!parse_learning_report(reply), "truncated report rejected");
    reply.operation = data.operation = policy_save; data.save_used = 1;
    data.save_attempted = 2; data.saved = 1; data.save_failed = 1; data.save_error = 91;
    pack(); require(parse_learning_report(reply).has_value(), "partial save report accepted");
    data.save_unknown = 2; pack(); require(!parse_learning_report(reply), "invalid uncertainty flag rejected");
    Client readonly(self(), L"--fixture-normal");
    require(!readonly.submit(policy_commit, 1, numbers({1,0})), "policy commands require opt in");
}
void local_tests() {
    report_tests();
    auto path = self();
    {
        Client client(path, L"--fixture-fragment");
        require(!client.submit(convert, 0, Bytes(request_limit + 4)), "oversized outgoing request rejected");
        require(client.submit(convert, 0, reading(L"あい")), "nonblocking submit");
        require(!client.submit(inspect, 0), "only one outstanding request");
        auto result = await(client);
        auto snapshot = parse_snapshot(result, 2);
        require(snapshot && snapshot->size() == 1 && (*snapshot)[0].candidates.size() == 2, "fragmented snapshot parsed");
        require((*snapshot)[0].candidates[0].text == L"甲" && (*snapshot)[0].candidates[1].dictionary == 1, "candidate identity retained");
        require(!parse_snapshot(result, 1), "wrong total reading rejected");
        auto first = request(client, inspect, 1), second = request(client, inspect, 1);
        uint32_t first_counter, second_counter, pid;
        std::memcpy(&first_counter, first.payload.data() + 4, 4);
        std::memcpy(&second_counter, second.payload.data() + 4, 4);
        std::memcpy(&pid, second.payload.data(), 4);
        require(first_counter == 1 && second_counter == 2 && pid == client.process_id(), "same child serves multiple requests");
        request(client, cancel, 1); request(client, quit, 1); closed(client);
    }
    {
        Client client(path, L"--fixture-reject");
        request(client, convert, 0, reading(L"あい"), 1);
        request(client, inspect, 0); request(client, quit, 0); closed(client);
    }
    for (auto mode : {L"bad_id", L"bad_operation", L"bad_generation", L"oversized", L"truncated", L"bad_snapshot", L"bad_utf16"}) {
        Client client(path, L"--fixture-" + std::wstring(mode));
        require(client.submit(convert, 0, reading(L"あい")), "corrupt fixture submit");
        require(FAILED(await(client).status), "corrupt response rejected"); closed(client);
        require(!client.submit(inspect, 0), "failed connection is not reused");
    }
    for (auto mode : {L"stall", L"unread"}) {
        Client client(path, L"--fixture-" + std::wstring(mode));
        Bytes data = std::wstring(mode) == L"unread" ? Bytes(request_limit) : Bytes{};
        require(client.submit(inspect, 0, std::move(data), 150), "timeout fixture submit");
        auto reply = await(client);
        require(reply.status == HRESULT_FROM_WIN32(ERROR_TIMEOUT), "deadline covers blocked reads and writes");
        require(!reply.outcome_unknown, "read-only failure has no learning uncertainty"); closed(client);
    }
    for (auto operation : {commit, save}) {
        Client client(path, L"--fixture-lostack");
        require(client.submit(operation, 1, {}, 150), "lost ack submit");
        auto reply = await(client);
        require(FAILED(reply.status) && reply.outcome_unknown, "lost learning ack is indeterminate");
        require(!client.submit(operation, 1), "no automatic reconnect or retry"); closed(client);
    }
    {
        Client client(path, L"--fixture-learn_failure");
        auto reply = request(client, commit, 1, {}, 2);
        require(reply.outcome_unknown, "server learning failure may include partial updates");
        client.stop(); closed(client);
    }
    cleanup_test(path, L"stall", false); cleanup_test(path, L"unread", true);
    std::puts("PERSISTENT_CLIENT_LOCAL_OK");
}
std::vector<uint32_t> inspect_state(Client& client, uint32_t generation) {
    auto reply = request(client, inspect, generation);
    require(reply.payload.size() == 64, "fixture inspection size");
    std::vector<uint32_t> result(16); std::memcpy(result.data(), reply.payload.data(), 64); return result;
}
void zero(const std::vector<uint32_t>& state) {
    for (size_t i = 0; i < 16; i += 4) require(state[i + 2] == 0 && state[i + 3] == 0, "fixture starts without learning");
}
std::wstring quote(const std::wstring& value) {
    std::wstring result = L"\""; unsigned slashes = 0;
    for (auto c : value) {
        if (c == L'\\') { ++slashes; continue; }
        result.append(slashes * (c == L'"' ? 2 : 1), L'\\'); slashes = 0;
        if (c == L'"') result.push_back(L'\\'); result.push_back(c);
    }
    result.append(slashes * 2, L'\\'); result.push_back(L'"'); return result;
}
void live_tests(const std::wstring& host, const std::wstring& root, bool verify) {
    auto path = self(); auto backend = path.substr(0, path.find_last_of(L"\\") + 1) + L"wnn_learning_probe.exe";
    auto args = L"--isolated " + quote(host) + L" " + quote(root) + L" pipe";
    if (!verify) {
        Client client(backend, args);
        zero(inspect_state(client, 0));
        auto conversion = request(client, convert, 0, reading(L"あいあい"));
        auto segments = parse_snapshot(conversion, 4); require(segments && segments->size() == 2, "native two-segment conversion");
        auto resized = request(client, resize, conversion.generation, numbers({0, 1}));
        auto smaller = parse_snapshot(resized, 4); require(smaller && (*smaller)[0].reading_length == 1, "native resize");
        request(client, commit, conversion.generation, numbers({2, 0, 0}), 1);
        request(client, cancel, resized.generation); zero(inspect_state(client, resized.generation));
        request(client, quit, resized.generation); closed(client);
    }
    Client client(backend, args);
    auto before = inspect_state(client, 0);
    if (!verify) zero(before);
    auto reply = request(client, convert, 0, reading(L"あい"));
    auto segments = parse_snapshot(reply, 2); require(segments && segments->size() == 1, "native candidates");
    uint32_t slot = UINT32_MAX, entry = UINT32_MAX;
    const auto& choices = (*segments)[0].candidates;
    for (uint32_t i = 0; i < choices.size(); ++i)
        if (choices[i].dictionary == before[8] && choices[i].text == L"甲") { slot = i; entry = choices[i].entry; }
    require(slot != UINT32_MAX, "native internal dictionary candidate");
    if (!verify) {
        // 入力待ちの時間を要求のタイムアウトに含めず、同じ候補と接続を保持する。
        auto pid = client.process_id(); Sleep(11000);
        zero(inspect_state(client, reply.generation));
        require(client.process_id() == pid, "idle conversion retains the same child");
        request(client, commit, reply.generation, numbers({1, slot}));
        request(client, commit, reply.generation, numbers({1, slot}), 1);
        request(client, save, reply.generation);
    }
    auto after = inspect_state(client, reply.generation);
    for (size_t i = 0; i < 16; i += 4) {
        bool chosen = after[i] == before[8] && after[i + 1] == entry;
        require(after[i + 2] == (chosen ? 1u : 0u) && after[i + 3] == (chosen ? 1u : 0u), "native exact candidate learning");
    }
    request(client, quit, reply.generation); closed(client);
    std::puts(verify ? "PERSISTENT_NATIVE_RESTART_VERIFY_OK" : "PERSISTENT_NATIVE_CONVERSION_LEARNING_OK");
}
void view_tests() {
    auto raw = std::make_shared<Snapshot>(); raw->generation = 4;
    Segment segment{}; segment.reading_length = 2; segment.selected = 1;
    segment.candidates = {{11, 7, L"甲"}, {12, 8, L"甲"}, {11, 9, L"乙"}};
    raw->segments.push_back(segment);
    auto view = make_view(raw);
    require(view && view->choices[0].size() == 2 && view->selected[0] == 0, "duplicate surfaces grouped");
    auto selected = view->selection({0});
    require(selected && (*selected)[0] == 1, "selected duplicate retains exact dictionary item");
    selected = view->selection({1}); require(selected && (*selected)[0] == 2, "other surface maps to its candidate");
    require(!view->selection({2}) && !view->selection({}), "invalid display selection rejected");
    require(resize_request(*view, {0}, 0, 1) == numbers({0, 1, 1, 1}), "resize seals candidate slots");
    Reply reply; reply.status = S_OK; reply.operation = readonly_convert; reply.generation = 1;
    reply.payload = numbers({1, 2, 2, 1});
    for (uint32_t dictionary : {11u, 12u}) {
        for (auto n : {dictionary, 7u, 1u}) number(reply.payload, n);
        reply.payload.push_back(0x32); reply.payload.push_back(0x75);
    }
    auto parsed = parse_snapshot(reply, 2);
    require(parsed && parsed->front().selected == 1, "readonly response has explicit initial selection");
    auto valid = reply.payload;
    for (size_t length = 0; length < valid.size(); ++length) {
        reply.payload.assign(valid.begin(), valid.begin() + length);
        require(!parse_snapshot(reply, 2), "truncated readonly snapshot rejected");
    }
    reply.payload = valid; uint32_t bad = 2; std::memcpy(reply.payload.data() + 12, &bad, 4);
    require(!parse_snapshot(reply, 2), "out-of-range initial selection rejected");
}
void readonly_tests(const std::wstring& host, const std::wstring& root, bool live, wnn::Action close, bool catalog = false) {
    auto path = self(); auto folder = path.substr(0, path.find_last_of(L"\\") + 1);
    auto backend = folder + (catalog ? L"wnn_backend_catalog_test.exe" : live ? L"wnn_backend.exe" : L"wnn_learning_probe.exe");
    auto args = catalog ? L"--isolated-readonly " + quote(host) + L" " + quote(root)
        : live ? L"--session-readonly" : L"--isolated " + quote(host) + L" " + quote(root) + L" readonly-pipe";
    const auto text = live ? L"にほんごにゅうりょく" : L"あいあい";
    Client client(backend, args, true);
    auto first = request(client, readonly_convert, 0, reading(text));
    auto view = make_view(first.snapshot); require(view && view->choices.size() >= 2, "readonly two segment conversion");
    auto pid = client.process_id();
    wnn::Model model; model.reading = text;
    require(model.load(view->choices, view->selected, view->reading_lengths), "load readonly view");
    auto old_length = model.reading_lengths[1]; require(old_length > 1, "second segment can shrink");
    require(view->choices[0].size() >= 2, "alternative prefix choice");
    auto apply = [&](wnn::Action action) { return wnn::apply_composition_action(model, action, [&] { client.stop(); }); };
    apply(wnn::Action::next); apply(wnn::Action::previous); apply(wnn::Action::next);
    require(model.popup && client.current_snapshot() == view->snapshot, "C-n/C-p keep current snapshot");
    require(apply(close).empty(), "closing popup does not commit");
    require(!model.popup && model.mode == wnn::Mode::converted && client.current_snapshot() == view->snapshot,
            "popup-only C-g/Enter retains connection and snapshot for resize");
    require(model.katakana(),"native katakana target exists");
    const auto literal=view->literal_slot(0,model.choices[0][model.selected[0]]);
    require(literal.has_value(),"native jserver katakana identity");
    view->slots[0][model.selected[0]]=*literal;
    apply(wnn::Action::segment_next);
    auto chosen = view->selection(model.selected); require(chosen.has_value(), "display selection maps to slots");
    const auto prefix = view->snapshot->segments[0].candidates[(*chosen)[0]];
    // 更新要求を偽造しても、読み取り専用のサーバー側で拒否する。
    Bytes commit_data = numbers({static_cast<uint32_t>(chosen->size())});
    for (auto slot : *chosen) number(commit_data, slot);
    request(client, commit, first.generation, commit_data, 1);
    request(client, policy_commit, first.generation, commit_data, 1);
    request(client, policy_save, first.generation, {}, 1);
    request(client, save, first.generation, {}, 1);
    request(client, inspect, first.generation, {}, 1);
    // 拒否要求はクライアントの表示用 provenance を無効化するため、次は保持済み世代を明示する。
    auto payload = resize_request(*view, model.selected, 1, static_cast<uint32_t>(old_length - 1));
    auto smaller = request(client, readonly_resize, first.generation, payload);
    auto shrunk = make_view(smaller.snapshot); require(shrunk.has_value(), "readonly resize snapshot");
    const auto& kept = shrunk->snapshot->segments[0].candidates[shrunk->snapshot->segments[0].selected];
    require(kept.dictionary == prefix.dictionary && kept.entry == prefix.entry && kept.text == prefix.text,
            "resize preserves dictionary and entry of prefix, not just surface");
    require(shrunk->reading_lengths[1] == old_length - 1 && client.process_id() == pid, "same child performs resize");
    request(client, readonly_resize, first.generation, payload, 1);
    auto grown = request(client, readonly_resize, smaller.generation,
                         resize_request(*shrunk, shrunk->selected, 1, static_cast<uint32_t>(old_length)));
    auto restored = make_view(grown.snapshot); require(restored && restored->reading_lengths[1] == old_length, "grow restores boundary");
    const auto& kept_again = restored->snapshot->segments[0].candidates[restored->snapshot->segments[0].selected];
    require(kept_again.dictionary == prefix.dictionary && kept_again.entry == prefix.entry && kept_again.text == prefix.text,
            "grow also preserves exact prefix candidate");
    request(client, cancel, grown.generation);
    request(client, readonly_resize, grown.generation,
            resize_request(*restored, restored->selected, 1, 1), 1);
    request(client, quit, grown.generation); closed(client);
    if (!live && !catalog) {
        Client observer(folder + L"wnn_learning_probe.exe", L"--isolated " + quote(host) + L" " + quote(root) + L" pipe");
        zero(inspect_state(observer, 0)); request(observer, quit, 0); closed(observer);
    }
    std::puts(live ? "LIVE_PERSISTENT_READONLY_CONVERSION_RESIZE_OK" : "ISOLATED_PERSISTENT_READONLY_NO_LEARNING_OK");
}
void catalog_reuse(const std::wstring& host,const std::wstring& root,bool learning) {
    const auto path=self();const auto backend=path.substr(0,path.find_last_of(L"\\")+1)+L"wnn_backend_catalog_test.exe";
    const auto args=(learning?L"--isolated-learning ":L"--isolated-readonly ")+quote(host)+L" "+quote(root);
    const auto key=[host,root,learning]{return std::string("private-catalog-")+std::to_string(learning)+std::string(root.begin(),root.end())+std::string(host.begin(),host.end());};
    DWORD pid=0;uint32_t generation=0;
    for(unsigned i=0;i<3;++i) {
        const auto began=std::chrono::steady_clock::now();
        Client client(backend,args,true,false,{},key);
        const auto reply=request(client,readonly_convert,0,reading(L"あい"));
        const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-began).count();
        std::printf("CATALOG_REUSE_TIMING index=%u learning=%u open_convert_ms=%.3f\n",i,learning?1:0,ms);
        require(reply.snapshot&&reply.snapshot->segments.size()==1,"reused real snapshot");
        if(i)require(client.process_id()==pid&&reply.generation>generation,"27 dictionaries retained across native clients");
        if(i==2)request(client,readonly_resize,generation,numbers({0,1,1,0}),1);
        pid=client.process_id();generation=reply.generation;
        if(i==1) {
            Client other(backend,args,true,false,{},key);
            auto concurrent=request(other,readonly_convert,0,reading(L"あいあい"));
            require(other.process_id()!=pid,"simultaneous conversions never share mutable buffer");
            request(other,quit,concurrent.generation);closed(other);
        }
        if(learning) {
            const auto& choices=reply.snapshot->segments[0].candidates;
            uint32_t literal=UINT32_MAX;
            for(uint32_t slot=0;slot<choices.size();++slot)if(choices[slot].dictionary==UINT32_MAX&&choices[slot].text==L"アイ"){literal=slot;break;}
            require(literal!=UINT32_MAX,"pseudo candidate for no-frequency-write learning cycle");
            const auto updated=request(client,policy_commit,reply.generation,numbers({1,literal}));
            require(updated.detail&&updated.detail->update_complete&&!updated.detail->attempted&&updated.detail->skipped==1,"pseudo candidate never updates dictionary frequency");
            const auto saved=request(client,policy_save,reply.generation);
            require(saved.detail&&saved.detail->save_used&&!saved.detail->save_failed&&!saved.detail->save_error,"completed save before returning lease");
        }else if(i!=1)request(client,cancel,reply.generation);
        client.stop();closed(client);
    }
    puts("CATALOG_NATIVE_REUSE_OK readonly_and_cancel_no_update concurrent_isolation stale_generation_rejected");
}
void catalog_learning(const std::wstring& host, const std::wstring& root, bool timed = false) {
    catalog_reuse(host,root,true);
    using Clock = std::chrono::steady_clock;
    auto elapsed = [](Clock::time_point start) { return std::chrono::duration<double, std::milli>(Clock::now() - start).count(); };
    auto path = self(); auto folder = path.substr(0, path.find_last_of(L"\\") + 1);
    for (unsigned row = 0; row < 27; ++row) {
        const auto opening = Clock::now();
        const auto backend=folder+L"wnn_backend_catalog_test.exe";
        const auto arguments=L"--isolated-learning "+quote(host)+L" "+quote(root);
        std::function<std::string()> reuse;
        if(row==1)reuse=[]{return std::string("private-catalog-saved");};
        Client client(backend,arguments,true,false,{},reuse);
        auto converted = request(client, readonly_convert, 0, reading(L"あい"));
        const auto open_convert_ms = elapsed(opening);
        require(converted.snapshot && converted.snapshot->segments.size() == 1, "catalog single segment");
        wchar_t target[16]; swprintf_s(target, L"甲%02u", row);
        const auto& candidates = converted.snapshot->segments[0].candidates;
        uint32_t slot = static_cast<uint32_t>(candidates.size());
        for (uint32_t i = 0; i < candidates.size(); ++i) if (candidates[i].text == target) { slot = i; break; }
        require(slot < candidates.size(), "catalog target dictionary candidate");
        auto payload = numbers({1, slot});
        const auto checking = Clock::now();
        if(row!=1)request(client, inspect, converted.generation, {}, 1);
        const auto local_reject_ms = elapsed(checking);
        if(row!=1) {
            request(client, commit, converted.generation, payload, 1);
            request(client, save, converted.generation, {}, 1);
            request(client, policy_commit, converted.generation + 1, payload, 1);
        }
        const auto updating = Clock::now();
        auto updated = request(client, policy_commit, converted.generation, payload);
        const auto update_ms = elapsed(updating);
        require(updated.detail && updated.detail->update_complete && !updated.detail->update_unknown, "catalog policy update report");
        if (row < 26 && row % 3 == 0) require(updated.detail->skipped > 0, "readonly frequency skipped");
        if(row!=1)request(client,reset_session,converted.generation,{},1); // 未保存の更新は再利用不可。
        const auto saving = Clock::now();
        auto saved = request(client, policy_save, converted.generation);
        const auto save_ms = elapsed(saving);
        require(saved.detail && saved.detail->save_used && !saved.detail->save_error && !saved.detail->save_unknown,
                "catalog save report");
        if (timed) {
            // Windows親側の送信から応答受信まで。TSF本文確定の時間は含めない。
            std::printf("CATALOG_TIMING {\"row\":%u,\"open_convert_ms\":%.3f,\"local_reject_ms\":%.3f,"
                "\"update_ms\":%.3f,\"save_ms\":%.3f,\"update_save_ms\":%.3f,"
                "\"update_operations\":%u,\"save_operations\":%u}\n", row, open_convert_ms, local_reject_ms,
                update_ms, save_ms, update_ms + save_ms, saved.detail->attempted, saved.detail->save_attempted);
            std::fflush(stdout);
        }
        if(row==1) {
            require(saved.detail->updated>0&&saved.detail->saved>0,"actual dictionary update and save completed");
            const auto pid=client.process_id();client.stop();closed(client);
            Client next(backend,arguments,true,false,{},reuse);
            const auto fresh=request(next,readonly_convert,0,reading(L"あい"));
            require(next.process_id()==pid&&fresh.generation>converted.generation,"prepared process reused after real frequency update/save");
            request(next,policy_commit,converted.generation,payload,1);
            request(next,cancel,fresh.generation);
            request(next,quit,fresh.generation);closed(next);
            puts("CATALOG_UPDATED_AND_SAVED_PROCESS_REUSED_NO_OLD_LEARNING_REPLAY_OK");continue;
        }
        request(client, policy_commit, converted.generation, payload, 1);
        request(client, policy_save, converted.generation, {}, 1);
        request(client, reset_session, converted.generation);
        request(client, policy_commit, converted.generation, payload, 1);
        const auto again=request(client,readonly_convert,0,reading(L"あい"));
        require(again.generation>converted.generation,"saved cycle has a new generation");
        request(client, policy_commit, converted.generation, payload, 1);
        request(client, cancel, again.generation);
        request(client, quit, again.generation); closed(client);
    }
    std::puts("CATALOG_27_POLICY_COMMIT_SAVE_PERMISSIONS_AND_REPLAY_GUARDS_OK");
}
// 通常backendを、私有サーバーと私有APPDATAだけへ接続する。
void runtime_reload_tests(const std::wstring& appdata, const std::wstring& host, const std::wstring& root, bool learning = false) {
    const std::wstring prefix = L"/exp/home/skk/tmp/codex/wnn-learn-";
    require(root.rfind(prefix, 0) == 0 && root.size() == prefix.size() + 8, "private server root");
    require(root.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789_", prefix.size()) == std::wstring::npos, "private root suffix");
    require(host.rfind(L"127.0.0.1:", 0) == 0, "loopback server");
    wchar_t* end = nullptr; auto offset = wcstol(host.c_str() + 10, &end, 10);
    require(end && !*end && offset >= 10000 && offset <= 65535 - 22273, "private server port");
    wchar_t profile[32768]; auto count = GetEnvironmentVariableW(L"USERPROFILE", profile, 32768);
    require(count && count < 32768, "profile path");
    const auto local_prefix = std::wstring(profile) + L"\\tmp\\codex\\wnn-runtime-";
    require(appdata.rfind(local_prefix, 0) == 0 && appdata.size() == local_prefix.size() + 8
        && appdata.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz0123456789_", local_prefix.size()) == std::wstring::npos, "private APPDATA");
    require(SetEnvironmentVariableW(L"APPDATA", appdata.c_str()), "set child configuration location");
    auto write = [&](const wchar_t* leaf, const std::string& bytes) {
        auto file = _wfopen((appdata + L"\\wnn-win-ime\\" + leaf).c_str(), L"wb");
        require(file != nullptr, "open private configuration");
        const auto written = fwrite(bytes.data(), 1, bytes.size(), file);
        const auto close = fclose(file);
        require(written == bytes.size() && !close, "write private configuration");
    };
    std::string server(host.begin(), host.end()), directory(root.begin(), root.end());
    write(L"wnn.conf", "version=1\nserver=" + server + "\ndictionary_root=" + directory
        + "/\nuser=fixture\ncatalog=wnn-dictionaries.tsv\nfuzokugo=full.fzk\n"
          "parameters=2 10 2 45 100 200 5 1 40 -100 200 -100 200 80 200 200 200\n");
    auto inventory = [&](unsigned dictionaries, int priority) {
        std::string result;
        for (unsigned i = 0; i < dictionaries; ++i) {
            char row[256]; snprintf(row, sizeof(row), "d%u\t%02u.dic\t%02u.h\t%d\t0\t1\r\n", i, i, i, priority);
            result += row;
        }
        write(L"wnn-dictionaries.tsv", result);
    };
    auto path = self(); auto backend = path.substr(0, path.find_last_of(L"\\") + 1) + L"wnn_backend.exe";
    auto contains = [](const Reply& reply, const wchar_t* text) {
        if (!reply.snapshot) return false;
        for (const auto& segment : reply.snapshot->segments)
            for (const auto& candidate : segment.candidates) if (candidate.text == text) return true;
        return false;
    };
    inventory(1, 5);
    DWORD pooled=0;
    for(unsigned i=0;i<2;++i) {
        Client cached(backend,L"--session-readonly",true,false,{},backend_reuse_key);
        auto reply=request(cached,readonly_convert,0,reading(L"あい"));
        if(i)require(cached.process_id()==pooled,"unchanged runtime file bytes reuse process");
        pooled=cached.process_id();cached.stop();closed(cached);
    }
    Client first(backend, L"--session-readonly", true);
    auto old = request(first, readonly_convert, 0, reading(L"あい"));
    require(contains(old, L"甲00") && !contains(old, L"甲01"), "one dictionary configuration");
    inventory(3, -15);
    {
        Client added(backend, L"--session-readonly", true,false,{},backend_reuse_key);
        auto reply = request(added, readonly_convert, 0, reading(L"あい"));
        require(added.process_id()!=pooled,"TSV bytes changed: old process discarded");
        require(contains(reply, L"甲00") && contains(reply, L"甲01") && contains(reply, L"甲02"), "three dictionaries after TSV-only replacement");
        request(added, policy_save, reply.generation, {}, 1);
        request(added, quit, reply.generation); closed(added);
    }
    auto original_view = make_view(old.snapshot);
    require(original_view.has_value(), "original runtime view");
    auto held = request(first, readonly_resize, old.generation,
        resize_request(*original_view, original_view->selected, 0, 2));
    require(contains(held, L"甲00") && !contains(held, L"甲01"), "existing session retains original inventory");
    request(first, quit, held.generation); closed(first);
    inventory(28, 5);
    {
        Client expanded(backend, L"--session-readonly", true);
        auto reply = request(expanded, readonly_convert, 0, reading(L"あい"));
        require(contains(reply, L"甲27"), "28 dictionaries without rebuilding");
        request(expanded, quit, reply.generation); closed(expanded);
    }
    inventory(1, 5);
    {
        Client removed(backend, L"--session-readonly", true);
        auto reply = request(removed, readonly_convert, 0, reading(L"あい"));
        require(contains(reply, L"甲00") && !contains(reply, L"甲01"), "dictionary removal without rebuilding");
        request(removed, quit, reply.generation); closed(removed);
    }
    if(learning) {
        require(wnn_learning_setting(),"test driver enabled only its own learning setting");
        DWORD pid=0;uint32_t previous=0;
        for(unsigned pass=0;pass<2;++pass) {
            Client client(backend,L"--session-learning",true,false,{},backend_reuse_key);
            const auto converted=request(client,readonly_convert,0,reading(L"あい"));
            const auto& choices=converted.snapshot->segments[0].candidates;
            if(pass)require(client.process_id()==pid&&converted.generation>previous,"normal backend learning environment reused");
            if(!pass) {
                uint32_t slot=UINT32_MAX;
                for(uint32_t i=0;i<choices.size();++i)if(choices[i].text==L"甲00"){slot=i;break;}
                require(slot!=UINT32_MAX,"normal backend private learning choice");
                const auto updated=request(client,policy_commit,converted.generation,numbers({1,slot}));
                require(updated.detail&&updated.detail->update_complete&&updated.detail->updated>0,"normal backend update report");
                const auto saved=request(client,policy_save,converted.generation);
                require(saved.detail&&saved.detail->saved>0&&!saved.detail->save_error,"normal backend save report");
            }else request(client,cancel,converted.generation);
            pid=client.process_id();previous=converted.generation;client.stop();closed(client);
        }
        puts("RUNTIME_NORMAL_LEARNING_SAVE_REUSE_OK");
    }
    puts("RUNTIME_RELOAD_ISOLATED_OK counts=1,3,28,1 held_session_unchanged readonly_save_rejected");
}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 5 && !wcscmp(argv[1], L"--runtime-learning-isolated")) { runtime_reload_tests(argv[2], argv[3], argv[4], true); return 0; }
        if (argc == 5 && !wcscmp(argv[1], L"--runtime-reload-isolated")) { runtime_reload_tests(argv[2], argv[3], argv[4]); return 0; }
        if (argc == 2 && !wcsncmp(argv[1], L"--fixture-", 10)) return fixture(argv[1] + 10);
        if (argc == 4 && (!wcscmp(argv[1], L"--isolated") || !wcscmp(argv[1], L"--verify-isolated"))) {
            live_tests(argv[2], argv[3], !wcscmp(argv[1], L"--verify-isolated")); return 0;
        }
        if (argc == 4 && !wcscmp(argv[1], L"--catalog-learning-timed-isolated")) { catalog_learning(argv[2], argv[3], true); return 0; }
        if (argc == 4 && !wcscmp(argv[1], L"--catalog-learning-isolated")) { catalog_learning(argv[2], argv[3]); return 0; }
        if (argc == 4 && !wcscmp(argv[1], L"--catalog-readonly-isolated")) { catalog_reuse(argv[2],argv[3],false); for (auto close : {wnn::Action::cancel, wnn::Action::accept}) readonly_tests(argv[2], argv[3], false, close, true); return 0; }
        if (argc == 4 && !wcscmp(argv[1], L"--readonly-isolated")) { for (auto close : {wnn::Action::cancel, wnn::Action::accept}) readonly_tests(argv[2], argv[3], false, close); return 0; }
        if (argc == 2 && !wcscmp(argv[1], L"--live-readonly")) { for (auto close : {wnn::Action::cancel, wnn::Action::accept}) readonly_tests(L"", L"", true, close); return 0; }
        if (argc != 1) return 64;
        validation_diagnostic_test(); reuse_tests(); view_tests(); event_io_tests(); notification_tests(); local_tests(); return 0;
    } catch (const std::exception& error) { std::printf("FAIL %s\n", error.what()); return 1; }
}
