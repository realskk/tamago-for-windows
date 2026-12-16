#include "isolated_config.h"
#include <cstdio>
#include <stdexcept>
void require(bool ok, const char* label) { if (!ok) throw std::runtime_error(label); }
int main() {
    using namespace wnn::isolated;
    try {
        const std::wstring root = L"/exp/home/skk/tmp/codex/wnn-learn-ab12_cd3/gui";
        auto make = [&](const std::wstring& host, const std::wstring& folder, const std::wstring& expires = L"1100") {
            return host + L"|" + folder + L"|" + expires;
        };
        auto valid = parse(make(L"127.0.0.1:21006", root), 1000);
        require(valid && valid->host == L"127.0.0.1:21006" && valid->root == root, "valid private fixture");
        for (auto host : {L"127.0.0.1:0", L"192.168.100.4:21006", L"127.0.0.1:43263", L"127.0.0.1:09999", L"127.0.0.1:-1"})
            require(!parse(make(host, root), 1000), "nonisolated endpoint rejected");
        for (auto folder : {L"/home/skk/.elisp", L"/exp/home/skk/tmp/codex/wnn-learn-ab12_cd3/../gui",
                            L"/exp/home/skk/tmp/codex/wnn-learn-abcdefgh/service", L"/exp/home/skk/tmp/codex/wnn-learn-ABCDefgh/gui"})
            require(!parse(make(L"127.0.0.1:21006", folder), 1000), "fixture path guard");
        for (auto time : {L"1000", L"999", L"22601", L"1100|extra", L"99999999999999999999", L"+1100"})
            require(!parse(make(L"127.0.0.1:21006", root, time), 1000), "invalid deadline rejected");
        require(!valid->valid(1100), "existing isolated connection expires");
        require(SetEnvironmentVariableW(variable, make(L"127.0.0.1:21006", root, std::to_wstring(now() + 60)).c_str()) != 0, "test environment");
        auto result = environment();
        require(result.present && !result.config, "environment cannot enable learning in another executable");
        SetEnvironmentVariableW(variable, nullptr);
        require(!environment().present, "normal process has no isolated setting");
        std::puts("ISOLATED_CONFIG_GUARDS_OK"); return 0;
    } catch (const std::exception& e) { std::printf("FAIL %s\n", e.what()); return 1; }
}
