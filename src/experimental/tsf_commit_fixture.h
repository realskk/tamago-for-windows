#pragma once
// SPDX-License-Identifier: LGPL-2.1-or-later
#include "TextService.h"
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <string>
namespace wnn::test {
using Ime::ComPtr;
inline void require(bool condition, const char* label) { if (!condition) throw std::runtime_error(label); }
struct State {
    std::string fail;
    HRESULT failure = E_FAIL;
    unsigned writes = 0, ends = 0;
    bool cursor_at_end = false;
    std::wstring text;
    std::function<void()> on_write, on_clone, on_collapse, on_selection, on_end;
    ITfCompositionSink* sink = nullptr;
    ITfComposition* active = nullptr;
    HRESULT step(const char* name) const { return fail == name ? failure : S_OK; }
};
class Range : public Ime::ComObject<Ime::ComInterface<ITfRange>> {
public:
    Range(State& state, ITfContext* context) : state_(state), context_(context) {}
    STDMETHODIMP GetText(TfEditCookie, DWORD, WCHAR*, ULONG, ULONG*) override { return E_NOTIMPL; }
    STDMETHODIMP SetText(TfEditCookie cookie, DWORD, const WCHAR* text, LONG length) override {
        require(cookie == 42, "existing write cookie used"); ++state_.writes;
        auto hr = state_.step("write"); if (hr != S_OK) return hr;
        state_.text.assign(text ? text : L"", length);
        if (state_.on_write) state_.on_write(); return S_OK;
    }
    STDMETHODIMP GetFormattedText(TfEditCookie, IDataObject**) override { return E_NOTIMPL; }
    STDMETHODIMP GetEmbedded(TfEditCookie, REFGUID, REFIID, IUnknown**) override { return E_NOTIMPL; }
    STDMETHODIMP InsertEmbedded(TfEditCookie, DWORD, IDataObject*) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftStart(TfEditCookie, LONG, LONG*, const TF_HALTCOND*) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEnd(TfEditCookie, LONG, LONG*, const TF_HALTCOND*) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftStartToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEndToRange(TfEditCookie, ITfRange*, TfAnchor) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftStartRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEndRegion(TfEditCookie, TfShiftDir, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP IsEmpty(TfEditCookie, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP Collapse(TfEditCookie, TfAnchor anchor) override {
        if (state_.step("collapse") != S_OK) return state_.step("collapse");
        end_ = anchor == TF_ANCHOR_END; if (state_.on_collapse) state_.on_collapse(); return S_OK;
    }
    STDMETHODIMP IsEqualStart(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP IsEqualEnd(TfEditCookie, ITfRange*, TfAnchor, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP CompareStart(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
    STDMETHODIMP CompareEnd(TfEditCookie, ITfRange*, TfAnchor, LONG*) override { return E_NOTIMPL; }
    STDMETHODIMP AdjustForInsert(TfEditCookie, ULONG, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP GetGravity(TfGravity*, TfGravity*) override { return E_NOTIMPL; }
    STDMETHODIMP SetGravity(TfEditCookie, TfGravity, TfGravity) override { return E_NOTIMPL; }
    STDMETHODIMP Clone(ITfRange** result) override {
        *result = nullptr; auto hr = state_.step("clone");
        if (hr == S_OK) { *result = new Range(state_, context_); if (state_.on_clone) state_.on_clone(); } return hr;
    }
    STDMETHODIMP GetContext(ITfContext** result) override { *result = context_; context_->AddRef(); return S_OK; }
    bool end() const { return end_; }
private:
    State& state_; ITfContext* context_; bool end_ = false;
};
class Composition final : public Ime::ComObject<Ime::ComInterface<ITfComposition>> {
public:
    Composition(State& state, ITfRange* range) : state_(state), range_(range) { state_.active = this; }
    ~Composition() override { if (state_.active == this) state_.active = nullptr; }
    STDMETHODIMP GetRange(ITfRange** result) override {
        *result = nullptr; auto hr = state_.step("range");
        if (hr == S_OK) { *result = range_; (*result)->AddRef(); } return hr;
    }
    STDMETHODIMP ShiftStart(TfEditCookie, ITfRange*) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEnd(TfEditCookie, ITfRange*) override { return E_NOTIMPL; }
    STDMETHODIMP EndComposition(TfEditCookie cookie) override {
        require(cookie == 42, "end uses same write cookie"); ++state_.ends;
        auto hr = state_.step("end"); if (hr != S_OK) return hr;
        if (state_.on_end) state_.on_end(); return S_OK;
    }
private:
    State& state_; ComPtr<ITfRange> range_;
};
class Context : public Ime::ComObject<Ime::ComInterface<ITfContext>,
    Ime::ComInterface<ITfContextComposition>, Ime::ComInterface<ITfInsertAtSelection>> {
public:
    explicit Context(State& state) : state_(state) {}
    STDMETHODIMP RequestEditSession(TfClientId, ITfEditSession* session, DWORD, HRESULT* result) override {
        *result = session->DoEditSession(42); return S_OK;
    }
    STDMETHODIMP InWriteSession(TfClientId, BOOL*) override { return E_NOTIMPL; }
    STDMETHODIMP GetSelection(TfEditCookie, ULONG, ULONG, TF_SELECTION*, ULONG*) override { return E_NOTIMPL; }
    STDMETHODIMP SetSelection(TfEditCookie, ULONG count, const TF_SELECTION* selection) override {
        auto hr = state_.step("selection"); if (hr != S_OK) return hr;
        require(count == 1, "single cursor"); state_.cursor_at_end = static_cast<Range*>(selection->range)->end();
        if (state_.on_selection) state_.on_selection(); return S_OK;
    }
    STDMETHODIMP GetStart(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP GetEnd(TfEditCookie, ITfRange**) override { return E_NOTIMPL; }
    STDMETHODIMP GetActiveView(ITfContextView**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumViews(IEnumTfContextViews**) override { return E_NOTIMPL; }
    STDMETHODIMP GetStatus(TF_STATUS*) override { return E_NOTIMPL; }
    STDMETHODIMP GetProperty(REFGUID, ITfProperty** result) override { *result = nullptr; return E_NOTIMPL; }
    STDMETHODIMP GetAppProperty(REFGUID, ITfReadOnlyProperty**) override { return E_NOTIMPL; }
    STDMETHODIMP TrackProperties(const GUID**, ULONG, const GUID**, ULONG, ITfReadOnlyProperty**) override { return E_NOTIMPL; }
    STDMETHODIMP EnumProperties(IEnumTfProperties**) override { return E_NOTIMPL; }
    STDMETHODIMP GetDocumentMgr(ITfDocumentMgr**) override { return E_NOTIMPL; }
    STDMETHODIMP CreateRangeBackup(TfEditCookie, ITfRange*, ITfRangeBackup**) override { return E_NOTIMPL; }
    STDMETHODIMP StartComposition(TfEditCookie, ITfRange* range, ITfCompositionSink* sink, ITfComposition** result) override {
        state_.sink = sink; *result = new Composition(state_, range); return S_OK;
    }
    STDMETHODIMP EnumCompositions(IEnumITfCompositionView**) override { return E_NOTIMPL; }
    STDMETHODIMP FindComposition(TfEditCookie, ITfRange*, IEnumITfCompositionView**) override { return E_NOTIMPL; }
    STDMETHODIMP TakeOwnership(TfEditCookie, ITfCompositionView*, ITfCompositionSink*, ITfComposition**) override { return E_NOTIMPL; }
    STDMETHODIMP InsertTextAtSelection(TfEditCookie, DWORD, const WCHAR*, LONG, ITfRange** result) override {
        *result = new Range(state_, static_cast<ITfContext*>(this)); return S_OK;
    }
    STDMETHODIMP InsertEmbeddedAtSelection(TfEditCookie, DWORD, IDataObject*, ITfRange**) override { return E_NOTIMPL; }
private:
    State& state_;
};
class Service : public Ime::TextService {
public:
    Service() : TextService(nullptr) {}
    unsigned normal = 0, forced = 0; bool reported_active = false;
    void onCompositionTerminated(bool external) override {
        if (external) ++forced; else { ++normal; reported_active = isComposing(); }
    }
};
inline HRESULT commit(Service* service, ITfContext* context, const wchar_t* text = L"日本", int length = 2) {
    HRESULT result = E_PENDING;
    auto session = ComPtr<Ime::EditSession>::make(ComPtr<ITfContext>(context),
        [service, text, length, &result](Ime::EditSession* edit, TfEditCookie) {
            result = service->commitCompositionChecked(edit, text, length);
        });
    session->DoEditSession(42); return result;
}

}
