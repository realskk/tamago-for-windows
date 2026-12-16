// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#include <string>
#include "learning_setting.h"
namespace wnn::session {
// UIでは呼ばない。時刻だけでなく設定とTSVの全バイトを比較する。
inline bool reuse_read(const std::wstring& path, DWORD limit, std::string& text) {
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    LARGE_INTEGER size{};DWORD got=0;
    const bool length=GetFileSizeEx(file,&size)&&size.QuadPart>0&&size.QuadPart<=limit;
    bool ok=false;
    if(length){text.resize(static_cast<size_t>(size.QuadPart));ok=ReadFile(file,text.data(),static_cast<DWORD>(text.size()),&got,nullptr)&&got==text.size();}
    CloseHandle(file);return ok;
}
inline std::string backend_reuse_key() {
    wchar_t base[32768];const auto n=GetEnvironmentVariableW(L"APPDATA",base,32768);
    if(!n||n>32000)return {};
    const auto folder=std::wstring(base)+L"\\wnn-win-ime\\";
    std::string config,catalog,name;
    if(!reuse_read(folder+L"wnn.conf",65536,config))return {};
    size_t begin=0;
    while(begin<config.size()) {
        auto end=config.find('\n',begin);if(end==std::string::npos)end=config.size();
        auto line=config.substr(begin,end-begin);begin=end+1;
        if(line.size()>=3&&line.compare(0,3,"\xef\xbb\xbf")==0)line.erase(0,3);
        auto trim=[](std::string s){const auto a=s.find_first_not_of(" \t\r");return a==std::string::npos?std::string{}:s.substr(a,s.find_last_not_of(" \t\r")-a+1);};
        const auto eq=line.find('=');
        if(eq!=std::string::npos&&trim(line.substr(0,eq))=="catalog") {
            if(!name.empty())return {};
            name=trim(line.substr(eq+1));
        }
    }
    if(name.empty()||name.size()>=128||name=="."||name=="..")return {};
    for(auto c:name)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='_'||c=='-'))return {};
    if(!reuse_read(folder+std::wstring(name.begin(),name.end()),262144,catalog))return {};
    // 各要素の境界を固定し、配置変更と学習設定も区別する。
    std::string result(reinterpret_cast<const char*>(folder.data()),folder.size()*sizeof(wchar_t));
    result.push_back('\0');result+=config;result.push_back('\0');result+=catalog;
    result.push_back('\0');result.push_back(wnn_learning_setting()?'1':'0');return result;
}
}
