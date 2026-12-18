// SPDX-License-Identifier: LGPL-2.1-or-later
#include "tsf_commit_fixture.h"
#include "registration_selection.h"
using namespace wnn::test;
struct Reading {
    std::wstring value;ULONG chunk=129;bool interim=false;unsigned selections=1,reads=0;
};
class SelectionRange : public Range {
public:
    SelectionRange(State& state,ITfContext* context,Reading& reading,size_t position=0)
        :Range(state,context),state(state),context(context),reading(reading),position(position){}
    STDMETHODIMP GetText(TfEditCookie cookie,DWORD flags,WCHAR* text,ULONG capacity,ULONG* fetched) override {
        require(cookie==42&&flags==TF_TF_MOVESTART,"read cookie and clone movement");++reading.reads;
        const auto hr=state.step("get-text");if(hr!=S_OK)return hr;
        const auto size=std::min<size_t>(capacity,std::min<size_t>(reading.chunk,reading.value.size()-position));
        std::copy_n(reading.value.data()+position,size,text);*fetched=static_cast<ULONG>(size);position+=size;return S_OK;
    }
    STDMETHODIMP Clone(ITfRange** result) override {
        *result=nullptr;const auto hr=state.step("clone");
        if(hr==S_OK)*result=new SelectionRange(state,context,reading,position);return hr;
    }
    size_t position=0;
private:
    State& state;ITfContext* context;Reading& reading;
};
class SelectionContext : public Context {
public:
    SelectionContext(State& state,Reading& reading):Context(state),state(state),reading(reading){}
    STDMETHODIMP GetSelection(TfEditCookie cookie,ULONG index,ULONG requested,TF_SELECTION* result,ULONG* fetched) override {
        require(cookie==42&&index==TF_DEFAULT_SELECTION&&requested==1,"default selection read");
        auto hr=state.step("get-selection");if(hr!=S_OK)return hr;
        *fetched=reading.selections;
        if(reading.selections){last=ComPtr<SelectionRange>::make(state,this,reading);result->range=last;result->range->AddRef();}
        result->style.fInterimChar=reading.interim;return S_OK;
    }
    ComPtr<SelectionRange> last;
private:
    State& state;Reading& reading;
};
int main() {
    try {
        for(auto value:{std::wstring(L"日本語"),std::wstring(L"Wnn Word"),std::wstring(128,L'a'),wnn::unicode_escape::decode(L"<TUE1><U+20BB7>野</TUE1>"),wnn::unicode_escape::decode(L"<TUE1>榊<U+E0100>原</TUE1>")}) {
            for(ULONG chunk:{1u,129u}) {
                State state;Reading reading{value,chunk};auto context=ComPtr<SelectionContext>::make(state,reading);std::wstring out=L"old";
                require(wnn::registration::selected_surface(context,42,out)==S_OK&&out==value,"whole selected surface preserved");
                require(context->last->position==0&&state.writes==0&&state.ends==0,"document and live selection untouched");
            }
        }
        for(auto value:{std::wstring(),std::wstring(129,L'a'),std::wstring(L" \u3000"),std::wstring(L"a\nb"),std::wstring(1,0),std::wstring(1,0xd800)}) {
            State state;Reading reading{value,1};auto context=ComPtr<SelectionContext>::make(state,reading);std::wstring out=L"old";
            require(wnn::registration::selected_surface(context,42,out)==S_FALSE&&out.empty(),"invalid/oversized selection never truncated");
        }
        for(auto stage:{"get-selection","clone","get-text"}) {
            State state;state.fail=stage;Reading reading{L"日本語"};auto context=ComPtr<SelectionContext>::make(state,reading);std::wstring out=L"old";
            require(wnn::registration::selected_surface(context,42,out)==E_FAIL&&out.empty(),"COM errors clear output");
        }
        for(bool interim:{false,true}) {
            State state;Reading reading{L"日本語"};reading.interim=interim;if(!interim)reading.selections=0;
            auto context=ComPtr<SelectionContext>::make(state,reading);std::wstring out;
            require(wnn::registration::selected_surface(context,42,out)==S_FALSE&&reading.reads==0,"empty or interim selection not captured");
        }
        std::puts("REGISTRATION_SELECTION_OK mock_COM_no_document_or_clipboard_changes");return 0;
    }catch(const std::exception& error){std::printf("FAIL %s\n",error.what());return 1;}
}
