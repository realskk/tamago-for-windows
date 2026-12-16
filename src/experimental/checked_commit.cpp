// SPDX-License-Identifier: LGPL-2.1-or-later
#include "TextService.h"

namespace Ime {
// 呼出元が持つ書込用 edit cookie を使い、別の編集セッションを予約しない。
HRESULT TextService::commitCompositionChecked(EditSession* session, const wchar_t* text, int length) {
    if (!session || !session->context() || length < 0 || (!text && length)) return E_INVALIDARG;
    if (!composition_) return E_UNEXPECTED;
    ComPtr<TextService> keepAlive(this);
    ComPtr<ITfComposition> active = composition_;
    const auto current = [&] { return static_cast<ITfComposition*>(composition_) == static_cast<ITfComposition*>(active); };
    const auto failure = [](HRESULT hr) { return FAILED(hr) ? hr : E_FAIL; };
    const auto cookie = session->editCookie();
    auto context = session->context();
    ComPtr<ITfRange> range;
    HRESULT hr = active->GetRange(&range);
    if (hr != S_OK || !range) return failure(hr);
    if (!current()) return E_ABORT;
    ComPtr<ITfContext> owner;
    hr = range->GetContext(&owner);
    if (hr != S_OK || !owner) return failure(hr);
    auto contextId = context.query<IUnknown>(), ownerId = owner.query<IUnknown>();
    if (!contextId || !ownerId || static_cast<IUnknown*>(contextId) != static_cast<IUnknown*>(ownerId)) return E_INVALIDARG;
    if (!current()) return E_ABORT;
    hr = range->SetText(cookie, TF_ST_CORRECTION, text, length);
    if (hr != S_OK) return failure(hr);
    if (!current()) return E_ABORT;
    ComPtr<ITfRange> cursor;
    hr = range->Clone(&cursor);
    if (hr != S_OK || !cursor) return failure(hr);
    if (!current()) return E_ABORT;
    hr = cursor->Collapse(cookie, TF_ANCHOR_END);
    if (hr != S_OK) return failure(hr);
    if (!current()) return E_ABORT;
    TF_SELECTION selection{};
    selection.range = cursor; selection.style.ase = TF_AE_NONE; selection.style.fInterimChar = FALSE;
    hr = context->SetSelection(cookie, 1, &selection);
    if (hr != S_OK) return failure(hr);
    if (!current()) return E_ABORT;
    // 表示属性の消去失敗は、本文の確定成功とは別に扱う。
    ComPtr<ITfProperty> attribute;
    if (context->GetProperty(GUID_PROP_ATTRIBUTE, &attribute) == S_OK && attribute) attribute->Clear(cookie, range);
    if (!current()) return E_ABORT;
    hr = active->EndComposition(cookie);
    if (hr != S_OK) return failure(hr);
    if (!current()) return E_ABORT;
    composition_ = nullptr;
    onCompositionTerminated(false);
    return S_OK;
}
}
