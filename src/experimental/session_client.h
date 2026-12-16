// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#include "learning_report.h"
#include "latency_sample.h"
#include "broker_transport.h"
#include "broker_runtime.h"
#include "child_output_pipe.h"
#include "backend_reuse_key.h"
#include "session_fault.h"
#include <chrono>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace wnn::session {
using Bytes = std::vector<unsigned char>;
constexpr uint32_t magic = 0x574e5331, version = 1;
constexpr size_t request_limit = 16384, response_limit = 4 * 1024 * 1024;
enum Operation : uint32_t { convert = 1, resize = 2, commit = 3, cancel = 4, quit = 5, inspect = 6, save = 7, readonly_convert = 8, readonly_resize = 9, reset_session = 12, policy_commit = WNN_POLICY_COMMIT, policy_save = WNN_POLICY_SAVE, registration_metadata=20, registration_apply=21 };
inline bool learning_operation(uint32_t op) { return op == commit || op == save || op == policy_commit || op == policy_save || op == registration_apply; }
inline void number(Bytes& bytes, uint32_t value) {
    const auto old = bytes.size(); bytes.resize(old + 4); std::memcpy(bytes.data() + old, &value, 4);
}
inline Bytes numbers(std::initializer_list<uint32_t> values) {
    Bytes bytes; for (auto value : values) number(bytes, value); return bytes;
}
inline Bytes reading(const std::wstring& text) {
    if (text.empty() || text.size() > 256) return {};
    for (auto c : text) if (!c || (c >= 0xd800 && c <= 0xdfff)) return {};
    Bytes bytes; number(bytes, static_cast<uint32_t>(text.size()));
    const auto old = bytes.size(); bytes.resize(old + text.size() * 2);
    std::memcpy(bytes.data() + old, text.data(), text.size() * 2);
    while (bytes.size() % 4) bytes.push_back(0);
    return bytes;
}
struct Candidate { uint32_t dictionary, entry; std::wstring text; };
struct Segment { uint32_t reading_length; std::vector<Candidate> candidates; uint32_t selected = 0; };
struct Snapshot { uint32_t generation; std::vector<Segment> segments; };
inline uint64_t clock_tick() {
    LARGE_INTEGER value{}; QueryPerformanceCounter(&value); return static_cast<uint64_t>(value.QuadPart);
}
struct Reply {
    RequestTiming timing;
    HRESULT status = E_FAIL;
    uint32_t operation = 0, id = 0, generation = 0, code = 0;
    bool outcome_unknown = false;
    Bytes payload;
    std::shared_ptr<const Snapshot> snapshot;
    std::optional<wnn_policy_report> detail;
    bool ok() const { return SUCCEEDED(status) && code == 0; }
};
inline std::optional<wnn_policy_report> parse_learning_report(const Reply& reply) {
    static_assert(sizeof(wnn_policy_report) == WNN_POLICY_REPORT_WORDS * 4);
    if (!reply.ok() || (reply.operation != policy_commit && reply.operation != policy_save)
        || reply.payload.size() != sizeof(wnn_policy_report)) return {};
    wnn_policy_report r{}; std::memcpy(&r, reply.payload.data(), sizeof(r));
    if (r.version != WNN_POLICY_REPORT_VERSION || r.operation != reply.operation || r.consumed != 1
        || r.update_complete > 1 || r.update_unknown > 1 || r.save_unknown > 1 || r.save_used > 1
        || r.attempted > 65536 || r.skipped > 131072 || r.updated > r.attempted || r.failed > 1
        || r.updated + r.failed != r.attempted || r.save_attempted > 64 || r.saved > r.save_attempted
        || r.saved + r.save_failed != r.save_attempted
        || (r.update_complete && (r.failed || r.update_error || r.update_unknown))
        || (r.update_unknown && (!r.failed || !r.update_error))
        || (r.save_unknown && (!r.save_failed || !r.save_error || !r.save_used))
        || (r.operation == policy_commit && (r.save_used || r.save_attempted || r.save_error || r.save_unknown))
        || (r.operation == policy_save && (!r.save_used || r.update_unknown))) return {};
    return r;
}
inline bool same_update(const wnn_policy_report& a, const wnn_policy_report& b) {
    return a.update_complete == b.update_complete && a.attempted == b.attempted && a.updated == b.updated
        && a.skipped == b.skipped && a.failed == b.failed && a.update_error == b.update_error
        && a.update_unknown == b.update_unknown && a.consumed == b.consumed;
}
inline std::optional<std::vector<Segment>> parse_snapshot(const Reply& reply, size_t reading_length) {
    if (!reply.ok() || !reply.generation || reply.payload.size() > response_limit) return {};
    size_t offset = 0, total = 0, candidates = 0;
    auto get = [&](uint32_t& value) {
        if (reply.payload.size() - offset < 4) return false;
        std::memcpy(&value, reply.payload.data() + offset, 4); offset += 4; return true;
    };
    uint32_t count;
    if (!get(count) || !count || count > 64) return {};
    std::vector<Segment> result;
    for (uint32_t i = 0; i < count; ++i) {
        Segment segment{}; uint32_t size;
        if (!get(segment.reading_length) || !segment.reading_length || segment.reading_length > 256
            || !get(size) || !size || size > 4096 - candidates) return {};
        if ((reply.operation == readonly_convert || reply.operation == readonly_resize)
            && (!get(segment.selected) || segment.selected >= size)) return {};
        total += segment.reading_length; candidates += size;
        if (total > 256) return {};
        for (uint32_t j = 0; j < size; ++j) {
            Candidate item{}; uint32_t length;
            if (!get(item.dictionary) || !get(item.entry) || !get(length) || !length || length > 1024
                || reply.payload.size() - offset < length * 2) return {};
            item.text.resize(length);
            std::memcpy(item.text.data(), reply.payload.data() + offset, length * 2); offset += length * 2;
            for (size_t k = 0; k < item.text.size(); ++k) {
                auto c = item.text[k];
                if (!c) return {};
                if (c >= 0xd800 && c <= 0xdbff) {
                    if (++k >= item.text.size() || item.text[k] < 0xdc00 || item.text[k] > 0xdfff) return {};
                } else if (c >= 0xdc00 && c <= 0xdfff) return {};
            }
            segment.candidates.push_back(std::move(item));
        }
        result.push_back(std::move(segment));
    }
    if (total != reading_length || offset != reply.payload.size()) return {};
    return result;
}
struct BrokerConnection {std::wstring endpoint;};
class Client {
    struct Request { uint32_t operation, generation; Bytes payload; DWORD timeout; uint64_t submitted; };
    struct State {
        std::atomic<bool> stop{false}, finished{false};
        std::atomic<DWORD> pid{0}, punctuation{0};
        std::atomic<bool> broker_learning{false}, broker_ready{false};
        std::mutex mutex; std::condition_variable wake, reply_ready;
        bool busy = false;
        std::optional<Request> pending;
        std::optional<Reply> result;
        std::shared_ptr<const Snapshot> snapshot;
        // 構築後は不変。通知にはService/COMの寿命を持ち込まない。
        std::function<void()> ready;
    };
    static void notify(const std::shared_ptr<State>& state) noexcept {
        state->reply_ready.notify_all();
        try { if (state->ready) state->ready(); } catch (...) {} // 失敗時は従来のpollで回収。
    }
    struct Handle {
        HANDLE value = nullptr;
        Handle() = default;
        explicit Handle(HANDLE h) : value(h) {}
        ~Handle() { close(); }
        Handle(const Handle&) = delete;
        Handle& operator=(const Handle&) = delete;
        void close() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); value = nullptr; }
    };
    struct Process {
        Handle child, job, input, output;
        uint32_t last_id=0, generation=0;
        HRESULT start(const std::wstring& executable, const std::wstring& arguments, const std::shared_ptr<State>& state) {
            SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
            Handle child_input, child_output;
            if (!open_child_output_pipe(output.value, child_output.value, &state->stop)
                || !CreatePipe(&child_input.value, &input.value, &security, 0)
                || !SetHandleInformation(input.value, HANDLE_FLAG_INHERIT, 0)) return HRESULT_FROM_WIN32(GetLastError());
            Handle null(CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                   &security, OPEN_EXISTING, 0, nullptr));
            if (null.value == INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());
            job.value = CreateJobObjectW(nullptr, nullptr);
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
            limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            if (!job.value || !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
                return HRESULT_FROM_WIN32(GetLastError());
            SIZE_T size = 0;
            InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
            std::vector<unsigned char> storage(size);
            auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
            if (!InitializeProcThreadAttributeList(attributes, 1, 0, &size)) return HRESULT_FROM_WIN32(GetLastError());
            struct Guard { LPPROC_THREAD_ATTRIBUTE_LIST p; ~Guard() { DeleteProcThreadAttributeList(p); } } guard{attributes};
            HANDLE inherited[] = {child_input.value, child_output.value, null.value};
            if (!UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited), nullptr, nullptr))
                return HRESULT_FROM_WIN32(GetLastError());
            STARTUPINFOEXW startup{}; startup.StartupInfo.cb = sizeof(startup); startup.lpAttributeList = attributes;
            startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
            startup.StartupInfo.hStdInput = child_input.value; startup.StartupInfo.hStdOutput = child_output.value;
            startup.StartupInfo.hStdError = null.value;
            PROCESS_INFORMATION process{};
            auto command = L"\"" + executable + L"\" " + arguments;
            if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
                CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
                &startup.StartupInfo, &process)) return HRESULT_FROM_WIN32(GetLastError());
            child.value = process.hProcess; Handle thread(process.hThread);
            if (!AssignProcessToJobObject(job.value, child.value) || ResumeThread(thread.value) == static_cast<DWORD>(-1)) {
                auto error = HRESULT_FROM_WIN32(GetLastError()); TerminateProcess(child.value, 1); return error;
            }
            state->pid = process.dwProcessId;
            return S_OK;
        }
        Reply exchange(const Request& request, uint32_t id, const std::shared_ptr<State>& state) {
            Reply reply; reply.id = id; reply.operation = request.operation;
            Bytes packet = numbers({magic, version, static_cast<uint32_t>(request.payload.size()), id,
                                    request.operation, request.generation, 0});
            packet.insert(packet.end(), request.payload.begin(), request.payload.end());
            const auto deadline = GetTickCount64() + request.timeout;
            Handle sent(CreateEventW(nullptr, TRUE, FALSE, nullptr));
            if (!sent.value) { reply.status=HRESULT_FROM_WIN32(GetLastError()); return reply; }
            std::atomic<bool> write_ok{false};
            std::thread writer([&] {
                DWORD total = 0, count;
                while (total < packet.size()) {
                    if (!WriteFile(input.value, packet.data() + total, static_cast<DWORD>(packet.size() - total), &count, nullptr) || !count) {
                        SetEvent(sent.value); return;
                    }
                    total += count;
                }
                write_ok = true; SetEvent(sent.value);
            });
            bool success = false;
            struct Guard {
                Handle& job; std::thread& writer; bool& success;
                ~Guard() { if (!success) job.close(); CancelSynchronousIo(writer.native_handle()); writer.join(); }
            } guard{job, writer, success};
            // 確定・保存は送信開始後の失敗を「結果不明」として扱い、自動再試行しない。
            reply.outcome_unknown = learning_operation(request.operation);
            auto read = [&](void* data, DWORD size) -> HRESULT {
                if (state->stop) return HRESULT_FROM_WIN32(ERROR_CANCELLED);
                if (GetTickCount64() >= deadline) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
                if (!broker::transfer(output.value, false, data, size, deadline, &state->stop))
                    return HRESULT_FROM_WIN32(GetLastError() ? GetLastError() : ERROR_BROKEN_PIPE);
                return S_OK;
            };
            uint32_t header[7]{};
            reply.status = read(header, sizeof(header));
            if (FAILED(reply.status)) {
                record_validation_fault(6,GetProcessId(child.value),request.operation,id,request.generation,nullptr);
                return reply;
            }
            if (header[0] != magic || header[1] != version || header[2] > response_limit || header[3] != id
                || header[4] != request.operation || header[6] > 2 || (header[6] && header[2])
                || (!header[6] && (request.operation == commit || request.operation == cancel || request.operation == save || request.operation == quit || request.operation == reset_session) && header[2])
                || (!header[6] && (request.operation == policy_commit || request.operation == policy_save) && header[2] != sizeof(wnn_policy_report))
                || (!header[6] && request.operation == inspect && header[2] != 64)) {
                record_validation_fault(1,GetProcessId(child.value),request.operation,id,request.generation,header);
                reply.status = HRESULT_FROM_WIN32(ERROR_INVALID_DATA); return reply;
            }
            if (!header[6] && (((request.operation == convert || request.operation == readonly_convert) && !header[5])
                || ((request.operation == resize || request.operation == readonly_resize) && header[5] <= request.generation)
                || ((request.operation == commit || request.operation == cancel || request.operation == save || request.operation == quit || request.operation == policy_commit || request.operation == policy_save || request.operation == reset_session)
                    && header[5] != request.generation))) {
                record_validation_fault(2,GetProcessId(child.value),request.operation,id,request.generation,header);
                reply.status = HRESULT_FROM_WIN32(ERROR_INVALID_DATA); return reply;
            }
            reply.generation = header[5]; reply.code = header[6]; reply.payload.resize(header[2]);
            reply.status = read(reply.payload.data(), header[2]);
            if (FAILED(reply.status)) {
                record_validation_fault(7,GetProcessId(child.value),request.operation,id,request.generation,header);
                return reply;
            }
            for (;;) {
                const auto now=GetTickCount64();
                if (state->stop || now >= deadline) {
                    reply.status = HRESULT_FROM_WIN32(state->stop ? ERROR_CANCELLED : ERROR_TIMEOUT); return reply;
                }
                const auto remaining=deadline-now;
                const auto waited=WaitForSingleObject(sent.value,static_cast<DWORD>(remaining>50?50:remaining));
                if (waited==WAIT_OBJECT_0) break;
                if (waited!=WAIT_TIMEOUT) { reply.status=HRESULT_FROM_WIN32(GetLastError()); return reply; }
            }
            if (!write_ok) { reply.status = E_FAIL; return reply; }
            reply.outcome_unknown = header[6] == 2 && learning_operation(request.operation);
            if (!header[6] && (request.operation == policy_commit || request.operation == policy_save)) {
                reply.detail = parse_learning_report(reply);
                if (!reply.detail) {
                    record_validation_fault(3,GetProcessId(child.value),request.operation,id,request.generation,header,reply.payload.data(),reply.payload.size());
                    reply.status = HRESULT_FROM_WIN32(ERROR_INVALID_DATA); reply.outcome_unknown = true; return reply;
                }
                reply.outcome_unknown = reply.detail->update_unknown || reply.detail->save_unknown;
            }
            success = true;
            return reply;
        }
    };
    static Reply broker_exchange(broker::Handle& pipe,const Request& request,uint32_t id,const std::shared_ptr<State>& state) {
        Reply reply;reply.id=id;reply.operation=request.operation;
        if(state->stop){reply.status=HRESULT_FROM_WIN32(ERROR_CANCELLED);return reply;}
        if(learning_operation(request.operation)&&!state->broker_learning){reply.status=E_ACCESSDENIED;return reply;}
        auto data=numbers({magic,version,static_cast<uint32_t>(request.payload.size()),id,request.operation,request.generation,0});
        data.insert(data.end(),request.payload.begin(),request.payload.end());
        const auto deadline=GetTickCount64()+request.timeout;
        reply.outcome_unknown=learning_operation(request.operation);
        broker::Frame response;
        if(!broker::write(pipe.value,{broker::exchange,id+1,std::move(data)},deadline,&state->stop)
            ||!broker::read(pipe.value,response,true,deadline,&state->stop)){
            reply.status=HRESULT_FROM_WIN32(GetLastError()?GetLastError():ERROR_BROKEN_PIPE);return reply;
        }
        auto invalid=[&]{reply.status=HRESULT_FROM_WIN32(ERROR_INVALID_DATA);return reply;};
        if(response.operation!=(broker::exchange|broker::response)||response.id!=id+1||response.data.size()<36)return invalid();
        uint32_t fields[9];std::memcpy(fields,response.data.data(),sizeof(fields));
        const auto* h=fields+2;const auto remote=static_cast<HRESULT>(fields[0]);
        if(fields[1]>1||h[0]!=magic||h[1]!=version||h[2]!=response.data.size()-36||h[2]>response_limit
            ||h[3]!=id||h[4]!=request.operation||h[6]>2||(h[6]&&h[2]))return invalid();
        if(SUCCEEDED(remote)&&!h[6]) {
            if(((request.operation==readonly_convert)&&!h[5])
                ||((request.operation==readonly_resize)&&h[5]<=request.generation)
                ||((request.operation==cancel||request.operation==quit||request.operation==policy_commit||request.operation==policy_save)&&h[5]!=request.generation)
                ||((request.operation==cancel||request.operation==quit)&&h[2])
                ||((request.operation==policy_commit||request.operation==policy_save)&&h[2]!=sizeof(wnn_policy_report)))return invalid();
        }
        reply.status=remote;reply.generation=h[5];reply.code=h[6];
        reply.payload.assign(response.data.begin()+36,response.data.end());
        reply.outcome_unknown=learning_operation(request.operation)&&(fields[1]||h[6]==2);
        if(reply.ok()&&(request.operation==policy_commit||request.operation==policy_save)) {
            reply.detail=parse_learning_report(reply);
            if(!reply.detail){reply.status=HRESULT_FROM_WIN32(ERROR_INVALID_DATA);reply.outcome_unknown=true;}
            else reply.outcome_unknown=reply.detail->update_unknown||reply.detail->save_unknown;
        }
        if(FAILED(remote)||(request.operation==quit&&reply.ok())) {
            // 相手が最終応答を破棄して閉じないよう、受信後に終了確認を返す。
            broker::write(pipe.value,{broker::goodbye,id+2,{}},deadline,&state->stop);
        }
        return reply;
    }
    static void run_broker(const std::shared_ptr<State>& state,const BrokerConnection& connection) {
        broker::Handle pipe;bool started=false;uint32_t id=0,reading_length=0;
        for(;;) {
            std::optional<Request> request;
            {
                std::unique_lock<std::mutex> lock(state->mutex);
                state->wake.wait(lock,[&]{return state->stop||state->pending.has_value();});
                if(state->stop)break;
                request=std::move(state->pending);state->pending.reset();
            }
            RequestTiming timing{request->submitted,clock_tick(),0,0};
            Reply reply;reply.id=++id;reply.operation=request->operation;
            try {
                if(!started) {
                    broker::Identity who;
                    if(!broker::current_identity(who))reply.status=HRESULT_FROM_WIN32(GetLastError());
                    else {
                        const auto deadline=GetTickCount64()+request->timeout;
                        const bool connected=connection.endpoint.empty()
                            ?broker::connect_runtime(pipe,who,deadline,&state->stop)
                            :broker::connect(pipe,connection.endpoint,who);
                        if(!connected)reply.status=HRESULT_FROM_WIN32(GetLastError());
                        else {
                            broker::Frame response;
                            if(!broker::write(pipe.value,{broker::hello,1,{}},deadline,&state->stop)
                                ||!broker::read(pipe.value,response,true,deadline,&state->stop))reply.status=HRESULT_FROM_WIN32(GetLastError()?GetLastError():ERROR_BROKEN_PIPE);
                            else if(response.operation!=(broker::hello|broker::response)||response.id!=1||response.data.size()!=12)reply.status=HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
                            else {
                                uint32_t settings[3];std::memcpy(settings,response.data.data(),sizeof(settings));
                                if(settings[0]||settings[1]>1||settings[2]>3)reply.status=HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
                                else {state->broker_learning=settings[1]!=0;state->punctuation=settings[2];state->broker_ready=true;started=true;reply.status=S_OK;}
                            }
                        }
                    }
                } else reply.status=S_OK;
                if(SUCCEEDED(reply.status)) {
                    timing.connected=clock_tick();
                    reply=broker_exchange(pipe,*request,id,state);
                    if(reply.ok()&&(request->operation==readonly_convert||request->operation==readonly_resize)) {
                        if(request->operation==readonly_convert&&request->payload.size()>=4)std::memcpy(&reading_length,request->payload.data(),4);
                        auto parsed=parse_snapshot(reply,reading_length);
                        if(!reading_length||!parsed)reply.status=HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
                        else reply.snapshot=std::make_shared<const Snapshot>(Snapshot{reply.generation,std::move(*parsed)});
                    }
                }
            }catch(...){reply.status=E_OUTOFMEMORY;reply.outcome_unknown=started&&learning_operation(request->operation);}
            timing.ready=clock_tick();reply.timing=timing;
            const bool ended=FAILED(reply.status)||(request->operation==quit&&reply.ok())||id==UINT32_MAX-2;
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                if(reply.snapshot)state->snapshot=reply.snapshot;
                state->result=std::move(reply);if(ended)state->stop=true;
            }
            notify(state);
            if(ended)break;
        }
        pipe.close();state->finished=true;state->reply_ready.notify_all();
    }
    // 各process内で少数の準備済み接続を保持。所有者は常に1 workerだけ。
    struct CachedProcess {
        std::wstring executable,arguments;std::string key;
        std::unique_ptr<Process> process;ULONGLONG returned;
    };
    struct Pool {std::mutex mutex;std::vector<CachedProcess> idle;};
    static Pool& pool() {static Pool value;return value;}
    static void run(const std::shared_ptr<State>& state, const std::wstring& executable,
                    const std::wstring& arguments,const std::function<std::string()>& reuse) {
        std::unique_ptr<Process> process;
        bool started=false,healthy=true,borrowed=false;uint32_t reading_length=0;
        std::string key;
        // 読取失敗や設定変更時には旧環境を採用しない。
        if(reuse)try{key=reuse();}catch(...){}
        if(!key.empty()) {
            auto& cache=pool();std::lock_guard<std::mutex> lock(cache.mutex);
            const auto now=GetTickCount64();
            for(auto it=cache.idle.begin();it!=cache.idle.end();) {
                if(now-it->returned>60000||it->key!=key||WaitForSingleObject(it->process->child.value,0)!=WAIT_TIMEOUT)
                    it=cache.idle.erase(it);
                else if(!process&&it->executable==executable&&it->arguments==arguments) {
                    process=std::move(it->process);it=cache.idle.erase(it);started=healthy=borrowed=true;
                    state->pid=GetProcessId(process->child.value);
                }else ++it;
            }
        }
        if(!process)process=std::make_unique<Process>();
        for (;;) {
            std::optional<Request> request;
            {
                std::unique_lock<std::mutex> lock(state->mutex);
                state->wake.wait(lock, [&] { return state->stop || state->pending.has_value(); });
                if (state->stop) break;
                request = std::move(state->pending); state->pending.reset();
            }
            RequestTiming timing{request->submitted,clock_tick(),0,0};
            Reply reply; reply.operation = request->operation;
            auto id=++process->last_id;reply.id=id;
            const auto began=GetTickCount64();
            try {
                reply.status = started ? S_OK : process->start(executable, arguments, state);
                if (SUCCEEDED(reply.status)) {
                    timing.connected=clock_tick();
                    started = true; reply = process->exchange(*request, id, state);
                    // 待機中にjserverが切れた場合、未更新の最初の変換だけを新規接続でやり直す。
                    // 確定/保存/伸縮は再送しない。停止/期限到達時にも再送しない。
                    const auto spent=GetTickCount64()-began;
                    if(borrowed&&request->operation==readonly_convert&&!reply.ok()&&!state->stop&&spent<request->timeout) {
                        process=std::make_unique<Process>();
                        reply.status=process->start(executable,arguments,state);
                        id=++process->last_id;
                        if(SUCCEEDED(reply.status)) {
                            Request retry=*request;retry.timeout-=static_cast<DWORD>(spent);
                            reply=process->exchange(retry,id,state);
                        }
                    }
                    borrowed=false;
                    if (reply.ok() && (request->operation == convert || request->operation == resize
                        || request->operation == readonly_convert || request->operation == readonly_resize)) {
                        if ((request->operation == convert || request->operation == readonly_convert) && request->payload.size() >= 4)
                            std::memcpy(&reading_length, request->payload.data(), 4);
                        auto parsed = parse_snapshot(reply, reading_length);
                        if (!reading_length || !parsed) reply.status = HRESULT_FROM_WIN32(ERROR_INVALID_DATA);
                        else reply.snapshot = std::make_shared<const Snapshot>(Snapshot{reply.generation, std::move(*parsed)});
                    }
                }
            } catch (...) {
                reply.status = E_OUTOFMEMORY;
                reply.outcome_unknown = started && learning_operation(request->operation);
            }
            if(reply.ok())process->generation=reply.generation;
            // 失敗、部分更新/保存、結果不明は再利用しない。再送もしない。
            healthy=healthy&&reply.ok()&&!reply.outcome_unknown;
            if(reply.detail)healthy=healthy&&reply.detail->update_complete&&!reply.detail->failed
                &&!reply.detail->update_error&&!reply.detail->save_error&&!reply.detail->save_failed;
            timing.ready=clock_tick();reply.timing=timing;
            const bool ended = FAILED(reply.status) || (request->operation == quit && reply.ok()) || id>=UINT32_MAX-1;
            if(ended)healthy=false;
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                if (reply.snapshot) state->snapshot = reply.snapshot;
                state->result = std::move(reply);
                if (ended) state->stop = true;
            }
            notify(state);
            if (ended) break;
        }
        if(started&&healthy&&!key.empty()&&process->last_id<UINT32_MAX-1) {
            // 停止済みUIとは独立して候補を破棄。未保存更新があればbackendが拒否する。
            auto cleanup=std::make_shared<State>();
            Request reset{reset_session,process->generation,{},1000,clock_tick()};
            auto reply=process->exchange(reset,++process->last_id,cleanup);
            std::string current;try{current=reuse();}catch(...){}
            if(reply.ok()&&current==key) {
                auto& cache=pool();std::lock_guard<std::mutex> lock(cache.mutex);
                if(cache.idle.size()<2)cache.idle.push_back({executable,arguments,std::move(key),std::move(process),GetTickCount64()});
            }
        }
        process.reset();state->finished=true;state->reply_ready.notify_all();
    }

