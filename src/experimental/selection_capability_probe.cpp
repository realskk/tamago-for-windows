// SPDX-License-Identifier: LGPL-2.1-or-later
#include <cstdio>
#define WNN_SELECTION_CAPABILITY_PROBE
#include "browser_line_worker.cpp"
int wmain(int argc,wchar_t**){
    DWORD session=0;if(argc!=1||!ProcessIdToSessionId(GetCurrentProcessId(),&session)||!session)return 77;
    Sleep(5000);
    using namespace wnn::browser_line;
    const auto owner=GetForegroundWindow();DWORD process=0;
    const auto thread=GetWindowThreadProcessId(owner,&process);
    GUITHREADINFO gui{sizeof(gui)};
    if(!owner||!process||!thread||!browser_process(process)||!GetGUIThreadInfo(thread,&gui)||!gui.hwndFocus){
        std::puts("{\"version\":1,\"browser_focused\":false,\"input_text_recorded\":false,\"selection_changed\":false}");return 0;
    }
    Request request{process,thread,1,owner,gui.hwndFocus,nullptr,wnn::line::Command::home,GetTickCount64()};
    if(FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)))return 66;
    {
        auto valid=[&]{DWORD now=0;GUITHREADINFO current{sizeof(current)};
            return GetForegroundWindow()==owner&&GetWindowThreadProcessId(owner,&now)==thread&&now==process
                &&GetGUIThreadInfo(thread,&current)&&current.hwndFocus==request.focus
                &&GetTickCount64()-request.started<5000;};
        uint32_t stage=0;UiaEditor editor(request,valid,stage);
        const auto result=editor.initialize();editor.capability_report(result);
    }
    CoUninitialize();return 0;
}
