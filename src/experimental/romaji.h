// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace wnn {
struct RomajiResult {
    std::wstring output, pending;
    // Positions of unmatched romaji letters, excluding explicit literal escapes.
    std::vector<size_t> resumable;
};
inline wchar_t tamago_fullwidth(wchar_t character, bool prefix = false) {
    switch (character) {
    case L' ': return L'　';
    case L'-': return L'−';
    case L'"': return L'”';
    case L'\'': return prefix ? L'’' : L'´';
    case L'\\': return prefix ? L'￥' : L'＼';
    case L'~': return prefix ? L'￣' : L'〜';
    default: return character >= L'!' && character <= L'~' ? static_cast<wchar_t>(character + 0xfee0) : character;
    }
}
// Tamago の z 記号入力と同じキー・Unicode 対応。大文字と小文字を区別する。
inline const std::map<std::wstring, std::wstring>& symbol_rules() {
    static const std::map<std::wstring, std::wstring> rules{
        {L"z1",L"○"},{L"z!",L"●"},{L"z2",L"▽"},{L"z@",L"▼"},{L"z3",L"△"},{L"z#",L"▲"},
        {L"z4",L"□"},{L"z$",L"■"},{L"z5",L"◇"},{L"z%",L"◆"},{L"z6",L"☆"},{L"z^",L"★"},
        {L"z7",L"◎"},{L"z&",L"£"},{L"z8",L"¢"},{L"z*",L"×"},{L"z9",L"♂"},{L"z(",L"【"},
        {L"z0",L"♀"},{L"z)",L"】"},{L"z-",L"〜"},{L"z_",L"∴"},{L"z=",L"≠"},{L"z+",L"±"},
        {L"z\\",L"＼"},{L"z|",L"‖"},{L"z`",L"´"},{L"z~",L"¨"},
        {L"zq",L"《"},{L"zQ",L"〈"},{L"zw",L"》"},{L"zW",L"〉"},
        {L"zr",L"々"},{L"zR",L"仝"},{L"zt",L"〆"},{L"zT",L"§"},{L"zp",L"〒"},{L"zP",L"↑"},
        {L"z[",L"『"},{L"z{",L"〔"},{L"z]",L"』"},{L"z}",L"〕"},
        {L"zs",L"ヽ"},{L"zS",L"ヾ"},{L"zd",L"ゝ"},{L"zD",L"ゞ"},{L"zf",L"〃"},{L"zF",L"→"},
        {L"zg",L"‐"},{L"zG",L"―"},{L"zh",L"←"},{L"zj",L"↓"},{L"zk",L"↑"},{L"zl",L"→"},
        {L"z;",L"゛"},{L"z:",L"゜"},{L"z'",L"‘"},{L"z\"",L"“"},
        {L"zx",L":-"},{L"zX",L":-)"},{L"zc",L"〇"},{L"zC",L"℃"},{L"zv",L"※"},{L"zV",L"÷"},
        {L"zb",L"°"},{L"zB",L"←"},{L"zn",L"′"},{L"zN",L"↓"},{L"zm",L"″"},{L"zM",L"〓"},
        {L"z,",L"‥"},{L"z<",L"≦"},{L"z.",L"…"},{L"z>",L"≧"},{L"z/",L"・"},{L"z?",L"∞"}
    };
    return rules;
}
inline const std::map<std::wstring, std::wstring>& kana_rules() {
    static const auto rules = [] {
        std::map<std::wstring, std::wstring> result;
        const std::wstring vowels = L"aiueo";
        auto row = [&](const wchar_t* prefix, const wchar_t* kana) {
            for (size_t i = 0; i < 5; ++i) result[std::wstring(prefix) + vowels[i]] = std::wstring(1, kana[i]);
        };
        row(L"", L"あいうえお"); row(L"k", L"かきくけこ"); row(L"s", L"さしすせそ");
        row(L"t", L"たちつてと"); row(L"n", L"なにぬねの"); row(L"h", L"はひふへほ");
        row(L"m", L"まみむめも"); row(L"r", L"らりるれろ"); row(L"l", L"らりるれろ");
        row(L"g", L"がぎぐげご"); row(L"z", L"ざじずぜぞ"); row(L"d", L"だぢづでど");
        row(L"b", L"ばびぶべぼ"); row(L"p", L"ぱぴぷぺぽ"); row(L"x", L"ぁぃぅぇぉ");
        auto contracted = [&](const wchar_t* prefix, const wchar_t* kana) {
            const std::wstring endings = L"aueo", small = L"ゃゅぇょ";
            for (size_t i = 0; i < endings.size(); ++i) result[std::wstring(prefix) + endings[i]] = std::wstring(kana) + small[i];
        };
        contracted(L"ky", L"き"); contracted(L"sy", L"し"); contracted(L"sh", L"し");
        contracted(L"ty", L"ち"); contracted(L"ch", L"ち"); contracted(L"ny", L"に");
        contracted(L"hy", L"ひ"); contracted(L"my", L"み"); contracted(L"ry", L"り");
        contracted(L"ly", L"り"); contracted(L"gy", L"ぎ"); contracted(L"zy", L"じ");
        contracted(L"jy", L"じ"); contracted(L"dy", L"ぢ"); contracted(L"by", L"び"); contracted(L"py", L"ぴ");
        for (const auto& pair : std::initializer_list<std::pair<const wchar_t*, const wchar_t*>>{
            {L"shi",L"し"},{L"chi",L"ち"},{L"tsu",L"つ"},{L"fu",L"ふ"},
            {L"ya",L"や"},{L"yi",L"い"},{L"yu",L"ゆ"},{L"ye",L"いぇ"},{L"yo",L"よ"},
            {L"wa",L"わ"},{L"wi",L"ゐ"},{L"wu",L"う"},{L"we",L"ゑ"},{L"wo",L"を"},
            {L"ja",L"じゃ"},{L"ji",L"じ"},{L"ju",L"じゅ"},{L"je",L"じぇ"},{L"jo",L"じょ"},
            {L"fa",L"ふぁ"},{L"fi",L"ふぃ"},{L"fe",L"ふぇ"},{L"fo",L"ふぉ"},
            {L"va",L"ヴぁ"},{L"vi",L"ヴぃ"},{L"vu",L"ヴ"},{L"ve",L"ヴぇ"},{L"vo",L"ヴぉ"},
            {L"tyi",L"てぃ"},{L"dyi",L"でぃ"},{L"xya",L"ゃ"},{L"xyu",L"ゅ"},{L"xyo",L"ょ"},
            {L"xtu",L"っ"},{L"xtsu",L"っ"},{L"xwa",L"ゎ"},{L"xka",L"ヵ"},{L"xke",L"ヶ"},
            {L"xti",L"てぃ"},{L"xdi",L"でぃ"},{L"xdu",L"どぅ"},{L"xde",L"でぇ"},{L"xdo",L"どぉ"},
            {L"xwi",L"うぃ"},{L"xwe",L"うぇ"},{L"xwo",L"うぉ"},
            {L"kwa",L"くゎ"},{L"kwi",L"くぃ"},{L"kwu",L"く"},{L"kwe",L"くぇ"},{L"kwo",L"くぉ"},
            {L"gwa",L"ぐゎ"},{L"gwi",L"ぐぃ"},{L"gwu",L"ぐ"},{L"gwe",L"ぐぇ"},{L"gwo",L"ぐぉ"},
            {L"tsa",L"つぁ"},{L"tsi",L"つぃ"},{L"tse",L"つぇ"},{L"tso",L"つぉ"},
            {L".",L"。"},{L",",L"、"},{L"-",L"ー"},{L"[",L"「"},{L"]",L"」"}}) result[pair.first] = pair.second;
        // Tamago の its-hira-enable-zenkaku-alphabet=t の数字・記号規則。
        // 句読点・長音・かぎ括弧は上の規則、~ は半角エスケープとして扱う。
        for (const wchar_t character : std::wstring(L"0123456789!@#$%^&*()=`\\|_+{}:;\"'<>?/"))
            result[std::wstring(1, character)] = std::wstring(1, tamago_fullwidth(character, true));
        return result;
    }();
    return rules;
}
inline RomajiResult romanize(std::wstring input, bool finish = false, bool period = false, bool comma = false) {
    RomajiResult result;
    while (!input.empty()) {
        if (input[0] == L'Z' || input[0] == L'~') {
            if (input.size() == 1 && !finish) { result.pending = input; break; }
            if (input.size() >= 2 && input[1] >= L' ' && input[1] <= L'~') {
                result.output += input[0] == L'Z' ? tamago_fullwidth(input[1], true) : input[1];
                input.erase(0, 2); continue;
            }
            result.output += input[0]; input.erase(0, 1); continue;
        }
        if (input.size() >= 2 && input[0] == L'z') {
            const auto symbol = symbol_rules().find(input.substr(0, 2));
            if (symbol != symbol_rules().end()) { result.output += symbol->second; input.erase(0, 2); continue; }
        }
        if (input[0] == L'N') { result.output += L"ん"; input.erase(0, 1); continue; }
        for (auto& c : input) if (c >= L'A' && c <= L'Z') c += L'a' - L'A';
        if (input[0] == L'n') {
            if (input.size() == 1) {
                if (finish) result.output += L"ん"; else result.pending = input;
                break;
            }
            if (input[1] == L'n' || input[1] == L'\'') { result.output += L"ん"; input.erase(0, 2); continue; }
            if (std::wstring(L"aiueoy").find(input[1]) == std::wstring::npos) {
                result.output += L"ん"; input.erase(0, 1); continue;
            }
        }
        if (input.size() >= 2 && input[0] == L'm' && std::wstring(L"bmp").find(input[1]) != std::wstring::npos) {
            result.output += L"ん"; input.erase(0, 1); continue;
        }
        if (input.size() >= 2 && input[0] == input[1] && std::wstring(L"kstchfrlgzjdbpv").find(input[0]) != std::wstring::npos) {
            result.output += L"っ"; input.erase(0, 1); continue;
        }
        if (input.size() >= 3 && input.compare(0, 3, L"tch") == 0) {
            result.output += L"っ"; input.erase(0, 1); continue;
        }
        if (!finish && input == L"tc") { result.pending = input; break; }
        const std::wstring* match = nullptr;
        size_t consumed = 0;
        bool prefix = false;
        for (const auto& rule : kana_rules()) {
            if (input.compare(0, rule.first.size(), rule.first) == 0 && rule.first.size() > consumed) {
                match = &rule.second; consumed = rule.first.size();
            }
            if (rule.first.compare(0, input.size(), input) == 0) prefix = true;
        }
        if (match) {
            if (consumed == 1 && input[0] == L'.' && period) result.output += L"．";
            else if (consumed == 1 && input[0] == L',' && comma) result.output += L"，";
            else result.output += *match; input.erase(0, consumed); continue; }
        if (prefix && !finish) { result.pending = input; break; }
        // 未対応の綴りも消さずに残し、削除や読み直しを可能にする。
        if (input[0] >= L'a' && input[0] <= L'z') result.resumable.push_back(result.output.size());
        result.output += input[0]; input.erase(0, 1);
    }
    return result;
}
}
