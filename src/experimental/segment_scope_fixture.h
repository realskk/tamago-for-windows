// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
// Serviceの実際の登録/解除を記録する。キーストローク配送そのものは模擬しない。
namespace segment_test {
class Manager final : public ITfKeystrokeMgr {
public:
    unsigned added = 0, removed = 0, calls = 0, fail_at = 0;
    std::vector<GUID> active;
    STDMETHODIMP QueryInterface(REFIID id, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id != IID_IUnknown && id != __uuidof(ITfKeystrokeMgr)) return E_NOINTERFACE;
        *out = static_cast<ITfKeystrokeMgr*>(this); AddRef(); return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override { auto n = --refs_; if (!n) delete this; return n; }
    STDMETHODIMP PreserveKey(TfClientId, REFGUID guid, const TF_PRESERVEDKEY*, const WCHAR*, ULONG) override {
        if (++calls == fail_at) return E_FAIL;
        for (const auto& key : active) if (key == guid) return TF_E_ALREADY_EXISTS;
        active.push_back(guid); ++added; return S_OK;
    }
    STDMETHODIMP UnpreserveKey(REFGUID guid, const TF_PRESERVEDKEY*) override {
        auto it = std::find(active.begin(), active.end(), guid);
        if (it == active.end()) return E_FAIL;
        active.erase(it); ++removed; return S_OK;
    }
    STDMETHODIMP AdviseKeyEventSink(TfClientId, ITfKeyEventSink*, BOOL) override { return E_NOTIMPL; }
    STDMETHODIMP UnadviseKeyEventSink(TfClientId) override { return E_NOTIMPL; }
    STDMETHODIMP GetForeground(CLSID*) override { return E_NOTIMPL; }
    STDMETHODIMP TestKeyDown(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP TestKeyUp(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP KeyDown(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP KeyUp(WPARAM, LPARAM, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP GetPreservedKey(ITfContext*, const TF_PRESERVEDKEY*, GUID*) override { return E_NOTIMPL; }
    STDMETHODIMP IsPreservedKey(REFGUID, const TF_PRESERVEDKEY*, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP SetPreservedKeyDescription(REFGUID, const WCHAR*, ULONG) override { return E_NOTIMPL; }
    STDMETHODIMP GetPreservedKeyDescription(REFGUID, BSTR*) override { return E_NOTIMPL; }
    STDMETHODIMP SimulatePreservedKey(ITfContext*, REFGUID, BOOL*) override { return E_NOTIMPL; }
private:
    ULONG refs_ = 1;
};
inline void run() {
    for (unsigned failed : {0u, 2u}) {
        tf::State state; auto context = ComPtr<tf::Context>::make(state);
        auto manager = ComPtr<Manager>::make(); manager->fail_at = 0;
        auto service = ComPtr<Service>::make(nullptr); service->test_segment_manager(manager);
        service->onActivate();
        require(manager->active.empty() && !manager->calls, "activation does not reserve Alt");
        service->test_segment_state(nullptr, wnn::Mode::converted);
        require(manager->active.empty(), "converted model without composition does not reserve Alt");
        service->test_segment_state(context, wnn::Mode::reading);
        require(manager->active.size()==3 && std::find(manager->active.begin(),manager->active.end(),kWnnSegmentNext)==manager->active.end(), "reading reserves katakana without segment movement");
        const auto reading_calls=manager->calls;
        auto input=ComPtr<Ime::EditSession>::make(ComPtr<ITfContext>(context),[&](Ime::EditSession* edit,TfEditCookie) {
            service->test_dispatch(wnn::Action::character,edit,L'a');
            service->test_dispatch(wnn::Action::character,edit,L'i');
        });input->DoEditSession(42);
        require(manager->calls==reading_calls,"typing does not re-register Alt-k per character");
        service->test_segment_state(context, wnn::Mode::ascii);
        require(manager->active.empty(), "ASCII does not reserve Alt");
        manager->fail_at=failed?manager->calls+failed:0;
        service->test_segment_state(context, wnn::Mode::converted);
        const unsigned expected = failed ? 4u : 5u;
        require(manager->active.size() == expected, "converted composition reserves its segment keys");
        const auto count = manager->calls;
        service->test_segment_sync(); service->test_segment_sync();
        require(manager->calls == count, "render does not duplicate reservations");
        const auto removed_before_focus=manager->removed;
        service->onKillFocus();
        require(manager->active.empty() && manager->removed == removed_before_focus+expected, "focus loss releases every successful reservation");
        service->test_segment_sync();
        require(manager->active.empty(), "background composition cannot reserve Alt again");
        service->onSetFocus();
        require(manager->active.size() == 5, "focus return restores own active conversion only");
        service->test_segment_state(context, wnn::Mode::reading);
        require(manager->active.size()==3, "return to reading retains only katakana keys");
        service->test_segment_state(context, wnn::Mode::converted);
        service->test_segment_open(false);
        require(manager->active.empty(), "keyboard close releases Alt");
        service->test_segment_sync();
        require(manager->active.empty(), "closed keyboard cannot reserve Alt");
        service->test_segment_open(true);
        require(manager->active.size() == 5, "open keyboard restores active conversion");
        state.sink->OnCompositionTerminated(42, state.active);
        require(manager->active.empty(), "forced composition end releases Alt");
        service->onDeactivate();
        require(manager->added == manager->removed, "activation lifecycle leaves no reserved keys");
    }
    puts("SEGMENT_SCOPE_OK idle_reading_ascii_focus_keyboard_end_partial_failure");
}
}
