// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "browser_line_core.h"
#include <cstdint>
namespace wnn::selection {
using browser_line::Snapshot;
// Plans are immutable until the real provider confirms both selection endpoints.
// State belongs to one verified input field; focus epochs must never be reused.
struct Plan {Snapshot before,after;uint64_t scope=0;size_t anchor=0;bool marked=false;};
class State {
    uint64_t scope_=0;
    Snapshot expected_;
    size_t anchor_=0;
    bool marked_=false;
    static bool valid(const Snapshot& s){
        return s.active_known&&s.first<=s.last&&s.last<=s.text.size()
            &&(s.active==s.first||s.active==s.last)
            &&native_line::boundary(s.text,s.first)&&native_line::boundary(s.text,s.last)
            &&s.text.size()<=native_line::document_limit;
    }
    bool continuing(uint64_t scope,const Snapshot& s)const{
        return marked_&&scope&&scope==scope_&&browser_line::same(s,expected_);
    }
    static Snapshot span(const Snapshot& before,size_t anchor,size_t active){
        return {before.text,std::min(anchor,active),std::max(anchor,active),active,true};
    }
public:
    void reset(){scope_=0;expected_={};anchor_=0;marked_=false;}
    bool marked()const{return marked_;}
    // Only a caller owning the complete native Shift-key sequence may use
    // this. API-observed mouse selections must never acquire a guessed end.
    bool recover_owned(uint64_t scope,Snapshot& actual)const{
        if(!marked_||scope!=scope_||!browser_line::same_span(actual,expected_))return false;
        actual.active=expected_.active;actual.active_known=true;return true;
    }
    bool begin(uint64_t scope,const Snapshot& before,Plan& out){
        if(!scope||!valid(before)){reset();return false;}
        out={before,span(before,before.active,before.active),scope,before.active,true};return true;
    }
    bool move(uint64_t scope,const Snapshot& before,size_t target,Plan& out){
        if(!scope||!valid(before)||!native_line::boundary(before.text,target)){reset();return false;}
        const bool keep=continuing(scope,before);
        if(!keep)reset();
        // Existing mouse selections retain their opposite end only if the
        // provider actually reports which end is active.
        const bool extend=keep||before.first!=before.last;
        const auto anchor=keep?anchor_:(extend?(before.active==before.first?before.last:before.first):target);
        out={before,span(before,anchor,target),scope,anchor,extend};return true;
    }
    bool cancel(uint64_t scope,const Snapshot& before,Plan& out){
        if(!scope||!valid(before)){reset();return false;}
        out={before,span(before,before.active,before.active),scope,before.active,false};return true;
    }
    bool all(uint64_t scope,const Snapshot& before,Plan& out){
        if(!scope||!valid(before)){reset();return false;}
        out={before,span(before,0,before.text.size()),scope,0,true};return true;
    }
    bool commit(const Plan& plan,uint64_t current_scope,const Snapshot& actual){
        if(!current_scope||plan.scope!=current_scope||!browser_line::same(plan.after,actual)){reset();return false;}
        scope_=current_scope;expected_=actual;anchor_=plan.anchor;marked_=plan.marked;return true;
    }
};

enum class Operation { begin, move, cancel, all };
inline HRESULT apply(browser_line::Editor& editor,State& state,uint64_t scope,Operation operation,
    size_t target,const std::function<bool()>& valid){
    auto refuse=[&](HRESULT hr){state.reset();return hr;};
    if(!valid())return refuse(E_ACCESSDENIED);
    Snapshot before;auto hr=editor.read(before);
    if(hr!=S_OK)return refuse(hr);
    Plan plan;bool planned=false;
    switch(operation){
    case Operation::begin:planned=state.begin(scope,before,plan);break;
    case Operation::move:planned=state.move(scope,before,target,plan);break;
    case Operation::cancel:planned=state.cancel(scope,before,plan);break;
    case Operation::all:planned=state.all(scope,before,plan);break;
    }
    if(!planned)return refuse(E_NOTIMPL);
    Snapshot current;hr=editor.read(current);
    if(hr!=S_OK||!browser_line::same(before,current)||!valid())return refuse(E_ACCESSDENIED);
    if(!browser_line::same(before,plan.after)){
        hr=editor.select(plan.anchor,plan.after.active,true);
        if(hr!=S_OK)return refuse(hr);
    }
    hr=editor.read(current);
    if(hr!=S_OK||!valid()||!state.commit(plan,scope,current))return refuse(E_FAIL);
    return S_OK;
}
}
