// SPDX-License-Identifier: LGPL-2.1-or-later
#include <windows.h>
#include <ole2.h>
#include <UIAutomation.h>
#include <servprov.h>
#include <wrl/client.h>
#include "browser_line_request.h"
#include "browser_line_core.h"
#include "line_clipboard.h"
#include "ia2_text.h"
#include "word_calculator.h"
namespace wnn::browser_line {
using Microsoft::WRL::ComPtr;
namespace {
struct BString {BSTR value=nullptr;~BString(){SysFreeString(value);}};
bool text(IUIAutomationTextRange* range,std::wstring& out){
    BString string;if(!range||range->GetText(static_cast<int>(native_line::document_limit+1),&string.value)!=S_OK)return false;
    const auto count=SysStringLen(string.value);if(count>native_line::document_limit)return false;
    out.assign(string.value?string.value:L"",count);return out.find(L'\0')==out.npos;
}
bool writable(IUIAutomationTextRange* range){
    VARIANT value;VariantInit(&value);const auto hr=range->GetAttributeValue(UIA_IsReadOnlyAttributeId,&value);
    const bool ok=hr==S_OK&&value.vt==VT_BOOL&&value.boolVal==VARIANT_FALSE;VariantClear(&value);return ok;
}
bool deletion_modifiers_allowed(){
    for(auto key:{VK_SHIFT,VK_MENU,VK_LWIN,VK_RWIN})if(GetAsyncKeyState(key)&0x8000)return false;
    return true;
}
bool browser_process(DWORD process){
    broker::Handle handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,process));
    wchar_t path[32768];DWORD count=32768;
    if(!handle.valid()||!QueryFullProcessImageNameW(handle.value,0,path,&count))return false;
    std::wstring name(path,count);name=name.substr(name.find_last_of(L"\\/")+1);
    return !_wcsicmp(name.c_str(),L"chrome.exe")||!_wcsicmp(name.c_str(),L"msedge.exe");
}
bool scope(const Request& r){
    if(!r.started||GetTickCount64()<r.started||GetTickCount64()-r.started>3000||GetForegroundWindow()!=r.owner)return false;
    DWORD process=0;
    if(GetWindowThreadProcessId(r.owner,&process)!=r.thread||process!=r.process)return false;
    if(GetWindowThreadProcessId(r.focus,&process)!=r.thread||process!=r.process||GetAncestor(r.focus,GA_ROOT)!=r.owner)return false;
    if(GetWindowThreadProcessId(r.notice,&process)!=r.thread||process!=r.process)return false;
    wchar_t type[64]{};
    if(!GetClassNameW(r.notice,type,64)||wcscmp(type,L"WnnExperimentalBackend"))return false;
    GUITHREADINFO gui{sizeof(gui)};
    if(!GetGUIThreadInfo(r.thread,&gui)||gui.hwndFocus!=r.focus)return false;
    DWORD_PTR allowed=0;
    return SendMessageTimeoutW(r.notice,permit_message,r.token,permit_signature,SMTO_ABORTIFHUNG|SMTO_BLOCK,150,&allowed)&&allowed==1;
}
class UiaEditor final : public Editor {
    const Request& request_;
    ComPtr<IUIAutomation> automation_;
    ComPtr<IUIAutomationElement> element_;
    ComPtr<IUIAutomationTextPattern> pattern_;
    ComPtr<IUIAutomationValuePattern> value_;
    std::function<bool()> valid_;
    std::wstring document_text_;
    uint32_t& stage_;
    Snapshot last_;bool last_valid_=false;
    ComPtr<IUIAutomationTextRange> last_range_;
#ifdef WNN_BROWSER_WORD_FIXTURE
    ComPtr<IUIAutomationElement> fixture_element_;
#endif
    bool focus_known(BOOL focused){
#ifdef WNN_BROWSER_WORD_FIXTURE
        if(fixture_element_)return true; // session-0 private DOM fixture only
#endif
        return focused!=FALSE;
    }
    bool same_focus(){
#ifdef WNN_BROWSER_WORD_FIXTURE
        if(fixture_element_){BOOL equal=FALSE;return automation_->CompareElements(element_.Get(),fixture_element_.Get(),&equal)==S_OK&&equal;}
#endif
        ComPtr<IUIAutomationElement> now;BOOL equal=FALSE;
        return automation_->GetFocusedElement(&now)==S_OK&&now
            &&automation_->CompareElements(element_.Get(),now.Get(),&equal)==S_OK&&equal;
    }
    ComPtr<ia2::IAccessibleText> ia2_text(){
        ComPtr<IUIAutomationLegacyIAccessiblePattern> legacy;ComPtr<IAccessible> accessible;ComPtr<IServiceProvider> services;ComPtr<ia2::IAccessibleText> result;
        if(element_->GetCurrentPatternAs(UIA_LegacyIAccessiblePatternId,IID_PPV_ARGS(&legacy))!=S_OK||!legacy
            ||legacy->GetIAccessible(&accessible)!=S_OK||!accessible||FAILED(accessible.As(&services))||!services
            ||services->QueryService(IID_IAccessible,IID_PPV_ARGS(&result))!=S_OK||!result)return {};
        long size=0;BString full;
        if(result->get_nCharacters(&size)!=S_OK||size<0||static_cast<size_t>(size)!=document_text_.size()
            ||result->get_text(0,size,&full.value)!=S_OK||SysStringLen(full.value)!=static_cast<UINT>(size)
            ||std::wstring(full.value?full.value:L"",size)!=document_text_)return {};
        return result;
    }
    bool offset(IUIAutomationTextRange* document,IUIAutomationTextRange* range,TextPatternRangeEndpoint end,size_t& result){
        ComPtr<IUIAutomationTextRange> prefix;int compared=1;
        if(document->Clone(&prefix)!=S_OK||!prefix||prefix->MoveEndpointByRange(TextPatternRangeEndpoint_End,range,end)!=S_OK
            ||prefix->CompareEndpoints(TextPatternRangeEndpoint_Start,document,TextPatternRangeEndpoint_Start,&compared)!=S_OK||compared)return false;
        std::wstring value;if(!text(prefix.Get(),value)||value.size()>document_text_.size()||document_text_.compare(0,value.size(),value))return false;
        result=value.size();return true;
    }
    ComPtr<IUIAutomationTextRange> point(IUIAutomationTextRange* document,size_t target){
        ComPtr<IUIAutomationTextRange> value;
        if(target>document_text_.size())return {};
        if(!target){
            if(document->Clone(&value)!=S_OK||!value||value->MoveEndpointByRange(TextPatternRangeEndpoint_End,document,TextPatternRangeEndpoint_Start)!=S_OK)return {};
        }else{
            // Find the complete prefix and verify its exact origin/content. This avoids
            // confusing UIA grapheme units with UTF-16 offsets, including surrogate pairs.
            BString prefix;prefix.value=SysAllocStringLen(document_text_.data(),static_cast<UINT>(target));if(!prefix.value)return {};
            if(document->FindText(prefix.value,FALSE,FALSE,&value)!=S_OK||!value)return {};
            int compared=1;std::wstring found;
            if(value->CompareEndpoints(TextPatternRangeEndpoint_Start,document,TextPatternRangeEndpoint_Start,&compared)!=S_OK||compared
                ||!text(value.Get(),found)||found!=document_text_.substr(0,target)
                ||value->MoveEndpointByRange(TextPatternRangeEndpoint_Start,value.Get(),TextPatternRangeEndpoint_End)!=S_OK)return {};
        }
        return value;
    }
public:
#ifdef WNN_BROWSER_WORD_FIXTURE
    void test_element(IUIAutomationElement* element){fixture_element_=element;}
#endif
#ifdef WNN_SELECTION_CAPABILITY_PROBE
    ComPtr<ia2::IAccessibleText> native_focus_ia2(){
        ComPtr<IAccessible> current;
        if(AccessibleObjectFromWindow(request_.focus,OBJID_CLIENT,IID_PPV_ARGS(&current))!=S_OK||!current)return {};
        for(int depth=0;depth<16&&valid_()&&same_focus();++depth){
            VARIANT focused;VariantInit(&focused);
            const auto hr=current->get_accFocus(&focused);ComPtr<IAccessible> next;
            if(hr==S_OK&&focused.vt==VT_DISPATCH&&focused.pdispVal)focused.pdispVal->QueryInterface(IID_PPV_ARGS(&next));
            if(hr==S_OK&&focused.vt==VT_I4&&focused.lVal!=CHILDID_SELF){
                ComPtr<IDispatch> child;
                if(current->get_accChild(focused,&child)==S_OK&&child)child.As(&next);
            }
            VariantClear(&focused);
            if(!next||next.Get()==current.Get())break;
            current=std::move(next);
        }
        ComPtr<IServiceProvider> services;ComPtr<ia2::IAccessibleText> result;
        if(!current||FAILED(current.As(&services))||!services||services->QueryService(IID_IAccessible,IID_PPV_ARGS(&result))!=S_OK||!result)return {};
        long size=0;BString value;
        if(result->get_nCharacters(&size)!=S_OK||size<0||static_cast<size_t>(size)!=document_text_.size()
            ||result->get_text(0,size,&value.value)!=S_OK||SysStringLen(value.value)!=static_cast<UINT>(size)
            ||std::wstring(value.value?value.value:L"",size)!=document_text_||!valid_()||!same_focus())return {};
        return result;
    }
    void capability_report(HRESULT initialized){
        Snapshot snapshot;
        const auto read_hr=initialized==S_OK?read(snapshot):initialized;
        ComPtr<IUIAutomationTextPattern2> caret_pattern;ComPtr<IUIAutomationTextRange> caret;
        BOOL active=FALSE;HRESULT pattern_hr=E_FAIL,caret_hr=E_FAIL;
        if(element_)pattern_hr=element_->GetCurrentPatternAs(UIA_TextPattern2Id,IID_PPV_ARGS(&caret_pattern));
        if(pattern_hr==S_OK&&caret_pattern)caret_hr=caret_pattern->GetCaretRange(&active,&caret);
        auto accessible=read_hr==S_OK?ia2_text():ComPtr<ia2::IAccessibleText>{};
        auto native=read_hr==S_OK?native_focus_ia2():ComPtr<ia2::IAccessibleText>{};
        std::printf("{\"version\":1,\"initialize_hr\":\"0x%08lx\",\"read_hr\":\"0x%08lx\",\"collapsed\":%s,\"active_end_known\":%s,\"text_pattern2_hr\":\"0x%08lx\",\"caret_hr\":\"0x%08lx\",\"caret_active\":%s,\"ia2_text_available\":%s,\"native_focus_ia2_available\":%s,\"input_text_recorded\":false,\"selection_changed\":false}\n",
            static_cast<unsigned long>(initialized),static_cast<unsigned long>(read_hr),
            read_hr==S_OK&&snapshot.first==snapshot.last?"true":"false",read_hr==S_OK&&snapshot.active_known?"true":"false",
            static_cast<unsigned long>(pattern_hr),static_cast<unsigned long>(caret_hr),active?"true":"false",accessible?"true":"false",native?"true":"false");
    }
#endif
#ifdef WNN_TRACKED_SELECTION_CLIENT
    bool same_element(const UiaEditor& other){
        BOOL equal=FALSE;return automation_->CompareElements(element_.Get(),other.element_.Get(),&equal)==S_OK&&equal;
    }
    bool movement_from(size_t point,size_t target,int& count){
        if(!last_valid_||!last_range_||point>last_.text.size()||target>last_.text.size()
            ||(point!=last_.first&&point!=last_.last))return false;
        count=0;if(point==target)return true;
        ComPtr<IUIAutomationTextRange> origin;
        if(last_range_->Clone(&origin)!=S_OK||!origin)return false;
        const auto endpoint=point==last_.first?TextPatternRangeEndpoint_Start:TextPatternRangeEndpoint_End;
        if(origin->MoveEndpointByRange(point==last_.first?TextPatternRangeEndpoint_End:TextPatternRangeEndpoint_Start,origin.Get(),endpoint)!=S_OK)return false;
        const bool backward=target<point;
        const auto first=std::min(point,target),length=std::max(point,target)-first;
        const auto wanted=last_.text.substr(first,length);
        count=exact_character_units(wanted,[&](int amount,int& moved,std::wstring& found){
            ComPtr<IUIAutomationTextRange> range;int raw=0;
            if(!valid_()||!same_focus()||origin->Clone(&range)!=S_OK||!range
                ||range->MoveEndpointByUnit(backward?TextPatternRangeEndpoint_Start:TextPatternRangeEndpoint_End,
                    TextUnit_Character,backward?-amount:amount,&raw)!=S_OK||!text(range.Get(),found))return false;
            moved=backward?-raw:raw;return moved>=0;
        },backward);
        return count>0&&count<=512;
    }
    bool character_target(size_t point,bool backward,size_t& target){
        if(!last_valid_||!last_range_||(point!=last_.first&&point!=last_.last))return false;
        ComPtr<IUIAutomationTextRange> range,document;
        if(last_range_->Clone(&range)!=S_OK||!range||pattern_->get_DocumentRange(&document)!=S_OK||!document)return false;
        const auto endpoint=point==last_.first?TextPatternRangeEndpoint_Start:TextPatternRangeEndpoint_End;
        if(range->MoveEndpointByRange(point==last_.first?TextPatternRangeEndpoint_End:TextPatternRangeEndpoint_Start,range.Get(),endpoint)!=S_OK)return false;
        int moved=0;const auto end=backward?TextPatternRangeEndpoint_Start:TextPatternRangeEndpoint_End;
        return range->MoveEndpointByUnit(end,TextUnit_Character,backward?-1:1,&moved)==S_OK
            &&offset(document.Get(),range.Get(),end,target)&&native_line::boundary(last_.text,target);
    }
#endif
    UiaEditor(const Request& request,std::function<bool()> valid,uint32_t& stage):request_(request),valid_(std::move(valid)),stage_(stage){}
    HRESULT initialize(){
        stage_=10;
        auto hr=CoCreateInstance(CLSID_CUIAutomation8,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&automation_));if(FAILED(hr))return hr;
        ComPtr<IUIAutomation2> bounded;
        if(FAILED(automation_.As(&bounded))||!bounded||FAILED(bounded->put_ConnectionTimeout(300))||FAILED(bounded->put_TransactionTimeout(500)))return E_FAIL;
        stage_=11;
#ifdef WNN_BROWSER_WORD_FIXTURE
        if(fixture_element_)element_=fixture_element_;
        else
#endif
        if(automation_->GetFocusedElement(&element_)!=S_OK||!element_)return E_FAIL;
        stage_=12;
        int process=0,type=0;BOOL focused=FALSE,password=TRUE,enabled=FALSE;
        if(element_->get_CurrentProcessId(&process)!=S_OK||static_cast<DWORD>(process)!=request_.process
            ||element_->get_CurrentControlType(&type)!=S_OK||type!=UIA_EditControlTypeId
            ||element_->get_CurrentHasKeyboardFocus(&focused)!=S_OK||!focus_known(focused)
            ||element_->get_CurrentIsPassword(&password)!=S_OK||password
            ||element_->get_CurrentIsEnabled(&enabled)!=S_OK||!enabled)return E_ACCESSDENIED;
        stage_=13;BOOL readonly=TRUE;
        if(element_->GetCurrentPatternAs(UIA_ValuePatternId,IID_PPV_ARGS(&value_))!=S_OK||!value_
            ||value_->get_CurrentIsReadOnly(&readonly)!=S_OK||readonly)return E_ACCESSDENIED;
        return element_->GetCurrentPatternAs(UIA_TextPatternId,IID_PPV_ARGS(&pattern_));
    }
    HRESULT read(Snapshot& out,bool need_active=true) override {
        stage_=20;
        if(!same_focus()||!valid_())return E_ACCESSDENIED;
        ComPtr<IUIAutomationTextRange> document,selected;
        ComPtr<IUIAutomationTextRangeArray> selections;int count=0;
        stage_=21;
        if(!pattern_||pattern_->get_DocumentRange(&document)!=S_OK||!document||!writable(document.Get())
            ||!text(document.Get(),document_text_)
            ||pattern_->GetSelection(&selections)!=S_OK||!selections||selections->get_Length(&count)!=S_OK||count!=1
            ||selections->GetElement(0,&selected)!=S_OK||!selected)return E_FAIL;
        stage_=22;
        BString raw;
        if(value_->get_CurrentValue(&raw.value)!=S_OK||SysStringLen(raw.value)>native_line::document_limit)return E_FAIL;
        std::wstring canonical;
        if(!canonical_text(document_text_,std::wstring(raw.value?raw.value:L"",SysStringLen(raw.value)),canonical))return E_NOTIMPL;
        document_text_=std::move(canonical);
        out.text=document_text_;
        if(!offset(document.Get(),selected.Get(),TextPatternRangeEndpoint_Start,out.first)
            ||!offset(document.Get(),selected.Get(),TextPatternRangeEndpoint_End,out.last)||out.first>out.last)return E_FAIL;
        // Independently check the actual selected text, not just prefix lengths.
        // Rich inline content and paragraph endpoints must map to this exact span.
        stage_=24;
        std::wstring selected_text;
        if(!text(selected.Get(),selected_text)||selected_text!=document_text_.substr(out.first,out.last-out.first))return E_NOTIMPL;
        out.active=out.last;
        out.active_known=out.first==out.last;
        // Once the exact deletion span is selected, its direction is immaterial.
        // Avoid slow unsupported caret/IA2 calls between Select and Delete.
        if(out.first!=out.last&&need_active){
            stage_=23;
            out.active_known=false;
            ComPtr<IUIAutomationTextPattern2> caret_pattern;ComPtr<IUIAutomationTextRange> caret;BOOL active=FALSE;
            if(element_->GetCurrentPatternAs(UIA_TextPattern2Id,IID_PPV_ARGS(&caret_pattern))==S_OK&&caret_pattern
                &&caret_pattern->GetCaretRange(&active,&caret)==S_OK&&active&&caret){
                out.active_known=offset(document.Get(),caret.Get(),TextPatternRangeEndpoint_Start,out.active)
                    &&(out.active==out.first||out.active==out.last);
            }
            if(!out.active_known){
                auto accessible=ia2_text();long caret_offset=-1;
                if(accessible&&accessible->get_caretOffset(&caret_offset)==S_OK&&caret_offset>=0){
                    out.active=static_cast<size_t>(caret_offset);
                    out.active_known=out.active==out.first||out.active==out.last;
                }
            }
        }
        if(!same_focus()||!valid_())return E_ACCESSDENIED;
        last_=out;last_range_=selected;last_valid_=true;return S_OK;
    }
    HRESULT select(size_t anchor,size_t active,bool direction_required) override {
        stage_=30;
        if(!valid_()||!same_focus())return E_ACCESSDENIED;
        if(!last_valid_)return E_FAIL;
        const auto expected=last_;
        Snapshot original;if(read(original)!=S_OK||!same(original,expected))return E_ABORT;
        HRESULT result=E_FAIL;
        if(line::word(request_.command)&&original.first==original.last&&anchor==active){
            // Locate word destinations from the real caret. Prefix FindText can
            // otherwise map a paragraph end to the following empty paragraph.
            stage_=36;
            const bool backward=active<original.active;
            const auto first=std::min(active,original.active),last=std::max(active,original.active);
            if(!last_range_||first==last||last>original.text.size())return E_NOTIMPL;
            const auto wanted=original.text.substr(first,last-first);
            ComPtr<IUIAutomationTextRange> chosen;
            const auto end=backward?TextPatternRangeEndpoint_Start:TextPatternRangeEndpoint_End;
            const int units=exact_character_units(wanted,[&](int count,int& moved,std::wstring& found){
                if(!valid_()||!same_focus())return false;
                ComPtr<IUIAutomationTextRange> candidate;int raw=0;
                if(last_range_->Clone(&candidate)!=S_OK||!candidate
                    ||candidate->MoveEndpointByUnit(end,TextUnit_Character,backward?-count:count,&raw)!=S_OK
                    ||(backward?(raw>0||raw< -count):(raw<0||raw>count))||!text(candidate.Get(),found))return false;
                moved=backward?-raw:raw;chosen=std::move(candidate);return true;
            },backward);
            if(!units||!chosen)return E_NOTIMPL;
            const auto collapse=backward?TextPatternRangeEndpoint_End:TextPatternRangeEndpoint_Start;
            if(chosen->MoveEndpointByRange(collapse,chosen.Get(),end)!=S_OK||!valid_()||!same_focus())return E_ACCESSDENIED;
            result=chosen->Select();
        }else if(active<anchor||line::word(request_.command)){
            stage_=31;
            auto accessible=ia2_text();if(!accessible)return E_NOTIMPL;
            if(!valid_()||!same_focus())return E_ACCESSDENIED;
            result=accessible->setSelection(0,static_cast<long>(anchor),static_cast<long>(active));
        }else if(!direction_required){
            // C-k starts at the verified active caret. Preserve that exact leaf
            // position: Chromium FindText can map a paragraph's last character
            // to the next empty paragraph even while GetText looks identical.
            stage_=34;
            if(anchor!=original.active||active<=anchor||active>original.text.size()||!last_range_)return E_NOTIMPL;
            ComPtr<IUIAutomationTextRange> origin;
            if(last_range_->Clone(&origin)!=S_OK||!origin)return E_FAIL;
            if(original.first!=original.last){
                const auto from=anchor==original.first?TextPatternRangeEndpoint_Start:TextPatternRangeEndpoint_End;
                const auto to=anchor==original.first?TextPatternRangeEndpoint_End:TextPatternRangeEndpoint_Start;
                if(origin->MoveEndpointByRange(to,origin.Get(),from)!=S_OK)return E_FAIL;
            }
            const auto wanted=original.text.substr(anchor,active-anchor);
            ComPtr<IUIAutomationTextRange> chosen;
            const int units=exact_character_units(wanted,[&](int count,int& moved,std::wstring& found){
                if(!valid_()||!same_focus())return false;
                ComPtr<IUIAutomationTextRange> candidate;
                if(origin->Clone(&candidate)!=S_OK||!candidate
                    ||candidate->MoveEndpointByUnit(TextPatternRangeEndpoint_End,TextUnit_Character,count,&moved)!=S_OK
                    ||!text(candidate.Get(),found))return false;
                chosen=std::move(candidate);return true;
            });
            if(!units||!chosen)return E_NOTIMPL;
            if(!valid_()||!same_focus())return E_ACCESSDENIED;
            result=chosen->Select();
        }else{
            stage_=32;
            ComPtr<IUIAutomationTextRange> document;
            if(pattern_->get_DocumentRange(&document)!=S_OK||!document)return E_FAIL;
            auto first=point(document.Get(),anchor),last=point(document.Get(),active);
            if(!first||!last||first->MoveEndpointByRange(TextPatternRangeEndpoint_End,last.Get(),TextPatternRangeEndpoint_End)!=S_OK)return E_FAIL;
            if(!valid_()||!same_focus())return E_ACCESSDENIED;
            result=first->Select();
        }
        if(result!=S_OK)return result;
        const Snapshot target{original.text,std::min(anchor,active),std::max(anchor,active),active};
        const auto deadline=GetTickCount64()+600;
        do{
            Snapshot after;result=read(after,direction_required);stage_=33;
            if(result!=S_OK||after.text!=original.text)return E_ABORT;
            if(selection_matches(after,target,direction_required))return S_OK;
            if(!selection_matches(after,original,direction_required))return E_ABORT;
            Sleep(5);
        }while(GetTickCount64()<deadline);
        return E_FAIL;
    }
    HRESULT erase(const Snapshot& selected,const Snapshot& expected) override {
        stage_=40;
        if(!last_valid_||!same_span(last_,selected))return E_FAIL;
        Snapshot current;
        if(read(current,false)!=S_OK||current.first>=current.last||!same_span(current,selected)
            ||!valid_()||!same_focus()||!deletion_modifiers_allowed()||(GetAsyncKeyState(VK_DELETE)&0x8000))return E_ACCESSDENIED;
        INPUT input[2]{};input[0].type=input[1].type=INPUT_KEYBOARD;
        input[0].ki.wVk=input[1].ki.wVk=VK_DELETE;
        input[0].ki.dwExtraInfo=input[1].ki.dwExtraInfo=delete_extra(request_.token);
        input[0].ki.dwFlags=KEYEVENTF_EXTENDEDKEY;
        input[1].ki.dwFlags=KEYEVENTF_EXTENDEDKEY|KEYEVENTF_KEYUP;
        // Unmodified Delete passes through the pinned Keyhac configuration.
        // A separate token tag lets the target IME reject stale delivery.
        // Chrome/Edge delete this exact nonempty selection with or without Ctrl.
        // Keep held Ctrl intact; Shift/Alt/Win are rejected here and by the IME.
        // No modifier synthesis and no repeat if the outcome is unknown.
        stage_=41;
        const auto sent=SendInput(2,input,sizeof(INPUT));
        if(sent!=2){
            if(sent==1)SendInput(1,input+1,sizeof(INPUT)); // release only; never repeat Delete down
            return E_FAIL;
        }
        const auto deadline=GetTickCount64()+500;
        do{
            Snapshot after;
            const auto hr=read(after,false);stage_=42;if(hr!=S_OK)return hr;
            if(same(after,expected))return S_OK;
            if(!same_focus()||!valid_())return E_ABORT;
            Sleep(5);
        }while(GetTickCount64()<deadline);
        return E_FAIL;
    }
};
}
HRESULT perform(const Request& request,DWORD client_process,uint32_t& stage){
    stage=1;
    if(request.process!=client_process||!browser_process(client_process)||!scope(request))return E_ACCESSDENIED;
    // Ctrl may remain physically held across Emacs-style command sequences.
    // Once the exact nonempty target is selected, Delete also deletes that span
    // with Ctrl held. Never synthesize Ctrl releases/restoration here.
    if(request.command==line::Command::kill&&!deletion_modifiers_allowed())return E_ACCESSDENIED;
    stage=2;
    const auto initialized=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(FAILED(initialized))return initialized;
    HRESULT result=E_FAIL;
    {
        auto valid=[&]{return scope(request);};
        UiaEditor editor(request,valid,stage);result=editor.initialize();
        if(result==S_OK&&line::word(request.command))result=apply_word(editor,request.command,valid,
            [](const std::wstring& text,size_t origin,int direction,size_t& target){return word_calculator::calculate(text,origin,direction,target);});
        else if(result==S_OK)result=apply(editor,request.command,valid,[&](const std::wstring& value){stage=35;return valid()&&line::clipboard(request.owner,value);});
    }
    CoUninitialize();return result;
}
}
