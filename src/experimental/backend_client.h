// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#include "backend_protocol.h"
#include "resize_request.h"
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace wnn {
struct Conversion {
    HRESULT status = E_FAIL;
    std::vector<std::vector<std::wstring>> choices;
    std::vector<size_t> selected;
    std::vector<size_t> reading_lengths;
};
inline Conversion parse_conversion(const std::vector<unsigned char>& bytes) {
    Conversion result;
    if (bytes.size() > WNN_WIRE_LIMIT) return result;
    size_t offset = 0;
    auto number = [&](uint32_t& value) {
        if (offset > bytes.size() || bytes.size() - offset < 4) return false;
        std::memcpy(&value, bytes.data() + offset, 4); offset += 4; return true;
    };
    uint32_t magic, version, segments;
    if (!number(magic) || magic != WNN_WIRE_MAGIC || !number(version) || version != WNN_WIRE_VERSION
        || !number(segments) || !segments || segments > 64) return result;
    size_t total_text = 0, total_reading = 0;
    for (uint32_t i = 0; i < segments; ++i) {
        uint32_t reading_length, count, selected;
        if (!number(reading_length) || !reading_length || reading_length > WNN_READING_LIMIT) return {};
        total_reading += reading_length;
        if (total_reading > WNN_READING_LIMIT) return {};
        result.reading_lengths.push_back(reading_length);
        if (!number(count) || !count || count > 4096 || !number(selected) || selected >= count) return {};
        std::vector<std::wstring> choices;
        for (uint32_t j = 0; j < count; ++j) {
            uint32_t length;
            if (!number(length) || !length || length > 1024 || bytes.size() - offset < length * 2) return {};
            std::wstring value(length, L'\0');
            std::memcpy(value.data(), bytes.data() + offset, length * 2); offset += length * 2;
            for (size_t k = 0; k < value.size(); ++k) {
                const auto c = value[k];
                if (!c) return {};
                if (c >= 0xd800 && c <= 0xdbff) {
                    if (++k >= value.size() || value[k] < 0xdc00 || value[k] > 0xdfff) return {};
                } else if (c >= 0xdc00 && c <= 0xdfff) return {};
            }
            choices.push_back(std::move(value));
        }
        total_text += choices[selected].size();
        if (total_text > 4096) return {};
        result.choices.push_back(std::move(choices)); result.selected.push_back(selected);
    }
    if (offset != bytes.size()) return {};
    result.status = S_OK;
    return result;
}
inline std::vector<unsigned char> encode_request(const std::wstring& reading, const ResizeRequest& resize) {
    std::vector<unsigned char> bytes;
    if (reading.empty() || reading.size() > WNN_READING_LIMIT || resize.prefix.size() >= 64
        || (!resize.target_length && !resize.prefix.empty()) || resize.target_length > reading.size()) return bytes;
    auto number = [&](uint32_t value) { const auto old = bytes.size(); bytes.resize(old + 4); std::memcpy(bytes.data() + old, &value, 4); };
    auto text = [&](const std::wstring& value) {
        if (value.empty() || value.size() > 1024) return false;
        for (auto c : value) if (!c || (c >= 0xd800 && c <= 0xdfff)) return false;
        const auto old = bytes.size(); bytes.resize(old + value.size() * 2);
        std::memcpy(bytes.data() + old, value.data(), value.size() * 2); return true;
    };
    number(WNN_REQUEST_MAGIC); number(WNN_WIRE_VERSION); number(static_cast<uint32_t>(reading.size()));
    number(resize.target_length); number(static_cast<uint32_t>(resize.prefix.size()));
    if (!text(reading)) return {};
    size_t before = 0, total_text = 0;
    for (const auto& prefix : resize.prefix) {
        if (!prefix.reading_length || prefix.reading_length > WNN_READING_LIMIT) return {};
        before += prefix.reading_length; total_text += prefix.text.size();
        if (total_text > 4096 || before + resize.target_length > reading.size()) return {};
        number(prefix.reading_length); number(static_cast<uint32_t>(prefix.text.size()));
        if (!text(prefix.text)) return {};
    }
    if (bytes.size() > WNN_REQUEST_LIMIT) return {};
    return bytes;
}
class ConversionTask {
    struct State {
        std::atomic<bool> stop{false};
        std::mutex mutex;
        std::optional<Conversion> result;
    };
    struct Handle {
        HANDLE value = nullptr;
        Handle() = default;
        explicit Handle(HANDLE h) : value(h) {}
        ~Handle() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); }
        Handle(const Handle&) = delete;
        Handle& operator=(const Handle&) = delete;
        void close() { if (value && value != INVALID_HANDLE_VALUE) CloseHandle(value); value = nullptr; }
    };
public:
    explicit ConversionTask(std::wstring executable, DWORD timeout = 8000,
                            std::wstring arguments = L"--convert-reading",
                            std::wstring reading = L"にほんごにゅうりょく", ResizeRequest resize = {}) : state_(std::make_shared<State>()) {
        auto state = state_;
        // スレッドが保持するのは独立した結果領域だけ。Service や COM を参照しない。
        std::thread([state, executable = std::move(executable), arguments = std::move(arguments), reading = std::move(reading), resize = std::move(resize), timeout] {
            Conversion result;
            try { result = run(state, executable, arguments, reading, resize, timeout); } catch (...) { result.status = E_OUTOFMEMORY; }
            std::lock_guard<std::mutex> lock(state->mutex);
            state->result = std::move(result);
        }).detach();
    }
    ~ConversionTask() { state_->stop = true; }
    std::optional<Conversion> take() {
        std::lock_guard<std::mutex> lock(state_->mutex);
        auto result = std::move(state_->result); state_->result.reset(); return result;
    }
