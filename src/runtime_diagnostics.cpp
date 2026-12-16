// SPDX-License-Identifier: LGPL-2.1-or-later
// 診断専用。登録済みIMEと実辞書を変更せず、子プロセスを期限付きで監督する。
#include "experimental/broker_runtime.h"
#include <bcrypt.h>
#include <userenv.h>
#include <filesystem>
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <algorithm>
namespace b=wnn::broker;
namespace fs=std::filesystem;
namespace {
std::atomic<bool> interrupted{false};
BOOL WINAPI control(DWORD event) {
    if(event==CTRL_C_EVENT||event==CTRL_BREAK_EVENT){interrupted=true;return TRUE;}
    return FALSE;
}
void require(bool value,const char* text){if(!value)throw std::runtime_error(text);}
std::wstring self() {
    wchar_t text[32768];const auto count=GetModuleFileNameW(nullptr,text,32768);
    require(count&&count<32768,"module path");return {text,count};
}
std::wstring env(const wchar_t* name) {
    const auto count=GetEnvironmentVariableW(name,nullptr,0);if(!count)return {};
    std::vector<wchar_t> value(count);const auto got=GetEnvironmentVariableW(name,value.data(),count);
    require(got<count,"environment read");return {value.data(),got};
}
std::wstring quote(const std::wstring& text) {
    require(text.find(L'"')==std::wstring::npos,"unexpected quote in diagnostic path");
    return L"\""+text+L"\"";
}
std::string utf8(const std::wstring& text) {
    if(text.empty())return {};
    const auto length=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),nullptr,0,nullptr,nullptr);
    require(length>0,"UTF-8 conversion");std::string value(length,0);
    require(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,text.data(),static_cast<int>(text.size()),value.data(),length,nullptr,nullptr)>0,"UTF-8 conversion");return value;
}
std::string json(const std::string& text) {
    std::string result="\"";
    for(unsigned char c:text) {
        if(c=='"'||c=='\\'){result+='\\';result+=static_cast<char>(c);}
        else if(c<32){char hex[7];sprintf_s(hex,"\\u%04x",static_cast<unsigned>(c));result+=hex;}
        else result+=static_cast<char>(c);
    }
    return result+'"';
}
void save(const fs::path& path,const std::string& text) {
    std::ofstream file(path,std::ios::binary|std::ios::trunc);file<<text;require(file.good(),"write diagnostic file");
}
std::string read(const fs::path& path) {
    std::ifstream file(path,std::ios::binary);require(file.good(),"read diagnostic output");
    std::string text;char buffer[4096];
    while(file.read(buffer,sizeof(buffer))||file.gcount()) {
        text.append(buffer,static_cast<size_t>(file.gcount()));require(text.size()<1024*1024,"diagnostic output too large");
    }
    return text;
}
std::wstring hash(const fs::path& path) {
    BCRYPT_ALG_HANDLE algorithm=nullptr;BCRYPT_HASH_HANDLE context=nullptr;
    require(BCryptOpenAlgorithmProvider(&algorithm,BCRYPT_SHA256_ALGORITHM,nullptr,0)>=0,"SHA256 provider");
    try {
        require(BCryptCreateHash(algorithm,&context,nullptr,0,nullptr,0,0)>=0,"SHA256 context");
        std::ifstream file(path,std::ios::binary);require(file.good(),"open pinned diagnostic file");char buffer[65536];
        while(file.read(buffer,sizeof(buffer))||file.gcount()) {
            require(!interrupted,"interrupted");
            require(BCryptHashData(context,reinterpret_cast<PUCHAR>(buffer),static_cast<ULONG>(file.gcount()),0)>=0,"SHA256 input");
        }
        require(file.eof(),"SHA256 file read");BYTE digest[32];
        require(BCryptFinishHash(context,digest,sizeof(digest),0)>=0,"SHA256 finish");
        std::wstring result;const wchar_t* digits=L"0123456789abcdef";
        for(auto c:digest){result+=digits[c>>4];result+=digits[c&15];}
        BCryptDestroyHash(context);BCryptCloseAlgorithmProvider(algorithm,0);return result;
    }catch(...){if(context)BCryptDestroyHash(context);BCryptCloseAlgorithmProvider(algorithm,0);throw;}
}
struct Task {
    b::Handle job,process;DWORD pid=0;
    void start(const std::wstring& executable,const std::wstring& arguments,const fs::path& prefix) {
        require(!process.valid(),"task already started");
        job.value=CreateJobObjectW(nullptr,nullptr);require(job.valid(),"create diagnostic job");
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};limit.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        require(SetInformationJobObject(job.value,JobObjectExtendedLimitInformation,&limit,sizeof(limit)),"configure diagnostic job");
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};
        b::Handle output(CreateFileW((prefix.wstring()+L".out").c_str(),GENERIC_WRITE,FILE_SHARE_READ,&sa,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));
        b::Handle error(CreateFileW((prefix.wstring()+L".err").c_str(),GENERIC_WRITE,FILE_SHARE_READ,&sa,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr));
        b::Handle input(CreateFileW(L"NUL",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,&sa,OPEN_EXISTING,0,nullptr));
        require(output.valid()&&error.valid()&&input.valid(),"diagnostic standard handles");
        SIZE_T size=0;InitializeProcThreadAttributeList(nullptr,1,0,&size);std::vector<BYTE> bytes(size);
        auto attributes=reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(bytes.data());
        require(InitializeProcThreadAttributeList(attributes,1,0,&size),"diagnostic process attributes");
        HANDLE inherited[]{output.value,error.value,input.value};
        STARTUPINFOEXW startup{};startup.StartupInfo.cb=sizeof(startup);startup.lpAttributeList=attributes;
        startup.StartupInfo.dwFlags=STARTF_USESTDHANDLES;startup.StartupInfo.hStdOutput=output.value;
        startup.StartupInfo.hStdError=error.value;startup.StartupInfo.hStdInput=input.value;
        auto command=quote(executable)+L" "+arguments;PROCESS_INFORMATION child{};
        const bool configured=UpdateProcThreadAttribute(attributes,0,PROC_THREAD_ATTRIBUTE_HANDLE_LIST,inherited,sizeof(inherited),nullptr,nullptr)!=FALSE;
        const bool made=configured&&CreateProcessW(executable.c_str(),command.data(),nullptr,nullptr,TRUE,
            CREATE_SUSPENDED|CREATE_NO_WINDOW|EXTENDED_STARTUPINFO_PRESENT,nullptr,nullptr,&startup.StartupInfo,&child);
        DeleteProcThreadAttributeList(attributes);require(made,"create diagnostic child");
        process.value=child.hProcess;b::Handle thread(child.hThread);pid=child.dwProcessId;
        if(!AssignProcessToJobObject(job.value,process.value)) {
            TerminateProcess(process.value,125);WaitForSingleObject(process.value,2000);
            throw std::runtime_error("assign diagnostic job");
        }
        require(ResumeThread(thread.value)!=static_cast<DWORD>(-1),"resume diagnostic child");
    }
    bool wait(DWORD milliseconds) {
        const auto until=GetTickCount64()+milliseconds;
        while(!interrupted&&GetTickCount64()<until) {
            const auto result=WaitForSingleObject(process.value,20);
            if(result==WAIT_OBJECT_0)return true;
            require(result==WAIT_TIMEOUT,"wait diagnostic child");
        }
        return false;
    }
    DWORD code() const {DWORD result=STILL_ACTIVE;require(GetExitCodeProcess(process.value,&result),"diagnostic exit code");return result;}
    void stop() {
        // Jobに属する今回の子孫だけを止める。別アプリを列挙しない。
        job.close();if(process.valid())WaitForSingleObject(process.value,2000);
    }
    ~Task(){stop();}
};
struct Report {
    fs::path folder,shared;std::string stage,error,lifecycle,native,server;
    DWORD lifecycle_code=STILL_ACTIVE,probe_code=STILL_ACTIVE,server_code=STILL_ACTIVE;
    DWORD lifecycle_pid=0,probe_pid=0;bool ok=false;
    void progress(const char* value) {
        stage=value;std::puts(value);std::fflush(stdout);
        const auto text="{\"stage\":"+json(stage)+",\"folder\":"+json(utf8(folder.wstring()))+",\"pid\":"+std::to_string(GetCurrentProcessId())+"}\n";
        save(folder/L"progress.json",text);
        if(!shared.empty())try{save(shared/L"search-runtime-progress.json",text);}catch(...){}
    }
    std::string encode() const {
        return "{\"version\":2,\"launcher\":\"native\",\"ok\":"+std::string(ok?"true":"false")
            +",\"session\":"+std::to_string([]{DWORD session=0;ProcessIdToSessionId(GetCurrentProcessId(),&session);return session;}())
            +",\"stage\":"+json(stage)+",\"error\":"+json(error)+",\"folder\":"+json(utf8(folder.wstring()))
            +",\"lifecycle_exit\":"+std::to_string(lifecycle_code)+",\"lifecycle\":"+json(lifecycle)
            +",\"probe_exit\":"+std::to_string(probe_code)+",\"native\":"+json(native)
            +",\"server_exit\":"+std::to_string(server_code)+",\"server\":"+json(server)
            +",\"installed_ime_changed\":false,\"installed_settings_changed\":false,\"dictionary_files_opened\":false}\n";
    }
};
fs::path temporary(const wchar_t* suffix) {
    const fs::path base=fs::path(env(L"USERPROFILE"))/L"tmp"/L"codex";
    require(!base.empty(),"temporary root");
    const auto folder=base/(std::wstring(L"wnn-runtime-")+suffix+L"-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64()));
    fs::create_directories(folder);return folder;
}
void cleanup(DWORD lifecycle,DWORD probe) {
    if(lifecycle) {
        const auto key=L"Software\\wnn-win-ime-test\\broker-runtime\\"+std::to_wstring(lifecycle);
        RegDeleteTreeW(HKEY_CURRENT_USER,key.c_str());
    }
    if(probe)DeleteAppContainerProfile((L"WnnPrivateProbe"+std::to_wstring(probe)).c_str());
}
bool has(const std::string& text,const char* expected){return text.find(expected)!=std::string::npos;}
int run(int argc,wchar_t** argv,bool isolated) {
    require(argc==5,"expected three pinned payload hashes");
    require(isolated||b::normal_runtime_context(),"use ordinary desktop without elevation");
    Report report;report.folder=temporary(isolated?L"isolated":L"desktop");
    if(!isolated)report.shared=fs::path(env(L"ProgramData"))/L"wnn-win-ime-dev"/L"state";
    const auto root=fs::path(self()).parent_path();
    Task lifecycle,server,probe;const auto oldEndpoint=env(L"WNN_SANDBOX_BROKER");
    try {
        report.progress("0/3 Verifying diagnostic files.");
        const wchar_t* files[]{L"wnn_appcontainer_ime_probe.exe",L"wnn_sandbox_ime.dll",L"wnn_broker_test.exe"};
        for(unsigned i=0;i<3;++i)require(b::valid_generation(argv[i+2])&&hash(root/files[i])==argv[i+2],"diagnostic payload hash mismatch");
        report.progress("1/3 Startup and version handoff (20 second limit).");
        lifecycle.start((root/files[2]).wstring(),isolated?L"--self-test":L"--desktop-lifecycle-test",report.folder/L"lifecycle");
        report.lifecycle_pid=lifecycle.pid;
        require(lifecycle.wait(20000),interrupted?"interrupted":"lifecycle timeout");
        report.lifecycle_code=lifecycle.code();lifecycle.stop();
        report.lifecycle=read(report.folder/L"lifecycle.out")+read(report.folder/L"lifecycle.err");
        require(report.lifecycle_code==0,"lifecycle test failed");
        report.progress("2/3 Starting private synthetic server.");
        b::Identity who;require(b::current_identity(who),"current identity");
        const auto endpoint=b::endpoint(who)+L"-test-desktop-"+std::to_wstring(GetCurrentProcessId());
        server.start((root/files[2]).wstring(),L"--serve-fixture "+quote(endpoint),report.folder/L"server");
        bool ready=false;const auto until=GetTickCount64()+3000;
        while(!interrupted&&GetTickCount64()<until) {
            if(WaitNamedPipeW(endpoint.c_str(),10)){ready=true;break;}
            if(server.code()!=STILL_ACTIVE)break;Sleep(20);
        }
        require(ready,"synthetic server readiness timeout");
        require(SetEnvironmentVariableW(L"WNN_SANDBOX_BROKER",endpoint.c_str()),"test environment");
        const auto probeFolder=report.folder/L"probe";fs::create_directory(probeFolder);
        report.progress("3/3 AppContainer conversion and popup (25 second limit).");
        probe.start((root/files[0]).wstring(),quote(probeFolder.wstring())+L" "+quote((root/files[1]).wstring()),report.folder/L"probe");
        report.probe_pid=probe.pid;
        require(probe.wait(25000),interrupted?"interrupted":"AppContainer probe timeout");
        report.probe_code=probe.code();probe.stop();
        report.native=read(report.folder/L"probe.out")+read(report.folder/L"probe.err");
        // GUI初期化失敗時は、未接続の合成serverを待たずに結果を残す。
        require(report.probe_code==0&&has(report.native,"\"sandbox_probe_hr\":\"0x00000000\"")
            &&has(report.native,"\"broker_conversion_hr\":\"0x00000000\"")
            &&has(report.native,"\"broker_finish_hr\":\"0x00000000\"")
            &&has(report.native,"\"popup_hr\":\"0x00000000\"")
            &&has(report.native,"\"app_container\":1")&&has(report.native,"profile_removed=true"),"AppContainer conversion/popup failed");
        require(server.wait(5000),"synthetic server exit timeout");report.server_code=server.code();
        report.server=read(report.folder/L"server.out")+read(report.folder/L"server.err");
        require(report.server_code==0&&has(report.server,"completed=true"),"synthetic server failed");
        report.ok=true;
    }catch(const std::exception& error){report.error=error.what();}
    lifecycle.stop();probe.stop();server.stop();cleanup(report.lifecycle_pid,report.probe_pid);
    SetEnvironmentVariableW(L"WNN_SANDBOX_BROKER",oldEndpoint.empty()?nullptr:oldEndpoint.c_str());
    report.progress(report.ok?"Completed.":"Stopped; saving diagnostic report.");
    const auto text=report.encode();save(report.folder/L"report.json",text);
    if(!report.shared.empty())try{save(report.shared/L"search-runtime-latest.json",text);}catch(...){}
    std::printf("%sREPORT=%s\n%s\n",text.c_str(),utf8((report.folder/L"report.json").wstring()).c_str(),
        report.ok?"SEARCH_RUNTIME_DIAGNOSTICS_OK":"SEARCH_RUNTIME_DIAGNOSTICS_FAILED");
    return report.ok?0:1;
}
int test_supervisor() {
    const auto folder=temporary(L"supervisor");const auto executable=self();
    {Task child;child.start(executable,L"--child-ok",folder/L"ok");require(child.wait(2000)&&child.code()==0,"successful child");}
    {Task child;child.start(executable,L"--child-error",folder/L"error");require(child.wait(2000)&&child.code()==7,"failed child");}
    {Task child;child.start(executable,L"--child-sleep",folder/L"timeout");const auto began=GetTickCount64();
        require(!child.wait(150),"timeout detected");child.stop();require(child.code()!=STILL_ACTIVE&&GetTickCount64()-began<3000,"timeout stops child");}
    {Task child;child.start(executable,L"--child-sleep",folder/L"cancel");interrupted=true;
        require(!child.wait(2000),"cancellation detected");child.stop();interrupted=false;require(child.code()!=STILL_ACTIVE,"cancellation stops child");}
    {Task child;const auto marker=folder/L"descendant.pid";
        child.start(executable,L"--child-parent "+quote(marker.wstring()),folder/L"descendant");require(child.wait(2000)&&child.code()==0,"parent exited with live descendant");
        const DWORD pid=static_cast<DWORD>(std::stoul(read(marker)));b::Handle descendant(OpenProcess(SYNCHRONIZE,FALSE,pid));require(descendant.valid(),"descendant handle");
        require(WaitForSingleObject(descendant.value,0)==WAIT_TIMEOUT,"descendant alive before job close");
        child.stop();require(WaitForSingleObject(descendant.value,2000)==WAIT_OBJECT_0,"job close stops descendant");}
    std::puts("RUNTIME_SUPERVISOR_TEST_OK success/failure/timeout/cancel/descendant_cleanup");return 0;
}
}
int wmain(int argc,wchar_t** argv) {
    SetConsoleCtrlHandler(control,TRUE);
    try {
        if(argc==2&&std::wstring(argv[1])==L"--child-ok")return 0;
        if(argc==2&&std::wstring(argv[1])==L"--child-error")return 7;
        if(argc==2&&std::wstring(argv[1])==L"--child-sleep"){Sleep(60000);return 0;}
        if(argc==3&&std::wstring(argv[1])==L"--child-parent") {
            auto command=quote(self())+L" --child-sleep";STARTUPINFOW startup{};startup.cb=sizeof(startup);PROCESS_INFORMATION child{};
            require(CreateProcessW(self().c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&startup,&child),"descendant fixture");
            save(argv[2],std::to_string(child.dwProcessId));CloseHandle(child.hThread);CloseHandle(child.hProcess);return 0;
        }
        if(argc==2&&std::wstring(argv[1])==L"--test-supervisor")return test_supervisor();
        if(argc==5&&std::wstring(argv[1])==L"--run")return run(argc,argv,false);
        if(argc==5&&std::wstring(argv[1])==L"--test-session")return run(argc,argv,true);
        std::puts("Use the supplied search-runtime-diagnostics.bat.");return 64;
    }catch(const std::exception& error){std::fprintf(stderr,"RUNTIME_DIAGNOSTICS_ERROR: %s (win32=%lu)\n",error.what(),GetLastError());return 1;}
}
