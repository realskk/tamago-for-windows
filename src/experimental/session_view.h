// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "session_client.h"
#include "unicode_escape.h"
#include <algorithm>
namespace wnn::session {
// 表示上の同表記はまとめるが、接続内の候補番号を捨てない。
struct View {
    std::shared_ptr<const Snapshot> snapshot;
    std::vector<std::vector<std::wstring>> choices;
    std::vector<std::vector<uint32_t>> slots;
    std::vector<size_t> selected, reading_lengths;
    // 同表記の通常辞書項目ではなく、jserverの文字種変換候補を選ぶ。
    std::optional<uint32_t> literal_slot(size_t segment,const std::wstring& text) const {
        if(!snapshot||segment>=snapshot->segments.size())return {};
        const auto& values=snapshot->segments[segment].candidates;
        for(uint32_t i=0;i<values.size();++i)
            if(values[i].dictionary==UINT32_MAX&&values[i].text==text)return i;
        return {};
    }
    std::optional<std::vector<uint32_t>> selection(const std::vector<size_t>& indices) const {
        if (!snapshot || indices.size() != slots.size()) return {};
        std::vector<uint32_t> result;
        for (size_t i = 0; i < indices.size(); ++i) {
            if (indices[i] >= slots[i].size()) return {};
            result.push_back(slots[i][indices[i]]);
        }
        return result;
    }
};
inline std::optional<View> make_view(std::shared_ptr<const Snapshot> snapshot) {
    if (!snapshot || snapshot->segments.empty()) return {};
    View view; view.snapshot = snapshot;
    for (const auto& segment : snapshot->segments) {
        if (segment.selected >= segment.candidates.size()) return {};
        std::vector<std::wstring> values; std::vector<uint32_t> slots;
        size_t selected = 0;
        for (uint32_t i = 0; i < segment.candidates.size(); ++i) {
            const auto& text = segment.candidates[i].text;
            auto found = std::find(values.begin(), values.end(), text);
            size_t index = static_cast<size_t>(found - values.begin());
            if (found == values.end()) { values.push_back(text); slots.push_back(i); }
            // 同表記でも、サーバーが現在選択した辞書項目を優先する。
            if (i == segment.selected) { selected = index; slots[index] = i; }
        }
        // Deduplicate by storage identity before making display-only copies.
        // Distinct storage words with equal Unicode labels keep separate slots.
        for(auto& value:values)value=unicode_escape::decode(value);
        view.choices.push_back(std::move(values)); view.slots.push_back(std::move(slots));
        view.selected.push_back(selected); view.reading_lengths.push_back(segment.reading_length);
    }
    return view;
}
inline Bytes resize_request(const View& view, const std::vector<size_t>& indices,
                            uint32_t segment, uint32_t length) {
    auto selected = view.selection(indices);
    if (!selected || segment >= selected->size() || !length || length > 256) return {};
    Bytes payload = numbers({segment, length, static_cast<uint32_t>(selected->size())});
    for (auto slot : *selected) number(payload, slot);
    return payload;
}
}
