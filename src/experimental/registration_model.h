// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "session_client.h"
#include "word_registration.h"
#include "registration_settings.h"
#include "unicode_escape.h"
namespace wnn::registration {
constexpr uint32_t metadata=session::registration_metadata,apply=session::registration_apply;
inline bool valid_text(const std::wstring& text,bool surface=false) {
    if(text.empty()||text.size()>WNN_REG_TEXT_LIMIT*2)return false;
    bool meaningful=false;size_t at=0,n=0;
    try {
        while(at<text.size()) {
            auto c=unicode_escape::take(text,at);
            if(!unicode_escape::scalar(c)||++n>WNN_REG_TEXT_LIMIT)return false;
            if(!surface&&(!WNN_EUC_LOOKUP(unicode,c)||c==L' '||c==0x3000))return false;
            if(c!=L' '&&c!=0x3000)meaningful=true;
        }
    }catch(const std::exception&){return false;}
    return meaningful;
}
struct Reader {
    const session::Bytes& bytes;size_t offset=0;
    uint32_t number(){if(bytes.size()-offset<4)throw std::runtime_error("Invalid registration response");uint32_t n;std::memcpy(&n,bytes.data()+offset,4);offset+=4;return n;}
    std::wstring string(){const auto n=number();if(n>256||bytes.size()-offset<n*2)throw std::runtime_error("Invalid registration string");
        std::wstring value(n,0);std::memcpy(value.data(),bytes.data()+offset,n*2);offset+=n*2;return value;}
    void padding(){while(offset<bytes.size()){if(bytes.size()-offset>2||bytes[offset++])throw std::runtime_error("Invalid registration padding");}}
    void end(){if(offset!=bytes.size())throw std::runtime_error("Trailing registration data");}
};
inline void string(session::Bytes& out,const std::wstring& text) {
    session::number(out,static_cast<uint32_t>(text.size()));const auto* p=reinterpret_cast<const BYTE*>(text.data());out.insert(out.end(),p,p+text.size()*2);
}
struct Pos {unsigned parent;std::wstring name;bool category()const{return !name.empty()&&name.back()==L'/';}};
struct Dictionary {std::wstring id;std::vector<Pos> positions;};
using RegistrationMode=registration_settings::Mode;
struct Form {std::vector<Dictionary> dictionaries;unsigned target=0;RegistrationMode mode=RegistrationMode::wnn_sync;};
inline bool sync_target(const Form& form,unsigned target) {
    return target<form.dictionaries.size()&&form.mode==RegistrationMode::wnn_sync&&form.dictionaries[target].id==L"ud";
}
template<class Direct,class Sync>
wnn_registration_result dispatch(RegistrationMode mode,const char* dictionary,Direct direct,Sync sync) {
    if(mode!=RegistrationMode::local&&mode!=RegistrationMode::wnn_sync)throw std::runtime_error("Invalid registration mode");
    // Exactly one path: failure/unknown from Sync is never retried through Direct.
    if(mode==RegistrationMode::wnn_sync&&dictionary&&std::strcmp(dictionary,"ud")==0)return sync();
    return direct();
}
inline Form parse(const session::Bytes& bytes) {
    Reader r{bytes};Form form;if(r.number()!=2)throw std::runtime_error("Invalid registration metadata version");
    auto mode=r.number();if(mode>1)throw std::runtime_error("Invalid registration mode");form.mode=static_cast<RegistrationMode>(mode);auto n=r.number();if(!n||n>64)throw std::runtime_error("No writable dictionary");
    for(unsigned i=0;i<n;i++) {
        Dictionary dictionary;dictionary.id=r.string();
        if(dictionary.id.empty()||dictionary.id.size()>63)throw std::runtime_error("Invalid dictionary id");
        for(const auto& previous:form.dictionaries)if(previous.id==dictionary.id)throw std::runtime_error("Duplicate dictionary id");
        if(dictionary.id==L"ud")form.target=i;
        auto count=r.number();if(!count||count>WNN_REG_POS_LIMIT)throw std::runtime_error("No part of speech");
        for(unsigned j=0;j<count;j++) {
            Pos pos{r.number(),r.string()};
            if(pos.name.empty()||pos.name.size()>127||(pos.parent!=WNN_REG_POS_ROOT&&(pos.parent>=j||!dictionary.positions[pos.parent].category())))throw std::runtime_error("Invalid part of speech tree");
            unsigned depth=0;
            for(auto parent=pos.parent;parent!=WNN_REG_POS_ROOT;parent=dictionary.positions[parent].parent)if(++depth>16)throw std::runtime_error("Part of speech tree too deep");
            for(const auto& previous:dictionary.positions)if(previous.parent==pos.parent&&previous.name==pos.name)throw std::runtime_error("Duplicate part of speech");
            dictionary.positions.push_back(std::move(pos));
        }
        for(unsigned j=0;j<count;j++)if(dictionary.positions[j].category()) {
            bool child=false;for(const auto& pos:dictionary.positions)if(pos.parent==j)child=true;
            if(!child)throw std::runtime_error("Empty part of speech category");
        }
        form.dictionaries.push_back(std::move(dictionary));
    }
    r.end();return form;
}
struct Choice {unsigned index;std::wstring label;};
inline std::vector<Choice> groups(const Dictionary& dictionary) {
    std::vector<Choice> result;
    for(unsigned i=0;i<dictionary.positions.size();i++)if(dictionary.positions[i].parent==WNN_REG_POS_ROOT) {
        auto name=dictionary.positions[i].name;if(dictionary.positions[i].category())name.pop_back();result.push_back({i,std::move(name)});
    }
    return result;
}
inline std::vector<Choice> details(const Dictionary& dictionary,unsigned group) {
    std::vector<Choice> result;
    for(unsigned i=0;i<dictionary.positions.size();i++)if(!dictionary.positions[i].category()) {
        unsigned parent=i;std::wstring label=dictionary.positions[i].name;
        while(parent!=group&&dictionary.positions[parent].parent!=WNN_REG_POS_ROOT) {
            parent=dictionary.positions[parent].parent;
            if(parent!=group){auto name=dictionary.positions[parent].name;name.pop_back();label=name+L" / "+label;}
        }
        if(parent==group)result.push_back({i,std::move(label)});
    }
    return result;
}
// Original Unicode enters this wire. Encoding belongs to the worker, exactly once.
inline std::wstring storage_surface(const std::wstring& original) {
    if(!valid_text(original,true))throw std::runtime_error("Invalid registration surface");
    return unicode_escape::encode(original,WNN_REG_TEXT_LIMIT);
}
inline session::Bytes request(unsigned target,unsigned pos,const std::wstring& reading,const std::wstring& surface) {
    if(!valid_text(reading)||!valid_text(surface,true))return {};
    auto result=session::numbers({target,pos});string(result,reading);string(result,surface);while(result.size()%4)result.push_back(0);return result;
}
// Static synthetic UI fixture; production choices always come from jserver.
inline session::Bytes fixture_metadata(RegistrationMode mode=RegistrationMode::wnn_sync) {
    const Pos nodes[]={
        {WNN_REG_POS_ROOT,L"普通名詞/"},
        {0,L"名詞"},
        {0,L"サ行(する)&名詞"},
        {0,L"一段&名詞"},
        {0,L"形容動詞&名詞"},
        {0,L"数詞"},
        {WNN_REG_POS_ROOT,L"固有名詞/"},
        {6,L"人名"},
        {6,L"地名"},
        {6,L"人名&地名"},
        {6,L"固有名詞"},
        {WNN_REG_POS_ROOT,L"動詞/"},
        {11,L"一段"},
        {11,L"一段&名詞"},
        {11,L"カ行五段"},
        {11,L"ガ行五段"},
        {11,L"サ行五段"},
        {11,L"タ行五段"},
        {11,L"ナ行五段"},
        {11,L"バ行五段"},
        {11,L"マ行五段"},
        {11,L"ラ行五段"},
        {11,L"ワ行五段"},
        {11,L"サ行(する)"},
        {11,L"サ行(する)&名詞"},
        {11,L"ザ行(ずる)"},
        {WNN_REG_POS_ROOT,L"特殊な動詞/"},
        {26,L"カ行(行く)"},
        {26,L"ラ行(下さい)"},
        {26,L"来(こ)"},
        {26,L"来(き)"},
        {26,L"来(く)"},
        {26,L"為(し)"},
        {26,L"為(す)"},
        {26,L"為(せ)"},
        {WNN_REG_POS_ROOT,L"動詞以外の用言/"},
        {35,L"形容詞"},
        {35,L"形容動詞"},
        {35,L"形容動詞&名詞"},
        {35,L"形容動詞(たる)"},
        {WNN_REG_POS_ROOT,L"その他の独立語/"},
        {40,L"副詞"},
        {40,L"連体詞"},
        {40,L"接続詞,感動詞"},
        {WNN_REG_POS_ROOT,L"接頭語,接尾語/"},
        {44,L"接頭語"},
        {44,L"接尾語"},
        {44,L"接尾人名"},
        {44,L"接頭地名"},
        {44,L"接尾地名"},
        {44,L"接頭数詞"},
        {44,L"助数詞"},
        {44,L"接頭助数詞"},
        {44,L"接尾助数詞"},
        {44,L"形容動詞化接尾語"},
        {44,L"サ行(する)&名詞化接尾語"},
        {44,L"接尾動詞"},
        {44,L"形容詞化接尾動詞"},
        {44,L"接頭語(お)"},
        {44,L"接頭語(各)"},
        {WNN_REG_POS_ROOT,L"単漢字"},
        {WNN_REG_POS_ROOT,L"疑似品詞/"},
        {61,L"数字"},
        {61,L"カナ"},
        {61,L"英数"},
        {61,L"記号"},
        {61,L"閉括弧"},
        {61,L"開括弧"},
        {61,L"付属語"},
    };
    auto out=session::numbers({2,static_cast<unsigned>(mode),2});
    for(const auto* id:{L"ud",L"other"}) {
        string(out,id);session::number(out,static_cast<unsigned>(std::size(nodes)));
        for(const auto& node:nodes){session::number(out,node.parent);string(out,node.name);}
    }
    return out;
}
}
