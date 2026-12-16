// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#pragma push_macro("small")
#include <aclapi.h>
#include <sddl.h>
#pragma pop_macro("small")
#include "learning_setting.h"
namespace wnn {
// 本人のこのキーだけに非継承の読取権限を追加する。設定ファイルは公開しない。
inline LSTATUS allow_runtime_settings_read(const wchar_t* path=WNN_LEARNING_KEY) {
    HKEY key=nullptr;
    auto error=RegOpenKeyExW(HKEY_CURRENT_USER,path,0,READ_CONTROL|WRITE_DAC,&key);
    if(error!=ERROR_SUCCESS)return error;
    PACL previous=nullptr,next=nullptr;PSECURITY_DESCRIPTOR descriptor=nullptr;PSID packages=nullptr;
    error=GetSecurityInfo(key,SE_REGISTRY_KEY,DACL_SECURITY_INFORMATION,nullptr,nullptr,&previous,nullptr,&descriptor);
    if(error==ERROR_SUCCESS&&!previous)error=ERROR_INVALID_SECURITY_DESCR;
    if(error==ERROR_SUCCESS&&!ConvertStringSidToSidW(L"S-1-15-2-1",&packages))error=GetLastError();
    if(error==ERROR_SUCCESS) {
        EXPLICIT_ACCESSW access{};access.grfAccessPermissions=KEY_QUERY_VALUE|READ_CONTROL;
        access.grfAccessMode=GRANT_ACCESS;access.grfInheritance=NO_INHERITANCE;
        access.Trustee.TrusteeForm=TRUSTEE_IS_SID;access.Trustee.TrusteeType=TRUSTEE_IS_GROUP;
        access.Trustee.ptstrName=static_cast<LPWSTR>(packages);
        error=SetEntriesInAclW(1,&access,previous,&next);
        if(error==ERROR_SUCCESS)error=SetSecurityInfo(key,SE_REGISTRY_KEY,DACL_SECURITY_INFORMATION,nullptr,nullptr,next,nullptr);
    }
    if(next)LocalFree(next);if(packages)LocalFree(packages);if(descriptor)LocalFree(descriptor);
    RegCloseKey(key);return error;
}
}