public:
    explicit Client(std::wstring executable, std::wstring arguments, bool policy = false, bool registration = false, std::function<void()> ready = {}, std::function<std::string()> reuse = {}) : state_(std::make_shared<State>()), policy_(policy), registration_(registration) {
        state_->ready = std::move(ready);
        auto state = state_;
        std::thread([state, executable = std::move(executable), arguments = std::move(arguments), reuse=std::move(reuse)] {
            try { run(state, executable, arguments, reuse); } catch (...) { {std::lock_guard<std::mutex> lock(state->mutex);state->stop=true;state->finished=true;} state->reply_ready.notify_all(); }
        }).detach();
    }
    explicit Client(BrokerConnection connection, std::function<void()> ready = {}):state_(std::make_shared<State>()),policy_(true),broker_(true) {
        state_->ready = std::move(ready);
        auto state=state_;
        std::thread([state,connection=std::move(connection)] {
            try{run_broker(state,connection);}catch(...){ {std::lock_guard<std::mutex> lock(state->mutex);state->stop=true;state->finished=true;} state->reply_ready.notify_all();}
        }).detach();
    }
    ~Client() { stop(); }
    Client(const Client&) = delete;
    Client& operator=(const Client&) = delete;
    bool submit(uint32_t operation, uint32_t generation, Bytes payload = {}, DWORD timeout = 8000) {
        const bool word=operation==registration_metadata||operation==registration_apply;
        if ((word ? (!registration_||broker_) : (operation < convert || (operation > policy_save && operation != reset_session) || (operation > readonly_resize && !policy_)))
            || !timeout || payload.size() > request_limit || payload.size() % 4) return false;
        std::lock_guard<std::mutex> lock(state_->mutex);
        if (state_->stop || state_->busy) return false;
        if (operation != inspect) state_->snapshot.reset();
        state_->pending = Request{operation, generation, std::move(payload), timeout, clock_tick()}; state_->busy = true;
        state_->wake.notify_one(); return true;
    }
    std::optional<Reply> take() {
        std::lock_guard<std::mutex> lock(state_->mutex);
        auto result = std::move(state_->result); state_->result.reset();
        if (result) state_->busy = false;
        return result;
    }
    // UIからは使わない。応答公開/停止/期限のいずれかまで待つ。
    std::optional<Reply> wait_reply(DWORD timeout) {
        std::unique_lock<std::mutex> lock(state_->mutex);
        state_->reply_ready.wait_for(lock,std::chrono::milliseconds(timeout),[&] {
            return state_->result.has_value() || state_->stop || state_->finished;
        });
        auto result=std::move(state_->result);state_->result.reset();
        if(result)state_->busy=false;
        return result;
    }
    std::shared_ptr<const Snapshot> current_snapshot() const {
        std::lock_guard<std::mutex> lock(state_->mutex);
        return !state_->stop && !state_->busy ? state_->snapshot : nullptr;
    }
    void stop() {
        { std::lock_guard<std::mutex> lock(state_->mutex); state_->stop = true; }
        state_->wake.notify_one();state_->reply_ready.notify_all();
    }
    bool closed() const { return state_->finished; }
    DWORD process_id() const { return state_->pid; }
    bool policy_learning() const { return broker_?state_->broker_learning.load():policy_; }
    bool via_broker() const {return broker_;}
    bool broker_ready() const {return state_->broker_ready;}
    DWORD broker_punctuation() const {return state_->punctuation;}
private:
    std::shared_ptr<State> state_;
    const bool policy_;
    const bool registration_=false;
    const bool broker_=false;
};
}
