// SPDX-License-Identifier: LGPL-2.1-or-later
#include "tsf_commit_fixture.h"
using namespace wnn::test;
void run() {
    {
        State state; auto context = ComPtr<Context>::make(state); auto service = ComPtr<Service>::make();
        service->startComposition(context); require(service->isComposing(), "start mocked composition");
        require(commit(service, context) == S_OK, "confirmed write and end");
        require(state.text == L"日本" && state.writes == 1 && state.ends == 1 && state.cursor_at_end, "text and final cursor");
        require(!service->isComposing() && service->normal == 1 && !service->reported_active, "cleanup only after success");
        require(commit(service, context) != S_OK && service->normal == 1 && state.ends == 1, "duplicate completion rejected");
    }
    for (auto stage : {"range", "write", "clone", "collapse", "selection", "end"}) {
        State state; auto context = ComPtr<Context>::make(state); auto service = ComPtr<Service>::make();
        service->startComposition(context); state.fail = stage;
        require(commit(service, context) == E_FAIL, "COM failure returned");
        require(service->isComposing() && service->normal == 0, "failed commit preserves composition and sends no success");
        require(state.ends == (state.fail == "end" ? 1u : 0u), "no end after earlier failure");
        state.fail.clear(); require(commit(service, context) == S_OK, "composition still usable after failure");
    }
    {
        State state; auto context = ComPtr<Context>::make(state); auto service = ComPtr<Service>::make();
        service->startComposition(context); state.fail = "write"; state.failure = S_FALSE;
        require(FAILED(commit(service, context)) && state.ends == 0 && service->normal == 0, "S_FALSE is not commit success");
    }
    {
        State state, other; auto context = ComPtr<Context>::make(state); auto wrong = ComPtr<Context>::make(other); auto service = ComPtr<Service>::make();
        service->startComposition(context);
        require(commit(service, wrong) == E_INVALIDARG && state.writes == 0 && state.ends == 0, "wrong context cannot commit");
        require(commit(service, context, nullptr, 1) == E_INVALIDARG, "invalid text rejected");
        require(service->isComposing(), "invalid call keeps composition");
        require(commit(service, context, L"", 0) == S_OK && state.text.empty(), "empty text cancellation supported");
    }
    for (std::string stage : {"write", "clone", "collapse", "selection", "end"}) {
        State state; auto context = ComPtr<Context>::make(state); auto service = ComPtr<Service>::make();
        service->startComposition(context);
        auto external = [&state] { state.sink->OnCompositionTerminated(42, state.active); };
        if (stage == "write") state.on_write = external;
        else if (stage == "clone") state.on_clone = external;
        else if (stage == "collapse") state.on_collapse = external;
        else if (stage == "selection") state.on_selection = external;
        else state.on_end = external;
        require(commit(service, context) == E_ABORT, "external termination cannot confirm explicit commit");
        require(service->forced == 1 && service->normal == 0 && !service->isComposing(), "external termination has no success notification");
        require(state.ends == (stage == "end" ? 1u : 0u), "stale composition is not ended again");
    }
    std::puts("CHECKED_COMMIT_COM_FAILURES_AND_REENTRANCY_OK (mock COM, not desktop input)");
}
int main() {
    try { run(); return 0; }
    catch (const std::exception& error) { std::printf("FAIL %s\n", error.what()); return 1; }
}