private:
    static Conversion run(const std::shared_ptr<State>& state, const std::wstring& executable,
                          const std::wstring& arguments, const std::wstring& reading, const ResizeRequest& resize, DWORD timeout) {
        Conversion failure;
        auto request = encode_request(reading, resize);
        if (request.empty()) { failure.status = E_INVALIDARG; return failure; }
        SECURITY_ATTRIBUTES security{sizeof(security), nullptr, TRUE};
        Handle read, write;
        if (!CreatePipe(&read.value, &write.value, &security, 0)
            || !SetHandleInformation(read.value, HANDLE_FLAG_INHERIT, 0)) return failure;
        Handle input_read, input_write;
        if (!CreatePipe(&input_read.value, &input_write.value, &security, 0)
            || !SetHandleInformation(input_write.value, HANDLE_FLAG_INHERIT, 0)) return failure;
        Handle null(CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               &security, OPEN_EXISTING, 0, nullptr));
        if (null.value == INVALID_HANDLE_VALUE) return failure;
        Handle job(CreateJobObjectW(nullptr, nullptr));
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job.value || !SetInformationJobObject(job.value, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return failure;
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<unsigned char> storage(size);
        auto attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        if (!InitializeProcThreadAttributeList(attributes, 1, 0, &size)) return failure;
        struct AttributeGuard { LPPROC_THREAD_ATTRIBUTE_LIST value; ~AttributeGuard() { DeleteProcThreadAttributeList(value); } } guard{attributes};
        HANDLE inherited[] = {write.value, input_read.value, null.value};
        if (!UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                       inherited, sizeof(inherited), nullptr, nullptr)) return failure;
        STARTUPINFOEXW startup{}; startup.StartupInfo.cb = sizeof(startup);
        startup.lpAttributeList = attributes;
        startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        startup.StartupInfo.hStdInput = input_read.value; startup.StartupInfo.hStdError = null.value;
        startup.StartupInfo.hStdOutput = write.value;
        PROCESS_INFORMATION process{};
        auto command = L"\"" + executable + L"\" " + arguments;
        if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE,
            CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, nullptr, nullptr,
            &startup.StartupInfo, &process)) { failure.status = HRESULT_FROM_WIN32(GetLastError()); return failure; }
        Handle child(process.hProcess), thread(process.hThread);
        if (!AssignProcessToJobObject(job.value, child.value) || ResumeThread(thread.value) == static_cast<DWORD>(-1)) {
            TerminateProcess(child.value, 1); return failure;
        }
        write.close(); input_read.close(); null.close(); thread.close();
        const auto deadline = GetTickCount64() + timeout;
        // 大きな要求で子が読まなくても、待機中止・期限を監視できるよう送信を分離する。
        std::atomic<bool> sent{false}, write_ok{false};
        std::thread writer([&] {
            DWORD written = 0;
            write_ok = WriteFile(input_write.value, request.data(), static_cast<DWORD>(request.size()), &written, nullptr)
                && written == request.size();
            input_write.close(); sent = true;
        });
        struct WriterGuard {
            Handle& job; std::thread& writer;
            ~WriterGuard() { job.close(); CancelSynchronousIo(writer.native_handle()); writer.join(); }
        } writer_guard{job, writer};
        std::vector<unsigned char> bytes;
        for (;;) {
            if (state->stop || GetTickCount64() >= deadline) {
                failure.status = HRESULT_FROM_WIN32(state->stop ? ERROR_CANCELLED : ERROR_TIMEOUT); return failure;
            }
            DWORD available = 0;
            if (!PeekNamedPipe(read.value, nullptr, 0, nullptr, &available, nullptr)) {
                if (GetLastError() != ERROR_BROKEN_PIPE) return failure;
                available = 0;
            }
            if (available) {
                if (available > WNN_WIRE_LIMIT - bytes.size()) return failure;
                const auto offset = bytes.size(); bytes.resize(offset + available);
                DWORD received = 0;
                if (!ReadFile(read.value, bytes.data() + offset, available, &received, nullptr) || !received) return failure;
                bytes.resize(offset + received);
            } else if (WaitForSingleObject(child.value, 0) == WAIT_OBJECT_0) {
                if (!sent) { Sleep(1); continue; }
                if (!write_ok) return failure;
                DWORD code = 1;
                if (!GetExitCodeProcess(child.value, &code) || code != 0) return failure;
                auto result = parse_conversion(bytes);
                if (FAILED(result.status)) return result;
                size_t total = 0; for (auto length : result.reading_lengths) total += length;
                if (total != reading.size()) return failure;
                if (resize.target_length) {
                    const auto target = resize.prefix.size();
                    if (target >= result.reading_lengths.size() || result.reading_lengths[target] != resize.target_length) return failure;
                    for (size_t i = 0; i < target; ++i)
                        if (result.reading_lengths[i] != resize.prefix[i].reading_length
                            || result.choices[i][result.selected[i]] != resize.prefix[i].text) return failure;
                }
                return result;
            } else Sleep(10);
        }
    }
    std::shared_ptr<State> state_;
};
}
