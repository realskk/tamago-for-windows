#include <windows.h>
#include <msctf.h>
#include <textstor.h>
#include <wrl/client.h>
#include <cstdio>
#include <cwchar>
#include "experimental/ids.h"
using Microsoft::WRL::ComPtr;
// 入力は行わず、Terminalと同じITfContextOwner方式で実ウィンドウを関連付ける。
class FocusOwner final : public ITfContextOwner, public ITfContextOwnerCompositionSink {
    ULONG references_=1;
    HWND window_;
    bool transitory_;
public:
    FocusOwner(HWND window, bool transitory):window_(window),transitory_(transitory){}
    STDMETHODIMP QueryInterface(REFIID iid,void** value) override {
        if(!value)return E_INVALIDARG;
        *value=nullptr;
        if(iid==IID_IUnknown || iid==IID_ITfContextOwner)*value=static_cast<ITfContextOwner*>(this);
        else if(iid==IID_ITfContextOwnerCompositionSink)*value=static_cast<ITfContextOwnerCompositionSink*>(this);
        else return E_NOINTERFACE;
        AddRef();return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override{return ++references_;}
    STDMETHODIMP_(ULONG) Release() override{ULONG n=--references_;if(!n)delete this;return n;}
    STDMETHODIMP GetACPFromPoint(const POINT*,DWORD,LONG* acp) override {if(!acp)return E_INVALIDARG;*acp=0;return S_OK;}
    STDMETHODIMP GetTextExt(LONG,LONG,RECT* rect,BOOL* clipped) override {
        if(!rect||!clipped)return E_INVALIDARG;
        *clipped=FALSE;GetWindowRect(window_,rect);rect->right=rect->left+1;return S_OK;
    }
    STDMETHODIMP GetScreenExt(RECT* rect) override {if(!rect)return E_INVALIDARG;GetWindowRect(window_,rect);return S_OK;}
    STDMETHODIMP GetStatus(TF_STATUS* status) override {if(!status)return E_INVALIDARG;*status={};if(transitory_)status->dwStaticFlags=TS_SS_TRANSITORY|TS_SS_NOHIDDENTEXT;return S_OK;}
    STDMETHODIMP GetWnd(HWND* window) override {if(!window)return E_INVALIDARG;*window=window_;return S_OK;}
    STDMETHODIMP GetAttribute(REFGUID,VARIANT* value) override {if(!value)return E_INVALIDARG;VariantInit(value);return S_OK;}
    STDMETHODIMP OnStartComposition(ITfCompositionView*,BOOL* accepted) override {if(!accepted)return E_INVALIDARG;*accepted=FALSE;return S_OK;}
    STDMETHODIMP OnUpdateComposition(ITfCompositionView*,ITfRange*) override {return S_OK;}
    STDMETHODIMP OnEndComposition(ITfCompositionView*) override {return S_OK;}
};

int check(DWORD flags, const wchar_t* path, bool automatic, bool transitory) {
    const HWND original_foreground=GetForegroundWindow();
    const HINSTANCE instance=GetModuleHandleW(nullptr);
    WNDCLASSW window_class{};window_class.lpfnWndProc=DefWindowProcW;window_class.hInstance=instance;
    window_class.lpszClassName=L"WnnTsfActivationProbe";
    if(!RegisterClassW(&window_class))return 8;
    const HWND window=CreateWindowExW(0,window_class.lpszClassName,L"Wnn TSF activation check (closes automatically)",
        WS_OVERLAPPEDWINDOW,100,100,600,140,nullptr,nullptr,instance,nullptr);
    if(!window)return 9;
    ComPtr<ITfThreadMgrEx> manager;
    HRESULT hr=CoCreateInstance(CLSID_TF_ThreadMgr,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&manager));
    std::printf("CREATE_THREAD hr=0x%08lx\n",hr);
    if(FAILED(hr)) return 1;
    TfClientId client=TF_CLIENTID_NULL;
    hr=manager->ActivateEx(&client, flags);
    std::printf("THREAD flags=0x%08lx hr=0x%08lx client=%lu\n",flags,hr,client);
    if(FAILED(hr))return 2;
    DWORD active=0;manager->GetActiveFlags(&active);
    if(automatic) {
        ComPtr<ITfInputProcessorProfileMgr> profiles;
        hr=CoCreateInstance(CLSID_TF_InputProcessorProfiles,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&profiles));
        if(SUCCEEDED(hr))hr=profiles->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR,kWnnLang,kWnnClsid,kWnnProfile,nullptr,TF_IPPMF_FORPROCESS);
        std::printf("PROFILE_PROCESS_ONLY hr=0x%08lx\n",hr);
        ComPtr<ITfDocumentMgr> document;
        ComPtr<ITfContext> context;
        ComPtr<ITfDocumentMgr> previous;
        manager->GetFocus(&previous);
        TfEditCookie cookie=0;
        ComPtr<FocusOwner> owner;owner.Attach(new FocusOwner(window,transitory));
        ComPtr<ITfSource> source;
        DWORD owner_cookie=TF_INVALID_COOKIE;
        HRESULT focused=manager->CreateDocumentMgr(&document);
        if(SUCCEEDED(focused))focused=document->CreateContext(client,0,static_cast<ITfContextOwnerCompositionSink*>(owner.Get()),&context,&cookie);
        if(SUCCEEDED(focused))focused=context.As(&source);
        if(SUCCEEDED(focused))focused=source->AdviseSink(IID_ITfContextOwner,static_cast<ITfContextOwner*>(owner.Get()),&owner_cookie);
        if(SUCCEEDED(focused))focused=document->Push(context.Get());
        ComPtr<ITfDocumentMgr> old_association;
        if(SUCCEEDED(focused))focused=manager->AssociateFocus(window,document.Get(),&old_association);
        if(SUCCEEDED(focused))focused=manager->SetFocus(document.Get());
        std::printf("DOCUMENT_FOCUS hr=0x%08lx\n",focused);
        TF_STATUS document_status{};
        const HRESULT status_result=context?context->GetStatus(&document_status):E_FAIL;
        std::printf("DOCUMENT_STATUS hr=0x%08lx static=0x%08lx dynamic=0x%08lx transitory_requested=%d\n",
            status_result,document_status.dwStaticFlags,document_status.dwDynamicFlags,transitory);
        if(SUCCEEDED(focused) && profiles) {
            hr=profiles->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR,kWnnLang,kWnnClsid,kWnnProfile,nullptr,TF_IPPMF_FORPROCESS);
            std::printf("PROFILE_AFTER_FOCUS hr=0x%08lx\n",hr);
        }
        ShowWindow(window,SW_SHOW);
        const BOOL requested_foreground=SetForegroundWindow(window);
        SetFocus(window);
        MSG msg{};
        const auto until=GetTickCount64()+1200;
        while(GetTickCount64()<until){while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}Sleep(10);}
        DWORD foreground_thread=GetWindowThreadProcessId(GetForegroundWindow(),nullptr);
        std::printf("WINDOW_FOCUS requested=%d foreground_thread_matches=%d keyboard_focus_matches=%d\n",
            requested_foreground,foreground_thread==GetCurrentThreadId(),::GetFocus()==window);
        DWORD active_after=0;manager->GetActiveFlags(&active_after);
        std::printf("THREAD_FLAGS_AFTER_WINDOW=0x%08lx\n",active_after);
        TF_INPUTPROCESSORPROFILE selected{};
        HRESULT selection=profiles?profiles->GetActiveProfile(GUID_TFCAT_TIP_KEYBOARD,&selected):E_FAIL;
        std::printf("ACTIVE_PROFILE hr=0x%08lx is_wnn=%d caps=0x%08lx\n",selection,SUCCEEDED(selection)&&IsEqualGUID(selected.clsid,kWnnClsid),selected.dwCaps);
        ComPtr<ITfDocumentMgr> current;
        HRESULT focus_result=manager->GetFocus(&current);
        std::printf("DOCUMENT_CURRENT hr=0x%08lx matches=%d\n",focus_result,current.Get()==document.Get());
        std::printf("PROFILE_MODULE_LOADED=%d (document focus; not a keyboard test)\n",GetModuleHandleW(L"wnn_experimental_ime.dll")?1:0);
        manager->SetFocus(previous.Get());
        ComPtr<ITfDocumentMgr> detached;
        manager->AssociateFocus(window,old_association.Get(),&detached);
        if(source && owner_cookie!=TF_INVALID_COOKIE)source->UnadviseSink(owner_cookie);
        if(document)document->Pop(TF_POPF_ALL);
        DestroyWindow(window);
        if(IsWindow(original_foreground))SetForegroundWindow(original_foreground);
        manager->Deactivate();
        if(foreground_thread!=GetCurrentThreadId())return 77;
        return FAILED(hr)||FAILED(focused)?7:0;
    }
    HMODULE module=LoadLibraryExW(path,nullptr,LOAD_WITH_ALTERED_SEARCH_PATH);
    if(!module){std::printf("LOAD error=%lu\n",GetLastError());manager->Deactivate();return 3;}
    auto get=reinterpret_cast<HRESULT(WINAPI*)(REFCLSID,REFIID,void**)>(GetProcAddress(module,"DllGetClassObject"));
    int result=0;
    {
        ComPtr<IClassFactory> factory;
        ComPtr<ITfTextInputProcessorEx> tip;
        hr=get?get(kWnnClsid,IID_PPV_ARGS(&factory)):E_FAIL;
        if(SUCCEEDED(hr))hr=factory->CreateInstance(nullptr,IID_PPV_ARGS(&tip));
        if(SUCCEEDED(hr))hr=tip->ActivateEx(manager.Get(),client,active);
        std::printf("DIRECT_TIP active=0x%08lx hr=0x%08lx\n",active,hr);
        if(FAILED(hr))result=4;
        else {HRESULT stopped=tip->Deactivate();std::printf("DEACTIVATE hr=0x%08lx\n",stopped);if(FAILED(stopped))result=5;}
    }
    DestroyWindow(window);
    manager->Deactivate();
    // libIME2 can retain process-wide resources; keep the module loaded until process exit.
    return result;
}
int wmain(int argc,wchar_t**argv){
    if(argc!=4)return 64;
    DWORD flags=wcstoul(argv[1],nullptr,0);
    if(FAILED(CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED)))return 6;
    const bool transitory=wcscmp(argv[3],L"transitory")==0;
    int result=check(flags,argv[2],wcscmp(argv[3],L"auto")==0 || transitory,transitory);
    CoUninitialize();return result;
}
