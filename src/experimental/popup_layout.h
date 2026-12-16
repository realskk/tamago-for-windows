// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "EditSession.h"
#include "ComObject.h"
#include "ComPtr.h"
#include <functional>
#include <memory>
#include <cstdint>
namespace wnn {
// 文字列を書き換えず、アプリのレイアウト完了後に候補の位置だけを取得する。
class PopupLayout {
    using Context = Ime::ComPtr<ITfContext>;
    using Trace = std::function<void(const char*, HRESULT)>;
    class Sink final : public Ime::ComObject<Ime::ComInterface<ITfTextLayoutSink>> {
    public:
        std::function<void(ITfContext*)> changed;
        STDMETHODIMP OnLayoutChange(ITfContext* context, TfLayoutCode code, ITfContextView*) override {
            try {
                auto callback = changed;
                if (code == TF_LC_CHANGE && callback) callback(context);
                return S_OK;
            } catch (...) { return E_FAIL; }
        }
    };
    struct State : std::enable_shared_from_this<State> {
        Context context;
        Ime::ComPtr<ITfSource> source;
        Ime::ComPtr<Sink> sink;
        DWORD cookie = TF_INVALID_COOKIE;
        TfClientId client = TF_CLIENTID_NULL;
        uint64_t epoch = 0;
        bool queued = false;
        std::function<bool()> valid;
        std::function<void(HWND, RECT)> draw;
        Trace trace;
        void log(const char* event, HRESULT hr) { if (trace) trace(event, hr); }
        void stop() {
            ++epoch; queued = false;
            if (sink) sink->changed = {};
            if (source && cookie != TF_INVALID_COOKIE) source->UnadviseSink(cookie);
            cookie = TF_INVALID_COOKIE; source = nullptr; sink = nullptr; context = nullptr;
            valid = {}; draw = {}; trace = {};
        }
        void request() {
            if (!context || queued || !valid || !valid()) return;
            const auto token = epoch;
            auto target = context;
            std::weak_ptr<State> weak = shared_from_this();
            queued = true;
            auto edit = Ime::ComPtr<Ime::EditSession>::make(target,
                [weak, target, token](Ime::EditSession* session, TfEditCookie ec) {
                    auto self = weak.lock();
                    if (!self || self->epoch != token || self->context != target) return;
                    self->queued = false;
                    if (!self->valid || !self->valid()) return;
                    Ime::ComPtr<ITfContextView> view;
                    HRESULT hr = target->GetActiveView(&view);
                    if (hr != S_OK || !view) { self->log("popup-view-unavailable", hr); return; }
                    TF_SELECTION selection{}; ULONG count = 0;
                    hr = target->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &count);
                    auto range = Ime::ComPtr<ITfRange>::takeover(std::move(selection.range));
                    if (hr != S_OK || count != 1 || !range) { self->log("popup-selection-unavailable", hr); return; }
                    RECT rect{}; BOOL clipped = FALSE;
                    hr = view->GetTextExt(ec, range, &rect, &clipped);
                    if (hr != S_OK) { self->log("popup-layout-unavailable", hr); return; }
                    // 非表示/最小化で返る空の矩形を画面左上の座標として使わない。
                    if (rect.bottom <= rect.top || rect.right < rect.left) { self->log("popup-layout-empty", S_FALSE); return; }
                    HWND owner = nullptr;
                    view->GetWnd(&owner);
                    if (!owner) owner = GetFocus();
                    if (self->epoch != token || !self->valid || !self->valid()) return;
                    auto draw = self->draw;
                    if (draw) draw(owner, rect);
                    self->log("popup-positioned", S_OK);
                });
            HRESULT outcome = E_FAIL;
            // 書込セッションへ入り直すとGecko等のレイアウトを再び無効にしてしまう。
            const auto hr = target->RequestEditSession(client, edit, TF_ES_ASYNC | TF_ES_READ, &outcome);
            if ((FAILED(hr) || FAILED(outcome)) && epoch == token) {
                queued = false; log("popup-read-request-failed", FAILED(hr) ? hr : outcome);
            }
        }
    };
    std::shared_ptr<State> state_ = std::make_shared<State>();
public:
    PopupLayout() = default;
    PopupLayout(const PopupLayout&) = delete;
    PopupLayout& operator=(const PopupLayout&) = delete;
    ~PopupLayout() { stop(); }
    void stop() { state_->stop(); }
    void update(Context context, TfClientId client, std::function<bool()> valid,
                std::function<void(HWND, RECT)> draw, Trace trace) {
        auto& state = *state_;
        if (state.context != context) {
            state.stop(); state.context = context; state.client = client;
            state.trace = trace;
            if (context && SUCCEEDED(context->QueryInterface(IID_ITfSource, reinterpret_cast<void**>(&state.source)))) {
                state.sink = Ime::ComPtr<Sink>::make();
                std::weak_ptr<State> weak = state_;
                state.sink->changed = [weak](ITfContext* changed) {
                    auto self = weak.lock();
                    if (self && self->context == changed) {
                        try { self->request(); }
                        catch (...) { self->queued = false; throw; }
                    }
                };
                const auto hr = state.source->AdviseSink(IID_ITfTextLayoutSink,
                    static_cast<ITfTextLayoutSink*>(static_cast<Sink*>(state.sink)), &state.cookie);
                if (FAILED(hr)) { state.cookie = TF_INVALID_COOKIE; state.log("popup-layout-advise-failed", hr); }
            }
        }
        state.valid = std::move(valid); state.draw = std::move(draw); state.trace = std::move(trace);
        state.request();
    }
};
}
