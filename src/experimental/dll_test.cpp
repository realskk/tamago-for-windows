#include "ids.h"
#include "activation_context.h"
#include <msctf.h>
#include <wrl/client.h>
#include <cstdio>
using Microsoft::WRL::ComPtr;
int run() {
    const HMODULE dll = LoadLibraryW(L"wnn_experimental_ime.dll");
    if (!dll) { std::printf("FAIL LoadLibrary %lu\n", GetLastError()); return 1; }
    auto get = reinterpret_cast<HRESULT (WINAPI*)(REFCLSID, REFIID, void**)>(GetProcAddress(dll, "DllGetClassObject"));
    if (!get) return 2;
    ComPtr<IClassFactory> factory;
    if (get(GUID_NULL, IID_PPV_ARGS(&factory)) != CLASS_E_CLASSNOTAVAILABLE || factory) return 3;
    if (FAILED(get(kWnnClsid, IID_PPV_ARGS(&factory)))) return 4;
    ComPtr<ITfTextInputProcessorEx> tip;
    if (FAILED(factory->CreateInstance(nullptr, IID_PPV_ARGS(&tip)))) return 5;
    if (wnn::desktop_activation_context(0) != S_OK) return 12;
    if (wnn::desktop_activation_context(TF_TMF_IMMERSIVEMODE | TF_TMF_CONSOLE) != S_OK) return 13;
    // SSH sessionでは実ThreadMgrを作れないため、起動方針と無効引数を検証する。
    if (wnn::desktop_activation_context(TF_TMF_SECUREMODE) != E_ACCESSDENIED) return 15;
    if (wnn::desktop_activation_context(TF_TMF_UIELEMENTENABLEDONLY) != E_NOTIMPL) return 16;
    if (tip->ActivateEx(nullptr, 1, 0) != E_INVALIDARG) return 17;
    if (tip->Activate(nullptr, TF_CLIENTID_NULL) != E_INVALIDARG) return 18;
    if (!ImpersonateSelf(SecurityIdentification)) return 19;
    const HRESULT impersonated = wnn::desktop_activation_context(0);
    const BOOL reverted = RevertToSelf();
    if (!reverted || SUCCEEDED(impersonated) || wnn::desktop_activation_context(0) != S_OK) { std::printf("FAIL identity token status=0x%08lx reverted=%d\n", impersonated, reverted); return 20; }
    std::puts("ACTIVATION_CONTEXT_OK desktop/immersive allowed; secure/UIElement-only/invalid rejected");
    ComPtr<ITfDisplayAttributeProvider> provider;
    if (FAILED(tip.As(&provider))) return 6;
    ComPtr<IEnumTfDisplayAttributeInfo> iterator;
    if (FAILED(provider->EnumDisplayAttributeInfo(&iterator))) return 7;
    ULONG count = 0;
    for (;;) {
        ComPtr<ITfDisplayAttributeInfo> attribute;
        ULONG fetched = 0;
        HRESULT hr = iterator->Next(1, &attribute, &fetched);
        if (hr == S_FALSE && !fetched) break;
        if (FAILED(hr) || fetched != 1) return 8;
        TF_DISPLAYATTRIBUTE value{};
        if (FAILED(attribute->GetAttributeInfo(&value))) return 9;
        ++count;
    }
    if (count != 3) return 10;
    std::puts("EXPERIMENTAL_DLL_OK attributes=3 (not a TSF input test)");
    return 0;
}
int main() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 11;
    const int result = run();
    CoUninitialize();
    return result;
}
