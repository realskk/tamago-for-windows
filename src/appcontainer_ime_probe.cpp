// SPDX-License-Identifier: LGPL-2.1-or-later
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "experimental/ids.h"
#include <objbase.h>
#include <userenv.h>
#include <sddl.h>
#include <aclapi.h>
#include <cstdio>
#include <string>
#include <vector>
#pragma comment(lib,"userenv.lib")
#pragma comment(lib,"advapi32.lib")
int child(int argc,wchar_t** argv) {
 if(argc!=6)return 64;
 HANDLE token=nullptr;DWORD container=0,size=0;
 if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token))return 2;
 BOOL ok=GetTokenInformation(token,TokenIsAppContainer,&container,sizeof(container),&size);CloseHandle(token);
 DWORD errors[3]{};
 for(int i=0;i<3;i++) {
  HANDLE f=CreateFileW(argv[i+2],GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,nullptr,OPEN_EXISTING,0,nullptr);
  errors[i]=f==INVALID_HANDLE_VALUE?GetLastError():0;if(f!=INVALID_HANDLE_VALUE)CloseHandle(f);
 }
 HMODULE dll=LoadLibraryExW(argv[2],nullptr,0);DWORD loadError=dll?0:GetLastError();if(dll)FreeLibrary(dll);
 HMODULE copy=LoadLibraryExW(argv[5],nullptr,0);DWORD copyError=copy?0:GetLastError();
 HMODULE ole=LoadLibraryW(L"ole32.dll");
 auto initialize=ole?reinterpret_cast<HRESULT(WINAPI*)(LPVOID,DWORD)>(GetProcAddress(ole,"CoInitializeEx")):nullptr;
 auto uninitialize=ole?reinterpret_cast<void(WINAPI*)()>(GetProcAddress(ole,"CoUninitialize")):nullptr;
 HRESULT com=initialize?initialize(nullptr,COINIT_APARTMENTTHREADED):E_NOTIMPL,factoryResult=E_PENDING,instanceResult=E_PENDING;
 IClassFactory* factory=nullptr;IUnknown* service=nullptr;
 // 検査用コピーを読み込むだけ。TIPをActivateせず、設定・辞書には触れない。
 HMODULE inspected=copy;
 if(inspected&&SUCCEEDED(com)) {
  auto get=reinterpret_cast<HRESULT(WINAPI*)(REFCLSID,REFIID,void**)>(GetProcAddress(inspected,"DllGetClassObject"));
  factoryResult=get?get(kWnnClsid,IID_IClassFactory,reinterpret_cast<void**>(&factory)):E_NOINTERFACE;
  if(SUCCEEDED(factoryResult))instanceResult=factory->CreateInstance(nullptr,IID_IUnknown,reinterpret_cast<void**>(&service));
 }
 DWORD sandboxStages[9];for(auto& stage:sandboxStages)stage=static_cast<DWORD>(E_PENDING);
 HRESULT sandboxResult=E_NOTIMPL;bool sandboxPresent=false;
 if(inspected&&SUCCEEDED(com)) {
  auto probe=reinterpret_cast<HRESULT(WINAPI*)(DWORD*,DWORD)>(GetProcAddress(inspected,"WnnSandboxProbe"));
  if(probe){sandboxPresent=true;sandboxResult=probe(sandboxStages,9);}
 }
 if(service)service->Release();if(factory)factory->Release();
 if(inspected&&!sandboxPresent)FreeLibrary(inspected);
 if(SUCCEEDED(com)&&uninitialize)uninitialize();if(ole)FreeLibrary(ole);
 char text[1600];int length=sprintf_s(text,"{\"app_container\":%lu,\"source_file_error\":%lu,\"private_deny_error\":%lu,\"private_allow_error\":%lu,\"source_load_error\":%lu,\"private_copy_load_error\":%lu,\"com_hr\":\"0x%08lx\",\"factory_hr\":\"0x%08lx\",\"instance_hr\":\"0x%08lx\",\"sandbox_probe_present\":%s,\"sandbox_probe_hr\":\"0x%08lx\",\"thread_create_hr\":\"0x%08lx\",\"thread_activate_hr\":\"0x%08lx\",\"tip_activate_hr\":\"0x%08lx\",\"message_window_ready\":%lu,\"popup_hr\":\"0x%08lx\",\"broker_route\":%lu,\"active_flags\":\"0x%08lx\",\"broker_conversion_hr\":\"0x%08lx\",\"broker_finish_hr\":\"0x%08lx\",\"dictionary_files_opened\":false}\n",container,errors[0],errors[1],errors[2],loadError,copyError,static_cast<unsigned long>(com),static_cast<unsigned long>(factoryResult),static_cast<unsigned long>(instanceResult),sandboxPresent?"true":"false",static_cast<unsigned long>(sandboxResult),sandboxStages[0],sandboxStages[1],sandboxStages[2],sandboxStages[3],sandboxStages[4],sandboxStages[5],sandboxStages[6],sandboxStages[7],sandboxStages[8]);
 DWORD wrote=0;WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),text,length,&wrote,nullptr);
 return ok && container==1 && errors[1]==ERROR_ACCESS_DENIED && errors[2]==0 ?0:3;
}
DWORD acl(const std::wstring& path,PSID app,bool allow) {
 // 私有試験ファイルだけに、通常利用者RXと試験コンテナーRXを設定する。
 std::wstring sddl=L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;GRGX;;;BU)";
 if(allow) {LPWSTR sid=nullptr;ConvertSidToStringSidW(app,&sid);sddl+=L"(A;;GRGX;;;";sddl+=sid;sddl+=L")";LocalFree(sid);}
 PSECURITY_DESCRIPTOR sd=nullptr;if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),SDDL_REVISION_1,&sd,nullptr))return GetLastError();
 BOOL present,def;PACL dacl=nullptr;GetSecurityDescriptorDacl(sd,&present,&dacl,&def);
 auto error=SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION|PROTECTED_DACL_SECURITY_INFORMATION,nullptr,nullptr,dacl,nullptr);LocalFree(sd);return error;
}
int wmain(int argc,wchar_t** argv) {
 if(argc>1 && std::wstring(argv[1])==L"--child")return child(argc,argv);
 if(argc!=3)return 64;
 // 呼出側が用意した私有フォルダ内にだけfixtureを作る。
 std::wstring root=argv[1],target=argv[2];
 if(root.find(L"\\tmp\\codex\\")==std::wstring::npos || root.find(L'"')!=std::wstring::npos || target.find(L'"')!=std::wstring::npos)return 64;
 wchar_t self[32768];GetModuleFileNameW(nullptr,self,32768);
 std::wstring executable=root+L"\\child.exe",deny=root+L"\\deny.txt",allow=root+L"\\allow.txt",copy=root+L"\\copy.dll";
 if(!CopyFileW(self,executable.c_str(),TRUE)||!CopyFileW(target.c_str(),copy.c_str(),TRUE))return 4;
 for(const auto& path:{deny,allow}){HANDLE f=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,0,nullptr);if(f==INVALID_HANDLE_VALUE)return 5;CloseHandle(f);}
 std::wstring name=L"WnnPrivateProbe"+std::to_wstring(GetCurrentProcessId());PSID app=nullptr;
 HRESULT hr=CreateAppContainerProfile(name.c_str(),L"Wnn private probe",L"Temporary file access experiment",nullptr,0,&app);
 if(FAILED(hr)){std::printf("CreateAppContainerProfile hr=0x%08lx\n",hr);return 6;}
 int result=7;
 do {
  if(acl(root,app,true)||acl(executable,app,true)||acl(deny,app,false)||acl(allow,app,true)||acl(copy,app,true))break;
  SECURITY_CAPABILITIES caps{};caps.AppContainerSid=app;
  SIZE_T size=0;InitializeProcThreadAttributeList(nullptr,2,0,&size);std::vector<BYTE> bytes(size);
  auto attrs=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(bytes.data());
  if(!InitializeProcThreadAttributeList(attrs,2,0,&size))break;
  HANDLE output=GetStdHandle(STD_OUTPUT_HANDLE);
  bool updated=UpdateProcThreadAttribute(attrs,0,PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES,&caps,sizeof(caps),nullptr,nullptr)
    && UpdateProcThreadAttribute(attrs,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,&output,sizeof(output),nullptr,nullptr);
  STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.lpAttributeList=attrs;
  si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;si.StartupInfo.hStdOutput=output;si.StartupInfo.hStdError=output;
  PROCESS_INFORMATION pi{};
  std::wstring command=L"\""+executable+L"\" --child \""+target+L"\" \""+deny+L"\" \""+allow+L"\" \""+copy+L"\"";
  BOOL made=updated && CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,TRUE,EXTENDED_STARTUPINFO_PRESENT|CREATE_NO_WINDOW,nullptr,root.c_str(),&si.StartupInfo,&pi);
  DWORD error=made?0:GetLastError();DeleteProcThreadAttributeList(attrs);
  if(!made){std::printf("CreateProcess error=%lu\n",error);break;}
  DWORD wait=WaitForSingleObject(pi.hProcess,15000),code=99;
  if(wait!=WAIT_OBJECT_0){TerminateProcess(pi.hProcess,99);WaitForSingleObject(pi.hProcess,5000);}
  GetExitCodeProcess(pi.hProcess,&code);CloseHandle(pi.hThread);CloseHandle(pi.hProcess);result=static_cast<int>(code);
 } while(false);
 FreeSid(app);hr=DeleteAppContainerProfile(name.c_str());
 std::printf("probe_exit=%d profile_removed=%s\n",result,SUCCEEDED(hr)?"true":"false");
 return FAILED(hr)?8:result;
}
