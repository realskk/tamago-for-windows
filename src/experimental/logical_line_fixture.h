#pragma once
// SPDX-License-Identifier: LGPL-2.1-or-later
#include "tsf_commit_fixture.h"
#include "logical_line.h"
using wnn::test::State;
using wnn::test::Range;
using wnn::test::Context;
using wnn::test::require;
using Ime::ComPtr;
struct Document {
    std::wstring text, copied;LONG start=0,end=0;TfActiveSelEnd active=TF_AE_END;
    unsigned writes=0,selections=0,copies=0;bool clipboard_ok=true,interim=false;
    ULONG chunk=256;LONG region=-1;DWORD static_flags=0;
};
class LineRange:public Range {
public:
    LineRange(State& state,ITfContext* context,Document& doc,LONG first,LONG last)
        :Range(state,context),first(first),last(last),state(state),context(context),doc(doc){}
    STDMETHODIMP Clone(ITfRange** result) override {
        *result=nullptr;auto hr=state.step("clone");if(hr==S_OK)*result=new LineRange(state,context,doc,first,last);return hr;
    }
    STDMETHODIMP Collapse(TfEditCookie,TfAnchor anchor) override {
        auto hr=state.step("collapse");if(hr==S_OK){if(anchor==TF_ANCHOR_START)last=first;else first=last;}return hr;
    }
    STDMETHODIMP IsEmpty(TfEditCookie,BOOL* empty) override {*empty=first==last;return S_OK;}
    STDMETHODIMP ShiftStart(TfEditCookie,LONG amount,LONG* moved,const TF_HALTCOND*) override {
        auto hr=state.step("shift");if(hr!=S_OK)return hr;
        LONG next=std::max<LONG>(0,std::min<LONG>(first+amount,static_cast<LONG>(doc.text.size())));
        if(doc.region>=0&&next<doc.region&&first>=doc.region)next=doc.region;
        *moved=next-first;first=next;if(first>last)last=first;return S_OK;
    }
    STDMETHODIMP ShiftEnd(TfEditCookie,LONG amount,LONG* moved,const TF_HALTCOND*) override {
        auto hr=state.step("shift");if(hr!=S_OK)return hr;
        LONG next=std::max<LONG>(0,std::min<LONG>(last+amount,static_cast<LONG>(doc.text.size())));
        if(doc.region>=0&&next>doc.region&&last<=doc.region)next=doc.region;
        *moved=next-last;last=next;if(last<first)first=last;return S_OK;
    }
    STDMETHODIMP GetText(TfEditCookie cookie,DWORD flags,WCHAR* buffer,ULONG capacity,ULONG* got) override {
        require(cookie==42&&flags==TF_TF_MOVESTART,"read session and clone cursor");
        auto hr=state.step("read");if(hr!=S_OK)return hr;
        *got=std::min<ULONG>(std::min<ULONG>(capacity,doc.chunk),last-first);
        std::copy_n(doc.text.data()+first,*got,buffer);first+=*got;return S_OK;
    }
    STDMETHODIMP CompareStart(TfEditCookie,ITfRange* other,TfAnchor anchor,LONG* result) override {
        auto range=static_cast<LineRange*>(other);*result=first-(anchor==TF_ANCHOR_START?range->first:range->last);return S_OK;
    }
    STDMETHODIMP ShiftStartToRange(TfEditCookie,ITfRange* other,TfAnchor anchor) override {
        auto range=static_cast<LineRange*>(other);first=anchor==TF_ANCHOR_START?range->first:range->last;if(first>last)last=first;return S_OK;
    }
    STDMETHODIMP ShiftEndToRange(TfEditCookie,ITfRange* other,TfAnchor anchor) override {
        auto range=static_cast<LineRange*>(other);last=anchor==TF_ANCHOR_START?range->first:range->last;if(last<first)first=last;return S_OK;
    }
    STDMETHODIMP SetText(TfEditCookie cookie,DWORD,const WCHAR*,LONG count) override {
        require(cookie==42&&count==0,"only planned deletion allowed");
        auto hr=state.step("write");if(hr!=S_OK)return hr;
        ++doc.writes;doc.text.erase(first,last-first);last=first;return S_OK;
    }
    LONG first,last;
private:State& state;ITfContext* context;Document& doc;
};
class LineContext:public Context {
public:
    LineContext(State& state,Document& doc):Context(state),state(state),doc(doc){}
    STDMETHODIMP GetStatus(TF_STATUS* status) override {*status={0,doc.static_flags};return state.step("status");}
    STDMETHODIMP GetSelection(TfEditCookie,ULONG,ULONG,TF_SELECTION* result,ULONG* got) override {
        auto hr=state.step("get-selection");if(hr!=S_OK)return hr;
        *got=1;result->range=new LineRange(state,this,doc,doc.start,doc.end);result->style={doc.active,doc.interim};return S_OK;
    }
    STDMETHODIMP SetSelection(TfEditCookie,ULONG,const TF_SELECTION* selection) override {
        auto hr=state.step("selection");if(hr!=S_OK)return hr;
        auto range=static_cast<LineRange*>(selection->range);
        doc.start=range->first;doc.end=range->last;doc.active=selection->style.ase;++doc.selections;return S_OK;
    }
    STDMETHODIMP GetStart(TfEditCookie,ITfRange** result) override {*result=new LineRange(state,this,doc,0,0);return S_OK;}
    STDMETHODIMP GetEnd(TfEditCookie,ITfRange** result) override {
        auto end=static_cast<LONG>(doc.text.size());*result=new LineRange(state,this,doc,end,end);return S_OK;
    }
private:State& state;Document& doc;
};
HRESULT apply(State& state,Document& doc,wnn::line::Command command) {
    auto context=ComPtr<LineContext>::make(state,doc);
    return wnn::line::apply(context,42,command,[&](const std::wstring& text){
        ++doc.copies;if(!doc.clipboard_ok)return false;doc.copied=text;return true;
    });
}
