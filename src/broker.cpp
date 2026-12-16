// SPDX-License-Identifier: LGPL-2.1-or-later
#include "experimental/broker_transport.h"
#include "experimental/session_client.h"
#include "experimental/input_settings.h"
#include "experimental/runtime_access.h"
#include "experimental/activation_context.h"
#include "experimental/runtime_setup.h"
#include <cstdio>
#include <stdexcept>
#include <atomic>
#include <mutex>
#include "experimental/registration_invocation.h"
#include "experimental/settings_invocation.h"
#include "experimental/browser_line_request.h"
namespace b=wnn::broker;
namespace s=wnn::session;
namespace {
struct Backend {std::wstring executable,arguments;bool learning=false;DWORD punctuation=0;std::wstring registration;unsigned registration_fixture=0;std::wstring settings;bool settings_fixture=false;};
bool allowed(uint32_t op,bool learning) {
    return op==s::readonly_convert||op==s::readonly_resize||op==s::cancel||op==s::quit
        ||(learning&&(op==s::policy_commit||op==s::policy_save));
}
bool serve(HANDLE pipe,const b::Identity& owner,const Backend& backend) {
    b::Frame request;
    if(!b::read(pipe,request,false,GetTickCount64()+30000)||request.id!=1||!b::client_identity(pipe,owner))return false;
    if(request.operation==wnn::browser_line::operation) {
        HRESULT result=E_ACCESSDENIED;uint32_t stage=1;
#ifndef WNN_BROKER_TEST
        ULONG process=0;wnn::browser_line::Request invocation;
        if(GetNamedPipeClientProcessId(pipe,&process)&&wnn::browser_line::parse(request.data,invocation)&&invocation.process==process){
            static std::mutex gate;static wnn::browser_line::ReplayGuard requests;
            bool claimed=false;{std::lock_guard<std::mutex> lock(gate);claimed=requests.claim(invocation,GetTickCount64());}
            if(claimed){
                static std::atomic<unsigned> active_browser{0};wnn::browser_line::Slot slot(active_browser);
                result=slot?wnn::browser_line::perform(invocation,process,stage):HRESULT_FROM_WIN32(ERROR_BUSY);
            }
        }
#endif
        std::vector<BYTE> bytes(8);memcpy(bytes.data(),&result,4);memcpy(bytes.data()+4,&stage,4);
        if(!b::write(pipe,{wnn::browser_line::operation|b::response,1,std::move(bytes)},GetTickCount64()+1000))return false;
        b::Frame acknowledgment;
        return b::read(pipe,acknowledgment,false,GetTickCount64()+1000)
            &&acknowledgment.operation==b::goodbye&&acknowledgment.id==2&&acknowledgment.data.empty();
    }
    if(request.operation==b::settings_open) {
        static std::mutex gate;static b::Handle window;
        std::lock_guard<std::mutex> lock(gate);
        DWORD error=ERROR_ACCESS_DENIED;
        if(!request.data.empty())error=ERROR_INVALID_DATA;
        else if(!backend.settings.empty()) {
            if(window.valid()&&WaitForSingleObject(window.value,0)==WAIT_TIMEOUT) {
                auto& api=wnn::registration::windows();HWND existing=api.find?api.find(L"WnnImeSettings",nullptr):nullptr;
                if(existing&&api.process&&api.show&&api.set_foreground){DWORD pid=0;api.process(existing,&pid);wnn::registration::grant_foreground(pid);api.show(existing,SW_RESTORE);api.set_foreground(existing);}
                error=ERROR_SUCCESS;
            }else if(wnn::settings_ui::launch(backend.settings,window,backend.settings_fixture))error=ERROR_SUCCESS;
            else error=GetLastError()?GetLastError():ERROR_GEN_FAILURE;
        }
        if(!b::write(pipe,{b::settings_open|b::response,1,s::numbers({error})},GetTickCount64()+5000))return false;
        b::Frame acknowledgment;
        return b::read(pipe,acknowledgment,false,GetTickCount64()+5000)
            &&acknowledgment.operation==b::goodbye&&acknowledgment.id==2&&acknowledgment.data.empty();
    }
    if(request.operation==wnn::registration::broker_open) {
        static std::mutex gate;static b::Handle dialog;
        std::lock_guard<std::mutex> lock(gate);
        wnn::registration::Invocation invocation;ULONG process=0;DWORD error=ERROR_ACCESS_DENIED;
        if(!backend.registration.empty()&&GetNamedPipeClientProcessId(pipe,&process)
            &&wnn::registration::parse_invocation(request.data,invocation)
            &&wnn::registration::invocation_owner(invocation,process)) {
            if(dialog.valid()&&WaitForSingleObject(dialog.value,0)==WAIT_TIMEOUT)error=ERROR_BUSY;
            else if(wnn::registration::launch_dialog(backend.registration,invocation,dialog,backend.registration_fixture))error=ERROR_SUCCESS;
            else error=GetLastError()?GetLastError():ERROR_GEN_FAILURE;
        }
        if(!b::write(pipe,{wnn::registration::broker_open|b::response,1,s::numbers({error})},GetTickCount64()+5000))return false;
        b::Frame acknowledgment;
        return b::read(pipe,acknowledgment,false,GetTickCount64()+5000)
            &&acknowledgment.operation==b::goodbye&&acknowledgment.id==2&&acknowledgment.data.empty();
    }
    if(request.operation!=b::hello||!request.data.empty())return false;
    auto settings=s::numbers({0,backend.learning?1u:0u,backend.punctuation});
    if(!b::write(pipe,{b::hello|b::response,1,std::move(settings)},GetTickCount64()+5000))return false;
    // 呼出側は実行ファイル名/引数/辞書パスを指定できない。
    s::Client client(backend.executable,backend.arguments,backend.learning,false,{},
        backend.arguments==L"--fixture"?std::function<std::string()>{}:s::backend_reuse_key);
    uint32_t next=2;
    while(next) {
        if(!b::read(pipe,request,false,0,nullptr,5000)||request.operation!=b::exchange||request.id!=next++)return false;
        if(request.data.size()<28)return false;
        uint32_t h[7];std::memcpy(h,request.data.data(),sizeof(h));
        if(h[0]!=s::magic||h[1]!=s::version||h[2]!=request.data.size()-28||h[3]!=request.id-1||h[6]
            ||!allowed(h[4],backend.learning))return false;
        s::Bytes payload(request.data.begin()+28,request.data.end());
        if(!client.submit(h[4],h[5],std::move(payload),8000))return false;
        auto reply=client.wait_reply(10000);
        if(!reply)return false;
        auto data=s::numbers({static_cast<uint32_t>(reply->status),reply->outcome_unknown?1u:0u,
            s::magic,s::version,static_cast<uint32_t>(reply->payload.size()),h[3],reply->operation,reply->generation,reply->code});
        data.insert(data.end(),reply->payload.begin(),reply->payload.end());
        if(!b::write(pipe,{b::exchange|b::response,request.id,std::move(data)},GetTickCount64()+5000))return false;
        if(FAILED(reply->status)||h[4]==s::quit) {
            b::Frame acknowledgment;
            return b::read(pipe,acknowledgment,false,GetTickCount64()+5000)
                &&acknowledgment.operation==b::goodbye&&acknowledgment.id==request.id+1&&acknowledgment.data.empty();
        }
    }
    return false;
}
std::wstring executable() {wchar_t text[32768];const auto size=GetModuleFileNameW(nullptr,text,32768);if(!size||size>=32768)throw std::runtime_error("module path");return text;}
// 世代を切り替えても、旧接続の確定・保存は最後まで処理する。
int managed_server(const b::RuntimeBinding& binding,const std::wstring& registry,bool fixture=false) {
    b::Identity who;if(!b::current_identity(who))return 1;
    b::RuntimeBinding current;
    if(!b::read_binding(current,registry.c_str())||!b::same_binding(binding,current))return 1;
    const auto name=b::runtime_endpoint(who,binding);
    b::Handle listener(b::create_pipe(name,who,true));if(!listener.valid())return 1;
    const auto backend=binding.executable.substr(0,binding.executable.find_last_of(L"\\")+1)+L"wnn_backend.exe";
    auto active=std::make_shared<std::atomic<unsigned>>(0);
    bool retiring=false;
    for(;;) {
        if(!b::read_binding(current,registry.c_str())||!b::same_binding(binding,current))retiring=true;
        if(retiring) {
            listener.close();
            if(!active->load())return 0;
            Sleep(20);continue;
        }
        if(!b::accept(listener.value,1000)) {
            if(GetLastError()==ERROR_TIMEOUT)continue;
            return 1;
        }
        if(active->load()>=16){DisconnectNamedPipe(listener.value);continue;}
        // 次の待受を先に確保し、pipe名の所有権が途切れるのを避ける。
        auto connected=std::make_shared<b::Handle>(listener.value);listener.value=nullptr;
        listener.value=b::create_pipe(name,who,false);if(!listener.valid())return 1;
        Backend settings;
        if(fixture)settings={binding.executable,L"--fixture",false,0};
        else {
            const auto punctuation=wnn::read_input_settings();const bool learning=wnn_learning_setting()!=0;
            settings={backend,learning?L"--session-learning":L"--session-readonly",learning,
                (punctuation.period?1u:0u)|(punctuation.comma?2u:0u)};
        }
        if(!fixture)settings.settings=binding.executable.substr(0,binding.executable.find_last_of(L"\\")+1)+L"wnn_settings.exe";
        if(!fixture)settings.registration=binding.executable.substr(0,binding.executable.find_last_of(L"\\")+1)+L"wnn_word_register.exe";
        ++*active;
        try {
            std::thread([connected,active,who,settings] {
                try {serve(connected->value,who,settings);}catch(...){}
                connected->close();--*active;
            }).detach();
        }catch(...){--*active;throw;}
    }
}
#ifdef WNN_BROKER_TEST
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
int fixture() {
    uint32_t h[7],generation=0;
    for(;;) {
        DWORD got=0;if(!ReadFile(GetStdHandle(STD_INPUT_HANDLE),h,sizeof(h),&got,nullptr)||got!=sizeof(h)||h[2]>s::request_limit)return 0;
        s::Bytes payload(h[2]);DWORD offset=0;
        while(offset<h[2]){if(!ReadFile(GetStdHandle(STD_INPUT_HANDLE),payload.data()+offset,h[2]-offset,&got,nullptr)||!got)return 1;offset+=got;}
        s::Bytes data;
        if(h[4]==s::readonly_convert){generation=1;data=s::numbers({1,2,1,0,0,0,1});data.push_back(0x32);data.push_back(0x75);}
        auto output=s::numbers({s::magic,s::version,static_cast<uint32_t>(data.size()),h[3],h[4],generation,0});
        output.insert(output.end(),data.begin(),data.end());
        if(!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),output.data(),static_cast<DWORD>(output.size()),&got,nullptr)||got!=output.size())return 1;
        if(h[4]==s::quit)return 0;
    }
}
s::Reply await_session(s::Client& client) {
    const auto deadline=GetTickCount64()+10000;
    while(GetTickCount64()<deadline){if(auto reply=client.take())return std::move(*reply);Sleep(2);}
    throw std::runtime_error("asynchronous client timeout");
}
void client_session(const std::wstring& name) {
    b::Handle ready(CreateEventW(nullptr,TRUE,FALSE,nullptr));require(ready.valid(),"broker notice event");
    s::Client client(s::BrokerConnection{name},[&]{SetEvent(ready.value);});
    require(client.submit(s::readonly_convert,0,s::reading(L"あい")),"async conversion submit");
    require(WaitForSingleObject(ready.value,5000)==WAIT_OBJECT_0,"broker reply completion notice");
    auto reply=await_session(client);
    require(reply.timing.submitted&&reply.timing.worker>=reply.timing.submitted
        &&reply.timing.connected>=reply.timing.worker&&reply.timing.ready>=reply.timing.connected,"broker request timing ordering");
    require(reply.ok()&&reply.snapshot&&reply.snapshot==client.current_snapshot()
        &&reply.snapshot->segments[0].candidates[0].text==L"甲","async conversion snapshot");
    require(client.via_broker()&&client.broker_ready()&&!client.policy_learning()&&client.broker_punctuation()==0,"async broker settings");
    require(client.submit(s::cancel,reply.generation),"async cancel submit");
    reply=await_session(client);require(reply.ok()&&!client.current_snapshot(),"async cancellation");
    require(client.submit(s::quit,reply.generation),"async quit submit");
    reply=await_session(client);require(reply.ok(),"async quit response");
}
void test_async(const b::Identity& who) {
    const auto name=b::endpoint(who)+L"-test-async-"+std::to_wstring(GetCurrentProcessId());
    b::Handle listener(b::create_pipe(name,who,true));require(listener.valid(),"async listener");
    std::thread worker([&]{if(b::accept(listener.value,5000))serve(listener.value,who,{executable(),L"--fixture",false,0});DisconnectNamedPipe(listener.value);});
    try{client_session(name);}catch(...){CancelIoEx(listener.value,nullptr);worker.join();throw;}
    worker.join();
}
void test_failure(const b::Identity& who,unsigned mode) {
    const auto name=b::endpoint(who)+L"-test-failure-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(mode);
    b::Handle listener(b::create_pipe(name,who,true));require(listener.valid(),"failure listener");
    std::atomic<bool> received{false},release{false};
    std::thread worker([&] {
        b::Frame message;
        if(b::accept(listener.value,5000)&&b::read(listener.value,message,false,GetTickCount64()+5000)
            &&b::client_identity(listener.value,who)
            &&b::write(listener.value,{b::hello|b::response,1,s::numbers({0,mode==2?1u:0u,0})},GetTickCount64()+5000)) {
            received=b::read(listener.value,message,false,GetTickCount64()+5000);
            if(mode==1&&received){const auto until=GetTickCount64()+5000;while(!release&&GetTickCount64()<until)Sleep(2);}
        }
        DisconnectNamedPipe(listener.value);
    });
    try {
        s::Client client(s::BrokerConnection{name});
        if(mode==1) {
            require(client.submit(s::readonly_convert,0,s::reading(L"あい")),"stalled conversion submit");
            const auto until=GetTickCount64()+5000;while(!received&&GetTickCount64()<until)Sleep(2);
            require(received,"server received stalled request");client.stop();
            const auto stopped=GetTickCount64()+1000;while(!client.closed()&&GetTickCount64()<stopped)Sleep(2);
            require(client.closed(),"stalled broker read cancels within one second");
        }else {
            require(client.submit(s::policy_save,0),"learning probe submit");auto reply=await_session(client);
            if(mode==0)require(reply.status==E_ACCESSDENIED&&!reply.outcome_unknown,"readonly denied before sending");
            else require(FAILED(reply.status)&&reply.outcome_unknown,"lost write acknowledgment remains unknown");
        }
    }catch(...){release=true;CancelIoEx(listener.value,nullptr);worker.join();throw;}
    release=true;worker.join();
    require(mode!=0||!received,"disabled learning never sent to server");
}
void test_idle(const b::Identity& who,bool partial) {
    const auto name=b::endpoint(who)+L"-test-idle-"+std::to_wstring(GetCurrentProcessId())+(partial?L"-partial":L"-complete");
    b::Handle listener(b::create_pipe(name,who,true));require(listener.valid(),"idle listener");
    std::atomic<bool> waiting{false},finished{false};bool received=false;DWORD error=0;
    std::thread worker([&] {
        if(b::accept(listener.value,5000)) {
            b::Frame request;waiting=true;
            received=b::read(listener.value,request,false,0,nullptr,100);
            error=GetLastError();
        }
        finished=true;
    });
    try {
        b::Handle client;require(b::connect(client,name,who),"idle connect");
        const auto until=GetTickCount64()+5000;while(!waiting&&!finished&&GetTickCount64()<until)Sleep(2);
        require(waiting,"idle read started");
        // 受信期限より長く待っても、操作を開始する前には切れない。
        Sleep(200);require(!finished,"idle wait preserves connection");
        if(partial) {
            BYTE first=static_cast<BYTE>(b::wire_magic);
            require(b::transfer(client.value,true,&first,1,GetTickCount64()+5000),"partial header write");
        }else require(b::write(client.value,{b::hello,1,{}},GetTickCount64()+5000),"frame after idle");
        const auto done=GetTickCount64()+5000;while(!finished&&GetTickCount64()<done)Sleep(2);
        require(finished,"frame read finishes");
        require(partial?(!received&&error==ERROR_TIMEOUT):received,"idle and partial frame deadlines");
    }catch(...){CancelIoEx(listener.value,nullptr);worker.join();throw;}
    worker.join();
}
void binding_value(HKEY key,const std::wstring& generation,const std::wstring& executable_path) {
    auto packed=generation;packed.push_back(0);packed+=executable_path;packed.push_back(0);packed.push_back(0);
    require(RegSetValueExW(key,L"BrokerRuntime",0,REG_MULTI_SZ,reinterpret_cast<const BYTE*>(packed.data()),
        static_cast<DWORD>(packed.size()*sizeof(wchar_t)))==ERROR_SUCCESS,"binding fixture value");
}
// Complete the greeting before closing a readiness probe. Connecting and closing
// before the server accepts the pipe can leave an ERROR_NO_DATA pipe instance.
void fixture_greeting(HANDLE pipe) {
    b::Frame reply;const auto deadline=GetTickCount64()+5000;
    require(b::write(pipe,{b::hello,1,{}},deadline)&&b::read(pipe,reply,true,deadline)
        &&reply.operation==(b::hello|b::response)&&reply.id==1&&reply.data.size()==12,"fixture readiness greeting");
}
void wait_runtime(const std::wstring& endpoint,b::Handle& process,DWORD& pid) {
    const auto until=GetTickCount64()+5000;
    while(GetTickCount64()<until) {
        b::Handle pipe;b::Identity who;
        if(b::current_identity(who)&&b::connect(pipe,endpoint,who)) {
            fixture_greeting(pipe.value);
            require(GetNamedPipeServerProcessId(pipe.value,&pid),"managed server PID");
            process.value=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
            require(process.valid(),"managed server process");return;
        }
        Sleep(20);
    }
    throw std::runtime_error("managed server readiness");
}
void test_managed(const b::Identity& who) {
    const auto registry=L"Software\\wnn-win-ime-test\\broker-runtime\\"+std::to_wstring(GetCurrentProcessId());
    HKEY key=nullptr;require(RegCreateKeyExW(HKEY_CURRENT_USER,registry.c_str(),0,nullptr,0,
        KEY_SET_VALUE|KEY_WOW64_64KEY,nullptr,&key,nullptr)==ERROR_SUCCESS,"private runtime key");
    b::Handle oldProcess,newProcess;DWORD oldPid=0,newPid=0;
    wchar_t nonce[17];swprintf_s(nonce,L"%08lx%08lx",GetCurrentProcessId(),GetTickCount());
    auto test_generation=[seed=std::wstring(nonce)](wchar_t c) {
        return std::wstring(48,c)+seed;
    };
    try {
        binding_value(key,test_generation(L'a'),executable());
        b::RuntimeBinding first;require(b::read_binding(first,registry.c_str()),"valid binding");
        {b::Handle cancelled;std::atomic<bool> stop{true};
            require(!b::connect_runtime(cancelled,who,GetTickCount64()+1000,&stop,registry.c_str())
                &&GetLastError()==ERROR_CANCELLED,"startup wait cancellation");}
        for(unsigned i=0;i<3;++i)require(b::start_runtime(registry.c_str(),true),"managed autostart");
        {b::Handle ready;require(b::connect_runtime(ready,who,GetTickCount64()+5000,nullptr,registry.c_str()),"connection waits for autostart");fixture_greeting(ready.value);}
        wait_runtime(b::runtime_endpoint(who,first),oldProcess,oldPid);
        {
            s::Client oldClient(s::BrokerConnection{b::runtime_endpoint(who,first)});
            require(oldClient.submit(s::readonly_convert,0,s::reading(L"あい")),"old conversion submit");
            auto reply=await_session(oldClient);
            if(!reply.ok()||!reply.snapshot)std::fprintf(stderr,"old conversion status=0x%08lx code=%u unknown=%d payload=%zu\n",static_cast<unsigned long>(reply.status),reply.code,reply.outcome_unknown,reply.payload.size());
            require(reply.ok()&&reply.snapshot,"old conversion");
            const auto generation=reply.generation;
            binding_value(key,test_generation(L'b'),executable());
            require(b::start_runtime(registry.c_str(),true),"new generation autostart");
            b::RuntimeBinding second;require(b::read_binding(second,registry.c_str()),"new binding");
            wait_runtime(b::runtime_endpoint(who,second),newProcess,newPid);
            require(newPid!=oldPid,"separate generation process");
            client_session(b::runtime_endpoint(who,second));
            Sleep(1200);require(WaitForSingleObject(oldProcess.value,0)==WAIT_TIMEOUT,"old conversion retained through update");
            require(oldClient.submit(s::cancel,generation),"old cancellation submit");reply=await_session(oldClient);require(reply.ok(),"old cancellation after update");
            require(oldClient.submit(s::quit,reply.generation),"old quit submit");reply=await_session(oldClient);require(reply.ok(),"old quit after update");
        }
        require(WaitForSingleObject(oldProcess.value,5000)==WAIT_OBJECT_0,"old server retires after client");
        binding_value(key,L"invalid",executable());
        b::RuntimeBinding rejected;require(!b::read_binding(rejected,registry.c_str())&&rejected.executable.empty(),"invalid binding refused");
        require(WaitForSingleObject(newProcess.value,5000)==WAIT_OBJECT_0,"invalid binding retires server");
        binding_value(key,test_generation(L'c'),L"relative.exe");
        require(!b::read_binding(rejected,registry.c_str()),"relative executable refused");
        binding_value(key,test_generation(L'c'),L"C:\\bad\"name.exe");
        require(!b::read_binding(rejected,registry.c_str()),"quoted executable refused");
    }catch(...) {
        RegCloseKey(key);RegDeleteTreeW(HKEY_CURRENT_USER,registry.c_str());
        for(auto process:{oldProcess.value,newProcess.value})if(process&&process!=INVALID_HANDLE_VALUE)WaitForSingleObject(process,5000);
        throw;
    }
    RegCloseKey(key);require(RegDeleteTreeW(HKEY_CURRENT_USER,registry.c_str())==ERROR_SUCCESS,"private runtime cleanup");
    std::puts("BROKER_LIFECYCLE_OK autostart/singleton/generation-handoff/drain/config-validation synthetic_only");
}
void test_native_setup() {
    const auto key=L"Software\\wnn-win-ime-test\\native-setup\\"+std::to_wstring(GetCurrentProcessId());
    const b::RuntimeBinding first{L"C:\\Program Files\\fixture\\wnn_broker.exe",std::wstring(64,L'a')};
    const b::RuntimeBinding second{L"C:\\Program Files\\other\\wnn_broker.exe",std::wstring(64,L'b')};
    try {
        bool failed=false;try{b::commit_runtime(first,key,key+L"\\Run",[]{return false;},true);}catch(...){failed=true;}
        b::RuntimeBinding actual;require(failed&&!b::read_binding(actual,key.c_str()),"failed first bootstrap leaves binding absent");
        b::commit_runtime(first,key,key+L"\\Run",[]{return true;},true);
        require(b::read_binding(actual,key.c_str())&&b::same_binding(first,actual),"native binding written as one value");
        b::RegistryKey fixture;fixture.open(key,true);DWORD learning=1;
        require(RegSetValueExW(fixture.value,L"LearningEnabled",0,REG_DWORD,reinterpret_cast<BYTE*>(&learning),sizeof(learning))==ERROR_SUCCESS,"private learning flag");
        failed=false;try{b::commit_runtime(second,key,key+L"\\Run",[]{return false;},true);}catch(...){failed=true;}
        require(failed&&b::read_binding(actual,key.c_str())&&b::same_binding(first,actual),"failed update rolls runtime binding back");
        require(wnn_learning_setting_at(key.c_str()),"native setup preserves learning flag");
        b::RegistryKey run;run.open(key+L"\\Run",false);wchar_t command[1024];DWORD type=0,size=sizeof(command);
        require(RegQueryValueExW(run.value,L"TamagoForWindowsBroker",nullptr,&type,reinterpret_cast<BYTE*>(command),&size)==ERROR_SUCCESS&&type==REG_SZ
            &&std::wstring(command)==L"\""+first.executable+L"\" --start","failed update restores logon startup command");
        b::commit_runtime(second,key,key+L"\\Run",[]{return true;},true);
        require(b::read_binding(actual,key.c_str())&&b::same_binding(second,actual),"native setup changes generation");
    }catch(...){RegDeleteTreeW(HKEY_CURRENT_USER,key.c_str());throw;}
    require(RegDeleteTreeW(HKEY_CURRENT_USER,key.c_str())==ERROR_SUCCESS,"private native bootstrap cleanup");
    std::puts("BROKER_NATIVE_SETUP_OK private_registry_atomic_binding_and_rollback_no_dictionary_access");
}
void test_identity(const b::Identity& who) {
    for(unsigned mode=0;mode<2;++mode) {
        const auto name=b::endpoint(who)+L"-test-security-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(mode);
        b::Handle listener(b::create_pipe(name,who,true));require(listener.valid(),"identity fixture pipe");
        auto expected=who;
        if(mode==0){DWORD size=SECURITY_MAX_SID_SIZE;expected.user.resize(size);require(CreateWellKnownSid(WinWorldSid,nullptr,expected.user.data(),&size),"wrong-owner SID");expected.user.resize(size);}
        else ++expected.session;
        b::Handle client;require(!b::connect(client,name,expected)&&!client.valid(),"wrong owner/session rejected");
        require(GetLastError()==static_cast<DWORD>(mode==0?ERROR_INVALID_OWNER:ERROR_NO_SUCH_LOGON_SESSION),"identity rejection reason");
    }
}
void test_registration_denied(const b::Identity& who) {
    const auto name=b::endpoint(who)+L"-test-registration-"+std::to_wstring(GetCurrentProcessId());
    b::Handle listener(b::create_pipe(name,who,true));require(listener.valid(),"registration private listener");
    std::thread worker([&]{if(b::accept(listener.value,5000))serve(listener.value,who,{executable(),L"--fixture",false,0});DisconnectNamedPipe(listener.value);});
    try {
        b::Handle client;require(b::connect(client,name,who),"registration authenticated connection");
        const auto deadline=GetTickCount64()+5000;
        const auto data=wnn::registration::invocation({reinterpret_cast<HWND>(static_cast<UINT_PTR>(0x1234)),L"試験単語"});
        require(b::write(client.value,{wnn::registration::broker_open,1,data},deadline),"registration request frame");
        b::Frame reply;const bool received=b::read(client.value,reply,true,deadline);
        if(!received||reply.operation!=(wnn::registration::broker_open|b::response)||reply.data!=s::numbers({ERROR_ACCESS_DENIED}))
            std::fprintf(stderr,"registration-denial received=%d error=%lu operation=%u bytes=%zu\n",received,GetLastError(),reply.operation,reply.data.size());
        require(received&&reply.operation==(wnn::registration::broker_open|b::response)&&reply.data==s::numbers({ERROR_ACCESS_DENIED}),"unconfigured registration cannot launch a dialog");
        require(b::write(client.value,{b::goodbye,2,{}},deadline),"registration response acknowledgment");
    }catch(...){CancelIoEx(listener.value,nullptr);worker.join();throw;}
    worker.join();
}
void test_browser_denied(const b::Identity& who) {
    const auto name=b::endpoint(who)+L"-test-browser-line-"+std::to_wstring(GetCurrentProcessId());
    b::Handle listener(b::create_pipe(name,who,true));require(listener.valid(),"browser line private listener");
    std::thread worker([&]{if(b::accept(listener.value,5000))serve(listener.value,who,{executable(),L"--fixture",false,0});DisconnectNamedPipe(listener.value);});
    try{
        b::Handle client;require(b::connect(client,name,who),"browser line authenticated connection");
        const auto deadline=GetTickCount64()+5000;
        require(b::write(client.value,{wnn::browser_line::operation,1,{}},deadline),"browser line malformed request");
        b::Frame reply;
        require(b::read(client.value,reply,true,deadline)&&reply.operation==(wnn::browser_line::operation|b::response)
            &&reply.data==s::numbers({static_cast<uint32_t>(E_ACCESSDENIED),1}),"test broker cannot run UI Automation");
        require(b::write(client.value,{b::goodbye,2,{}},deadline),"browser line acknowledgment");
    }catch(...){CancelIoEx(listener.value,nullptr);worker.join();throw;}
    worker.join();
}
void test_settings(const b::Identity& who) {
    for(unsigned mode=0;mode<3;++mode) {
        const auto name=b::endpoint(who)+L"-test-settings-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(mode);
        b::Handle listener(b::create_pipe(name,who,true));require(listener.valid(),"settings listener");
        Backend backend{executable(),L"--fixture",false,0};
        if(mode){backend.settings=executable().substr(0,executable().find_last_of(L"\\")+1)+L"wnn_settings.exe";backend.settings_fixture=true;}
        std::thread worker([&]{if(b::accept(listener.value,5000))serve(listener.value,who,backend);DisconnectNamedPipe(listener.value);});
        try {
            b::Handle client;require(b::connect(client,name,who),"settings authenticated client");
            const auto deadline=GetTickCount64()+5000;const auto payload=mode==2?s::numbers({1}):s::Bytes{};
            require(b::write(client.value,{b::settings_open,1,payload},deadline),"settings frame");b::Frame response;
            const DWORD expected=mode==0?ERROR_ACCESS_DENIED:mode==2?ERROR_INVALID_DATA:ERROR_SUCCESS;
            require(b::read(client.value,response,true,deadline)&&response.operation==(b::settings_open|b::response)&&response.id==1&&response.data==s::numbers({expected}),"settings route configuration and empty-only payload");
            require(b::write(client.value,{b::goodbye,2,{}},deadline),"settings acknowledgment");
        }catch(...){CancelIoEx(listener.value,nullptr);worker.join();throw;}
        worker.join();
    }
}
void test_session(const b::Identity& who,unsigned mode) {
    const auto name=b::endpoint(who)+L"-test-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(mode);
    b::Handle listener(b::create_pipe(name,who,true));require(listener.valid(),"private pipe creation");
    std::atomic<bool> served{false};
    std::thread worker([&]{if(b::accept(listener.value,5000))served=serve(listener.value,who,{executable(),L"--fixture",false,0});DisconnectNamedPipe(listener.value);});
    bool result=false;
    try {
        b::Handle client;require(b::connect(client,name,who),"owner/session verified connect");
        auto deadline=GetTickCount64()+5000;
        require(b::write(client.value,{b::hello,1,{}},deadline),"hello write");b::Frame reply;
        require(b::read(client.value,reply,true,deadline)&&reply.operation==(b::hello|b::response)&&reply.data==s::numbers({0,0,0}),"hello settings");
        auto data=s::numbers({s::magic,s::version,0,1,s::readonly_convert,0,0});
        auto reading=s::reading(L"あい");data.insert(data.end(),reading.begin(),reading.end());
        const auto size=static_cast<uint32_t>(reading.size());std::memcpy(data.data()+8,&size,4);
        if(mode==1){data=s::numbers({s::magic,s::version,0,1,s::policy_save,0,0});}
        if(mode==2){data.resize(b::maximum_request+4);}
        if(mode==3){data=s::numbers({s::magic,s::version,0,1,s::inspect,0,0});}
        require(b::write(client.value,{b::exchange,mode==4?1u:2u,std::move(data)},deadline),"session write");
        const bool received=b::read(client.value,reply,true,deadline);
        if(mode==0) {
            require(received&&reply.id==2&&reply.data.size()>36,"conversion response");
            uint32_t fields[9];std::memcpy(fields,reply.data.data(),sizeof(fields));
            require(fields[0]==0&&fields[1]==0&&fields[2]==s::magic&&fields[5]==1&&fields[6]==s::readonly_convert&&fields[7]==1&&fields[8]==0,"conversion identity");
            s::Reply decoded;decoded.status=static_cast<HRESULT>(fields[0]);decoded.operation=fields[6];decoded.generation=fields[7];decoded.payload.assign(reply.data.begin()+36,reply.data.end());
            auto snapshot=s::parse_snapshot(decoded,2);require(snapshot&&(*snapshot)[0].candidates[0].text==L"甲","conversion candidates");
        }else require(!received,"invalid/learning/inspection/replayed request rejected");
        result=true;
    } catch(...) {CancelIoEx(listener.value,nullptr);worker.join();throw;}
    worker.join();require(result,"client completed");
}
#endif
}
int broker_main(int argc,wchar_t** argv) {
    try {
#ifdef WNN_BROKER_TEST
        if(argc==2&&std::wstring(argv[1])==L"--fixture")return fixture();
        if(argc==4&&std::wstring(argv[1])==L"--managed-fixture") {
            const std::wstring registry=argv[2];
            if(registry.find(L"Software\\wnn-win-ime-test\\broker-runtime\\")!=0)return 64;
            b::RuntimeBinding binding;
            if(!b::read_binding(binding,registry.c_str())||binding.generation!=argv[3]
                ||_wcsicmp(binding.executable.c_str(),executable().c_str()))return 1;
            return managed_server(binding,registry,true);
        }
        if(argc==2&&std::wstring(argv[1])==L"--desktop-lifecycle-test") {
            require(b::normal_runtime_context(),"ordinary desktop runtime context");
            b::Identity who;require(b::current_identity(who),"desktop identity");test_managed(who);return 0;
        }
        if(argc==3&&std::wstring(argv[1])==L"--serve-registration-preview") {
            require(b::normal_runtime_context(),"ordinary desktop registration preview");
            b::Identity who;require(b::current_identity(who),"registration preview owner");
            const std::wstring name=argv[2];require(name.find(b::endpoint(who)+L"-test-registration-preview-")==0,"private registration preview endpoint");
            const auto dialog=executable().substr(0,executable().find_last_of(L"\\")+1)+L"wnn_word_register.exe";
            b::Handle pipe(b::create_pipe(name,who,true));require(pipe.valid(),"registration preview listener");
            for(;;) {
                if(!b::accept(pipe.value,1000)){if(GetLastError()==ERROR_TIMEOUT)continue;return 1;}
                serve(pipe.value,who,{executable(),L"--fixture",false,0,dialog,2});DisconnectNamedPipe(pipe.value);
            }
        }
        if(argc==3&&std::wstring(argv[1])==L"--serve-fixture") {
            b::Identity who;require(b::current_identity(who),"fixture owner");
            const std::wstring name=argv[2];require(name.find(b::endpoint(who)+L"-test-")==0,"private endpoint");
            b::Handle pipe(b::create_pipe(name,who,true));require(pipe.valid(),"fixture listener");
            require(b::accept(pipe.value,15000),"fixture connection");
            const bool ok=serve(pipe.value,who,{executable(),L"--fixture",false,0});
            // client側の切断で終了するため、EOF自体は成功扱いにしない。
            std::printf("BROKER_FIXTURE_SERVER_END completed=%s\n",ok?"true":"false");return 0;
        }
        if(argc==3&&std::wstring(argv[1])==L"--client-fixture") {
            b::Identity who;require(b::current_identity(who),"fixture client identity");
            b::Handle token;DWORD container=0,size=0;
            require(OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token.value)
                &&GetTokenInformation(token.value,TokenIsAppContainer,&container,sizeof(container),&size)&&container==1,"actual AppContainer client");
            bool brokerRoute=false;
            require(wnn::text_service_activation_context(0,brokerRoute)==S_OK&&brokerRoute,"AppContainer routes through broker");
            require(wnn::desktop_activation_context(0)==E_ACCESSDENIED,"AppContainer cannot start direct backend");
            require(wnn::text_service_activation_context(TF_TMF_SECUREMODE,brokerRoute)==E_ACCESSDENIED&&!brokerRoute,"secure mode rejected");
            require(wnn::text_service_activation_context(TF_TMF_UIELEMENTENABLEDONLY,brokerRoute)==E_NOTIMPL&&!brokerRoute,"UI-only mode still unsupported");
            const std::wstring endpoint=argv[2];const auto suffix=endpoint.rfind(L"-test-container-");
            require(suffix!=std::wstring::npos,"test registry suffix");
            const auto registry=L"Software\\wnn-win-ime-test\\broker-container\\"+endpoint.substr(suffix+16);
            const auto input=wnn::read_input_settings(registry.c_str());
            require(input.period&&input.comma&&wnn_learning_setting_at(registry.c_str()),"AppContainer runtime settings readable");
            b::RuntimeBinding runtime;
            require(b::read_binding(runtime,registry.c_str())&&runtime.generation==std::wstring(64,L'a'),"AppContainer runtime binding readable");
            require(!b::normal_runtime_context(),"AppContainer cannot bootstrap runtime");
            HKEY writable=nullptr;const auto writeAccess=RegOpenKeyExW(HKEY_CURRENT_USER,registry.c_str(),0,KEY_SET_VALUE,&writable);
            if(writable)RegCloseKey(writable);
            require(writeAccess==ERROR_ACCESS_DENIED,"AppContainer cannot modify runtime settings");
            client_session(argv[2]);
            std::puts("BROKER_APPCONTAINER_CLIENT_OK synthetic_conversion_no_dictionaries");return 0;
        }
        if(argc==2&&std::wstring(argv[1])==L"--self-test") {
            b::Identity who;require(b::current_identity(who),"current identity");
            test_native_setup();test_browser_denied(who);test_registration_denied(who);test_settings(who);test_identity(who);test_managed(who);test_async(who);test_idle(who,false);test_idle(who,true);
            for(unsigned mode=0;mode<3;++mode)test_failure(who,mode);
            for(unsigned mode=0;mode<5;++mode)test_session(who,mode);
            std::puts("BROKER_TEST_OK conversion/identity/learning-denial/inspection-denial/limits/replay");return 0;
        }
        return 64;
#else
        if(!b::normal_runtime_context())return 1;
        if(argc==2&&std::wstring(argv[1])==L"--configure"){b::configure_installed_runtime(executable());return 0;}
        if(argc==2&&std::wstring(argv[1])==L"--start")return b::start_runtime()?0:1;
        if(argc!=3||std::wstring(argv[1])!=L"--serve"||!b::valid_generation(argv[2]))return 64;
        b::RuntimeBinding binding;
        if(!b::read_binding(binding)||binding.generation!=argv[2]||_wcsicmp(binding.executable.c_str(),executable().c_str()))return 1;
        const auto settingsAccess=wnn::allow_runtime_settings_read();
        if(settingsAccess!=ERROR_SUCCESS)return 1;
        return managed_server(binding,WNN_LEARNING_KEY);
#endif
    }catch(const std::exception& error){std::fprintf(stderr,"BROKER_FAILED %s\n",error.what());return 1;}
}

#ifdef WNN_BROKER_TEST
int wmain(int argc,wchar_t** argv) {return broker_main(argc,argv);}
#else
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int) {return broker_main(__argc,__wargv);}
#endif
