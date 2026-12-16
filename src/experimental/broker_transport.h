// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#pragma push_macro("small")
#include <sddl.h>
#include <aclapi.h>
#include <cstdint>
#include <atomic>
#include <cstring>
#include <string>
#include <vector>
#pragma pop_macro("small")

namespace wnn::broker {
constexpr uint32_t wire_magic=0x574e4231, wire_version=1;
constexpr uint32_t hello=1, exchange=2, goodbye=3, registration_open=4, settings_open=5, logical_line=6, response=0x80000000;
constexpr DWORD client_access=FILE_READ_DATA|FILE_WRITE_DATA|FILE_READ_ATTRIBUTES|READ_CONTROL|SYNCHRONIZE;
static_assert(client_access==0x120083);
constexpr uint32_t maximum_request=16412, maximum_response=4*1024*1024+64;
struct Handle {
    HANDLE value=nullptr;
    Handle()=default; explicit Handle(HANDLE h):value(h){}
    ~Handle(){close();}
    Handle(const Handle&)=delete; Handle& operator=(const Handle&)=delete;
    void close(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);value=nullptr;}
    bool valid()const{return value&&value!=INVALID_HANDLE_VALUE;}
};
struct Identity {std::vector<BYTE> user;DWORD session=0;};
inline bool identity(HANDLE token,Identity& out) {
    DWORD size=0;GetTokenInformation(token,TokenUser,nullptr,0,&size);
    if(!size||size>65536)return false;
    std::vector<BYTE> bytes(size);
    if(!GetTokenInformation(token,TokenUser,bytes.data(),size,&size))return false;
    auto sid=reinterpret_cast<TOKEN_USER*>(bytes.data())->User.Sid;
    out.user.resize(GetLengthSid(sid));
    if(!CopySid(static_cast<DWORD>(out.user.size()),out.user.data(),sid))return false;
    return GetTokenInformation(token,TokenSessionId,&out.session,sizeof(out.session),&size)!=FALSE;
}
inline bool current_identity(Identity& out) {
    Handle token;if(!OpenProcessToken(GetCurrentProcess(),TOKEN_QUERY,&token.value))return false;
    return identity(token.value,out);
}
inline std::wstring endpoint(const Identity& who) {
    LPWSTR sid=nullptr;if(who.user.empty()||!ConvertSidToStringSidW(const_cast<BYTE*>(who.user.data()),&sid))return {};
    std::wstring name=L"\\\\.\\pipe\\TamagoForWindows-v1-"+std::to_wstring(who.session)+L"-"+sid;
    LocalFree(sid);return name;
}
inline bool finish_io(HANDLE pipe,OVERLAPPED& ov,BOOL immediate,DWORD& count,ULONGLONG deadline,const std::atomic<bool>* stop=nullptr) {
    bool done=immediate!=FALSE;
    if(!done&&GetLastError()==ERROR_IO_PENDING) {
        DWORD waited=WAIT_TIMEOUT;
        while(GetTickCount64()<deadline&&!(stop&&*stop)) {
            const auto now=GetTickCount64();if(now>=deadline)break;
            const auto remaining=deadline-now;
            waited=WaitForSingleObject(ov.hEvent,static_cast<DWORD>(remaining>50?50:remaining));
            if(waited!=WAIT_TIMEOUT)break;
        }
        if(waited==WAIT_OBJECT_0)done=GetOverlappedResult(pipe,&ov,&count,FALSE)!=FALSE;
        else {
            CancelIoEx(pipe,&ov);
            // OVERLAPPED領域は取消完了まで保持する。UIスレッドからは呼ばない。
            GetOverlappedResult(pipe,&ov,&count,TRUE);
            SetLastError(stop&&*stop?ERROR_CANCELLED:ERROR_TIMEOUT);
        }
    }
    return done;
}
inline bool transfer(HANDLE pipe,bool write,void* data,DWORD length,ULONGLONG deadline,const std::atomic<bool>* stop=nullptr) {
    DWORD offset=0;
    while(offset<length) {
        Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!event.valid())return false;
        OVERLAPPED ov{};ov.hEvent=event.value;DWORD count=0;
        auto address=static_cast<BYTE*>(data)+offset;
        const BOOL ready=write?WriteFile(pipe,address,length-offset,&count,&ov):ReadFile(pipe,address,length-offset,&count,&ov);
        if(!finish_io(pipe,ov,ready,count,deadline,stop)||!count)return false;
        offset+=count;
    }
    return true;
}
struct Frame {uint32_t operation=0,id=0;std::vector<BYTE> data;};
inline bool read(HANDLE pipe,Frame& frame,bool reply,ULONGLONG deadline,const std::atomic<bool>* stop=nullptr,
    DWORD authenticated_frame_timeout=0) {
    uint32_t h[5]{};
    DWORD offset=0;
    if(authenticated_frame_timeout) {
        // 認証済み接続は操作待ちで切断しない。最初の1byteから受信期限を数える。
        if(!transfer(pipe,false,h,1,~ULONGLONG{0},stop))return false;
        offset=1;deadline=GetTickCount64()+authenticated_frame_timeout;
    }
    if(!transfer(pipe,false,reinterpret_cast<BYTE*>(h)+offset,sizeof(h)-offset,deadline,stop))return false;
    if(h[0]!=wire_magic||h[1]!=wire_version||!h[3]
       ||(h[2]!=(hello|(reply?response:0))&&h[2]!=(exchange|(reply?response:0))&&h[2]!=(registration_open|(reply?response:0))&&h[2]!=(settings_open|(reply?response:0))&&h[2]!=(logical_line|(reply?response:0))&&(reply||h[2]!=goodbye))
       ||h[4]>(reply?maximum_response:maximum_request)||(!reply&&h[4]%4)){SetLastError(ERROR_INVALID_DATA);return false;}
    frame.operation=h[2];frame.id=h[3];frame.data.resize(h[4]);
    return transfer(pipe,false,frame.data.data(),h[4],deadline,stop);
}
inline bool write(HANDLE pipe,const Frame& frame,ULONGLONG deadline,const std::atomic<bool>* stop=nullptr) {
    if(frame.data.size()>maximum_response||(!(frame.operation&response)&&frame.data.size()%4))return false;
    uint32_t h[]={wire_magic,wire_version,frame.operation,frame.id,static_cast<uint32_t>(frame.data.size())};
    return transfer(pipe,true,h,sizeof(h),deadline,stop)
        &&transfer(pipe,true,const_cast<BYTE*>(frame.data.data()),static_cast<DWORD>(frame.data.size()),deadline,stop);
}
inline HANDLE create_pipe(const std::wstring& name,const Identity& who,bool first) {
    LPWSTR sid=nullptr;if(!ConvertSidToStringSidW(const_cast<BYTE*>(who.user.data()),&sid))return INVALID_HANDLE_VALUE;
    // AppContainerには通信に必要な権利だけ。別のpipe instance作成権限は与えない。
    const std::wstring text=L"D:P(A;;GA;;;SY)(A;;GA;;;"+std::wstring(sid)+L")(A;;0x120083;;;AC)S:(ML;;NW;;;LW)";
    LocalFree(sid);PSECURITY_DESCRIPTOR sd=nullptr;
    if(!ConvertStringSecurityDescriptorToSecurityDescriptorW(text.c_str(),SDDL_REVISION_1,&sd,nullptr))return INVALID_HANDLE_VALUE;
    SECURITY_ATTRIBUTES sa{sizeof(sa),sd,FALSE};
    HANDLE pipe=CreateNamedPipeW(name.c_str(),PIPE_ACCESS_DUPLEX|FILE_FLAG_OVERLAPPED|(first?FILE_FLAG_FIRST_PIPE_INSTANCE:0),
        PIPE_TYPE_BYTE|PIPE_WAIT|PIPE_REJECT_REMOTE_CLIENTS,17,65536,65536,0,&sa);
    LocalFree(sd);return pipe;
}
inline bool accept(HANDLE pipe,DWORD timeout=30000) {
    Handle event(CreateEventW(nullptr,TRUE,FALSE,nullptr));if(!event.valid())return false;
    OVERLAPPED ov{};ov.hEvent=event.value;DWORD count=0;
    BOOL ready=ConnectNamedPipe(pipe,&ov);
    if(!ready&&GetLastError()==ERROR_PIPE_CONNECTED)return true;
    return finish_io(pipe,ov,ready,count,GetTickCount64()+timeout);
}
inline bool client_identity(HANDLE pipe,const Identity& owner) {
    // 初回メッセージを読んだ後、その送信者tokenを確認する。
    if(!ImpersonateNamedPipeClient(pipe))return false;
    Handle token;Identity peer;
    const bool ok=OpenThreadToken(GetCurrentThread(),TOKEN_QUERY,TRUE,&token.value)&&identity(token.value,peer);
    if(!RevertToSelf())TerminateProcess(GetCurrentProcess(),ERROR_CANNOT_IMPERSONATE);
    return ok&&peer.session==owner.session&&EqualSid(peer.user.data(),const_cast<BYTE*>(owner.user.data()));
}
inline bool connect(Handle& pipe,const std::wstring& name,const Identity& owner,DWORD* stage=nullptr) {
    if(stage)*stage=1;
    pipe.value=CreateFileW(name.c_str(),client_access,0,nullptr,OPEN_EXISTING,
        FILE_FLAG_OVERLAPPED|SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
    if(!pipe.valid())return false;
    if(stage)*stage=2;
    PSID sid=nullptr;PSECURITY_DESCRIPTOR sd=nullptr;
    const DWORD error=GetSecurityInfo(pipe.value,SE_KERNEL_OBJECT,OWNER_SECURITY_INFORMATION,&sid,nullptr,nullptr,nullptr,&sd);
    const bool same=error==ERROR_SUCCESS&&sid&&EqualSid(sid,const_cast<BYTE*>(owner.user.data()));
    if(sd)LocalFree(sd);
    ULONG session=0;
    if(!same){pipe.close();SetLastError(error?error:ERROR_INVALID_OWNER);return false;}
    if(stage)*stage=3;
    if(!GetNamedPipeServerSessionId(pipe.value,&session)){const auto why=GetLastError();pipe.close();SetLastError(why);return false;}
    if(session!=owner.session){pipe.close();SetLastError(ERROR_NO_SUCH_LOGON_SESSION);return false;}
    return true;
}
}
