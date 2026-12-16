// SPDX-License-Identifier: LGPL-2.1-or-later
#include "popup_layout.h"
#include "tsf_commit_fixture.h"
#include <deque>
namespace tf = wnn::test;
using Ime::ComPtr;
using tf::require;
class View final : public Ime::ComObject<Ime::ComInterface<ITfContextView>> {
public:
    HRESULT layout = TS_E_NOLAYOUT;
    RECT rect{100, 100, 100, 120};
    unsigned reads = 0;
    STDMETHODIMP GetRangeFromPoint(TfEditCookie, const POINT*, DWORD, ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP GetTextExt(TfEditCookie ec, ITfRange*, RECT* out, BOOL* clipped) override {
        require(ec == 42, "read session cookie"); ++reads;
        *out = rect; *clipped = FALSE; return layout;
    }
    STDMETHODIMP GetScreenExt(RECT*) override { return E_NOTIMPL; }
    STDMETHODIMP GetWnd(HWND* out) override { *out = reinterpret_cast<HWND>(1); return S_OK; }
};
class Context final : public tf::Context, public ITfSource {
public:
    explicit Context(tf::State& state) : tf::Context(state), state_(state) {}
    ComPtr<View> view = ComPtr<View>::make();
    ComPtr<ITfTextLayoutSink> sink;
    std::deque<ComPtr<ITfEditSession>> pending;
    HRESULT request_error = S_OK;
    unsigned removed = 0;
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        if (id != IID_ITfSource) return tf::Context::QueryInterface(id, out);
        *out = static_cast<ITfSource*>(this); AddRef(); return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return tf::Context::AddRef(); }
    STDMETHODIMP_(ULONG) Release() override { return tf::Context::Release(); }
    STDMETHODIMP RequestEditSession(TfClientId, ITfEditSession* edit, DWORD flags, HRESULT* result) override {
        require(flags == (TF_ES_ASYNC | TF_ES_READ), "placement must request async read, never write");
        if (FAILED(request_error)) { *result = request_error; return request_error; }
        pending.emplace_back(edit); *result = TF_S_ASYNC; return S_OK;
    }
    STDMETHODIMP GetSelection(TfEditCookie, ULONG, ULONG, TF_SELECTION* selection, ULONG* count) override {
        selection->range = new tf::Range(state_, static_cast<ITfContext*>(this)); *count = 1; return S_OK;
    }
    STDMETHODIMP GetActiveView(ITfContextView** out) override { *out = view; (*out)->AddRef(); return S_OK; }
    STDMETHODIMP AdviseSink(REFIID id, IUnknown* object, DWORD* cookie) override {
        require(id == IID_ITfTextLayoutSink && !sink, "one layout sink per context");
        auto hr = object->QueryInterface(IID_ITfTextLayoutSink, reinterpret_cast<void**>(&sink));
        *cookie = 1; return hr;
    }
    STDMETHODIMP UnadviseSink(DWORD cookie) override { require(cookie == 1, "matching subscription"); ++removed; sink = nullptr; return S_OK; }
    void changed() { auto listener = sink; if (listener) listener->OnLayoutChange(this, TF_LC_CHANGE, view); }
    void run() {
        require(!pending.empty(), "queued read session exists");
        auto edit = pending.front(); pending.pop_front(); edit->DoEditSession(42);
    }
private:
    tf::State& state_;
};
int main() {
    try {
        tf::State fixture;
        auto context = ComPtr<Context>::make(fixture);
        ComPtr<ITfContext> base(static_cast<ITfContext*>(context));
        wnn::PopupLayout layout;
        bool visible = true; unsigned drawn = 0, unavailable = 0;
        auto update = [&] {
            layout.update(base, 1, [&] { return visible; },
                [&](HWND owner, RECT rect) { require(owner == reinterpret_cast<HWND>(1) && rect.bottom == 120, "position from current view"); ++drawn; },
                [&](const char* event, HRESULT hr) { if (std::string(event) == "popup-layout-unavailable" && hr == TS_E_NOLAYOUT) ++unavailable; });
        };
        update(); require(drawn == 0 && context->pending.size() == 1, "no draw inside text-write session");
        context->run(); require(drawn == 0 && unavailable == 1, "layout-not-ready keeps popup pending");
        context->view->layout = S_OK; context->changed(); context->run();
        require(drawn == 1 && fixture.writes == 0, "layout notification shows popup without another key or text write");
        context->changed(); context->changed();
        require(context->pending.size() == 1, "layout notifications coalesced"); context->run();
        require(drawn == 2, "position refreshed on layout change");
        context->changed(); visible = false; context->run();
        require(drawn == 2, "closed popup is not resurrected by pending callback");
        visible = true; update(); auto listener = context->sink;
        layout.stop(); context->run(); listener->OnLayoutChange(base, TF_LC_CHANGE, context->view);
        require(drawn == 2 && !context->sink && context->pending.empty(), "stop detaches source and ignores stale queued or sink callbacks");
        update(); layout.stop(); update();
        require(context->pending.size() == 2, "new popup may queue after old popup was stopped");
        context->run(); require(drawn == 2, "old read cannot target newly opened popup");
        context->run(); require(drawn == 3, "new read shows new popup");
        context->view->rect = {}; context->changed(); context->run();
        require(drawn == 3, "empty/minimized rectangle is not shown at origin");
        context->view->rect = {100, 100, 100, 120};
        layout.stop(); context->request_error = TF_E_LOCKED; update();
        require(context->pending.empty(), "rejected request does not stay queued");
        context->request_error = S_OK; context->changed(); context->run();
        require(drawn == 4, "layout notification can retry rejected read");
        context->changed(); layout.stop();
        context->run(); require(drawn == 4, "focus/deactivate cancellation keeps popup hidden");
        require(fixture.writes == 0, "all placement operations remain read-only");
        std::puts("POPUP_LAYOUT_OK deferred-read notification-retry coalescing stale-cancellation empty-rect no-text-writes");
        return 0;
    } catch (const std::exception& error) { std::printf("FAIL %s\n", error.what()); return 1; }
}
