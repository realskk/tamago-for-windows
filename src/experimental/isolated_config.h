// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#include <cstdint>
#include <optional>
#include <string>
namespace wnn::isolated {
constexpr wchar_t variable[] = L"WNN_IME_ISOLATED_TEST";
struct Config {
    std::wstring host, root;
    uint64_t expires;
    bool valid(uint64_t now) const { return expires > now && expires - now <= 21600; }
    std::wstring arguments() const { return L"--isolated \"" + host + L"\" \"" + root + L"\" policy-ime-pipe"; }
};
inline uint64_t now() {
    FILETIME time{}; GetSystemTimeAsFileTime(&time);
    ULARGE_INTEGER value{}; value.LowPart = time.dwLowDateTime; value.HighPart = time.dwHighDateTime;
    return value.QuadPart / 10000000 - 11644473600ULL;
}
inline bool decimal(const std::wstring& text, uint64_t& result) {
    result = 0;
    if (text.empty() || text.size() > 12 || (text.size() > 1 && text[0] == L'0')) return false;
    for (auto c : text) {
        if (c < L'0' || c > L'9') return false;
        result = result * 10 + c - L'0';
    }
    return true;
}
inline std::optional<Config> parse(const std::wstring& token, uint64_t time) {
    if (token.size() > 240) return {};
    const auto first = token.find(L'|'), second = token.find(L'|', first == token.npos ? 0 : first + 1);
    if (first == token.npos || second == token.npos || token.find(L'|', second + 1) != token.npos) return {};
    Config config{token.substr(0, first), token.substr(first + 1, second - first - 1), 0};
    const std::wstring loopback = L"127.0.0.1:", prefix = L"/exp/home/skk/tmp/codex/wnn-learn-";
    uint64_t offset;
    if (config.host.compare(0, loopback.size(), loopback) || !decimal(config.host.substr(loopback.size()), offset)
        || offset < 10000 || offset > 65535 - 22273) return {};
    if (config.root.size() != prefix.size() + 8 + 4 || config.root.compare(0, prefix.size(), prefix)
        || config.root.substr(config.root.size() - 4) != L"/gui") return {};
    for (size_t i = prefix.size(); i < prefix.size() + 8; ++i) {
        auto c = config.root[i];
        if (!(c >= L'a' && c <= L'z') && !(c >= L'0' && c <= L'9') && c != L'_') return {};
    }
    if (!decimal(token.substr(second + 1), config.expires) || !config.valid(time)) return {};
    return config;
}
struct Environment { bool present = false; std::optional<Config> config; };
inline Environment environment() {
    wchar_t token[256], executable[32768];
    SetLastError(ERROR_SUCCESS);
    DWORD size = GetEnvironmentVariableW(variable, token, 256);
    if (!size && GetLastError() == ERROR_ENVVAR_NOT_FOUND) return {};
    Environment result; result.present = true;
    const DWORD length = GetModuleFileNameW(nullptr, executable, 32768);
    if (!size || size >= 256 || !length || length >= 32768) return result;
    const std::wstring path(executable);
    if (_wcsicmp(path.substr(path.find_last_of(L"\\/") + 1).c_str(), L"wnn_input_host.exe")) return result;
    result.config = parse(std::wstring(token, size), now());
    return result;
}
}
