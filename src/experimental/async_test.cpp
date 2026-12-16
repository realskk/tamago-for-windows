#include "backend_client.h"
#include "model.h"
#include <cstdio>
#include <stdexcept>
using Bytes = std::vector<unsigned char>;
void number(Bytes& bytes, uint32_t value) {
    const auto old = bytes.size(); bytes.resize(old + 4); std::memcpy(bytes.data() + old, &value, 4);
}
void string(Bytes& bytes, const std::wstring& value) {
    number(bytes, static_cast<uint32_t>(value.size()));
    const auto old = bytes.size(); bytes.resize(old + value.size() * 2);
    std::memcpy(bytes.data() + old, value.data(), value.size() * 2);
}
Bytes fixture() {
    Bytes bytes;
    number(bytes, WNN_WIRE_MAGIC); number(bytes, WNN_WIRE_VERSION); number(bytes, 3);
    number(bytes, 1); number(bytes, 2); number(bytes, 0); string(bytes, L"一"); string(bytes, L"壱");
    number(bytes, 1); number(bytes, 1); number(bytes, 0); string(bytes, L"二");
    number(bytes, 1); number(bytes, 1); number(bytes, 0); string(bytes, L"三");
    return bytes;
}
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
wnn::Conversion await(wnn::ConversionTask& task) {
    const auto deadline = GetTickCount64() + 4000;
    while (GetTickCount64() < deadline) { auto value = task.take(); if (value) return std::move(*value); Sleep(5); }
    throw std::runtime_error("task did not finish");
}
bool read_request() {
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE);
    auto exact = [&](void* data, DWORD size) {
        DWORD offset = 0;
        while (offset < size) {
            DWORD count = 0;
            if (!ReadFile(input, static_cast<char*>(data) + offset, size - offset, &count, nullptr) || !count) return false;
            offset += count;
        }
        return true;
    };
    uint32_t header[5];
    if (!exact(header, sizeof(header)) || header[0] != WNN_REQUEST_MAGIC || header[1] != WNN_WIRE_VERSION
        || !header[2] || header[2] > WNN_READING_LIMIT || header[4] >= 64) return false;
    std::vector<wchar_t> reading(header[2]);
    if (!exact(reading.data(), header[2] * 2)) return false;
    for (uint32_t i = 0; i < header[4]; ++i) {
        uint32_t prefix[2];
        if (!exact(prefix, sizeof(prefix)) || !prefix[0] || !prefix[1] || prefix[1] > 1024) return false;
        std::vector<wchar_t> text(prefix[1]);
        if (!exact(text.data(), prefix[1] * 2)) return false;
    }
    char extra; DWORD count = 0;
    return !ReadFile(input, &extra, 1, &count, nullptr) && GetLastError() == ERROR_BROKEN_PIPE;

}
int wmain(int argc, wchar_t** argv) {
    if (argc == 2 && !wcscmp(argv[1], L"--fixture-unread")) { Sleep(10000); return 0; }
    if (argc == 2 && wcsncmp(argv[1], L"--fixture-", 10) == 0 && !read_request()) return 1;
    if (argc == 2 && !wcscmp(argv[1], L"--fixture-stall")) { Sleep(10000); return 0; }
    if (argc == 2 && (!wcscmp(argv[1], L"--fixture-success") || !wcscmp(argv[1], L"--fixture-corrupt"))) {
        auto bytes = fixture();
        if (!wcscmp(argv[1], L"--fixture-corrupt")) bytes[0] ^= 0xff;
        DWORD written = 0;
        return WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr)
               && written == bytes.size() ? 0 : 1;
    }
    try {
        wchar_t filename[32768]; GetModuleFileNameW(nullptr, filename, 32768);
        auto path = std::wstring(filename);
        if (argc == 2 && !wcscmp(argv[1], L"--live")) {
            auto backend = path.substr(0, path.find_last_of(L"\\") + 1) + L"wnn_backend.exe";
            wnn::ConversionTask task(backend);
            auto result = await(task);
            require(SUCCEEDED(result.status), "live backend response");
            wnn::Model model; model.reading = L"にほんごにゅうりょく";
            require(model.load(std::move(result.choices), std::move(result.selected), std::move(result.reading_lengths)), "load live candidates");
            require(model.text() == L"日本語入力", "live conversion text");
            require(model.choices.size() == 2 && model.choices[0].size() >= 3, "live candidates");
            model.apply(wnn::Action::next);
            require(model.text() == L"ニホンゴ入力" && model.popup, "live candidate selection");
            wnn::ConversionTask tokyo(backend, 8000, L"--convert-reading", L"とうきょう");
            auto other = await(tokyo);
            require(SUCCEEDED(other.status), "second dynamic reading response");
            wnn::Model second; second.reading = L"とうきょう";
            require(second.load(std::move(other.choices), std::move(other.selected), std::move(other.reading_lengths)), "second dynamic reading model");
            require(!second.text().empty() && second.text() != L"日本語入力", "reading crosses input pipe");
            second.apply(wnn::Action::cancel);
            require(second.text() == L"とうきょう", "live cancel restores submitted reading");
            // 前の文節を別候補のまま保ち、2番目の文節を縮める。
            const auto prefix_text = model.choices[0][model.selected[0]];
            const auto old_length = model.reading_lengths[1];
            model.cursor = model.span(1).first;
            wnn::ResizeRequest request;
            require(model.resize_request(-1, request), "live second segment shrink request");
            wnn::ConversionTask shrink(backend, 8000, L"--convert-reading", model.reading, request);
            auto smaller = await(shrink); require(SUCCEEDED(smaller.status), "live shrink response");
            require(model.load(std::move(smaller.choices), std::move(smaller.selected), std::move(smaller.reading_lengths)), "load shrunk result");
            require(model.reading_lengths[1] == old_length - 1 && model.choices[0][model.selected[0]] == prefix_text, "shrink preserves earlier selection and changes reading length");
            model.cursor = model.span(1).first;
            require(model.resize_request(1, request), "grow shrunk second segment");
            wnn::ConversionTask grow(backend, 8000, L"--convert-reading", model.reading, request);
            auto bigger = await(grow); require(SUCCEEDED(bigger.status), "live grow response");
            require(model.load(std::move(bigger.choices), std::move(bigger.selected), std::move(bigger.reading_lengths)), "load grown result");
            require(model.reading_lengths[1] == old_length && model.choices[0][model.selected[0]] == prefix_text, "grow preserves earlier selection");
            model.apply(wnn::Action::cancel); require(model.text() == L"にほんごにゅうりょく", "resize cancel restores entire original reading");
            std::puts("LIVE_ASYNC_CONVERSION_AND_RESIZE_OK (two readings, prefix selection preserved)"); return 0;
        }
        auto bytes = fixture();
        auto result = wnn::parse_conversion(bytes);
        require(SUCCEEDED(result.status), "parse valid response");
        wnn::Model model; model.reading = L"あいう";
        require(model.load(result.choices, result.selected, result.reading_lengths) && model.text() == L"一二三", "three segment model");
        model.apply(wnn::Action::right);
        require(model.active() == 1, "dynamic segment boundary");
        model.apply(wnn::Action::end);
        require(model.active() == 2 && model.span(2).first == 2, "dynamic final segment");
        require(!model.load({{}}, {0}), "reject empty candidate set");
        for (size_t i = 0; i < bytes.size(); ++i) {
            Bytes truncated(bytes.begin(), bytes.begin() + i);
            require(FAILED(wnn::parse_conversion(truncated).status), "reject truncated response");
        }
        auto extra = bytes; extra.push_back(0);
        require(FAILED(wnn::parse_conversion(extra).status), "reject trailing bytes");
        auto invalid = bytes; uint32_t huge = 0xffffffff; std::memcpy(invalid.data() + 16, &huge, 4);
        require(FAILED(wnn::parse_conversion(invalid).status), "reject excessive candidates");
        invalid = bytes; uint16_t surrogate = 0xd800; std::memcpy(invalid.data() + 28, &surrogate, 2);
        require(FAILED(wnn::parse_conversion(invalid).status), "reject invalid UTF-16");
        invalid = bytes; uint32_t zero = 0; std::memcpy(invalid.data() + 12, &zero, 4);
        require(FAILED(wnn::parse_conversion(invalid).status), "reject zero reading length");
        wnn::ResizeRequest resize; resize.target_length = 1;
        resize.prefix.push_back({1, L"一"});
        require(!wnn::encode_request(L"あいう", resize).empty(), "valid resize request");
        resize.prefix[0].reading_length = 3;
        require(wnn::encode_request(L"あいう", resize).empty(), "reject resize past reading end");
        resize.prefix[0].reading_length = 1; resize.target_length = 0;
        require(wnn::encode_request(L"あいう", resize).empty(), "initial conversion cannot contain prefix");
        wnn::ConversionTask success(path, 2000, L"--fixture-success", L"あいう");
        require(SUCCEEDED(await(success).status), "child process pipe conversion");
        wnn::ConversionTask wrong_length(path, 2000, L"--fixture-success", L"あ");
        require(FAILED(await(wrong_length).status), "reject result with wrong total reading length");
        resize.target_length = 1;
        wnn::ConversionTask prefix_success(path, 2000, L"--fixture-success", L"あいう", resize);
        require(SUCCEEDED(await(prefix_success).status), "resize request and matching prefix response");
        resize.prefix[0].text = L"壱";
        wnn::ConversionTask wrong_prefix(path, 2000, L"--fixture-success", L"あいう", resize);
        require(FAILED(await(wrong_prefix).status), "reject changed prefix selection");
        wnn::ConversionTask corrupt(path, 2000, L"--fixture-corrupt");
        require(FAILED(await(corrupt).status), "child invalid response rejected");
        wnn::ConversionTask stalled(path, 150, L"--fixture-stall");
        require(await(stalled).status == HRESULT_FROM_WIN32(ERROR_TIMEOUT), "child deadline");
        wnn::ResizeRequest large; large.target_length = 1;
        for (int i = 0; i < 4; ++i) large.prefix.push_back({1, std::wstring(1024, L'a')});
        require(wnn::encode_request(std::wstring(256, L'a'), large).size() > 4096, "large request exceeds anonymous pipe buffer");
        wnn::ConversionTask unread(path, 150, L"--fixture-unread", std::wstring(256, L'a'), large);
        require(await(unread).status == HRESULT_FROM_WIN32(ERROR_TIMEOUT), "deadline covers blocked input writer");
        const auto start = GetTickCount64();
        { wnn::ConversionTask cancelled(path, 3000, L"--fixture-stall"); }
        require(GetTickCount64() - start < 100, "cancellation does not wait for child");
        std::puts("ASYNC_BACKEND_TEST_OK"); return 0;
    } catch (const std::exception& error) { std::printf("FAIL %s\n", error.what()); return 1; }
}
