// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#include <richedit.h>
#include <commctrl.h>
#include <richole.h>
#include <tom.h>
#include <wrl/client.h>
#include <functional>
#include <algorithm>
#include <climits>
#include "native_line_plan.h"
namespace wnn::native_line {
struct Snapshot {std::wstring text;DWORD first=0,last=0;size_t active=0;bool rich=false;};
inline bool scope(HWND window,HWND owner){
    DWORD pid=0;
    return window&&owner&&GetForegroundWindow()==owner&&GetFocus()==window&&IsWindowEnabled(window)
        &&GetAncestor(window,GA_ROOT)==owner&&IsWindowUnicode(window)
        &&GetWindowThreadProcessId(window,&pid)==GetCurrentThreadId()&&pid==GetCurrentProcessId();
}
inline bool kind(HWND window,bool& rich){
    wchar_t name[32]{};GetClassNameW(window,name,32);
    rich=!_wcsicmp(name,L"RichEdit50W")||!_wcsicmp(name,L"RichEdit20W");
    if(!rich&&_wcsicmp(name,L"Edit"))return false;
    const auto style=GetWindowLongPtrW(window,GWL_STYLE);
    return !(style&(ES_READONLY|ES_PASSWORD));
}
inline LRESULT length(HWND window,bool rich){
    if(!rich)return SendMessageW(window,WM_GETTEXTLENGTH,0,0);
    GETTEXTLENGTHEX query{GTL_PRECISE|GTL_NUMCHARS,1200};
    return SendMessageW(window,EM_GETTEXTLENGTHEX,reinterpret_cast<WPARAM>(&query),0);
}
inline bool active_side(HWND window,const Snapshot& state,size_t& active){
    if(state.first==state.last){active=state.last;return true;}
    if(!state.rich){
        // Win10 1809以降の標準EDIT。古いOSで未対応メッセージの0を誤認しない。
        using VersionFn=LONG(WINAPI*)(OSVERSIONINFOW*);
        const auto version_fn=reinterpret_cast<VersionFn>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"RtlGetVersion"));
        OSVERSIONINFOW version{sizeof(version)};
        if(!version_fn||version_fn(&version)!=0||version.dwMajorVersion<10
            ||(version.dwMajorVersion==10&&version.dwBuildNumber<17763))return false;
        const auto index=SendMessageW(window,EM_GETCARETINDEX,0,0);
        // 未対応の古いEDITも0を返す。選択中の0は区別できないので推測しない。
        if(index<=0||(index!=state.first&&index!=state.last))return false;
        active=static_cast<size_t>(index);return true;
    }
    Microsoft::WRL::ComPtr<IRichEditOle> object;
    if(!SendMessageW(window,EM_GETOLEINTERFACE,0,reinterpret_cast<LPARAM>(object.GetAddressOf()))||!object)return false;
    Microsoft::WRL::ComPtr<ITextDocument> document;Microsoft::WRL::ComPtr<ITextSelection> selection;
    if(FAILED(object.As(&document))||FAILED(document->GetSelection(&selection))||!selection)return false;
    long first=0,last=0,flags=0;
    if(FAILED(selection->GetStart(&first))||FAILED(selection->GetEnd(&last))||FAILED(selection->GetFlags(&flags))
        ||first<0||last<0||static_cast<DWORD>(first)!=state.first||static_cast<DWORD>(last)!=state.last)return false;
    active=(flags&tomSelStartActive)?state.first:state.last;return true;
}
inline HRESULT read(HWND window,HWND owner,Snapshot& out){
    if(!scope(window,owner)||!kind(window,out.rich))return E_ACCESSDENIED;
    const auto size=length(window,out.rich);
    if(size<0||size>static_cast<LRESULT>(document_limit))return E_FAIL;
    SendMessageW(window,EM_GETSEL,reinterpret_cast<WPARAM>(&out.first),reinterpret_cast<LPARAM>(&out.last));
    if(out.first>out.last||out.last>static_cast<DWORD>(size))return E_FAIL;
    out.text.assign(static_cast<size_t>(size)+1,L'\0');
    LRESULT got;
    if(out.rich){
        GETTEXTEX query{static_cast<DWORD>(out.text.size()*sizeof(wchar_t)),GT_RAWTEXT,1200,nullptr,nullptr};
        got=SendMessageW(window,EM_GETTEXTEX,reinterpret_cast<WPARAM>(&query),reinterpret_cast<LPARAM>(out.text.data()));
    }else got=SendMessageW(window,WM_GETTEXT,out.text.size(),reinterpret_cast<LPARAM>(out.text.data()));
    if(got!=size||out.text[static_cast<size_t>(size)]!=L'\0')return E_FAIL;
    out.text.resize(static_cast<size_t>(size));
    if(out.text.find(L'\0')!=std::wstring::npos)return E_FAIL;
    // RichEditの表/オブジェクト等を通常テキストとして切り取らない。
    if(out.rich&&out.text.find_first_of(L"\x0007\xfffc\xfdd0\xfdee\xfddf")!=std::wstring::npos)return E_NOTIMPL;
    if(!active_side(window,out,out.active))return E_FAIL;
    DWORD first=0,last=0;
    SendMessageW(window,EM_GETSEL,reinterpret_cast<WPARAM>(&first),reinterpret_cast<LPARAM>(&last));
    return scope(window,owner)&&first==out.first&&last==out.last&&length(window,out.rich)==size?S_OK:E_FAIL;
}
inline bool selected(HWND window,size_t first,size_t last){
    DWORD a=0,b=0;SendMessageW(window,EM_GETSEL,reinterpret_cast<WPARAM>(&a),reinterpret_cast<LPARAM>(&b));
    return a==std::min(first,last)&&b==std::max(first,last);
}
inline HRESULT apply(HWND owner,HWND view,line::Command command,const std::function<bool(const std::wstring&)>& save){
    const auto window=GetFocus();
    if(!view||(window!=view&&!IsChild(view,window)))return E_ACCESSDENIED;
    Snapshot state;auto hr=read(window,owner,state);if(hr!=S_OK)return hr;
    Plan target;const auto result=plan(state.text,state.first,state.last,state.active,command,target);
    if(result==Result::unsupported)return E_FAIL;
    if(result==Result::no_change)return S_FALSE;
    if(command==line::Command::kill){
        auto copied=state.text.substr(target.erase_start,target.erase_count);
        if(state.rich){
            std::wstring normal;
            for(size_t i=0;i<copied.size();++i){normal+=copied[i];if(copied[i]==L'\r'&&(i+1==copied.size()||copied[i+1]!=L'\n'))normal+=L'\n';}
            copied=std::move(normal);
        }
        if(!save(copied))return E_FAIL;
        // clipboard処理中にフォーカスや本文が変わったら削除しない。
        Snapshot again;hr=read(window,owner,again);
        if(hr!=S_OK||again.text!=state.text||again.first!=state.first||again.last!=state.last||again.active!=state.active)return E_FAIL;
        SendMessageW(window,EM_SETSEL,target.erase_start,target.erase_start+target.erase_count);
        if(!scope(window,owner)||!selected(window,target.erase_start,target.erase_start+target.erase_count))return E_FAIL;
        SendMessageW(window,EM_REPLACESEL,TRUE,reinterpret_cast<LPARAM>(L""));
        if(length(window,state.rich)!=static_cast<LRESULT>(state.text.size()-target.erase_count)
            ||!selected(window,target.erase_start,target.erase_start))return E_FAIL;
    }else{
        if(!scope(window,owner))return E_ACCESSDENIED;
        SendMessageW(window,EM_SETSEL,target.anchor,target.active);
        if(!selected(window,target.anchor,target.active))return E_FAIL;
    }
    SendMessageW(window,EM_SCROLLCARET,0,0);return S_OK;
}
}
