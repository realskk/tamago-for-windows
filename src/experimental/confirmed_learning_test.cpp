// SPDX-License-Identifier: LGPL-2.1-or-later
#include "confirmed_learning.h"
#include "tsf_commit_fixture.h"
#include <fstream>
namespace ws = wnn::session;
namespace wl = wnn::learning;
namespace tf = wnn::test;
using tf::require;
using Ime::ComPtr;
std::wstring self() { wchar_t path[32768]; require(GetModuleFileNameW(nullptr, path, 32768) != 0, "module path"); return path; }
std::wstring quote(const std::wstring& value) {
    std::wstring result = L"\""; unsigned slashes = 0;
    for (auto c : value) {
        if (c == L'\\') { ++slashes; continue; }
        result.append(slashes * (c == L'"' ? 2 : 1), L'\\'); slashes = 0;
        if (c == L'"') result.push_back(L'\\'); result.push_back(c);
    }
    result.append(slashes * 2, L'\\'); result.push_back(L'"'); return result;
}
ws::Reply await(ws::Client& client) {
    const auto deadline = GetTickCount64() + 6000;
    while (GetTickCount64() < deadline) { if (auto result = client.take()) return std::move(*result); Sleep(2); }
    throw std::runtime_error("client deadline");
}
ws::Reply request(ws::Client& client, uint32_t op, uint32_t gen, ws::Bytes payload = {}) {
    require(client.submit(op, gen, std::move(payload)), "submit request");
    auto result = await(client); require(result.ok(), "backend operation succeeded"); return result;
}
wl::Result await(const std::shared_ptr<wl::Completion>& completion) {
    const auto deadline = GetTickCount64() + 6000;
    while (GetTickCount64() < deadline) { if (auto result = completion->take()) return *result; Sleep(2); }
    throw std::runtime_error("learning completion deadline");
}
class Service final : public tf::Service {
public:
    wl::CompositionOwner composition;
    void start(ITfContext* context) { startComposition(context); if (isComposing()) composition.begin(*this, context); }
    std::unique_ptr<ws::Client> conversion;
    std::shared_ptr<const ws::Snapshot> displayed;
    void onCompositionTerminated(bool external) override {
        composition.invalidate();
        tf::Service::onCompositionTerminated(external);
        conversion.reset(); displayed.reset(); // 現用 Service と同じ入力状態の後始末を再現する。
    }
};
HRESULT commit(wl::Ticket& ticket, Service& service, ITfContext* context) {
    HRESULT result = E_PENDING;
    auto session = ComPtr<Ime::EditSession>::make(ComPtr<ITfContext>(context),
        [&ticket, &service, &result](Ime::EditSession* edit, TfEditCookie) { result = ticket.commit(service, edit); });
    session->DoEditSession(42); return result;
}
bool exact(void* data, DWORD size) {
    DWORD done = 0, count;
    while (done < size) {
        if (!ReadFile(GetStdHandle(STD_INPUT_HANDLE), static_cast<unsigned char*>(data) + done, size - done, &count, nullptr) || !count) return false;
        done += count;
    }
    return true;
}
void event(const std::wstring& path, uint32_t operation) {
    HANDLE file = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, 0, nullptr);
    require(file != INVALID_HANDLE_VALUE, "fixture event file"); DWORD written;
    const bool ok = WriteFile(file, &operation, 4, &written, nullptr) && written == 4;
    CloseHandle(file); require(ok, "fixture event write");
}
int fixture(const std::wstring& mode, const std::wstring& path) {
    uint32_t header[7], generation = 0;
    for (;;) {
        if (!exact(header, sizeof(header)) || header[2] > ws::request_limit) return 0;
        ws::Bytes input(header[2]); if (!exact(input.data(), header[2])) return 1;
        ws::Bytes body; uint32_t code = 0;
        if (header[4] == ws::convert || header[4] == ws::resize || header[4] == ws::readonly_convert || header[4] == ws::readonly_resize) {
            ++generation; body = ws::numbers({1, 2, 2});
            if (header[4] == ws::readonly_convert || header[4] == ws::readonly_resize) ws::number(body, 0);
            for (uint32_t dictionary : {0u, 1u}) {
                const std::wstring text=mode==L"unicode" ? (dictionary ? L"<TUE1><U+20BB7>野</TUE1>" : L"<TUE1>榊<U+E0100>原</TUE1>") : L"甲";
                for(auto value:{dictionary,0u,static_cast<uint32_t>(text.size())})ws::number(body,value);
                const auto* bytes=reinterpret_cast<const BYTE*>(text.data());body.insert(body.end(),bytes,bytes+text.size()*2);
            }
        }
        if(mode==L"unicode" && header[4]==ws::commit) {
            if(input!=ws::numbers({1,1}))return 1; // Exact original candidate slot, not a display lookup.
        }
        if (header[4] == ws::commit || header[4] == ws::save) event(path, header[4]);
        if (header[4] == ws::commit && mode == L"lostack") { Sleep(10000); return 0; }
        if ((header[4] == ws::commit && mode == L"updatefail") || (header[4] == ws::save && mode == L"savefail")) code = 2;
        auto output = ws::numbers({ws::magic, ws::version, static_cast<uint32_t>(body.size()), header[3], header[4], generation, code});
        output.insert(output.end(), body.begin(), body.end()); DWORD written;
        if (!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), output.data(), static_cast<DWORD>(output.size()), &written, nullptr)
            || written != output.size()) return 0;
        if (header[4] == ws::quit) return 0;
    }
}
std::vector<uint32_t> events(const std::wstring& path) {
    std::ifstream input(path, std::ios::binary); std::vector<uint32_t> result; uint32_t value;
    while (input.read(reinterpret_cast<char*>(&value), 4)) result.push_back(value);
    return result;
}
void load_conversion(Service& service, const std::wstring& executable, const std::wstring& args) {
    service.conversion = std::make_unique<ws::Client>(executable, args);
    auto reply = request(*service.conversion, ws::convert, 0, ws::reading(L"あい"));
    require(reply.snapshot != nullptr, "immutable snapshot attached to response"); service.displayed = reply.snapshot;
}
std::unique_ptr<wl::Ticket> ticket(Service& service, uint32_t slot = 1, DWORD timeout = 2000) {
    return wl::Ticket::prepare(service.conversion, service.displayed, {slot}, L"甲", wl::Reason::accept, service.composition.current(), timeout);
}
void local_tests() {
    wchar_t profile[32768]; auto size = GetEnvironmentVariableW(L"USERPROFILE", profile, 32768);
    require(size && size < 32768, "test profile");
    auto folder = std::wstring(profile) + L"\\tmp\\codex\\wnn-confirmed-learning-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    require(CreateDirectoryW(folder.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS, "test folder");
    unsigned index = 0;
    for (const std::string scenario : {"success", "write", "end", "external", "drop", "lostack", "updatefail", "savefail"}) {
        const auto path = folder + L"\\" + std::to_wstring(index++) + L".bin";
        auto mode = scenario == "lostack" ? L"lostack" : scenario == "updatefail" ? L"updatefail" : scenario == "savefail" ? L"savefail" : L"normal";
        tf::State state; auto context = ComPtr<tf::Context>::make(state); auto service = ComPtr<Service>::make();
        service->start(context); load_conversion(*service, self(), L"--fixture " + std::wstring(mode) + L" " + quote(path));
        auto receipt = ticket(*service, 1, 150); require(receipt != nullptr && !service->conversion, "connection moved before TSF cleanup");
        auto completion = receipt->completion();
        if (scenario == "drop") {
            receipt.reset(); auto result = await(completion);
            require(!result.tsf_confirmed && !result.attempted && events(path).empty(), "discarded selection does not learn"); continue;
        }
        if (scenario == "write" || scenario == "end") state.fail = scenario;
        if (scenario == "external") state.on_write = [&state] { state.sink->OnCompositionTerminated(42, state.active); };
        auto hr = commit(*receipt, *service, context);
        if (scenario == "write" || scenario == "end" || scenario == "external") {
            require(hr != S_OK, "failed TSF operation returned"); auto result = await(completion);
            require(!result.tsf_confirmed && !result.attempted && events(path).empty(), "TSF failure suppresses learning and save");
            if (scenario != "external") {
                service->conversion = receipt->reclaim(); require(service->conversion != nullptr, "failed commit returns active connection");
                require(service->conversion->current_snapshot() == service->displayed, "same candidates remain available");
            }
        } else {
            require(hr == S_OK && state.text == L"甲" && service->normal == 1 && !service->displayed, "TSF text survives UI cleanup");
            require(commit(*receipt, *service, context) == E_UNEXPECTED, "same ticket is single use");
            receipt.reset(); // Service や ticket の寿命から独立して通知が完了する。
            auto result = await(completion);
            require(result.tsf_confirmed && result.attempted, "learning follows successful TSF commit");
            if (scenario == "success") require(result.saved && result.updated && result.status == S_OK && events(path) == std::vector<uint32_t>{3, 7}, "update and save once");
            if (scenario == "lostack" || scenario == "updatefail") require(!result.saved && result.outcome_unknown && events(path) == std::vector<uint32_t>{3}, "unknown update is not retried or saved");
            if (scenario == "savefail") require(result.updated && !result.saved && result.outcome_unknown && events(path) == std::vector<uint32_t>{3, 7}, "save failure does not repeat update");
            require(state.text == L"甲", "learning failure preserves confirmed text");
        }
    }
    {
        tf::State state; auto context = ComPtr<tf::Context>::make(state);
        auto service = ComPtr<Service>::make(); service->start(context); auto path = folder + L"\\provenance.bin";
        load_conversion(*service, self(), L"--fixture normal " + quote(path)); auto original = service->displayed;
        require(!wl::Ticket::prepare(service->conversion, original, {1}, L"別の表記", wl::Reason::accept, service->composition.current()), "displayed text mismatch rejected");
        require(!wl::Ticket::prepare(service->conversion, original, {99}, L"甲", wl::Reason::accept, service->composition.current()), "invalid candidate rejected");
        auto other = std::make_unique<ws::Client>(self(), L"--fixture normal " + quote(path));
        auto foreign = request(*other, ws::convert, 0, ws::reading(L"あい"));
        require(!wl::Ticket::prepare(service->conversion, foreign.snapshot, {1}, L"甲", wl::Reason::accept, service->composition.current()), "foreign connection snapshot rejected");
        require(service->conversion->submit(ws::resize, original->generation, ws::numbers({0, 1})), "resize starts");
        require(!wl::Ticket::prepare(service->conversion, original, {1}, L"甲", wl::Reason::accept, service->composition.current()), "pending resize prevents old selection learning");
        auto resized = await(*service->conversion); require(resized.ok(), "resize response");
        require(!wl::Ticket::prepare(service->conversion, original, {1}, L"甲", wl::Reason::accept, service->composition.current()), "stale snapshot rejected");
        require(events(path).empty(), "invalid selections send no learning request");
    }
    {
        tf::State state; auto context = ComPtr<tf::Context>::make(state); auto service = ComPtr<Service>::make();
        service->start(context); auto path = folder + L"\\old-composition.bin";
        load_conversion(*service, self(), L"--fixture normal " + quote(path));
        auto receipt = ticket(*service); require(receipt != nullptr, "prepare old composition");
        auto completion = receipt->completion();
        service->OnCompositionTerminated(42, state.active); service->start(context);
        require(commit(*receipt, *service, context) == E_ABORT, "old input cannot commit new composition");
        require(state.writes == 0 && state.ends == 0 && !await(completion).attempted && events(path).empty(), "old input is rejected before TSF write");
    }
    std::puts("CONFIRMED_LEARNING_LOCAL_OK (mock COM and fixture child)");
}
std::vector<uint32_t> inspect(ws::Client& client) {
    auto reply = request(client, ws::inspect, 0); require(reply.payload.size() == 64, "fixture inspection");
    std::vector<uint32_t> result(16); std::memcpy(result.data(), reply.payload.data(), 64); return result;
}
void zero(const std::vector<uint32_t>& state) {
    for (size_t i = 0; i < 16; i += 4) require(state[i + 2] == 0 && state[i + 3] == 0, "no learning before TSF success");
}
uint32_t choice(const Service& service, uint32_t dictionary) {
    require(service.displayed && service.displayed->segments.size() == 1, "single segment");
    const auto& candidates = service.displayed->segments[0].candidates;
    for (uint32_t i = 0; i < candidates.size(); ++i) if (candidates[i].dictionary == dictionary && candidates[i].text == L"甲") return i;
    throw std::runtime_error("internal dictionary candidate missing");
}
void live_tests(const std::wstring& host, const std::wstring& folder, bool verify) {
    auto path = self(); auto backend = path.substr(0, path.find_last_of(L"\\") + 1) + L"wnn_learning_probe.exe";
    auto args = L"--isolated " + quote(host) + L" " + quote(folder) + L" pipe";
    ws::Client observer(backend, args);
    if (!verify) {
        zero(inspect(observer));
        for (const std::string scenario : {"write", "end", "external", "external_end", "drop"}) {
            tf::State state; auto context = ComPtr<tf::Context>::make(state); auto service = ComPtr<Service>::make();
            service->start(context); load_conversion(*service, backend, args);
            auto before = inspect(*service->conversion); auto selected = choice(*service, before[8]);
            auto receipt = ticket(*service, selected); require(receipt != nullptr, "live sealed selection");
            if (scenario == "drop") receipt.reset();
            else {
                if (scenario == "write" || scenario == "end") state.fail = scenario;
                auto external = [&state] { state.sink->OnCompositionTerminated(42, state.active); };
                if (scenario == "external") state.on_write = external;
                if (scenario == "external_end") state.on_end = external;
                auto completion = receipt->completion();
                require(commit(*receipt, *service, context) != S_OK, "failed live TSF commit");
                require(!await(completion).attempted, "failed live TSF does not submit learning");
                receipt.reset();
            }
            zero(inspect(observer)); // 最終参照を保持し、未保存更新があれば観測する。
        }
    }
    tf::State state; auto context = ComPtr<tf::Context>::make(state); auto service = ComPtr<Service>::make();
    service->start(context); load_conversion(*service, backend, args);
    auto before = inspect(*service->conversion); auto selected = choice(*service, before[8]);
    auto entry = service->displayed->segments[0].candidates[selected].entry;
    if (!verify) {
        std::vector<uint32_t> slots{selected};
        auto receipt = wl::Ticket::prepare(service->conversion, service->displayed, slots, L"甲", wl::Reason::accept, service->composition.current());
        require(receipt != nullptr, "prepare successful live selection");
        slots[0] = selected == 0 ? 1 : 0; auto completion = receipt->completion();
        require(commit(*receipt, *service, context) == S_OK, "live checked TSF commit");
        require(!service->conversion && !service->displayed && service->normal == 1, "UI cleanup cannot destroy notification connection");
        require(commit(*receipt, *service, context) == E_UNEXPECTED, "duplicate live ticket rejected");
        receipt.reset(); service = nullptr;
        auto result = await(completion);
        require(result.saved && result.updated && !result.outcome_unknown, "confirmed selection learned and saved after UI service destruction");
        require(state.text == L"甲", "same surface was committed by TSF");
    }
    auto after = inspect(observer);
    // observer の辞書番号は別接続の番号。辞書の役割と単語番号で照合する。
    for (size_t i = 0; i < 16; i += 4) {
        bool chosen = i >= 8 && after[i + 1] == entry;
        require(after[i + 2] == (chosen ? 1u : 0u) && after[i + 3] == (chosen ? 1u : 0u), "only confirmed internal entry changed");
    }
    std::puts(verify ? "CONFIRMED_LEARNING_RESTART_VERIFY_OK" : "CONFIRMED_LEARNING_ISOLATED_OK (mock TSF + real Windows client/libwnn/jserver)");
}
int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 4 && !wcscmp(argv[1], L"--fixture")) return fixture(argv[2], argv[3]);
        if (argc == 4 && (!wcscmp(argv[1], L"--isolated") || !wcscmp(argv[1], L"--verify-isolated"))) {
            live_tests(argv[2], argv[3], !wcscmp(argv[1], L"--verify-isolated")); return 0;
        }
        if (argc != 1) return 64;
        local_tests(); return 0;
    } catch (const std::exception& error) { std::printf("FAIL %s\n", error.what()); return 1; }
}
