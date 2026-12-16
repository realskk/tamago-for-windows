// SPDX-License-Identifier: LGPL-2.1-or-later
#include "ids.h"
#include <msctf.h>
#include <wrl/client.h>
#include <cstdio>
#include <filesystem>
#include <string>
using Microsoft::WRL::ComPtr;

namespace {
// COMの32/64ビット登録を分け、併存する他方のDLLを上書きしない。
constexpr REGSAM class_view = sizeof(void*) == 4 ? KEY_WOW64_32KEY : KEY_WOW64_64KEY;
// AppContainerはbroker経由。Secure/UIElement専用環境は起動時に拒否する。
// 独自ブランド/入力モードのタスクバー表示に必要な能力を宣言する。
const GUID categories[] = {GUID_TFCAT_TIP_KEYBOARD, GUID_TFCAT_DISPLAYATTRIBUTEPROVIDER,
                           GUID_TFCAT_TIPCAP_IMMERSIVESUPPORT,
                           GUID_TFCAT_TIPCAP_SYSTRAYSUPPORT};
std::wstring class_key() { return std::wstring(L"Software\\Classes\\CLSID\\") + kWnnClsidText; }
HRESULT registry_string(HKEY key, const wchar_t* name, const wchar_t* value) {
    const auto size = static_cast<DWORD>((wcslen(value) + 1) * sizeof(wchar_t));
    return HRESULT_FROM_WIN32(RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value), size));
}
bool report(const char* action, HRESULT result) {
    std::printf("%s HRESULT=0x%08lx\n", action, static_cast<unsigned long>(result));
    return SUCCEEDED(result);
}
int register_profile(const std::wstring& dll, bool enable_user) {
    // libIME2 の全ユーザー用登録ヘルパーは呼ばない。
    HKEY key = nullptr;
    const auto path = class_key() + L"\\InprocServer32";
    LSTATUS error = RegCreateKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, nullptr, 0, KEY_WRITE | class_view, nullptr, &key, nullptr);
    if (error != ERROR_SUCCESS) return report("Create COM key", HRESULT_FROM_WIN32(error)) ? 0 : 1;
    HRESULT hr = registry_string(key, nullptr, dll.c_str());
    if (SUCCEEDED(hr)) hr = registry_string(key, L"ThreadingModel", L"Apartment");
    RegCloseKey(key);
    if (!report("COM registration", hr)) return 1;
    ComPtr<ITfInputProcessorProfiles> profiles;
    hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&profiles));
    if (!report("Create profiles", hr)) return 1;
    if (!report("Register TIP", profiles->Register(kWnnClsid))) return 1;
    ComPtr<ITfInputProcessorProfileMgr> profile_manager;
    if (!report("Create profile manager", profiles.As(&profile_manager))) return 1;
    // Windowsの入力インジケーターは旧AddLanguageProfileだけではなく、
    // RegisterProfileで登録する。Microsoft SampleIMEと同じく負のresource ID。
    // resource 101はassets/icon/tamago.rc.inで埋め込んでいる。
    if (!report("Register profile", profile_manager->RegisterProfile(kWnnClsid, kWnnLang, kWnnProfile,
        kWnnName, static_cast<ULONG>(wcslen(kWnnName)), dll.c_str(), static_cast<ULONG>(dll.size()),
        static_cast<ULONG>(-101), nullptr, 0, FALSE, 0))) return 1;
    if (enable_user && !report("Enable profile for current user", profiles->EnableLanguageProfile(kWnnClsid, kWnnLang, kWnnProfile, TRUE))) return 1;
    ComPtr<ITfCategoryMgr> manager;
    if (!report("Create categories", CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&manager)))) return 1;
    for (const auto& category : categories) {
        if (!report("Register category", manager->RegisterCategory(kWnnClsid, category, kWnnClsid))) return 1;
    }
    std::puts("EXPERIMENTAL_IME_REGISTERED (default input method unchanged)");
    return 0;
}
int remove_com() {
    HKEY classes = nullptr;
    auto result = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Software\\Classes\\CLSID", 0,
                                 KEY_WRITE | KEY_READ | class_view, &classes);
    if (result == ERROR_SUCCESS) {
        result = RegDeleteTreeW(classes, kWnnClsidText);
        RegCloseKey(classes);
    }
    return report("Remove architecture COM key", (result == ERROR_FILE_NOT_FOUND) ? S_OK : HRESULT_FROM_WIN32(result)) ? 0 : 1;
}
int unregister_profile() {
    bool ok = true;
    ComPtr<ITfCategoryMgr> manager;
    HRESULT hr = CoCreateInstance(CLSID_TF_CategoryMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&manager));
    if (SUCCEEDED(hr)) {
        for (const auto& category : categories) {
            const auto result = manager->UnregisterCategory(kWnnClsid, category, kWnnClsid);
            ok = report("Remove category", result) && ok;
        }
    } else { report("Create categories", hr); ok = false; }
    ComPtr<ITfInputProcessorProfiles> profiles;
    hr = CoCreateInstance(CLSID_TF_InputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&profiles));
    if (SUCCEEDED(hr)) {
        hr = profiles->Unregister(kWnnClsid);
        ok = report("Unregister TIP", hr) && ok;
    } else { report("Create profiles", hr); ok = false; }
    HKEY classes = nullptr;
    auto result = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Software\\Classes\\CLSID", 0,
                                 KEY_WRITE | KEY_READ | class_view, &classes);
    if (result == ERROR_SUCCESS) {
        result = RegDeleteTreeW(classes, kWnnClsidText);
        RegCloseKey(classes);
    }
    if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) { report("Remove COM key", HRESULT_FROM_WIN32(result)); ok = false; }
    return ok ? 0 : 1;
}
}
int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && std::wstring(argv[1]) == L"--architecture") {
        std::puts(sizeof(void*) == 4 ? "WNN_REGISTRATION_ARCH=x86 COM_VIEW=32" : "WNN_REGISTRATION_ARCH=x64 COM_VIEW=64");
        return 0;
    }
    // 32ビット版の除去で共通TIPを消さない。併存版の除去は別途扱う。
    if (sizeof(void*) == 4 && argc == 2 && std::wstring(argv[1]) == L"--unregister") {
        std::puts("32-bit removal requires a side-by-side-aware removal procedure"); return 64;
    }
    const std::wstring action = argc == 2 ? argv[1] : L"";
    const bool registration = action == L"--register" || action == L"--register-machine";
    if (!registration && action != L"--unregister" && action != L"--remove-com") {
        std::puts("Usage: wnn_experimental_register --register|--register-machine|--unregister|--remove-com"); return 64;
    }
    wchar_t executable[32768];
    const DWORD length = GetModuleFileNameW(nullptr, executable, 32768);
    if (!length || length >= 32768) return 1;
    const auto dll = std::filesystem::path(executable).parent_path() / L"wnn_experimental_ime.dll";
    if (registration && !std::filesystem::is_regular_file(dll)) return 1;
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
    const int result = registration ? register_profile(dll.wstring(), action == L"--register")
        : action == L"--remove-com" ? remove_com() : unregister_profile();
    CoUninitialize();
    return result;
}
