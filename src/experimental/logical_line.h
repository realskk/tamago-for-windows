// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <msctf.h>
#include <algorithm>
#include <functional>
#include <string>
#include "ComPtr.h"
#include "line_command.h"
#include "line_clipboard.h"

namespace wnn::line {
using Ime::ComPtr;
constexpr LONG limit = 65536;
inline bool newline(wchar_t ch) { return ch==L'\r'||ch==L'\n'||ch==0x2028||ch==0x2029; }

// 本文はこの編集セッション内だけで使い、診断には渡さない。
inline HRESULT read(ITfRange* range,TfEditCookie cookie,LONG length,std::wstring& text) {
    text.clear();if(length<0||length>limit+2)return E_INVALIDARG;
    ComPtr<ITfRange> copy;auto hr=range->Clone(&copy);if(hr!=S_OK||!copy)return E_FAIL;
    while(text.size()<static_cast<size_t>(length)) {
        wchar_t buffer[256];ULONG got=0;
        const auto wanted=static_cast<ULONG>(std::min<size_t>(std::size(buffer),length-text.size()));
        hr=copy->GetText(cookie,TF_TF_MOVESTART,buffer,wanted,&got);
        if(hr!=S_OK||!got||got>wanted)return E_FAIL;
        text.append(buffer,got);
    }
    return S_OK;
}

// 256文字ずつ、直近の改行か実際の文書端まで探す。途中の領域境界を行末と誤認しない。
inline HRESULT distance(ITfContext* context,ITfRange* caret,TfEditCookie cookie,bool backward,LONG& result) {
    ComPtr<ITfRange> scan;auto hr=caret->Clone(&scan);if(hr!=S_OK||!scan)return E_FAIL;
    LONG total=0;
    while(total<limit) {
        ComPtr<ITfRange> chunk;hr=scan->Clone(&chunk);if(hr!=S_OK||!chunk)return E_FAIL;
        LONG moved=0;const auto wanted=std::min<LONG>(256,limit-total);
        hr=backward?chunk->ShiftStart(cookie,-wanted,&moved,nullptr):chunk->ShiftEnd(cookie,wanted,&moved,nullptr);
        if(hr!=S_OK||moved>(backward?0:wanted)||moved<(backward?-wanted:0))return E_FAIL;
        const LONG count=backward?-moved:moved;
        std::wstring text;hr=read(chunk,cookie,count,text);if(hr!=S_OK)return hr;
        if(backward) {
            for(size_t i=text.size();i>0;--i)if(newline(text[i-1])){
                result=-(total+static_cast<LONG>(text.size()-i));return S_OK;
            }
        }else{
            for(size_t i=0;i<text.size();++i)if(newline(text[i])){
                result=total+static_cast<LONG>(i);return S_OK;
            }
        }
        total+=count;
        hr=chunk->Collapse(cookie,backward?TF_ANCHOR_START:TF_ANCHOR_END);if(hr!=S_OK)return hr;
        scan=chunk;
        if(count<wanted) {
            ComPtr<ITfRange> edge;
            hr=backward?context->GetStart(cookie,&edge):context->GetEnd(cookie,&edge);
            if(hr!=S_OK||!edge)return E_FAIL;
            LONG compared=1;hr=scan->CompareStart(cookie,edge,TF_ANCHOR_START,&compared);
            if(hr!=S_OK||compared)return E_FAIL;
            result=backward?-total:total;return S_OK;
        }
    }
    return E_FAIL; // 長大行を途中で切ったり、折り返し位置へ代用したりしない。
}

// 呼出側が取得したRW cookieを使う。キーボード合成やCtrl-Xによる選択方向の推測はしない。
inline HRESULT apply(ITfContext* context,TfEditCookie cookie,Command command,
                     const std::function<bool(const std::wstring&)>& save) {
    if(!context)return E_INVALIDARG;
    TF_SELECTION selection{};ULONG fetched=0;
    auto hr=context->GetSelection(cookie,TF_DEFAULT_SELECTION,1,&selection,&fetched);
    auto original=ComPtr<ITfRange>::takeover(std::move(selection.range));
    if(hr!=S_OK||fetched!=1||!original||selection.style.fInterimChar)return E_FAIL;
    BOOL empty=FALSE;hr=original->IsEmpty(cookie,&empty);if(hr!=S_OK)return hr;
    if(!empty&&selection.style.ase!=TF_AE_START&&selection.style.ase!=TF_AE_END)return E_FAIL;
    const bool at_start=!empty&&selection.style.ase==TF_AE_START;
    ComPtr<ITfRange> caret;hr=original->Clone(&caret);if(hr!=S_OK||!caret)return E_FAIL;
    hr=caret->Collapse(cookie,at_start?TF_ANCHOR_START:TF_ANCHOR_END);if(hr!=S_OK)return hr;
    LONG offset=0;hr=distance(context,caret,cookie,command==Command::home,offset);if(hr!=S_OK)return hr;
    if(command==Command::kill&&offset==0) {
        ComPtr<ITfRange> peek;hr=caret->Clone(&peek);if(hr!=S_OK||!peek)return E_FAIL;
        LONG moved=0;hr=peek->ShiftEnd(cookie,2,&moved,nullptr);if(hr!=S_OK||moved<0||moved>2)return E_FAIL;
        if(!moved)return S_FALSE; // 文書末尾。クリップボードも選択も変えない。
        std::wstring text;hr=read(peek,cookie,moved,text);if(hr!=S_OK||text.empty()||!newline(text[0]))return E_FAIL;
        offset=text[0]==L'\r'&&text.size()>1&&text[1]==L'\n'?2:1;
    }
    ComPtr<ITfRange> target;hr=caret->Clone(&target);if(hr!=S_OK||!target)return E_FAIL;
    LONG moved=0;
    hr=offset<0?target->ShiftStart(cookie,offset,&moved,nullptr):target->ShiftEnd(cookie,offset,&moved,nullptr);
    if(hr!=S_OK||moved!=offset)return E_FAIL;
    if(command==Command::kill) {
        std::wstring text;hr=read(target,cookie,offset,text);if(hr!=S_OK)return hr;
        // 保存に失敗した場合は本文を削除しない。失敗時の自動再実行もしない。
        if(!save(text))return E_FAIL;
        hr=target->SetText(cookie,0,L"",0);if(hr!=S_OK)return hr;
        hr=target->Collapse(cookie,TF_ANCHOR_START);if(hr!=S_OK)return hr;
        TF_SELECTION after{target,{TF_AE_END,FALSE}};
        return context->SetSelection(cookie,1,&after);
    }
    hr=target->Collapse(cookie,offset<0?TF_ANCHOR_START:TF_ANCHOR_END);if(hr!=S_OK)return hr;
    if(empty) {
        TF_SELECTION after{target,{TF_AE_END,FALSE}};
        return context->SetSelection(cookie,1,&after);
    }
    // 選択範囲がある場合もマークを残し、現在の端だけを移動する。
    ComPtr<ITfRange> anchor;hr=original->Clone(&anchor);if(hr!=S_OK||!anchor)return E_FAIL;
    hr=anchor->Collapse(cookie,at_start?TF_ANCHOR_END:TF_ANCHOR_START);if(hr!=S_OK)return hr;
    LONG compared=0;hr=target->CompareStart(cookie,anchor,TF_ANCHOR_START,&compared);if(hr!=S_OK)return hr;
    hr=compared<0?anchor->ShiftStartToRange(cookie,target,TF_ANCHOR_START):anchor->ShiftEndToRange(cookie,target,TF_ANCHOR_START);
    if(hr!=S_OK)return hr;
    TF_SELECTION after{anchor,{compared<0?TF_AE_START:TF_AE_END,FALSE}};
    return context->SetSelection(cookie,1,&after);
}
}
