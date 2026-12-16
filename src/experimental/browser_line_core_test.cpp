// SPDX-License-Identifier: LGPL-2.1-or-later
#include "browser_line_core.h"
#include "browser_line_request.h"
#include "selection_state.h"
#include <cstdio>
#include <stdexcept>
#include <vector>
using namespace wnn::browser_line;
void require(bool value,const char* label){if(!value)throw std::runtime_error(label);}
struct Fake final:Editor {
    Snapshot state;
    unsigned reads=0,selections=0,deletions=0,directional_selection_reads=0;
    bool readonly=false,reverse=true,change_before_selection=false,delete_unknown=false;
    bool lose_direction_on_select=false,change_selected_span=false,change_before_erase=false,fail_final_read=false;
    HRESULT read(Snapshot& out,bool need_active=true) override {
        ++reads;if(readonly)return E_ACCESSDENIED;
        if(change_before_selection&&reads==2)state.text+=L"x";
        out=state;
        if(out.first!=out.last){
            if(need_active)++directional_selection_reads;
            else out.active_known=false;
        }
        return S_OK;
    }
    HRESULT select(size_t anchor,size_t active,bool /*direction_required*/) override {
        if(!reverse&&active<anchor)return E_NOTIMPL;
        ++selections;state.first=std::min(anchor,active);state.last=std::max(anchor,active);state.active=active;
        if(lose_direction_on_select)state.active_known=false;
        if(change_selected_span&&state.first<state.last)++state.first;
        return S_OK;
    }
    HRESULT erase(const Snapshot& selected,const Snapshot& expected) override {
        if(change_before_erase)state.text+=L"x";
        Snapshot current;
        if(fail_final_read||read(current,false)!=S_OK||!same_span(current,selected))return E_FAIL;
        ++deletions;if(delete_unknown)return E_FAIL;
        state=expected;return S_OK;
    }
};
void selection_state_tests(){
    wnn::selection::State state;wnn::selection::Plan plan;
    Snapshot s{L"abc日本語def",3,3,3};
    auto accept=[&](uint64_t scope=1){s=plan.after;require(state.commit(plan,scope,s),"selection verified commit");};
    require(state.begin(1,s,plan),"mark begins at caret");accept();
    require(state.move(1,s,6,plan)&&plan.after.first==3&&plan.after.last==6,"mark extends");accept();
    require(state.move(1,s,4,plan)&&plan.after.first==3&&plan.after.last==4,"mark shrinks");accept();
    require(state.move(1,s,2,plan)&&plan.after.first==2&&plan.after.last==3&&plan.after.active==2,"mark crosses anchor");accept();
    require(state.move(1,s,3,plan)&&plan.after.first==3&&plan.after.last==3,"collapse retains mark");accept();
    require(state.marked()&&state.move(1,s,1,plan)&&plan.after.last==3,"mark continues after collapse");accept();
    require(state.cancel(1,s,plan)&&plan.after.active==1&&plan.after.first==1,"cancel preserves moving point");accept();
    require(!state.marked(),"cancel disables mark");
    require(state.all(1,s,plan)&&plan.after.first==0&&plan.after.last==s.text.size(),"select all");accept();
    require(state.move(1,s,2,plan)&&plan.after.first==0&&plan.after.last==2,"all selection can shrink");accept();
    require(state.begin(1,s,plan),"restart at active point");accept();
    require(state.move(2,s,4,plan)&&plan.after.first==4&&plan.after.last==4,"field switch drops mark");
    require(!state.commit(plan,3,plan.after),"focus switch during request refuses commit");
    s={L"abc",1,1,1};require(state.begin(1,s,plan),"new mark");accept();
    s.text=L"axc";require(state.move(1,s,2,plan)&&plan.after.first==2,"text edit invalidates old mark");
    s={L"abc",0,2,0};require(state.move(1,s,1,plan)&&plan.after.first==1&&plan.after.last==2,"mouse reverse selection keeps anchor");
    s.active_known=false;require(!state.cancel(1,s,plan),"unknown direction never guessed");
    s={L"\U00020bb7a",0,0,0};require(!state.move(1,s,1,plan),"surrogate interior refuses");
}
void selection_adapter_tests(){
    using wnn::selection::Operation;
    wnn::selection::State state;Fake editor;auto valid=[] {return true;};
    editor.state={L"abcdef",2,2,2};
    auto step=[&](Operation command,size_t target=0){return wnn::selection::apply(editor,state,1,command,target,valid);};
    require(step(Operation::begin)==S_OK&&state.marked()&&!editor.selections,"mark requires no synthetic selection");
    require(step(Operation::move,5)==S_OK&&editor.state.first==2&&editor.state.active==5,"adapter extends");
    require(step(Operation::move,1)==S_OK&&editor.state.first==1&&editor.state.last==2&&editor.state.active==1,"adapter reverses");
    require(step(Operation::cancel)==S_OK&&!state.marked()&&editor.state.first==1&&editor.state.last==1,"adapter cancel retains active point");
    require(step(Operation::all)==S_OK&&editor.state.first==0&&editor.state.last==6,"adapter all");
    require(!editor.deletions&&editor.state.text==L"abcdef","selection never edits text");
    editor.state.active_known=false;const auto count=editor.selections;
    require(step(Operation::cancel)==E_NOTIMPL&&editor.selections==count,"unknown active point refuses without selection change");
    editor.state={L"abcdef",2,2,2};require(step(Operation::begin)==S_OK,"restart adapter");
    editor.readonly=true;require(FAILED(step(Operation::move,3))&&!state.marked(),"provider failure clears mark");
}
int main(){
 try{
    selection_state_tests();
    selection_adapter_tests();
    using wnn::line::Command;
    auto unit_probe=[](std::vector<std::wstring> units){
        return [units](int count,int& moved,std::wstring& found){
            moved=std::min(count,static_cast<int>(units.size()));found.clear();
            for(int i=0;i<moved;++i)found+=units[i];return true;
        };
    };
    require(exact_character_units(L"かき",unit_probe({L"か",L"き",L"\n",L"\n"}))==2,
        "character movement stops before the next empty paragraph");
    const std::wstring emoji=L"\xd83d\xde00",combined=L"e\x0301";
    require(exact_character_units(emoji+combined,unit_probe({emoji,combined,L"\n"}))==2,
        "UTF-16 length is not used as a UIA Character count");
    require(exact_character_units(emoji,unit_probe({emoji}))==1,
        "document end saturation is retried with exact movement");
    require(!exact_character_units(L"e",unit_probe({combined,L"x"})),
        "a boundary inside a grapheme is refused");
    require(exact_character_units(L"\r\n",unit_probe({L"\r\n",L"x"}))==1,
        "CRLF can be one provider character unit");
    require(!exact_character_units(L"abc",unit_probe({L"a",L"x",L"c"})),
        "provider text mismatch is refused");
    require(!exact_character_units(L"abc",[](int,int&,std::wstring&){return false;}),
        "cancelled or failed range probe is refused");
    std::wstring canonical;
    require(canonical_text(L"abc\r",L"abc",canonical)&&canonical==L"abc","virtual terminal paragraph is not a deletable newline");
    require(canonical_text(L"abc\n",L"abc\n",canonical)&&canonical==L"abc\n","real terminal newline is preserved");
    require(!canonical_text(L"abc",L"abd",canonical)&&!canonical_text(L"abc\nx",L"abc",canonical),"inconsistent text/value is refused");
    std::wstring clipboard=L"unchanged";
    auto save=[&](const std::wstring& text){clipboard=text;return true;};
    auto yes=[] {return true;};
    const Snapshot original_selection{L"abcde",1,3,1};
    const Snapshot same_selection_without_direction{L"abcde",1,3,3,false};
    const Snapshot different_selection_without_direction{L"abcde",1,4,4,false};
    require(selection_matches(same_selection_without_direction,original_selection,false)
        &&!selection_matches(same_selection_without_direction,original_selection,true)
        &&!selection_matches(different_selection_without_direction,original_selection,false),
        "selection polling accepts unchanged bounds without direction and refuses different bounds");
    Fake editor;editor.state={L"abcde",5,5,5};
    require(apply(editor,Command::home,yes,save)==S_OK&&editor.state.active==0,"home");
    require(apply(editor,Command::end,yes,save)==S_OK&&editor.state.active==5,"end");
    editor.state={L"abcde",2,2,2};
    require(apply(editor,Command::kill,yes,save)==S_OK&&editor.state.text==L"ab"&&clipboard==L"cde"&&editor.deletions==1,"cut remainder once");
    editor=Fake{};editor.state={L"abcde",2,2,2};editor.lose_direction_on_select=true;
    require(apply(editor,Command::kill,yes,save)==S_OK&&editor.state.text==L"ab"&&clipboard==L"cde"&&editor.deletions==1,"known caret cut completes when provider cannot report selected active end");
    require(!editor.directional_selection_reads,"cut does not query active end after selecting its target");
    require(editor.reads==3,"core cut has two origin reads and one final deletion check, with no redundant selected read");
    for(bool read_failure:{false,true}){
        editor=Fake{};editor.state={L"abcde",2,2,2};
        editor.change_before_erase=!read_failure;editor.fail_final_read=read_failure;
        require(FAILED(apply(editor,Command::kill,yes,save))&&!editor.deletions,
            "final deletion check refuses intervening text change and provider failure");
    }
    editor=Fake{};editor.state={L"日本語入力",2,2,2};
    require(apply(editor,Command::kill,yes,save)==S_OK&&editor.state.text==L"日本"&&clipboard==L"語入力","confirmed Japanese text cut uses UTF-16 offsets");
    editor=Fake{};editor.state={L"日本\xd83d\xde00" L"入力",2,2,2};
    require(apply(editor,Command::kill,yes,save)==S_OK&&editor.state.text==L"日本"&&clipboard==L"\xd83d\xde00" L"入力","Japanese and supplementary character cut preserves surrogate pair");
    editor=Fake{};editor.state={L"abcde",1,3,3,false};clipboard=L"untouched";
    require(apply(editor,Command::kill,yes,save)==E_NOTIMPL&&!editor.selections&&!editor.deletions&&clipboard==L"untouched","unknown initial active end never guessed for cut");
    editor=Fake{};editor.state={L"abcde",1,3,3};editor.lose_direction_on_select=true;
    require(FAILED(apply(editor,Command::home,yes,save))&&!editor.deletions,"movement still requires known selection direction");
    editor=Fake{};editor.state={L"abcde",2,2,2};editor.lose_direction_on_select=true;editor.change_selected_span=true;
    require(FAILED(apply(editor,Command::kill,yes,save))&&!editor.deletions,"missing direction does not allow a wrong selected span");
    editor=Fake{};editor.state={L"abc\r\ndef",3,3,3};
    require(apply(editor,Command::kill,yes,save)==S_OK&&editor.state.text==L"abcdef"&&clipboard==L"\r\n","cut CRLF together");
    for(auto newline:{L'\n',L'\r',wchar_t{0x2028},wchar_t{0x2029}}){
        editor=Fake{};editor.state={std::wstring(L"abc")+newline+L"de",3,3,3};
        require(apply(editor,Command::kill,yes,save)==S_OK&&editor.state.text==L"abcde","hard line break");
    }
    editor=Fake{};editor.state={L"  abc\ndef",4,4,4};
    require(apply(editor,Command::home,yes,save)==S_OK&&editor.state.active==0,"before indentation, not visual wrapping");
    editor=Fake{};editor.state={L"abcde",1,3,1};
    require(apply(editor,Command::end,yes,save)==S_OK&&editor.state.first==3&&editor.state.last==5&&editor.state.active==5,"cross anchor forwards");
    editor.state={L"abcde",1,3,3};
    require(apply(editor,Command::home,yes,save)==S_OK&&editor.state.first==0&&editor.state.last==1&&editor.state.active==0,"cross anchor backwards");
    editor.state={L"abcde",1,3,1};
    require(apply(editor,Command::kill,yes,save)==S_OK&&editor.state.text==L"a"&&clipboard==L"bcde","kill from active start rather than selection");
    editor=Fake{};editor.state={L"abc",3,3,3};clipboard=L"untouched";
    require(apply(editor,Command::kill,yes,save)==S_FALSE&&clipboard==L"untouched"&&!editor.selections&&!editor.deletions,"EOF changes nothing");
    editor=Fake{};editor.state={L"abc",1,1,1};
    require(FAILED(apply(editor,Command::kill,[]{return false;},save))&&!editor.reads,"stale request");
    require(FAILED(apply(editor,Command::kill,yes,[](const std::wstring&){return false;}))&&!editor.selections&&!editor.deletions,"clipboard failure keeps selection and text");
    editor.change_before_selection=true;editor.reads=0;
    require(FAILED(apply(editor,Command::kill,yes,save))&&!editor.deletions&&!editor.selections,"changed text is not deleted");
    editor=Fake{};editor.state={L"abc",1,1,1};editor.delete_unknown=true;
    require(FAILED(apply(editor,Command::kill,yes,save))&&editor.deletions==1,"unknown deletion never replayed");
    editor=Fake{};editor.state={L"abc",1,2,2};editor.reverse=false;
    require(apply(editor,Command::home,yes,save)==E_NOTIMPL&&!editor.selections,"unsupported direction is not guessed");
    editor=Fake{};editor.state={L"a\xfffc" L"b",1,1,1};
    require(apply(editor,Command::kill,yes,save)==E_NOTIMPL&&!editor.deletions,"embedded content refused");
    editor=Fake{};editor.state={std::wstring(65536,L'a'),1,1,1};
    require(FAILED(apply(editor,Command::kill,yes,save))&&!editor.selections,"oversized document refused");
    for(const auto* newline:{L"\n",L"\r\n"}){
        editor=Fake{};const std::wstring prefix=L"@Takamori さ";
        const std::wstring trailing=std::wstring(newline)+newline;
        editor.state={prefix+L"かき"+trailing,prefix.size(),prefix.size(),prefix.size()};
        require(apply(editor,Command::kill,yes,save)==S_OK&&editor.state.text==prefix+trailing&&clipboard==L"かき",
            "Japanese mid-line kill preserves newline and following empty line");
    }
    // Word adapter uses independently supplied destinations; no clipboard/deletion.
    unsigned calculations=0;
    auto word=[&](const std::wstring& text,size_t origin,int direction,size_t& target){
        ++calculations;require(text==L"日本語を入力する","word calculator sees exact snapshot");
        target=direction>0?(origin<4?4:8):(origin>4?4:0);return S_OK;
    };
    editor=Fake{};editor.state={L"日本語を入力する",0,0,0};clipboard=L"untouched";
    require(apply_word(editor,Command::word_forward,yes,word)==S_OK&&editor.state.active==4,"word forward");
    require(apply_word(editor,Command::word_backward,yes,word)==S_OK&&editor.state.active==0,"word backward");
    require(!editor.deletions&&clipboard==L"untouched","word movement does not cut or copy");
    editor.state={L"日本語を入力する",1,5,5};
    require(apply_word(editor,Command::word_forward,yes,word)==S_OK&&editor.state.first==1&&editor.state.active==8,"word selection keeps anchor");
    editor.state={L"日本語を入力する",1,5,1};
    require(apply_word(editor,Command::word_backward,yes,word)==S_OK&&editor.state.first==0&&editor.state.last==5&&editor.state.active==0,"word reverse selection");
    editor=Fake{};editor.state={L"日本語を入力する",1,5,5,false};
    const auto old_calculations=calculations;
    require(apply_word(editor,Command::word_forward,yes,word)==E_NOTIMPL&&calculations==old_calculations&&!editor.selections,"unknown active side refuses before calculation");
    editor=Fake{};editor.state={L"日本語を入力する",0,0,0};editor.change_before_selection=true;
    require(FAILED(apply_word(editor,Command::word_forward,yes,word))&&!editor.selections,"text changed during calculation is not moved");
    editor=Fake{};editor.state={L"日本語を入力する",0,0,0};
    bool still_valid=true;
    require(FAILED(apply_word(editor,Command::word_forward,[&]{return still_valid;},[&](const auto&,size_t,int,size_t& out){still_valid=false;out=4;return S_OK;}))&&!editor.selections,"intervening input or focus invalidates word result");
    require(FAILED(apply_word(editor,Command::word_forward,yes,[](const auto&,size_t,int,size_t&){return E_FAIL;}))&&!editor.selections,"calculator failure has no substitute");
    require(FAILED(apply_word(editor,Command::word_forward,yes,[](const auto&,size_t,int,size_t& out){out=999;return S_OK;}))&&!editor.selections,"out-of-range result refused");
    editor.state={L"日本語を入力する",4,4,4};
    require(FAILED(apply_word(editor,Command::word_forward,yes,[](const auto&,size_t,int,size_t& out){out=0;return S_OK;})),"wrong direction refused");
    editor.state={L"a\xd842\xdfb7" L"b",0,0,0};
    require(FAILED(apply_word(editor,Command::word_forward,yes,[](const auto&,size_t,int,size_t& out){out=2;return S_OK;})),"surrogate interior target refused");
    auto backward_units=[](int count,int& moved,std::wstring& found){
        const std::wstring value=L"日本語";moved=std::min(count,3);found=value.substr(3-moved);return true;
    };
    require(exact_character_units(L"本語",backward_units,true)==2,"backward UIA units compare suffix rather than prefix");
    require(exact_character_units(L"語",backward_units,true)==1,"one backward unit");
    Request request{123,456,789,reinterpret_cast<HWND>(static_cast<UINT_PTR>(12)),reinterpret_cast<HWND>(static_cast<UINT_PTR>(13)),reinterpret_cast<HWND>(static_cast<UINT_PTR>(14)),Command::kill,123456};
    Request decoded;auto bytes=pack(request);
    require(parse(bytes,decoded)&&decoded.process==123&&decoded.thread==456&&decoded.command==Command::kill&&decoded.token==789&&decoded.started==123456,"request roundtrip");
    for(auto command:{Command::word_forward,Command::word_backward}){
        request.command=command;require(parse(pack(request),decoded)&&decoded.command==command,"word request roundtrip");
    }
    auto invalid_command=pack(request);invalid_command[4]=5;
    require(!parse(invalid_command,decoded),"unknown command refused");
    std::atomic<unsigned> occupied{0};
    {
        Slot first(occupied),second(occupied),third(occupied);
        require(static_cast<bool>(first)&&static_cast<bool>(second)&&!static_cast<bool>(third)&&occupied==2,"accessibility work is limited to two broker slots");
    }
    require(occupied==0,"accessibility slots are released");
    ReplayGuard guard;
    require(guard.claim(request,123456)&&!guard.claim(request,123457),"duplicate request is not executed twice");
    ++request.token;require(guard.claim(request,123457),"new shortcut can run");
    request.started=1;require(!guard.claim(request,123456),"expired request cannot run");
    request.started=999999;require(!guard.claim(request,123456),"future timestamp cannot run");
    bytes.back()=1;require(!parse(bytes,decoded),"reserved request data refused");
    bytes=pack(request);bytes.pop_back();require(!parse(bytes,decoded),"truncated request refused");
    std::puts("BROWSER_LINE_CORE_OK synthetic only; no actual keys/clipboard/dictionaries");return 0;
 }catch(const std::exception& e){std::printf("FAIL %s\n",e.what());return 1;}
}
