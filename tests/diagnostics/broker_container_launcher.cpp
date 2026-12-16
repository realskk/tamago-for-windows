// SPDX-License-Identifier: LGPL-2.1-or-later
// 合成変換だけを使い、導入済みIMEや実辞書には接続しない。
#include "experimental/broker_transport.h"
#include "experimental/runtime_access.h"
#include <userenv.h>
#include <cstdio>
#pragma comment(lib,"userenv.lib")
#pragma comment(lib,"advapi32.lib")
namespace b=wnn::broker;
DWORD grant(const std::wstring& path,PSID app) {
 LPWSTR sid=nullptr;ConvertSidToStringSidW(app,&sid);
 std::wstring sddl=L"D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;GRGX;;;BU)(A;;GRGX;;;"+std::wstring(sid)+L")";LocalFree(sid);
 PSECURITY_DESCRIPTOR sd=nullptr;if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(),SDDL_REVISION_1,&sd,nullptr))return GetLastError();
 BOOL present,def;PACL dacl=nullptr;GetSecurityDescriptorDacl(sd,&present,&dacl,&def);
 auto error=SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()),SE_FILE_OBJECT,DACL_SECURITY_INFORMATION|PROTECTED_DACL_SECURITY_INFORMATION,nullptr,nullptr,dacl,nullptr);LocalFree(sd);return error;
}
int wmain(int argc,wchar_t** argv) {
 if(argc!=3&&argc!=4)return 64;
 std::wstring root=argv[1],target=argv[2],clientTarget=argc==4?argv[3]:argv[2];
 if(root.find(L"\\tmp\\codex\\")==std::wstring::npos||root.find(L'"')!=std::wstring::npos||target.find(L'"')!=std::wstring::npos)return 64;
 std::wstring copy=root+L"\\client.exe";if(!CopyFileW(clientTarget.c_str(),copy.c_str(),TRUE))return 2;
 b::Identity who;if(!b::current_identity(who))return 3;
 std::wstring name=L"WnnBrokerIntegration"+std::to_wstring(GetCurrentProcessId());PSID app=nullptr;
 HRESULT hr=CreateAppContainerProfile(name.c_str(),L"Wnn private integration",L"Synthetic conversion only",nullptr,0,&app);
 if(FAILED(hr))return 4;
 std::wstring registry=L"Software\\wnn-win-ime-test\\broker-container\\"+std::to_wstring(GetCurrentProcessId());
 HKEY options=nullptr;
 if(RegCreateKeyExW(HKEY_CURRENT_USER,registry.c_str(),0,nullptr,0,KEY_SET_VALUE,nullptr,&options,nullptr)!=ERROR_SUCCESS){FreeSid(app);DeleteAppContainerProfile(name.c_str());return 8;}
 DWORD punctuation=3,learning=1;
 std::wstring runtime(64,L'a');runtime.push_back(0);runtime+=target;runtime.push_back(0);runtime.push_back(0);
 RegSetValueExW(options,L"BrokerRuntime",0,REG_MULTI_SZ,reinterpret_cast<const BYTE*>(runtime.data()),static_cast<DWORD>(runtime.size()*sizeof(wchar_t)));
 RegSetValueExW(options,L"InputPunctuation",0,REG_DWORD,reinterpret_cast<BYTE*>(&punctuation),sizeof(punctuation));
 RegSetValueExW(options,L"LearningEnabled",0,REG_DWORD,reinterpret_cast<BYTE*>(&learning),sizeof(learning));RegCloseKey(options);
 if(wnn::allow_runtime_settings_read(registry.c_str())!=ERROR_SUCCESS){RegDeleteTreeW(HKEY_CURRENT_USER,registry.c_str());FreeSid(app);DeleteAppContainerProfile(name.c_str());return 9;}
 PROCESS_INFORMATION server{},client{};int result=5;
 do {
  if(grant(root,app)||grant(copy,app))break;
  auto pipe=b::endpoint(who)+L"-test-container-"+std::to_wstring(GetCurrentProcessId());
  auto command=L"\""+target+L"\" --serve-fixture \""+pipe+L"\"";
  STARTUPINFOW plain{};plain.cb=sizeof(plain);plain.dwFlags=STARTF_USESTDHANDLES;
  plain.hStdOutput=GetStdHandle(STD_OUTPUT_HANDLE);plain.hStdError=GetStdHandle(STD_ERROR_HANDLE);
  if(!CreateProcessW(target.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW,nullptr,root.c_str(),&plain,&server))break;
  bool ready=false;
  for(unsigned attempt=0;attempt<100;++attempt){if(WaitNamedPipeW(pipe.c_str(),10)){ready=true;break;}Sleep(20);}
  if(!ready){std::puts("SERVER_NOT_READY");break;}
  SIZE_T size=0;InitializeProcThreadAttributeList(nullptr,2,0,&size);std::vector<BYTE> bytes(size);
  auto attrs=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(bytes.data());if(!InitializeProcThreadAttributeList(attrs,2,0,&size))break;
  SECURITY_CAPABILITIES caps{};caps.AppContainerSid=app;HANDLE output=GetStdHandle(STD_OUTPUT_HANDLE);
  bool set=UpdateProcThreadAttribute(attrs,0,PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES,&caps,sizeof(caps),nullptr,nullptr)
       &&UpdateProcThreadAttribute(attrs,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,&output,sizeof(output),nullptr,nullptr);
  STARTUPINFOEXW si{};si.StartupInfo.cb=sizeof(si);si.lpAttributeList=attrs;
  si.StartupInfo.dwFlags=STARTF_USESTDHANDLES;si.StartupInfo.hStdOutput=output;si.StartupInfo.hStdError=output;
  command=L"\""+copy+L"\" --client-fixture \""+pipe+L"\"";
  BOOL made=set&&CreateProcessW(copy.c_str(),command.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,root.c_str(),&si.StartupInfo,&client);
  DWORD error=made?0:GetLastError();DeleteProcThreadAttributeList(attrs);
  if(!made){std::printf("CLIENT_CREATE_ERROR=%lu\n",error);break;}
  DWORD clientCode=99,serverCode=99;
  if(WaitForSingleObject(client.hProcess,15000)!=WAIT_OBJECT_0)break;
  GetExitCodeProcess(client.hProcess,&clientCode);
  std::printf("CLIENT_EXIT=0x%08lx\n",clientCode);
  if(clientCode){result=6;break;}
  if(WaitForSingleObject(server.hProcess,15000)!=WAIT_OBJECT_0)break;
  GetExitCodeProcess(server.hProcess,&serverCode);
  std::printf("BROKER_CONTAINER_RESULT client=%lu server=%lu\n",clientCode,serverCode);
  result=clientCode||serverCode?6:0;
 }while(false);
 for(auto p:{client,server}){if(p.hProcess){if(WaitForSingleObject(p.hProcess,0)!=WAIT_OBJECT_0){TerminateProcess(p.hProcess,99);WaitForSingleObject(p.hProcess,5000);}CloseHandle(p.hProcess);CloseHandle(p.hThread);}}
 RegDeleteTreeW(HKEY_CURRENT_USER,registry.c_str());
 FreeSid(app);hr=DeleteAppContainerProfile(name.c_str());std::printf("PROFILE_REMOVED=%s\n",SUCCEEDED(hr)?"true":"false");return FAILED(hr)?7:result;
}
