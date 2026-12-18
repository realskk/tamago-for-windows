// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include "euc_jp_table.h"
namespace wnn::unicode_escape {
inline bool scalar(uint32_t c) {return c>=32 && !(c>=127&&c<=159) && !(c>=0xd800&&c<=0xdfff) && c<=0x10ffff;}
inline bool selector(uint32_t c) {return (c>=0xfe00&&c<=0xfe0f)||(c>=0xe0100&&c<=0xe01ef);}
inline uint32_t take(const std::wstring& s,size_t& at) {
    uint32_t c=static_cast<uint32_t>(s.at(at++));
    if(c>=0xd800&&c<=0xdbff) {
        if(at==s.size())throw std::runtime_error("Unpaired Unicode surrogate");
        auto low=static_cast<uint32_t>(s[at++]);if(low<0xdc00||low>0xdfff)throw std::runtime_error("Unpaired Unicode surrogate");
        c=0x10000+((c-0xd800)<<10)+(low-0xdc00);
    }
    if(c>0x10ffff||(c>=0xd800&&c<=0xdfff))throw std::runtime_error("Invalid Unicode scalar");
    return c;
}
inline void append(std::wstring& s,uint32_t c) {
    if(sizeof(wchar_t)==2&&c>0xffff){c-=0x10000;s+=static_cast<wchar_t>(0xd800+(c>>10));s+=static_cast<wchar_t>(0xdc00+(c&1023));}
    else s+=static_cast<wchar_t>(c);
}
inline size_t count(const std::wstring& s) {size_t at=0,n=0;while(at<s.size()){take(s,at);++n;}return n;}
inline std::wstring token(uint32_t c) {
    std::wstring digits;do {digits.insert(digits.begin(),L"0123456789ABCDEF"[c&15]);c>>=4;}while(c);
    while(digits.size()<4)digits.insert(digits.begin(),L'0');return L"<U+"+digits+L">";
}
inline std::wstring encode(const std::wstring& text,size_t limit=255) {
    std::wstring body;size_t at=0,n=0;bool changed=false;
    while(at<text.size()) {
        const auto c=take(text,at);if(!scalar(c))throw std::runtime_error("Control or invalid Unicode character");
        if(++n>limit)throw std::runtime_error("Unicode word exceeds character limit");
        if(c!=L'<'&&WNN_EUC_LOOKUP(unicode,c))append(body,c);
        else {body+=token(c);changed=true;}
    }
    auto out=changed ? L"<TUE1>"+body+L"</TUE1>" : body;
    if(count(out)>limit)throw std::runtime_error("Escaped word exceeds dictionary limit");return out;
}
inline std::wstring body(const std::wstring& s,size_t at,size_t end) {
    std::wstring out;
    while(at<end) {
        if(s[at]!=L'<'){out+=s[at++];continue;}
        const size_t start=at;if(s.compare(at,3,L"<U+")!=0)throw std::runtime_error("Malformed Unicode escape");
        at+=3;uint32_t value=0;size_t digits=0;
        while(at<end&&s[at]!=L'>') {
            const auto c=s[at++];if(++digits>6)throw std::runtime_error("Long Unicode escape");
            if(c>=L'0'&&c<=L'9')value=(value<<4)+(c-L'0');
            else if(c>=L'A'&&c<=L'F')value=(value<<4)+(c-L'A'+10);
            else throw std::runtime_error("Noncanonical Unicode escape");
        }
        if(at==end||digits<4||!scalar(value))throw std::runtime_error("Invalid Unicode escape scalar");
        ++at;if(s.substr(start,at-start)!=token(value))throw std::runtime_error("Noncanonical Unicode escape");
        append(out,value);
    }
    return out;
}
inline std::wstring decode(const std::wstring& text,bool strict=false) {
    std::wstring out;size_t at=0;
    for(;;) {
        auto start=text.find(L"<TUE1>",at);
        if(start==std::wstring::npos){out+=text.substr(at);break;}
        out+=text.substr(at,start-at);auto end=text.find(L"</TUE1>",start+6);
        if(end==std::wstring::npos){if(strict)throw std::runtime_error("Unclosed Unicode frame");out+=text.substr(start);break;}
        try {out+=body(text,start+6,end);}catch(const std::runtime_error&){if(strict)throw;out+=text.substr(start,end+7-start);}
        at=end+7;
    }
    return out;
}
inline size_t next(const std::wstring& text,size_t at) {
    if(at>=text.size())return text.size();take(text,at);
    while(at<text.size()){size_t end=at;if(!selector(take(text,end)))break;at=end;}return at;
}
inline size_t previous(const std::wstring& text,size_t at) {
    size_t last=0,pos=0;while(pos<at){last=pos;pos=next(text,pos);}return last;
}
inline size_t floor(const std::wstring& text,size_t at) {
    size_t pos=0;while(pos<text.size()){auto end=next(text,pos);if(end>at)break;pos=end;}return pos;
}
}
