// SPDX-License-Identifier: LGPL-2.1-or-later
#include <windows.h>
namespace {HWND expected_foreground=nullptr;HWND fixture_foreground(){return expected_foreground;}}
#define GetForegroundWindow fixture_foreground
#include "native_line.h"
#undef GetForegroundWindow
#include <cstdio>
#include <stdexcept>
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::wstring content(HWND window,bool rich){
    const auto size=wnn::native_line::length(window,rich);std::wstring out(static_cast<size_t>(size)+1,0);
    if(rich){GETTEXTEX q{static_cast<DWORD>(out.size()*2),GT_RAWTEXT,1200,nullptr,nullptr};SendMessageW(window,EM_GETTEXTEX,reinterpret_cast<WPARAM>(&q),reinterpret_cast<LPARAM>(out.data()));}
    else GetWindowTextW(window,out.data(),static_cast<int>(out.size()));
    out.resize(static_cast<size_t>(size));return out;
}
void reset(HWND window,const wchar_t* text,LONG anchor,LONG active){
    SetWindowTextW(window,text);SetFocus(window);SendMessageW(window,EM_SETSEL,anchor,active);SendMessageW(window,EM_SCROLLCARET,0,0);UpdateWindow(window);
}
void widgets(HWND owner,HWND window,bool rich){
    using wnn::line::Command;using namespace wnn::native_line;
    std::wstring copied;unsigned saves=0;bool allowed=true;
    const auto save=[&](const std::wstring& text){++saves;if(!allowed)return false;copied=text;return true;};
    const auto apply=[&](Command command){return wnn::native_line::apply(owner,window,command,save);};
    reset(window,L"abcde",5,5);
    require(apply(Command::home)==S_OK&&selected(window,0,0),"native home changes actual control");
    require(apply(Command::end)==S_OK&&selected(window,5,5),"native end changes actual control");
    SendMessageW(window,EM_SETSEL,2,2);
    require(apply(Command::kill)==S_OK&&content(window,rich)==L"ab"&&copied==L"cde","native kill changes actual control and saves suffix");
    require(SendMessageW(window,EM_UNDO,0,0)&&content(window,rich)==L"abcde","native kill undo restores text");
    reset(window,L"first\r\nnext",5,5);
    require(apply(Command::kill)==S_OK&&content(window,rich)==L"firstnext"&&copied==L"\r\n","native CRLF joins line and clipboard is Windows newline");
    for(bool reversed:{false,true}){
        reset(window,L"abcde",reversed?3:1,reversed?1:3);
        Snapshot check;const auto checked=read(window,owner,check);
        if(!rich&&checked!=S_OK){
            const auto before=saves;
            require(FAILED(apply(Command::kill))&&content(window,rich)==L"abcde"
                &&selected(window,1,3)&&saves==before,"unknown classic caret side refuses without edits");
            std::puts("NATIVE_LINE_SELECTION_REFUSED classic caret index unavailable");continue;
        }
        require(apply(Command::kill)==S_OK&&content(window,rich)==(reversed?L"a":L"abc")&&copied==(reversed?L"bcde":L"de"),"native active end decides kill origin");
        reset(window,L"abcde",reversed?3:1,reversed?1:3);
        require(apply(Command::home)==S_OK&&selected(window,0,reversed?3:1),"native home retains opposite anchor");
        require(apply(Command::end)==S_OK&&selected(window,reversed?3:1,5),"native end crosses opposite anchor");
        reset(window,L"abcde",reversed?5:1,reversed?1:5);
        require(apply(Command::kill)==(reversed?S_OK:S_FALSE),"native selection ending at document end has correct active side");
    }
    reset(window,L"abcde",2,2);allowed=false;
    require(FAILED(apply(Command::kill))&&content(window,rich)==L"abcde"&&selected(window,2,2),"clipboard failure keeps text and selection");allowed=true;
    reset(window,L"abcde",5,5);const auto before=saves;
    require(apply(Command::kill)==S_FALSE&&saves==before&&content(window,rich)==L"abcde","EOF does not save or delete");
    reset(window,L"first\r\nsecond",rich?8:9,rich?8:9);
    require(apply(Command::home)==S_OK&&selected(window,rich?6:7,rich?6:7),"native CR/CRLF positions stay aligned");
    reset(window,L"abcde",2,2);const auto style=GetWindowLongPtrW(window,GWL_STYLE);
    SendMessageW(window,EM_SETREADONLY,TRUE,0);
    require(FAILED(apply(Command::kill))&&content(window,rich)==L"abcde","readonly control refused");
    SendMessageW(window,EM_SETREADONLY,FALSE,0);
    SetWindowLongPtrW(window,GWL_STYLE,style|ES_PASSWORD);
    require(FAILED(apply(Command::kill))&&saves==before,"password style refused before copying");
    SetWindowLongPtrW(window,GWL_STYLE,style);
    expected_foreground=nullptr;
    require(FAILED(apply(Command::kill))&&content(window,rich)==L"abcde","foreground mismatch refused");expected_foreground=owner;
    SendMessageW(window,EM_SETLIMITTEXT,document_limit+10,0);
    const std::wstring long_text(document_limit+1,L'x');reset(window,long_text.c_str(),0,0);
    require(FAILED(apply(Command::kill))&&content(window,rich)==long_text,"oversized native document refused");
    std::printf("NATIVE_LINE_CONTROL_OK kind=%s home/end/kill/undo/selection/newlines/refusals\n",rich?"richedit":"edit");
}
void plans(){
    using namespace wnn::native_line;using wnn::line::Command;Plan p;
    for(auto separator:{L"\r",L"\n",L"\r\n",L"\u2028",L"\u2029"}){
        const std::wstring text=L"  日本語"+std::wstring(separator)+L"next";
        require(plan(text,4,4,4,Command::home,p)==Result::ready&&p.active==0,"plan before indentation");
        require(plan(text,4,4,4,Command::end,p)==Result::ready&&p.active==5,"plan logical end");
        require(plan(text,5,5,5,Command::kill,p)==Result::ready&&p.erase_count==wcslen(separator),"plan whole newline");
    }
    const std::wstring wrapped(1000,L'あ');
    require(plan(wrapped,400,400,400,Command::home,p)==Result::ready&&p.active==0,"soft wrapping ignored");
    require(plan(wrapped,400,400,400,Command::end,p)==Result::ready&&p.active==1000,"long logical end");
    require(plan(L"a\r\nb",2,2,2,Command::kill,p)==Result::unsupported,"split CRLF refused");
    require(plan(L"\xd83d\xde00",1,1,1,Command::kill,p)==Result::unsupported,"split UTF16 pair refused");
    require(plan(L"abc",1,2,0,Command::kill,p)==Result::unsupported,"unknown active side refused");
    require(plan(std::wstring(document_limit+1,L'x'),0,0,0,Command::kill,p)==Result::unsupported,"plan document bound");
}
}
int main(){
    OleInitialize(nullptr);
    const auto rich=LoadLibraryW(L"Msftedit.dll");HWND owner=nullptr;
    try{
        plans();require(rich!=nullptr,"load rich edit");
        owner=CreateWindowExW(0,L"STATIC",L"Private native line test",WS_OVERLAPPEDWINDOW,0,0,480,240,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        require(owner!=nullptr,"create owner");expected_foreground=owner;ShowWindow(owner,SW_SHOWNOACTIVATE);SetActiveWindow(owner);UpdateWindow(owner);
        for(bool is_rich:{false,true}){
            const auto edit=CreateWindowExW(0,is_rich?MSFTEDIT_CLASS:L"EDIT",L"",WS_CHILD|WS_VISIBLE|WS_VSCROLL|ES_MULTILINE,0,0,400,160,owner,nullptr,GetModuleHandleW(nullptr),nullptr);
            require(edit!=nullptr,"create native control");widgets(owner,edit,is_rich);DestroyWindow(edit);
        }
        DestroyWindow(owner);FreeLibrary(rich);OleUninitialize();std::puts("NATIVE_LINE_OK synthetic_windows no_real_clipboard_no_dictionary");return 0;
    }catch(const std::exception& error){if(owner)DestroyWindow(owner);if(rich)FreeLibrary(rich);OleUninitialize();std::printf("NATIVE_LINE_FAILED %s\n",error.what());return 1;}
}
