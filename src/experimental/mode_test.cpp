#include "model.h"
#include <cstdio>
#include <stdexcept>
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
void type(wnn::Model& model, const wchar_t* value) { while (*value) require(model.input(*value++), "input accepted"); }
int main() {
    using wnn::Action; using wnn::Mode;
    try {
        wnn::Model model;
        model.apply(Action::ascii); type(model, L"Abq 12");
        require(model.text() == L"Abq 12" && model.mode == Mode::ascii, "literal case q space digits");
        require(model.apply(Action::accept) == L"Abq 12" && model.mode == Mode::idle, "ascii commits and returns Japanese");
        type(model, L"nihon"); model.apply(Action::ascii);
        require(model.text() == L"にほん", "q finalizes pending n and preserves reading");
        type(model, L" test"); require(model.text() == L"にほん test", "mixed reading and ascii");
        model.apply(Action::next); require(model.mode == Mode::ascii && !model.popup, "ascii cannot convert");
        model.apply(Action::home); model.apply(Action::right); model.apply(Action::erase);
        require(model.text() == L"にん test", "ascii mode deletes kana by character");
        type(model, L"X"); model.apply(Action::left); model.apply(Action::backspace);
        require(model.text() == L"Xん test", "ascii insertion movement and backspace");
        model.apply(Action::end); model.apply(Action::backspace);
        require(model.text() == L"Xん tes", "ascii end and backspace");
        model.apply(Action::cancel); require(model.mode == Mode::idle && model.text().empty(), "cancel removes entire mixed composition");
        model.apply(Action::ascii); type(model, L"a"); model.apply(Action::backspace);
        require(model.mode == Mode::ascii && model.text().empty(), "empty ascii stays ascii until commit or cancel");
        type(model, L"ka"); require(model.text() == L"ka", "empty ascii does not reset to Japanese");
        model.apply(Action::cancel); type(model, L"ka"); require(model.text() == L"か", "cancel resets Japanese input");
        model.load({{L"日本"}}, {0});
        require(model.apply(Action::ascii) == L"日本" && model.mode == Mode::ascii && model.text().empty(), "converted q commits old result separately");
        type(model, L"abc"); require(model.text() == L"abc", "first letters after converted q remain ascii"); model.apply(Action::cancel);
        require(model.mode == Mode::idle, "cancel new ascii after converted q");
        type(model, L"n"); require(model.apply(Action::accept) == L"ん", "close commits pending reading n");
        type(model, L"nihon"); model.finish_reading(); model.load({{L"日本",L"二本"}}, {0}); model.apply(Action::next);
        require(model.popup && model.commit_all() == L"二本", "toggle closes and commits selected candidate with popup");
        model.apply(Action::ascii); type(model, L"A B"); require(model.apply(Action::accept) == L"A B", "close commits ascii unchanged");
        model.clear(); type(model, L"Abc def");
        require(model.mode == Mode::ascii && model.text() == L"Abc def", "uppercase initial enters ascii including first letter");
        require(model.apply(Action::accept) == L"Abc def", "uppercase initial commits literal text");
        type(model, L"ka"); require(model.text() == L"か", "Japanese resumes after uppercase initial commit");
        type(model, L"Bcd"); require(model.mode == Mode::ascii && model.text() == L"かBcd", "uppercase during reading preserves prior kana");
        model.apply(Action::cancel); type(model, L"N"); require(model.mode == Mode::reading && model.text() == L"ん", "special uppercase N remains nasal");
        model.clear(); type(model, L"zFzX"); require(model.mode == Mode::reading && model.text() == L"→:-)", "uppercase symbol suffix does not enter ascii");
        model.clear(); model.apply(Action::wide_ascii); type(model, L"Abc 123\\~'\"-");
        require(model.text() == L"Ａｂｃ　１２３＼〜´”−", "Q fullwidth uses Tamago punctuation and preserves case");
        require(model.apply(Action::accept) == L"Ａｂｃ　１２３＼〜´”−", "Q fullwidth commits whole input");
        type(model, L"ka"); require(model.text() == L"か", "Q commit restores Japanese");
        model.apply(Action::wide_ascii); type(model, L"a"); model.apply(Action::cancel);
        require(model.mode == Mode::idle && !model.wide_ascii, "Q cancel clears prior kana and width state");
        model.apply(Action::ascii); type(model, L"A"); require(model.text() == L"A", "q stays halfwidth after Q");
        model.clear(); model.apply(Action::ascii); type(model, L"?!123.,-[]");
        require(model.text() == L"?!123.,-[]", "q preserves halfwidth punctuation and digits");
        require(model.apply(Action::accept) == L"?!123.,-[]", "q punctuation commit stays literal");
        type(model, L"?!123"); require(model.text() == L"？！１２３", "Japanese fullwidth rules resume after q commit");
        model.apply(Action::cancel); model.apply(Action::wide_ascii); type(model, L"?!123");
        require(model.text() == L"？！１２３", "Q punctuation remains fullwidth");
        for (bool period : {false, true}) for (bool comma : {false, true}) {
            model.clear(); model.period = period; model.comma = comma;
            type(model, L"n.,");
            require(model.text() == std::wstring(L"ん") + (period ? L"．" : L"。") + (comma ? L"，" : L"、"), "configurable Japanese punctuation");
            model.clear(); type(model, L"z.z,Z.Z,~.~,");
            require(model.text() == L"…‥．，.,", "explicit punctuation escapes unchanged");
            model.clear(); model.apply(Action::ascii); type(model, L".,");
            require(model.text() == L".,", "ASCII punctuation unchanged by settings");
        }
        puts("INPUT_MODES_OK"); return 0;
    } catch (const std::exception& error) { printf("FAIL %s\n", error.what()); return 1; }
}
