// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <msctf.h>
#include "ComPtr.h"
#include "registration_model.h"
namespace wnn::registration {
// Called inside a TSF read edit session. Never edits the live range or clipboard.
inline HRESULT selected_surface(ITfContext* context,TfEditCookie cookie,std::wstring& output) {
    output.clear();if(!context)return E_INVALIDARG;
    TF_SELECTION selection{};ULONG count=0;
    auto hr=context->GetSelection(cookie,TF_DEFAULT_SELECTION,1,&selection,&count);
    auto original=Ime::ComPtr<ITfRange>::takeover(std::move(selection.range));
    if(hr!=S_OK)return FAILED(hr)?hr:E_FAIL;
    if(count!=1||!original||selection.style.fInterimChar)return S_FALSE;
    Ime::ComPtr<ITfRange> copy;
    hr=original->Clone(&copy);if(hr!=S_OK||!copy)return FAILED(hr)?hr:E_FAIL;
    std::wstring value;
    while(value.size()<=WNN_REG_TEXT_LIMIT*2) {
        wchar_t text[WNN_REG_TEXT_LIMIT*2+1];ULONG fetched=0;
        const auto capacity=static_cast<ULONG>(std::size(text)-value.size());
        hr=copy->GetText(cookie,TF_TF_MOVESTART,text,capacity,&fetched);
        if(hr!=S_OK)return FAILED(hr)?hr:E_FAIL;
        if(fetched>capacity)return E_UNEXPECTED;
        if(!fetched) {
            if(!valid_text(value,true))return S_FALSE;
            output=std::move(value);return S_OK;
        }
        value.append(text,fetched);
    }
    return S_FALSE; // Refuse oversized selections rather than registering a prefix.
}
}
