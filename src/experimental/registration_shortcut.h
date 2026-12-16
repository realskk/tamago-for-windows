// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <msctf.h>
#include "shortcut_settings.h"
#include "key_input.h"
namespace wnn::registration {
struct Shortcut {
    std::wstring key=L"C-M-d";
    shortcuts::Settings exclusions{shortcuts::terminal|shortcuts::emacs|shortcuts::x_emacs,{}};
    bool enabled=true;
};
inline bool chord(const std::wstring& text,wchar_t& letter,UINT& modifiers) {
    modifiers=0;letter=0;size_t i=0;
    while(i+2<text.size()&&text[i+1]==L'-') {
        UINT flag=text[i]==L'C'?TF_MOD_CONTROL:text[i]==L'M'?TF_MOD_ALT:text[i]==L'S'?TF_MOD_SHIFT:0;
        if(!flag||(modifiers&flag))return false;modifiers|=flag;i+=2;
    }
    if(i+1!=text.size()||text[i]<L'a'||text[i]>L'z'||!(modifiers&TF_MOD_CONTROL)||!(modifiers&(TF_MOD_ALT|TF_MOD_SHIFT)))return false;
    letter=text[i];return true;
}
inline bool valid(const Shortcut& value) {
    wchar_t letter;UINT modifiers;std::vector<std::wstring> names;
    return chord(value.key,letter,modifiers)&&value.exclusions.excluded<=15&&shortcuts::executable_names(value.exclusions.executables,names);
}
inline Shortcut read_shortcut(const wchar_t* path=WNN_LEARNING_KEY) {
    Shortcut out;HKEY key=nullptr;
    if(RegOpenKeyExW(HKEY_CURRENT_USER,path,0,KEY_QUERY_VALUE|KEY_WOW64_64KEY,&key)!=ERROR_SUCCESS)return out;
    DWORD type=0,size=0;auto hr=RegQueryValueExW(key,L"RegistrationShortcut",nullptr,&type,nullptr,&size);
    if(hr==ERROR_FILE_NOT_FOUND){RegCloseKey(key);return out;}
    out.enabled=false;
    if(hr==ERROR_SUCCESS&&type==REG_MULTI_SZ&&size>=10&&size<=10000&&!(size%2)) {
        std::wstring data(size/2,0);
        if(RegQueryValueExW(key,L"RegistrationShortcut",nullptr,&type,reinterpret_cast<BYTE*>(data.data()),&size)==ERROR_SUCCESS&&type==REG_MULTI_SZ&&size==data.size()*2) {
            std::vector<std::wstring> fields;size_t start=0;
            for(unsigned i=0;i<5;i++){auto end=data.find(L'\0',start);if(end==data.npos)break;fields.push_back(data.substr(start,end-start));start=end+1;}
            if(fields.size()==5&&start==data.size()-1&&data.back()==0&&fields[0]==L"1"&&(fields[1]==L"0"||fields[1]==L"1")&&fields[3].size()==1&&fields[3][0]>=L'A'&&fields[3][0]<=L'P') {
                Shortcut candidate;candidate.enabled=fields[1]==L"1";candidate.key=fields[2];candidate.exclusions={static_cast<DWORD>(fields[3][0]-L'A'),fields[4]};
                if(valid(candidate))out=std::move(candidate);
            }
        }
    }
    RegCloseKey(key);return out;
}
inline bool matches(const Shortcut& value,UINT code,LPARAM parameter,const BYTE* state,HKL layout) {
    wchar_t letter;UINT modifiers;
    if(!value.enabled||!chord(value.key,letter,modifiers)||(state[VK_LWIN]&0x80)||(state[VK_RWIN]&0x80)||(state[VK_RMENU]&0x80))return false;
    const UINT pressed=((state[VK_CONTROL]&0x80)?TF_MOD_CONTROL:0)|(alt_down(state,parameter)?TF_MOD_ALT:0)|((state[VK_SHIFT]&0x80)?TF_MOD_SHIFT:0);
    return pressed==modifiers&&shortcut_character(code,parameter,state,layout)==letter;
}
}
