// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone plain-text adaptation of GNU Emacs word-motion semantics.
// See provenance.json and COPYING.txt; not linked into the IME.
#pragma once
#include "word_profile.h"
#include <algorithm>
#include <string>
#include <vector>
namespace wnn_word {
constexpr size_t maximum_units=65535;
inline const Property* property(uint32_t scalar){
    if(scalar>0x10ffff||(scalar>=0xd800&&scalar<=0xdfff))return nullptr;
    const auto end=std::end(ranges);
    const auto after=std::upper_bound(std::begin(ranges),end,scalar,
        [](uint32_t cp,const Range& row){return cp<row.first;});
    if(after==std::begin(ranges))return nullptr;
    const auto& row=*(after-1);
    return scalar<=row.last?&properties[row.property]:nullptr;
}
inline bool separated(const Property& left,const Property& right){
    const bool different=left.script!=right.script;
    if(!left.has_categories||!right.has_categories)return different;
    const auto check=[&](const Rule& rule){
        return (!rule.first||((left.categories&rule.first)&&!(right.categories&rule.first)))
            &&(!rule.second||(!(left.categories&rule.second)&&(right.categories&rule.second)));
    };
    if(different){for(const auto& rule:combining)if(check(rule))return false;}
    else {for(const auto& rule:separating)if(check(rule))return true;}
    return different;
}
inline bool destination(const std::u16string& text,size_t origin,int direction,size_t& result){
    if((direction!=1&&direction!=-1)||origin>text.size()||text.size()>maximum_units)return false;
    std::vector<const Property*> chars;std::vector<size_t> units;
    chars.reserve(text.size());units.reserve(text.size()+1);
    for(size_t i=0;i<text.size();){
        units.push_back(i);uint32_t cp=text[i++];
        if(cp>=0xd800&&cp<=0xdbff){
            if(i==text.size()||text[i]<0xdc00||text[i]>0xdfff)return false;
            cp=0x10000+((cp-0xd800)<<10)+(text[i++]-0xdc00);
        }else if(cp>=0xdc00&&cp<=0xdfff)return false;
        const auto p=property(cp);if(!p||p->hook)return false;chars.push_back(p);
    }
    units.push_back(text.size());
    const auto found=std::lower_bound(units.begin(),units.end(),origin);
    if(found==units.end()||*found!=origin)return false;
    size_t at=static_cast<size_t>(found-units.begin());
    if(direction==1){
        while(at<chars.size()&&!chars[at]->word)++at;
        if(at<chars.size()){
            ++at;
            while(at<chars.size()&&chars[at]->word&&!separated(*chars[at-1],*chars[at]))++at;
        }
    }else{
        while(at&&!chars[at-1]->word)--at;
        if(at){
            --at;
            while(at&&chars[at-1]->word&&!separated(*chars[at-1],*chars[at]))--at;
        }
    }
    result=units[at];return true;
}
}
