// SPDX-License-Identifier: LGPL-2.1-or-later
#include <windows.h>
#include "product_version.h"
#include <shellapi.h>
#include <filesystem>
#include <cstdio>
#include <vector>
int wmain() {
    wchar_t self[32768]{};
    if(!GetModuleFileNameW(nullptr,self,32768))return 1;
    const auto folder=std::filesystem::path(self).parent_path();
    for(const auto* name:{L"wnn_experimental_ime.dll",L"wnn_settings.exe",L"wnn_word_register.exe"}) {
        const auto path=folder/name;
        if(ExtractIconExW(path.c_str(),-1,nullptr,nullptr,0)!=1)return 2;
        // RegisterProfileへ渡す負のresource IDからもShellが読めることを検証する。
        HICON large=nullptr,small=nullptr;
        if(ExtractIconExW(path.c_str(),-101,&large,&small,1)!=2||!large||!small)return 8;
        DestroyIcon(large);DestroyIcon(small);
        const auto module=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_AS_DATAFILE|LOAD_LIBRARY_AS_IMAGE_RESOURCE);
        if(!module)return 3;
        for(int size:{16,20,24,32,48,64,128,256}) {
            const auto icon=static_cast<HICON>(LoadImageW(module,MAKEINTRESOURCEW(101),IMAGE_ICON,size,size,0));
            if(!icon)return 4;
            ICONINFO info{};if(!GetIconInfo(icon,&info)||!info.hbmColor)return 5;
            BITMAP bitmap{};if(!GetObjectW(info.hbmColor,sizeof(bitmap),&bitmap)||bitmap.bmWidth!=size||bitmap.bmHeight!=size)return 6;
            BITMAPINFO dib{};dib.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);dib.bmiHeader.biWidth=size;dib.bmiHeader.biHeight=-size;dib.bmiHeader.biPlanes=1;dib.bmiHeader.biBitCount=32;dib.bmiHeader.biCompression=BI_RGB;
            std::vector<DWORD> pixels(static_cast<size_t>(size)*size);const auto dc=CreateCompatibleDC(nullptr);
            const auto rows=GetDIBits(dc,info.hbmColor,0,size,pixels.data(),&dib,DIB_RGB_COLORS);DeleteDC(dc);
            bool clear=false,opaque=false;for(auto pixel:pixels){clear|=(pixel>>24)==0;opaque|=(pixel>>24)==255;}
            DeleteObject(info.hbmColor);DeleteObject(info.hbmMask);DestroyIcon(icon);
            if(rows!=size||!clear||!opaque)return 7;
        }
        FreeLibrary(module);
    }
    for(const auto* name:{L"wnn_experimental_ime.dll",L"wnn_settings.exe",L"wnn_word_register.exe",L"wnn_broker.exe",L"wnn_backend.exe",L"wnn_experimental_register.exe",L"wnn_learning_probe.exe",L"wnn_word_motion.exe"}) {
        const auto path=folder/name;DWORD ignored=0;
        const auto bytes=GetFileVersionInfoSizeW(path.c_str(),&ignored);if(!bytes)return 9;
        std::vector<BYTE> data(bytes);if(!GetFileVersionInfoW(path.c_str(),0,bytes,data.data()))return 10;
        VS_FIXEDFILEINFO* fixed=nullptr;UINT size=0;
        if(!VerQueryValueW(data.data(),L"\\",reinterpret_cast<void**>(&fixed),&size)||size<sizeof(*fixed))return 11;
        if(fixed->dwFileVersionMS!=MAKELONG(WNN_PRODUCT_VERSION_MINOR,WNN_PRODUCT_VERSION_MAJOR)
            ||fixed->dwFileVersionLS!=MAKELONG(0,WNN_PRODUCT_VERSION_PATCH))return 12;
        wchar_t* product=nullptr;
        if(!VerQueryValueW(data.data(),L"\\StringFileInfo\\040904b0\\ProductVersion",reinterpret_cast<void**>(&product),&size)
            ||std::wstring(product)!=WNN_PRODUCT_VERSION)return 13;
    }
    std::puts("PRODUCT_VERSION_OK shipped_files_match_VERSION");
    std::puts("PRODUCT_ICON_OK DLL/settings/registration sizes=16,20,24,32,48,64,128,256 alpha=verified negative_resource_id=verified no_registration_changes");
    return 0;
}
