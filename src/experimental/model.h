#pragma once
#include <algorithm>
#include <array>
#include <string>
#include <utility>
#include <vector>
#include "romaji.h"
#include "resize_request.h"

namespace wnn {
enum class Mode { idle, reading, converted, ascii };
inline std::wstring katakana_text(std::wstring value) {
    for(auto& c:value) if((c>=0x3041&&c<=0x3096)||c==0x309d||c==0x309e)c+=0x60;
    return value;
}
enum class Action { katakana, begin, left, right, home, end, next, previous, accept, cancel, backspace, erase, kill_end, character, ascii, wide_ascii, toggle, grow, shrink, segment_next, segment_previous };

inline size_t next_character(const std::wstring& value, size_t pos) {
    if (pos >= value.size()) return value.size();
    const auto first = value[pos++];
    if (first >= 0xd800 && first <= 0xdbff && pos < value.size() && value[pos] >= 0xdc00 && value[pos] <= 0xdfff) ++pos;
    return pos;
}
inline size_t previous_character(const std::wstring& value, size_t pos) {
    if (!pos) return 0;
    const auto last = value[--pos];
    if (last >= 0xdc00 && last <= 0xdfff && pos && value[pos - 1] >= 0xd800 && value[pos - 1] <= 0xdbff) --pos;
    return pos;
}

class Model {
public:
    Mode mode = Mode::idle;
    size_t cursor = 0;
    bool popup = false;
    bool wide_ascii = false;
    bool period = false, comma = false;
    std::wstring reading;
    std::vector<size_t> reading_lengths;
    std::vector<size_t> selected{0, 0};
    std::vector<std::vector<std::wstring>> choices{
        {L"日本語", L"ニホンゴ", L"にほんご", L"日本語1", L"日本語2", L"日本語3", L"日本語4", L"日本語5", L"日本語6", L"日本語7", L"日本語8", L"日本語9"},
        {L"入力", L"入緑", L"にゅうりょく"}
    };
    std::wstring text() const {
        if (mode == Mode::idle) return L"";
        if (mode == Mode::reading || mode == Mode::ascii) return reading;
        std::wstring value;
        for (size_t i = 0; i < choices.size(); ++i) value += choices[i][selected[i]];
        return value;
    }
    size_t active() const {
        size_t end = 0;
        for (size_t i = 0; i < choices.size(); ++i) {
            end += choices[i][selected[i]].size();
            if (cursor < end) return i;
        }
        return choices.size() - 1;
    }
    std::pair<size_t, size_t> span(size_t segment) const {
        size_t first = 0;
        for (size_t i = 0; i < segment; ++i) first += choices[i][selected[i]].size();
        return {first, first + choices[segment][selected[segment]].size()};
    }
    size_t page_start() const { return selected[active()] / 9 * 9; }
    std::vector<std::wstring> page() const {
        const auto& values = choices[active()];
        const auto first = page_start();
        return {values.begin() + first, values.begin() + std::min(first + 9, values.size())};
    }
    bool load(std::vector<std::vector<std::wstring>> values, std::vector<size_t> selection, std::vector<size_t> lengths = {}) {
        if (values.empty() || values.size() != selection.size()) return false;
        for (size_t i = 0; i < values.size(); ++i) {
            if (selection[i] >= values[i].size()) return false;
            for (const auto& value : values[i]) if (value.empty()) return false;
        }
        if (!lengths.empty()) {
            if (lengths.size() != values.size()) return false;
            size_t total = 0;
            for (auto length : lengths) { if (!length || length > 256) return false; total += length; }
            if (total != reading.size()) return false;
        }
        reading_lengths = std::move(lengths);
        choices = std::move(values); selected = std::move(selection);
        mode = Mode::converted; cursor = 0; popup = false; return true;
    }
    void clear() {
        mode = Mode::idle; cursor = 0; popup = false; selected.assign(choices.size(), 0);
        reading.clear(); reading_lengths.clear(); resumable_.clear(); pending_.clear(); pending_start_ = 0; wide_ascii = false;
    }
    bool resize_request(int delta, ResizeRequest& result) const {
        if (mode != Mode::converted || reading_lengths.size() != choices.size() || (delta != 1 && delta != -1)) return false;
        const auto segment = active();
        size_t before = 0;
        for (size_t i = 0; i < segment; ++i) before += reading_lengths[i];
        const auto length = static_cast<int>(reading_lengths[segment]) + delta;
        if (length < 1 || before + length > reading.size()) return false;
        ResizeRequest request; request.target_length = static_cast<uint32_t>(length);
        for (size_t i = 0; i < segment; ++i)
            request.prefix.push_back({static_cast<uint32_t>(reading_lengths[i]), choices[i][selected[i]]});
        result = std::move(request); return true;
    }
    bool symbol_continuation(wchar_t character) const {
        return mode == Mode::reading && pending_ == L"z"
            && symbol_rules().count(pending_ + character) != 0;
    }
    bool literal_continuation(wchar_t character) const {
        return symbol_continuation(character) || (mode == Mode::reading
            && (pending_ == L"Z" || pending_ == L"~") && character >= L' ' && character <= L'~');
    }
    bool input(wchar_t character) {
        if (mode == Mode::converted || reading.size() >= 256) return false;
        if (mode == Mode::idle) { clear(); mode = Mode::reading; }
        if (mode == Mode::reading && character >= L'A' && character <= L'Z'
            && character != L'N' && character != L'Q' && character != L'Z' && !literal_continuation(character))
            apply(Action::ascii);
        if (mode == Mode::ascii) { replace_reading(cursor, 0, std::wstring(1, wide_ascii ? tamago_fullwidth(character) : character)); ++cursor; return true; }
        if (pending_.empty()) pending_start_ = cursor;
        auto result = romanize(pending_ + character, false, period, comma);
        if (reading.size() - pending_.size() + result.output.size() + result.pending.size() > 256) return false;
        replace_romanized(pending_start_, pending_.size(), result);
        pending_start_ += result.output.size(); pending_ = std::move(result.pending);
        cursor = pending_start_ + pending_.size(); return true;
    }
    void finish_reading() {
        if (pending_.empty()) return;
        auto result = romanize(pending_, true, period, comma);
        const auto old_end = pending_start_ + pending_.size();
        replace_romanized(pending_start_, pending_.size(), result);
        if (cursor >= old_end) cursor = cursor - pending_.size() + result.output.size();
        pending_.clear(); pending_start_ = cursor;
    }
    bool katakana() {
        if(mode==Mode::reading) {
            finish_reading(); if(reading.empty())return false;
            reading=katakana_text(reading);cursor=reading.size();return true;
        }
        if(mode!=Mode::converted||reading_lengths.size()!=choices.size())return false;
        const auto segment=active();size_t offset=0;
        for(size_t i=0;i<segment;++i)offset+=reading_lengths[i];
        const auto literal=katakana_text(reading.substr(offset,reading_lengths[segment]));
        const auto found=std::find(choices[segment].begin(),choices[segment].end(),literal);
        if(found==choices[segment].end())return false;
        choose(static_cast<size_t>(found-choices[segment].begin()));popup=false;return true;
    }
    bool choose_slot(size_t slot) {
        if (mode != Mode::converted || !popup || slot >= page().size()) return false;
        choose(page_start() + slot);
        popup = false;
        return true;
    }
    // モード切替など、候補一覧の有無によらず全体を確定する経路。
    std::wstring commit_all() {
        finish_reading();
        auto value = text(); clear(); return value;
    }
    // 確定時だけ返り値を返す。候補選択は確定文字列を生成しない。
    std::wstring apply(Action action) {
        if (action == Action::begin) { clear(); mode = Mode::reading; reading = L"にほんごにゅうりょく"; return L""; }
        if (action == Action::ascii || action == Action::wide_ascii) {
            std::wstring committed;
            if (mode == Mode::converted) { committed = text(); clear(); }
            finish_reading(); mode = Mode::ascii; popup = false; wide_ascii = action == Action::wide_ascii;
            return committed;
        }
        if (mode == Mode::idle) return L"";
        if ((action == Action::segment_next || action == Action::segment_previous) && mode != Mode::converted) return L"";
        if (mode == Mode::reading && action != Action::backspace && action != Action::cancel) finish_reading();
        const auto value = text();
        switch (action) {
        case Action::segment_next:
            cursor = active() + 1 < choices.size() ? span(active() + 1).first : value.size();
            popup = false; break;
        case Action::segment_previous: {
            const auto segment = active();
            const auto start = span(segment).first;
            cursor = cursor > start || !segment ? start : span(segment - 1).first;
            popup = false; break;
        }
        case Action::left: cursor = previous_character(value, cursor); popup = false; break;
        case Action::right: cursor = next_character(value, cursor); popup = false; break;
        case Action::home: cursor = 0; popup = false; break;
        case Action::end: cursor = value.size(); popup = false; break;
        case Action::next:
        case Action::previous:
            if (mode == Mode::ascii) break;
            if (mode == Mode::reading) { mode = Mode::converted; cursor = 0; }
            else {
                const auto segment = active();
                const auto count = choices[segment].size();
                choose((selected[segment] + (action == Action::next ? 1 : count - 1)) % count);
                popup = true;
            }
            break;
        case Action::backspace:
            if (mode == Mode::converted) { mode = Mode::reading; popup = false; cursor = 0; }
            else if (cursor) {
                const auto previous = previous_character(reading, cursor);
                replace_reading(previous, cursor - previous, L""); cursor = previous;
                pending_.clear(); resume_reading();
            }
            if (mode == Mode::reading && reading.empty()) clear();
            break;
        case Action::erase:
            if ((mode == Mode::reading || mode == Mode::ascii) && cursor < reading.size()) {
                replace_reading(cursor, next_character(reading, cursor) - cursor, L"");
                resume_reading();
            }
            if (mode == Mode::reading && reading.empty()) clear();
            break;
        case Action::kill_end:
            if (mode == Mode::converted) {
                if (popup) popup = false;
                else { mode = Mode::reading; selected.assign(choices.size(), 0); cursor = 0; }
            } else if (mode == Mode::reading || mode == Mode::ascii) {
                const bool removed = cursor < reading.size();
                replace_reading(cursor, reading.size() - cursor, L""); pending_.clear(); pending_start_ = cursor;
                if (removed) resume_reading();
                if (mode == Mode::reading && reading.empty()) clear();
            }
            break;
        case Action::katakana: katakana(); break;
        case Action::accept:
            if (mode == Mode::converted && popup) popup = false;
            else return commit_all();
            break;
        case Action::cancel:
            if (popup) popup = false;
            else if (mode == Mode::converted) { mode = Mode::reading; selected.assign(choices.size(), 0); cursor = reading.size(); }
            else clear();
            break;
        default: break;
        }
        return L"";
    }
private:
    std::wstring pending_;
    size_t pending_start_ = 0;
    // Per UTF-16 code unit: letters left by failed/incomplete romaji, not escaped ASCII.
    std::vector<bool> resumable_;
    void replace_reading(size_t start, size_t count, const std::wstring& text) {
        resumable_.resize(reading.size(), false);
        reading.replace(start, count, text);
        resumable_.erase(resumable_.begin() + start, resumable_.begin() + start + count);
        resumable_.insert(resumable_.begin() + start, text.size(), false);
    }
    void replace_romanized(size_t start, size_t count, const RomajiResult& result) {
        replace_reading(start, count, result.output + result.pending);
        for (const auto offset : result.resumable) resumable_[start + offset] = true;
        for (size_t i = 0; i < result.pending.size(); ++i) resumable_[start + result.output.size() + i] = true;
    }
    void resume_reading() {
        if (mode != Mode::reading) return;
        pending_.clear(); pending_start_ = cursor;
        size_t start = cursor;
        while (start && start <= resumable_.size() && resumable_[start - 1]) --start;
        if (start == cursor) return;
        // Recover only the incomplete suffix; keep preceding unmatched letters visible.
        auto result = romanize(reading.substr(start, cursor - start), false, period, comma);
        pending_ = std::move(result.pending);
        pending_start_ = cursor - pending_.size();
    }
    void choose(size_t index) {
        const auto segment = active();
        const auto range = span(segment);
        const size_t relative = cursor - range.first;
        selected[segment] = index;
        const size_t length = choices[segment][index].size();
        const size_t limit = segment + 1 < choices.size() ? length - 1 : length;
        cursor = span(segment).first + std::min(relative, limit);
    }
};
}
