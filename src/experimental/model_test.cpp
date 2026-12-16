#include "model.h"
#include <cstdio>
#include <stdexcept>

void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
int main() {
    using wnn::Action; using wnn::Mode;
    try {
        {
            wnn::Model m;
            for(auto c:std::wstring(L"nihonn"))require(m.input(c),"romaji for katakana");
            require(m.katakana()&&m.text()==L"ニホン"&&m.mode==Mode::reading&&m.cursor==3,"Alt-k changes whole reading without committing");
            require(m.katakana()&&m.text()==L"ニホン","katakana is idempotent");
            m.input(L'g');m.input(L'o');require(m.text()==L"ニホンご","later input keeps hiragana rules");
            m.clear();m.input(L'n');require(m.katakana()&&m.text()==L"ン","pending n finishes before katakana");
            m.clear();m.mode=Mode::reading;m.reading=L"にほんごにゅうりょく";
            require(m.load({{L"日本語",L"ニホンゴ"},{L"入力",L"ニュウリョク"}},{0,0},{4,6}),"two segment katakana fixture");
            m.popup=true;require(m.katakana()&&m.text()==L"ニホンゴ入力"&&!m.popup&&m.mode==Mode::converted,"only target segment changes and popup closes");
            m.apply(Action::cancel);require(m.text()==L"にほんごにゅうりょく","cancel restores original reading");
            m.clear();require(!m.katakana(),"idle is unchanged");
            m.mode=Mode::ascii;m.reading=L"abc";require(!m.katakana()&&m.text()==L"abc","ASCII mode is unchanged");
        }
        wnn::Model model;
        model.apply(Action::begin);
        require(model.mode == Mode::reading && model.cursor == 0, "begin reading");
        model.apply(Action::next);
        require(model.text() == L"日本語入力" && !model.popup, "first conversion has no popup");
        model.apply(Action::next);
        require(model.popup && model.text() == L"ニホンゴ入力", "next candidate opens popup");
        require(model.choose_slot(2), "number selection accepted");
        require(!model.popup && model.mode == Mode::converted && model.text() == L"にほんご入力", "selection stays uncommitted");
        auto committed = model.apply(Action::accept);
        require(committed == L"にほんご入力" && model.mode == Mode::idle, "commit entire text");
        require(model.apply(Action::accept).empty(), "commit is not repeated");
        model.apply(Action::begin); model.apply(Action::next); model.apply(Action::next);
        model.apply(Action::cancel);
        require(!model.popup && model.mode == Mode::converted, "cancel closes popup");
        model.apply(Action::cancel);
        require(model.mode == Mode::reading, "cancel restores reading");
        model.apply(Action::cancel);
        require(model.mode == Mode::idle && model.text().empty(), "cancel clears reading");
        model.apply(Action::begin); model.apply(Action::next);
        for (int i = 0; i < 3; ++i) model.apply(Action::right);
        require(model.active() == 1 && model.span(1) == std::make_pair(size_t{3}, size_t{5}), "cursor chooses second segment");
        model.apply(Action::next);
        require(model.text() == L"日本語入緑", "only active segment changes");
        model.apply(Action::begin); model.apply(Action::next);
        for (int i = 0; i < 9; ++i) model.apply(Action::next);
        require(model.selected[0] == 9 && model.page_start() == 9 && model.page().size() == 3, "page boundary");
        require(!model.choose_slot(3) && model.popup, "invalid number preserves candidates");
        require(model.choose_slot(2) && model.selected[0] == 11, "number on second page");
        model.apply(Action::next);
        require(model.selected[0] == 0 && model.page_start() == 0, "wrap to first candidate");
        model.apply(Action::previous);
        require(model.selected[0] == 11 && model.page_start() == 9, "wrap to final candidate");
        model.apply(Action::begin); model.apply(Action::next);
        for (int i = 0; i < 3; ++i) model.apply(Action::next);
        for (int i = 0; i < 3; ++i) model.apply(Action::right);
        model.apply(Action::next);
        require(model.choose_slot(0) && model.active() == 0 && model.cursor == 2, "shorter candidate keeps cursor in target segment");
        std::wstring utf16; utf16.push_back(0xd83d); utf16.push_back(0xde00); utf16.push_back(L'x');
        require(wnn::next_character(utf16, 0) == 2 && wnn::previous_character(utf16, 2) == 0, "surrogate pair movement");
        model.apply(Action::home); model.apply(Action::left);
        require(model.cursor == 0, "left boundary");
        model.apply(Action::end); model.apply(Action::right);
        require(model.cursor == model.text().size(), "right boundary");
        model.clear(); model.reading = L"にほんごにゅうりょく";
        require(model.load({{L"日本語", L"ニホンゴ"}, {L"入力"}}, {1, 0}, {4, model.reading.size() - 4}), "load resize metadata");
        wnn::ResizeRequest resize;
        require(model.resize_request(1, resize) && resize.prefix.empty() && resize.target_length == 5, "first segment grows by reading character");
        model.cursor = model.span(1).first;
        require(model.resize_request(-1, resize) && resize.prefix.size() == 1 && resize.prefix[0].text == L"ニホンゴ", "resize uses cursor segment and preserves prefix candidate");
        require(!model.resize_request(1, resize), "last segment cannot grow beyond reading");
        model.reading = L"あいう"; require(model.load({{L"亜"}, {L"伊"}, {L"宇"}}, {0,0,0}, {1,1,1}), "load one character segments");
        require(!model.resize_request(-1, resize), "one character segment cannot shrink");
        require(!model.load({{L"亜"}}, {0}, {2}), "reject incomplete reading metadata");
        model.clear(); model.reading = L"あいうえおか";
        require(model.load({{L"日", L"ニホン"}, {L"語"}, {L"入力"}}, {0,0,0}, {1,2,3}), "three segment navigation setup");
        model.popup = true;
        model.apply(Action::segment_next);
        require(model.cursor == 1 && model.active() == 1 && !model.popup, "M-f chooses next segment and closes popup");
        model.apply(Action::segment_next); require(model.cursor == 2 && model.active() == 2, "M-f reaches final segment start");
        model.apply(Action::segment_next); require(model.cursor == 4 && model.active() == 2, "M-f at final segment reaches composition end");
        model.apply(Action::segment_next); require(model.cursor == 4, "M-f at end does not wrap");
        model.apply(Action::segment_previous); require(model.cursor == 2, "M-b at end reaches final segment start");
        model.apply(Action::segment_previous); require(model.cursor == 1 && model.active() == 1, "M-b at segment start reaches previous start");
        model.apply(Action::segment_previous); model.apply(Action::segment_previous);
        require(model.cursor == 0, "M-b at beginning does not wrap");
        model.apply(Action::next); require(model.text() == L"ニホン語入力", "longer candidate before navigation");
        model.apply(Action::right); model.apply(Action::right); model.apply(Action::segment_previous);
        require(model.cursor == 0 && model.selected[0] == 1, "M-b inside segment returns to start without changing candidate");
        model.apply(Action::segment_next); require(model.cursor == 3 && model.active() == 1, "M-f uses current candidate display length");
        model.apply(Action::segment_next);
        require(model.cursor == 4 && model.active() == 2 && model.reading == L"あいうえおか", "navigation preserves reading and follows changed candidate");
        model.apply(Action::cancel); require(model.text() == L"あいうえおか", "navigation does not prevent cancel to original reading");
        model.clear(); model.input(L'n'); model.apply(Action::segment_next);
        require(model.text() == L"n" && model.mode == Mode::reading, "segment movement is inactive while reading");
        std::puts("EXPERIMENTAL_MODEL_OK");
        return 0;
    } catch (const std::exception& error) { std::printf("FAIL %s\n", error.what()); return 1; }
}
