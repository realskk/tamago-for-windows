// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <string>
#include "line_command.h"
namespace wnn::native_line {
constexpr size_t document_limit=65535;
struct Plan {size_t anchor=0,active=0,erase_start=0,erase_count=0;};
enum class Result { ready, no_change, unsupported };
inline bool hard_break(wchar_t ch){return ch==L'\r'||ch==L'\n'||ch==0x2028||ch==0x2029;}
inline bool boundary(const std::wstring& text,size_t pos){
    if(pos>text.size())return false;
    if(!pos||pos==text.size())return true;
    if(text[pos-1]==L'\r'&&text[pos]==L'\n')return false;
    return !(text[pos-1]>=0xd800&&text[pos-1]<=0xdbff&&text[pos]>=0xdc00&&text[pos]<=0xdfff);
}
inline Result plan(const std::wstring& text,size_t first,size_t last,size_t active,line::Command command,Plan& out){
    if(text.size()>document_limit||first>last||last>text.size()||(active!=first&&active!=last)
        ||!boundary(text,first)||!boundary(text,last)||text.find(L'\0')!=std::wstring::npos)return Result::unsupported;
    size_t target=active;
    if(command==line::Command::home){while(target&&!hard_break(text[target-1]))--target;}
    else {while(target<text.size()&&!hard_break(text[target]))++target;}
    if(command==line::Command::kill){
        if(target==active){
            if(target==text.size())return Result::no_change;
            target+=text[target]==L'\r'&&target+1<text.size()&&text[target+1]==L'\n'?2:1;
        }
        out={active,active,active,target-active};
    }else out={first==last?target:(active==first?last:first),target,0,0};
    return Result::ready;
}
}
