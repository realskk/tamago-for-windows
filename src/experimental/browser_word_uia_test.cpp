// SPDX-License-Identifier: LGPL-2.1-or-later
// Production adapter with a session-0-only private-element/focus fixture.
#define WNN_BROWSER_WORD_FIXTURE
#include "browser_line_worker.cpp"
#include <cstdio>
HWND private_browser(DWORD process){
    struct Search{DWORD process;HWND found=nullptr;} search{process};
    EnumWindows([](HWND window,LPARAM data)->BOOL{
        auto& query=*reinterpret_cast<Search*>(data);DWORD pid=0;wchar_t type[64]{};
        GetWindowThreadProcessId(window,&pid);GetClassNameW(window,type,64);
        if(pid==query.process&&!wcscmp(type,L"Chrome_WidgetWin_1")){query.found=window;return FALSE;}
        return TRUE;
    },reinterpret_cast<LPARAM>(&search));return search.found;
}
int wmain(int argc,wchar_t** argv){
    DWORD session=~DWORD(0);ProcessIdToSessionId(GetCurrentProcessId(),&session);
    if(session!=0||(argc!=5&&argc!=6))return 77;
    const DWORD expected=wcstoul(argv[1],nullptr,10);const int direction=_wtoi(argv[2]);
    const size_t target=wcstoul(argv[3],nullptr,10);const bool refusal=_wtoi(argv[4])!=0;
    const size_t anchor=argc==6?wcstoul(argv[5],nullptr,10):target;
    DWORD pid=0;const auto owner=private_browser(expected);const auto thread=GetWindowThreadProcessId(owner,&pid);
    if(!expected||pid!=expected||!owner)return 65;
    DWORD browser_session=~DWORD(0);if(!ProcessIdToSessionId(expected,&browser_session)||browser_session!=0)return 65;
    if(FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)))return 66;
    struct Apartment{~Apartment(){CoUninitialize();}} apartment;
    using namespace wnn::browser_line;
    Request request{expected,thread,1,owner,owner,nullptr,direction==1?wnn::line::Command::word_forward:wnn::line::Command::word_backward,GetTickCount64()};
    const auto valid=[&]{DWORD now=0;return IsWindow(owner)&&GetWindowThreadProcessId(owner,&now)==thread&&now==expected;};
    uint32_t stage=0;HRESULT result=E_FAIL;Snapshot before,after;
    {
        ComPtr<IUIAutomation> automation;ComPtr<IUIAutomationElement> root,element;ComPtr<IUIAutomationCondition> condition;BString name;
        VARIANT key{};key.vt=VT_BSTR;key.bstrVal=SysAllocString(L"WnnWordFixture");
        if(FAILED(CoCreateInstance(CLSID_CUIAutomation8,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&automation)))
            ||automation->ElementFromHandle(owner,&root)!=S_OK||!root
            ||automation->CreatePropertyCondition(UIA_NamePropertyId,key,&condition)!=S_OK||!condition
            ||root->FindFirst(TreeScope_Descendants,condition.Get(),&element)!=S_OK||!element||element->get_CurrentName(&name.value)!=S_OK
            ||!name.value||wcscmp(name.value,L"WnnWordFixture")){VariantClear(&key);return 67;}
        VariantClear(&key);
        UiaEditor editor(request,valid,stage);editor.test_element(element.Get());result=editor.initialize();
        const bool initialized=result==S_OK;
        if(result==S_OK)result=editor.read(before);
        if(result==S_OK)result=apply_word(editor,request.command,valid,
            [](const std::wstring& text,size_t origin,int dir,size_t& out){return wnn::word_calculator::calculate(text,origin,dir,out);});
        const auto operation_stage=stage;
        const auto read=initialized?editor.read(after):E_FAIL;
        const bool moved=result==S_OK&&read==S_OK&&after.first==std::min(anchor,target)&&after.last==std::max(anchor,target)&&after.active==target&&before.text==after.text;
        const bool refused=refusal&&FAILED(result)&&read==S_OK&&same_span(before,after);
        std::printf("{\"ok\":%s,\"refused\":%s,\"stage\":%u,\"hr\":\"0x%08lx\",\"target\":%zu,\"synthetic_only\":true}\n",moved||refused?"true":"false",refused?"true":"false",operation_stage,static_cast<unsigned long>(result),after.active);
        if(!moved&&!refused){return 1;}
    }
    return 0;
}
