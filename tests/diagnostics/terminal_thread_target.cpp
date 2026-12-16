// 読取フックの別プロセス試験専用。製品用の配布には含めない。
#include <windows.h>
int wmain(int argc,wchar_t**argv){
    if(argc!=2)return 64;
    WNDCLASSW type{};type.lpfnWndProc=DefWindowProcW;type.hInstance=GetModuleHandleW(nullptr);type.lpszClassName=L"WnnThreadProbeTarget";
    if(!RegisterClassW(&type))return 1;
    HWND window=CreateWindowW(type.lpszClassName,L"Wnn diagnostic self-test",WS_OVERLAPPEDWINDOW,0,0,200,100,nullptr,nullptr,type.hInstance,nullptr);
    if(!window)return 2;
    ShowWindow(window,SW_SHOWNOACTIVATE);
    HANDLE ready=CreateFileW(argv[1],GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(ready==INVALID_HANDLE_VALUE)return 3;
    CloseHandle(ready);
    MSG message{};while(GetMessageW(&message,nullptr,0,0)>0){TranslateMessage(&message);DispatchMessageW(&message);}
    return 0;
}
