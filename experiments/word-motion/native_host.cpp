// SPDX-License-Identifier: GPL-3.0-or-later
// Private word-motion pilot. GPL research engine plus LGPL native-control adapter.
#include <windows.h>
#include <msctf.h>
#include <imm.h>
#include <wrl/client.h>
#ifdef WNN_WORD_MOTION_TEST
namespace {HWND fixture_owner=nullptr;HWND fixture_foreground(){return fixture_owner;}}
#define GetForegroundWindow fixture_foreground
#endif
#include "../../src/experimental/native_line.h"
#ifdef WNN_WORD_MOTION_TEST
#undef GetForegroundWindow
#endif
#include "word_core.h"
#include <cstdio>
#include <stdexcept>
using Microsoft::WRL::ComPtr;
namespace {
HWND fields[2]{},labels[2]{},explanation=nullptr,status_line=nullptr;
ComPtr<ITfThreadMgr> manager;
struct FieldState {bool composition=false,alt_used=false;};
FieldState field_state[2];
enum class Composition { clear, active, unknown };
Composition composition(HWND window,const FieldState& state){
    if(state.composition)return Composition::active;
    // A native IME composition is another explicit veto, independent of TSF.
    const auto context=ImmGetContext(window);
    if(context){const auto bytes=ImmGetCompositionStringW(context,GCS_COMPSTR,nullptr,0);ImmReleaseContext(window,context);if(bytes>0)return Composition::active;}
    if(!manager)return Composition::unknown;
    ComPtr<ITfDocumentMgr> document;ComPtr<ITfContext> edit;
    ComPtr<ITfContextComposition> compositions;ComPtr<IEnumITfCompositionView> views;ComPtr<ITfCompositionView> first;
    if(manager->GetFocus(&document)!=S_OK||!document||document->GetTop(&edit)!=S_OK||!edit
        ||FAILED(edit.As(&compositions))||compositions->EnumCompositions(&views)!=S_OK||!views)return Composition::unknown;
    ULONG fetched=0;const auto result=views->Next(1,&first,&fetched);
    if(FAILED(result))return Composition::unknown;
    return fetched?Composition::active:Composition::clear;
}
HRESULT move_control(HWND window,HWND owner,int direction,Composition composing){
    using namespace wnn::native_line;
    if(composing!=Composition::clear)return E_ACCESSDENIED;
    Snapshot before;auto result=read(window,owner,before);if(result!=S_OK)return result;
    std::u16string text;for(wchar_t unit:before.text)text.push_back(static_cast<char16_t>(unit));
    size_t target=0;
    if(!wnn_word::destination(text,before.active,direction,target)||!boundary(before.text,target))return E_NOTIMPL;
    if(target==before.active)return S_FALSE;
    const size_t anchor=before.first==before.last?target:(before.active==before.first?before.last:before.first);
    Snapshot current;result=read(window,owner,current);
    if(result!=S_OK||current.text!=before.text||current.first!=before.first||current.last!=before.last||current.active!=before.active)return E_ABORT;
    if(!scope(window,owner))return E_ACCESSDENIED;
    // Only this application's own verified control is ever changed. No SendInput.
    SendMessageW(window,EM_SETSEL,anchor,target);
    if(!scope(window,owner)||!selected(window,anchor,target)||length(window,before.rich)!=static_cast<LRESULT>(before.text.size()))return E_FAIL;
    SendMessageW(window,EM_SCROLLCARET,0,0);return S_OK;
}
void status(HRESULT result){
    if(!status_line)return;
    if(result==S_OK)SetWindowTextW(status_line,L"単語移動しました（本文・選択文字列は記録しません）");
    else if(result==S_FALSE)SetWindowTextW(status_line,L"同じ位置です（文書端など）");
    else SetWindowTextW(status_line,L"移動を見送りました：未確定入力・位置不明・未対応の境界など");
}
LRESULT CALLBACK field_proc(HWND window,UINT message,WPARAM wp,LPARAM lp,UINT_PTR,DWORD_PTR data){
    auto& state=*reinterpret_cast<FieldState*>(data);
    if(message==WM_IME_STARTCOMPOSITION)state.composition=true;
    else if(message==WM_IME_ENDCOMPOSITION)state.composition=false;
    if(message==WM_KILLFOCUS)state.alt_used=false;
    const bool alt=(lp&(1LL<<29))!=0||(GetKeyState(VK_MENU)&0x8000);
    if((message==WM_SYSKEYDOWN||message==WM_KEYDOWN)&&alt&&(wp=='F'||wp=='B')
        &&!(GetKeyState(VK_CONTROL)&0x8000)&&!(GetKeyState(VK_SHIFT)&0x8000)
        &&!(GetKeyState(VK_LWIN)&0x8000)&&!(GetKeyState(VK_RWIN)&0x8000)){
        const auto composing=composition(window,state);
        // Existing IME reading/conversion commands have priority.
        if(composing==Composition::active)return DefSubclassProc(window,message,wp,lp);
        if(composing==Composition::unknown){status(E_ACCESSDENIED);return DefSubclassProc(window,message,wp,lp);}
        state.alt_used=true;
        status(move_control(window,GetAncestor(window,GA_ROOT),wp=='F'?1:-1,composing));return 0;
    }
    if(message==WM_SYSCHAR&&state.alt_used&&(wp=='f'||wp=='F'||wp=='b'||wp=='B'))return 0;
    if((message==WM_SYSKEYUP||message==WM_KEYUP)&&(wp==VK_MENU||wp==VK_LMENU||wp==VK_RMENU)&&state.alt_used){state.alt_used=false;return 0;}
    if(message==WM_NCDESTROY)RemoveWindowSubclass(window,field_proc,1);
    return DefSubclassProc(window,message,wp,lp);
}
void arrange(HWND owner){
    RECT area{};GetClientRect(owner,&area);const int width=std::max(200L,area.right-24),height=std::max(65L,(area.bottom-166)/2);
    MoveWindow(explanation,12,10,width,53,TRUE);
    for(int i=0;i<2;++i){const int top=70+i*(height+26);MoveWindow(labels[i],12,top,width,20,TRUE);MoveWindow(fields[i],12,top+22,width,height,TRUE);}
    MoveWindow(status_line,12,area.bottom-28,width,22,TRUE);
}
LRESULT CALLBACK owner_proc(HWND window,UINT message,WPARAM wp,LPARAM lp){
    if(message==WM_SIZE){arrange(window);return 0;}
    if(message==WM_SETFOCUS&&fields[0]){SetFocus(fields[0]);return 0;}
    if(message==WM_DESTROY){PostQuitMessage(0);return 0;}
    return DefWindowProcW(window,message,wp,lp);
}
#ifdef WNN_WORD_MOTION_TEST
void require(bool ok,const char* note){if(!ok)throw std::runtime_error(note);}
void reset(HWND window,const wchar_t* text,LONG anchor,LONG active){SetWindowTextW(window,text);SetFocus(window);SendMessageW(window,EM_SETSEL,anchor,active);}
void check_field(HWND owner,HWND window,bool rich){
    using namespace wnn::native_line;
    const auto move=[&](int dir){return move_control(window,owner,dir,Composition::clear);};
    reset(window,L"日本語を入力する",0,0);
    require(move(1)==S_OK&&selected(window,4,4),"Japanese first word");
    require(move(1)==S_OK&&selected(window,8,8),"Japanese second word");
    require(move(1)==S_FALSE&&selected(window,8,8),"EOF stops");
    require(move(-1)==S_OK&&selected(window,4,4),"Japanese backward word");
    require(move(-1)==S_OK&&selected(window,0,0),"BOF");
    reset(window,L"abc日本語def123かな",0,0);
    for(size_t target:{3u,6u,12u,14u})require(move(1)==S_OK&&selected(window,target,target),"mixed forward");
    for(size_t target:{12u,6u,3u,0u})require(move(-1)==S_OK&&selected(window,target,target),"mixed backward");
    reset(window,L"abc def",2,2);require(move(1)==S_OK&&selected(window,3,3),"inside word");
    require(move(1)==S_OK&&selected(window,7,7),"skip whitespace");
    reset(window,L"first\r\n\r\nnext",5,5);const size_t end=rich?11:13;
    require(move(1)==S_OK&&selected(window,end,end),"CRLF and blank paragraph");
    reset(window,L"abc def",1,5);
    Snapshot state;
    if(read(window,owner,state)==S_OK){
        require(move(1)==S_OK&&selected(window,1,7),"selection grows at active end");
        require(move(-1)==S_OK&&selected(window,1,4),"selection shrinks at active end");
    }else std::puts("WORD_SELECTION_REFUSED classic caret side unavailable");
    reset(window,L"abc def",6,4);
    if(read(window,owner,state)==S_OK)require(move(-1)==S_OK&&selected(window,0,6),"reverse active end");
    reset(window,L"\xD842\xDFB7野家と心香",0,0);
    require(move(1)==S_OK&&selected(window,5,5),"supplementary UTF16");
    reset(window,L"abc def",0,0);
    require(FAILED(move_control(window,owner,1,Composition::active))&&selected(window,0,0),"active composition not touched");
    require(FAILED(move_control(window,owner,1,Composition::unknown))&&selected(window,0,0),"unknown composition not touched");
    SendMessageW(window,EM_SETREADONLY,TRUE,0);
    require(FAILED(move(1))&&selected(window,0,0),"readonly");SendMessageW(window,EM_SETREADONLY,FALSE,0);
    const auto style=GetWindowLongPtrW(window,GWL_STYLE);SetWindowLongPtrW(window,GWL_STYLE,style|ES_PASSWORD);
    require(FAILED(move(1))&&selected(window,0,0),"password");SetWindowLongPtrW(window,GWL_STYLE,style);
    fixture_owner=nullptr;require(FAILED(move(1))&&selected(window,0,0),"foreign foreground");fixture_owner=owner;
    require(GetWindowTextLengthW(window)==7,"moves never change document");
}
#endif
}
#ifdef WNN_WORD_MOTION_TEST
int main(){
    const auto initialized=OleInitialize(nullptr);HMODULE rich=LoadLibraryW(L"Msftedit.dll");HWND owner=nullptr;
    try{
        require(SUCCEEDED(initialized)&&rich,"initialize controls");
        owner=CreateWindowExW(0,L"STATIC",L"Synthetic word controls",WS_OVERLAPPEDWINDOW,0,0,600,400,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
        require(owner!=nullptr,"owner");fixture_owner=owner;ShowWindow(owner,SW_SHOWNOACTIVATE);SetActiveWindow(owner);
        for(bool is_rich:{false,true}){
            const auto field=CreateWindowExW(0,is_rich?MSFTEDIT_CLASS:L"EDIT",L"",WS_CHILD|WS_VISIBLE|ES_MULTILINE|ES_AUTOVSCROLL,0,0,500,240,owner,nullptr,GetModuleHandleW(nullptr),nullptr);
            require(field!=nullptr,"field");check_field(owner,field,is_rich);DestroyWindow(field);
        }
        DestroyWindow(owner);FreeLibrary(rich);OleUninitialize();std::puts("WORD_CONTROLS_OK synthetic_only no_keys_sent no_dictionary_access");return 0;
    }catch(const std::exception& error){if(owner)DestroyWindow(owner);if(rich)FreeLibrary(rich);if(SUCCEEDED(initialized))OleUninitialize();std::printf("WORD_CONTROLS_FAILED %s\n",error.what());return 1;}
}
#else
int WINAPI wWinMain(HINSTANCE instance,HINSTANCE,PWSTR,int){
    const auto initialized=OleInitialize(nullptr);if(FAILED(initialized))return 1;
    TfClientId client=TF_CLIENTID_NULL;
    if(FAILED(CoCreateInstance(CLSID_TF_ThreadMgr,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&manager)))||FAILED(manager->Activate(&client))){OleUninitialize();return 2;}
    const auto rich=LoadLibraryW(L"Msftedit.dll");if(!rich){manager->Deactivate();manager.Reset();OleUninitialize();return 3;}
    INITCOMMONCONTROLSEX common{sizeof(common),ICC_STANDARD_CLASSES};InitCommonControlsEx(&common);
    WNDCLASSW type{};type.lpfnWndProc=owner_proc;type.hInstance=instance;type.lpszClassName=L"WnnWordMotionPilot";type.hCursor=LoadCursorW(nullptr,IDC_IBEAM);type.hbrBackground=reinterpret_cast<HBRUSH>(COLOR_WINDOW+1);
    RegisterClassW(&type);
    const auto owner=CreateWindowExW(0,type.lpszClassName,L"Tamago 単語移動の試用（このウィンドウ内だけ）",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,850,620,nullptr,nullptr,instance,nullptr);
    if(!owner){FreeLibrary(rich);manager->Deactivate();manager.Reset();OleUninitialize();return 4;}
    explanation=CreateWindowExW(0,L"STATIC",L"確定済み本文で Alt-f / Alt-b：Emacs と同じ単語移動。\n未確定入力中は IME の操作を優先します。この試用は他のアプリに影響しません。",WS_CHILD|WS_VISIBLE,0,0,0,0,owner,nullptr,instance,nullptr);
    status_line=CreateWindowExW(0,L"STATIC",L"先頭へカーソルを置き、Alt-f / Alt-b を試して下さい。",WS_CHILD|WS_VISIBLE,0,0,0,0,owner,nullptr,instance,nullptr);
    const wchar_t* names[]{L"上：通常の EDIT",L"下：RichEdit"};
    const wchar_t* example=L"日本語を入力する\r\nabc日本語def123かな\r\nfoo_bar foo-bar camelCase\r\n";
    for(int i=0;i<2;++i){
        labels[i]=CreateWindowExW(0,L"STATIC",names[i],WS_CHILD|WS_VISIBLE,0,0,0,0,owner,nullptr,instance,nullptr);
        fields[i]=CreateWindowExW(WS_EX_CLIENTEDGE,i?MSFTEDIT_CLASS:L"EDIT",example,WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_VSCROLL|ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN,0,0,0,0,owner,nullptr,instance,nullptr);
        if(!fields[i]){DestroyWindow(owner);FreeLibrary(rich);manager->Deactivate();manager.Reset();OleUninitialize();return 5;}
        SetWindowSubclass(fields[i],field_proc,1,reinterpret_cast<DWORD_PTR>(&field_state[i]));
        SendMessageW(fields[i],EM_SETLIMITTEXT,wnn_word::maximum_units,0);SendMessageW(fields[i],WM_SETFONT,reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)),TRUE);
        SendMessageW(fields[i],EM_SETSEL,0,0);
    }
    arrange(owner);ShowWindow(owner,SW_SHOW);UpdateWindow(owner);SetFocus(fields[0]);
    MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}
    manager->Deactivate();manager.Reset();FreeLibrary(rich);OleUninitialize();return 0;
}
#endif
