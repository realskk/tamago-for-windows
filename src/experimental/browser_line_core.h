// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#include <functional>
#include "native_line_plan.h"
namespace wnn::browser_line {
// A provider may append a virtual paragraph delimiter to TextPattern.GetText.
// Trust only an exact correspondence with the edit control's ValuePattern value.
inline bool canonical_text(const std::wstring& presented,const std::wstring& value,std::wstring& out){
    if(value.size()>native_line::document_limit)return false;
    if(presented!=value){
        if(presented.size()<=value.size()||presented.compare(0,value.size(),value))return false;
        const auto tail=presented.substr(value.size());
        if(tail!=L"\r"&&tail!=L"\n"&&tail!=L"\r\n")return false;
    }
    out=value;return true;
}
// UIA Character is not a UTF-16 code unit. Search for an exact text span
// using fresh clones of the actual caret; never reconstruct paragraph endpoints
// with FindText. A provider failure or a boundary inside a grapheme is refused.
inline int exact_character_units(const std::wstring& wanted,
    const std::function<bool(int,int&,std::wstring&)>& probe,bool backward=false){
    if(wanted.empty()||wanted.size()>native_line::document_limit)return 0;
    int low=1,high=static_cast<int>(wanted.size());bool initial=true;
    while(low<=high){
        const int count=initial?high:low+(high-low)/2;initial=false;
        int moved=0;std::wstring found;
        if(!probe(count,moved,found)||moved<0||moved>count)return 0;
        if(moved<count){high=std::min(count-1,moved);continue;}
        if(found==wanted)return count;
        if(found.size()<wanted.size()&&wanted.compare(backward?wanted.size()-found.size():0,found.size(),found)==0)low=count+1;
        else if(found.size()>wanted.size()&&found.compare(backward?found.size()-wanted.size():0,wanted.size(),wanted)==0)high=count-1;
        else return 0;
    }
    return 0;
}
struct Snapshot {std::wstring text;size_t first=0,last=0,active=0;bool active_known=true;};
inline bool same_span(const Snapshot& a,const Snapshot& b){return a.text==b.text&&a.first==b.first&&a.last==b.last;}
inline bool same(const Snapshot& a,const Snapshot& b){return same_span(a,b)&&a.active_known&&b.active_known&&a.active==b.active;}
inline bool selection_matches(const Snapshot& actual,const Snapshot& expected,bool direction_required){
    return direction_required?same(actual,expected):same_span(actual,expected);
}
struct Editor {
    virtual ~Editor()=default;
    virtual HRESULT read(Snapshot&,bool need_active=true)=0;
    virtual HRESULT select(size_t anchor,size_t active,bool direction_required)=0;
    virtual HRESULT erase(const Snapshot& selected,const Snapshot& expected)=0;
};
// Calculator is an independent executable; this adapter shares no Emacs tables.
inline HRESULT apply_word(Editor& editor,line::Command command,const std::function<bool()>& valid,
    const std::function<HRESULT(const std::wstring&,size_t,int,size_t&)>& calculate){
    if(!line::word(command))return E_INVALIDARG;
    if(!valid())return E_ACCESSDENIED;
    Snapshot before;auto hr=editor.read(before);if(hr!=S_OK)return hr;
    if(!before.active_known||before.text.size()>native_line::document_limit
        ||before.first>before.last||before.last>before.text.size()
        ||(before.active!=before.first&&before.active!=before.last)
        ||!native_line::boundary(before.text,before.first)||!native_line::boundary(before.text,before.last)
        ||!native_line::boundary(before.text,before.active)
        ||before.text.find(L'\0')!=before.text.npos
        ||before.text.find_first_of(L"\x0007\xfffc\xfdd0\xfdee\xfddf")!=before.text.npos)return E_NOTIMPL;
    size_t target=0;const int direction=command==line::Command::word_forward?1:-1;
    if(!valid())return E_ACCESSDENIED;
    hr=calculate(before.text,before.active,direction,target);if(hr!=S_OK)return hr;
    if(!valid())return E_ACCESSDENIED;
    if(!native_line::boundary(before.text,target)||(direction>0?target<before.active:target>before.active))return E_FAIL;
    if(target==before.active)return S_FALSE;
    Snapshot current;hr=editor.read(current);if(hr!=S_OK||!same(current,before)||!valid())return E_ACCESSDENIED;
    const auto anchor=before.first==before.last?target:(before.active==before.first?before.last:before.first);
    hr=editor.select(anchor,target,true);if(hr!=S_OK)return hr;
    const Snapshot expected{before.text,std::min(anchor,target),std::max(anchor,target),target};
    hr=editor.read(current);
    return hr==S_OK&&valid()&&same(current,expected)?S_OK:E_FAIL;
}
inline HRESULT apply(Editor& editor,line::Command command,const std::function<bool()>& valid,
    const std::function<bool(const std::wstring&)>& save){
    if(!valid())return E_ACCESSDENIED;
    Snapshot before;auto hr=editor.read(before);if(hr!=S_OK)return hr;
    // The initial active end determines the command's origin. Never guess it.
    if(!before.active_known)return E_NOTIMPL;
    // Embedded content has no guaranteed correspondence with plain text offsets.
    if(before.text.find_first_of(L"\x0007\xfffc\xfdd0\xfdee\xfddf")!=before.text.npos)return E_NOTIMPL;
    native_line::Plan plan;
    const auto result=native_line::plan(before.text,before.first,before.last,before.active,command,plan);
    if(result==native_line::Result::unsupported)return E_INVALIDARG;
    if(result==native_line::Result::no_change)return S_FALSE;
    if(!valid())return E_ACCESSDENIED;
    if(command==line::Command::kill&&!save(before.text.substr(plan.erase_start,plan.erase_count)))return E_FAIL;
    Snapshot current;hr=editor.read(current);
    if(hr!=S_OK||!same(before,current)||!valid())return E_ACCESSDENIED;
    const auto anchor=command==line::Command::kill?plan.erase_start:plan.anchor;
    const auto active=command==line::Command::kill?plan.erase_start+plan.erase_count:plan.active;
    const bool direction_required=command!=line::Command::kill;
    hr=editor.select(anchor,active,direction_required);if(hr!=S_OK)return hr;
    const Snapshot selected{before.text,std::min(anchor,active),std::max(anchor,active),active};
    if(command!=line::Command::kill){
        hr=editor.read(current,true);if(hr!=S_OK)return hr;
        return selection_matches(current,selected,true)?S_OK:E_FAIL;
    }
    // erase receives the planned span, not just the last observed selection.
    // It must read/verify that exact span immediately before the only Delete.
    // Avoid a redundant full UIA snapshot between Select's own verification
    // and this final check: it only prolongs the visible selection.
    if(!valid())return E_ACCESSDENIED;
    Snapshot expected{before.text,plan.erase_start,plan.erase_start,plan.erase_start};
    expected.text.erase(plan.erase_start,plan.erase_count);
    // Only one deletion attempt. A failed/unknown outcome is never replayed.
    return editor.erase(selected,expected);
}
}
