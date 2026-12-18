// SPDX-License-Identifier: LGPL-2.1-or-later
#include "unicode_escape.h"
#include "session_view.h"
#include "model.h"
#include "registration_model.h"
#include "encoding.h"
#include <cstdio>
#include <functional>
using namespace wnn::unicode_escape;
void check(bool ok,const char* why){if(!ok)throw std::runtime_error(why);}
void rejects(const std::function<void()>& f){bool failed=false;try{f();}catch(const std::exception&){failed=true;}check(failed,"invalid input accepted");}
int main(){try{
    const auto ivs=decode(L"<TUE1>榊<U+E0100>原</TUE1>",true);
    const auto supplementary=decode(L"<TUE1><U+20BB7>野</TUE1>",true);
    check(count(ivs)==3&&count(supplementary)==2,"Unicode scalar counts");
    check(encode(ivs)==L"<TUE1>榊<U+E0100>原</TUE1>","IVS canonical storage");
    check(encode(supplementary)==L"<TUE1><U+20BB7>野</TUE1>","supplementary storage");
    for(auto text:{std::wstring(L"普通の語"),ivs,supplementary,std::wstring(L"<U+20BB7>"),std::wstring(L"<TUE1><U+20BB7></TUE1>"),decode(L"<TUE1><U+1F600></TUE1>")})
        check(decode(encode(text),true)==text,"roundtrip without rescanning");
    check(encode(L">")==L">"&&encode(L"<")==L"<TUE1><U+003C></TUE1>","literal delimiters");
    check(decode(L"<U+20BB7>")==L"<U+20BB7>"&&decode(L"<TUE2><U+20BB7></TUE2>")==L"<TUE2><U+20BB7></TUE2>","unknown and bare syntax preserved");
    for(auto bad:{L"<TUE1><U+020BB7></TUE1>",L"<TUE1><U+20bb7></TUE1>",L"<TUE1><U+D800></TUE1>",L"<TUE1><U+0000></TUE1>",L"<TUE1><U+110000></TUE1>",L"<TUE1>incomplete",L"<TUE1><TUE1>x</TUE1>"}){
        check(decode(bad)==bad,"malformed syntax retained");rejects([&]{decode(bad,true);});
    }
    check(decode(L"<TUE1><bad></TUE1><TUE1><U+20BB7>野</TUE1>")==L"<TUE1><bad></TUE1>"+supplementary,"valid frame after malformed");
    check(encode(std::wstring(255,L'a')).size()==255,"input at limit");
    rejects([]{encode(std::wstring(256,L'a'));});rejects([]{encode(L"<",19);});
    for(auto bad:{std::wstring(1,0),std::wstring(1,0x7f),std::wstring(1,0x85),std::wstring(1,0xd800),std::wstring(1,0xdc00)})rejects([&]{encode(bad);});
    for(const auto& pair:wnn_euc_unicode){
        wchar_t original=pair.key,decoded[2];unsigned short stored[2];
        check(wnn_encode_reading(&original,1,stored,2)&&stored[0]==pair.value,"EUC encode table");
        check(wnn_decode_text(stored,decoded,2)==1&&decoded[0]==original,"EUC decode table");
    }
    check(next(ivs,0)==ivs.size()-1&&previous(ivs,ivs.size()-1)==0,"base and IVS caret unit");
    check(next(supplementary,0)==supplementary.size()-1,"surrogate pair caret unit");
    auto snap=std::make_shared<wnn::session::Snapshot>();snap->generation=9;
    wnn::session::Segment segment;segment.reading_length=3;segment.selected=1;
    const auto saved=encode(supplementary);
    segment.candidates={{7,100,saved},{8,101,saved},{9,102,supplementary}};
    snap->segments.push_back(segment);auto view=wnn::session::make_view(snap);
    check(view&&view->choices[0].size()==2&&view->choices[0][0]==supplementary&&view->choices[0][1]==supplementary,"decode after raw-identity deduplication");
    check(snap->segments[0].candidates[0].text==saved&&view->slots[0][0]==1&&view->slots[0][1]==2,"storage and selected IDs unchanged");
    check(view->selection({0})->at(0)==1&&snap->segments[0].candidates[1].dictionary==8,"learning original selected candidate");
    wnn::Model model;model.reading=L"よしの";check(model.load(view->choices,view->selected,view->reading_lengths),"load Unicode display view");
    check(model.text()==supplementary&&model.span(0).second==supplementary.size(),"UTF-16 display span");
    model.apply(wnn::Action::right);check(model.cursor==supplementary.size()-1,"converted character motion");
    check(model.commit_all()==supplementary,"Unicode commit");
    model.reading=L"よしの";model.load(view->choices,view->selected,view->reading_lengths);model.apply(wnn::Action::cancel);
    check(model.text()==L"よしの"&&model.cursor==3,"cancel original reading");
    check(wnn::registration::valid_text(supplementary,true)&&wnn::registration::storage_surface(supplementary)==saved,"Unicode registration surface");
    auto bytes=wnn::registration::request(0,1,L"よしの",supplementary);wnn::registration::Reader reader{bytes};reader.number();reader.number();reader.string();
    check(reader.string()==supplementary,"UI wire retains original surface");
    rejects([]{wnn::registration::storage_surface(std::wstring(128,L'<'));});
    std::puts("UNICODE_ESCAPE_OK codec/EUC-13104/UTF16/view/identity/commit/cancel/registration synthetic_only");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}}
