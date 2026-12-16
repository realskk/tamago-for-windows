// SPDX-License-Identifier: LGPL-2.1-or-later
#include "composition_action.h"
#include <cstdio>
#include <stdexcept>
void require(bool condition, const char* message) { if (!condition) throw std::runtime_error(message); }
int main() {
    using wnn::Action; using wnn::Mode;
    try {
        {
            wnn::Model m; int stopped = 0;
            auto kill = [&] { wnn::apply_composition_action(m, Action::kill_end, [&] { ++stopped; }); };
            for (auto c : std::wstring(L"nihongo")) m.input(c);
            m.apply(Action::home); kill();
            require(m.mode == Mode::idle && m.text().empty(), "C-a C-k clears entire reading");
            for (auto c : std::wstring(L"nihongo")) m.input(c);
            m.apply(Action::home); m.apply(Action::right); kill();
            require(m.text() == L"に" && m.cursor == 1, "C-k removes suffix only");
            kill(); require(m.text() == L"に", "C-k at end preserves reading");
            m.input(L'k'); kill(); m.input(L'a');
            require(m.text() == L"にkあ", "C-k finalizes pending spelling without stale romaji");
            m.clear(); m.apply(Action::ascii); m.input(L'a'); m.apply(Action::home); kill();
            require(m.mode == Mode::ascii && m.reading.empty(), "C-k preserves temporary ASCII mode");
            require(stopped == 5, "C-k closes obsolete backend");
        }
        for (bool popup : {false, true}) {
            wnn::Model m; m.mode = Mode::reading; m.reading = L"にほんご";
            require(m.load({{L"日本語", L"ニホンゴ"}}, {0}, {4}), "converted C-k fixture");
            m.popup = popup; int stopped = 0;
            auto kill = [&] { wnn::apply_composition_action(m, Action::kill_end, [&] { ++stopped; }); };
            if (popup) {
                kill(); require(m.mode == Mode::converted && !m.popup && stopped == 0, "C-k closes popup without canceling conversion");
            }
            kill(); require(m.mode == Mode::reading && m.reading == L"にほんご" && m.cursor == 0 && stopped == 1, "first C-k restores reading at start without deletion");
            kill(); require(m.mode == Mode::idle && m.reading.empty(), "next C-k removes restored reading");
        }
        for (auto candidate : {Action::next, Action::previous}) for (auto close : {Action::cancel, Action::accept}) {
            wnn::Model model; model.reading = L"にほんごにゅうりょく";
            require(model.load({{L"日本語", L"ニホンゴ"}, {L"入力", L"にゅうりょく"}}, {0, 0}, {4, 6}), "load conversion");
            unsigned stopped = 0;
            auto apply = [&](Action action) { return wnn::apply_composition_action(model, action, [&] { ++stopped; }); };
            apply(candidate); require(model.popup && stopped == 0, "candidate change retains backend");
            const auto text = model.text(); const auto selected = model.selected;
            require(apply(close).empty(), "closing popup produces no committed text");
            require(!model.popup && model.mode == Mode::converted && model.text() == text && model.selected == selected,
                    "first C-g/Enter only closes candidate popup");
            require(stopped == 0, "closing candidate popup must retain backend for resize");
            apply(Action::segment_next);
            wnn::ResizeRequest resize;
            require(model.active() == 1 && model.resize_request(-1, resize), "resize remains available after closing popup");
            require(resize.prefix.size() == 1 && resize.prefix[0].text == L"ニホンゴ", "selected prefix preserved");
            if (close == Action::accept) {
                require(apply(Action::accept) == text && model.mode == Mode::idle && stopped == 1,
                        "second Enter commits full composition and closes backend");
                require(apply(Action::accept).empty(), "committed text is not repeated");
            } else {
                apply(Action::cancel);
                require(model.mode == Mode::reading && stopped == 1, "second C-g returns to reading and closes backend");
                apply(Action::cancel); require(model.mode == Mode::idle, "third C-g removes reading");
            }
        }
        {
            wnn::Model model; model.reading = L"あまい";
            require(model.load({{L"甘い", L"あまい"}}, {0}, {3}), "load cancel cursor fixture");
            unsigned stopped = 0;
            auto apply = [&](Action action) { return wnn::apply_composition_action(model, action, [&] { ++stopped; }); };
            apply(Action::next); const auto cursor = model.cursor;
            apply(Action::cancel);
            require(model.mode == Mode::converted && !model.popup && model.cursor == cursor && stopped == 0,
                    "closing popup preserves converted cursor and connection");
            apply(Action::cancel);
            require(model.mode == Mode::reading && model.text() == L"あまい" && stopped == 1,
                    "cancel restores original reading without committing");
            require(model.cursor == model.reading.size(), "restored reading cursor is at the end");
            require(model.input(L'a') && model.text() == L"あまいあ", "typing after cancel appends to restored reading");
            apply(Action::backspace);
            require(model.text() == L"あまい", "backspace deletes from restored reading end");
            apply(Action::cancel); require(model.mode == Mode::idle, "next cancel still removes reading");
        }
        for (auto action : {Action::backspace, Action::ascii, Action::wide_ascii, Action::begin}) {
            wnn::Model model; model.reading = L"にほん";
            require(model.load({{L"日本", L"二本"}}, {0}, {3}), "load termination fixture");
            unsigned stopped = 0;
            wnn::apply_composition_action(model, Action::next, [&] { ++stopped; });
            wnn::apply_composition_action(model, action, [&] { ++stopped; });
            require(stopped == 1, "termination action still closes backend with popup open");
        }
        std::puts("COMPOSITION_ACTION_OK"); return 0;
    } catch (const std::exception& e) { std::printf("FAIL %s\n", e.what()); return 1; }
}
