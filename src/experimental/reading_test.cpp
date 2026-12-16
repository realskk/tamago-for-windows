#include "model.h"
#include <cstdio>
#include <stdexcept>
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
wnn::Model type(const wchar_t* input) {
    wnn::Model model;
    while (*input) require(model.input(*input++), "input accepted");
    return model;
}
int main() {
    using wnn::Action;
    try {
        require(type(L"nihongonyuuryoku").text() == L"にほんごにゅうりょく", "sample romaji");
        require(type(L"?").text() == L"？", "Japanese question mark is fullwidth");
        require(type(L"nihon?!123").text() == L"にほん？！１２３", "nasal before fullwidth punctuation and digits");
        require(type(L"0123456789!@#$%^&*()=`\\|_+{}:;\"'<>?/").text()
            == L"０１２３４５６７８９！＠＃＄％＾＆＊（）＝｀￥｜＿＋｛｝：；”’＜＞？／", "Tamago fullwidth number and punctuation rules");
        require(type(L".,-[]").text() == L"。、ー「」", "Japanese punctuation exceptions are preserved");
        require(type(L"~?~!~1z?Z?").text() == L"?!1∞？", "literal escapes and z question symbol take priority");

        require(type(L"sittsi").text() == L"しっつぃ", "small tsu and aliases");
        require(type(L"gakkou").text() == L"がっこう", "geminate consonant");
        require(type(L"mattya").text() == L"まっちゃ", "contracted consonant");
        require(type(L"matcha").text() == L"まっちゃ", "tch spelling");
        require(type(L"kan'i").text() == L"かんい", "apostrophe nasal");
        require(type(L"shinbun").apply(Action::accept) == L"しんぶん", "nasal before consonant and final n");
        require(type(L"nn").text() == L"ん", "double n");
        require(type(L"sempai").text() == L"せんぱい", "m before p");
        require(type(L"la").text() == L"ら" && type(L"xa").text() == L"ぁ", "Tamago l and x distinction");
        require(type(L"wiwe").text() == L"ゐゑ", "historical kana");
        auto model = type(L"nihongo");
        model.apply(Action::home); model.input(L'a');
        require(model.text() == L"あにほんご", "insert at beginning");
        model.apply(Action::erase);
        require(model.text() == L"あほんご", "delete next kana");
        model.apply(Action::end); model.apply(Action::backspace);
        require(model.text() == L"あほん", "delete previous kana");
        model.apply(Action::left); model.input(L'k'); model.input(L'a');
        require(model.text() == L"あほかん", "insert in middle");
        model = type(L"ky"); model.apply(Action::backspace);
        require(model.text() == L"k", "delete pending key");
        model.input(L'a'); require(model.text() == L"か", "resume pending syllable");
        model = type(L"sakakba");
        require(model.text() == L"さかkば", "mistyped consonant remains visible before deletion");
        model.apply(Action::backspace); model.input(L'i');
        require(model.text() == L"さかき" && model.cursor == 3, "deleted kana exposes resumable consonant");
        model = type(L"kyba"); model.apply(Action::backspace); model.input(L'a');
        require(model.text() == L"きゃ", "deleted kana exposes a multi-letter romaji prefix");
        model = type(L"kya"); model.apply(Action::backspace); model.input(L'a');
        require(model.text() == L"きあ", "existing kana is not converted back into romaji");
        model = type(L"zyba"); model.apply(Action::backspace); model.apply(Action::backspace); model.input(L'3');
        require(model.text() == L"△", "recovered z prefix uses Tamago symbol rules");
        model = type(L"~kba"); model.apply(Action::backspace); model.input(L'i');
        require(model.text() == L"kい", "explicit halfwidth escape remains literal after deletion");
        model = type(L"sakakba"); model.apply(Action::home); model.input(L'a'); model.apply(Action::end);
        model.apply(Action::backspace); model.input(L'i');
        require(model.text() == L"あさかき", "romaji provenance follows insertion before typo");
        model = type(L"sakakbaya"); model.apply(Action::left); model.apply(Action::backspace); model.input(L'i');
        require(model.text() == L"さかきや", "correction preserves text after the caret");
        model = type(L"sakakba"); model.apply(Action::left); model.apply(Action::erase); model.input(L'i');
        require(model.text() == L"さかき", "forward deletion also restores exposed romaji");
        model = type(L"sakakba"); model.apply(Action::left); model.apply(Action::kill_end); model.input(L'i');
        require(model.text() == L"さかき", "kill to end also restores exposed romaji");
        model = type(L"Abc"); model.apply(Action::backspace); model.input(L'i');
        require(model.text() == L"Abi" && model.mode == wnn::Mode::ascii, "ASCII mode stays ASCII after deletion");
        model = type(L"n"); model.apply(Action::home); model.input(L'a');
        require(model.text() == L"あん", "movement finalizes pending n");
        model = type(L"nihongo"); model.load({{L"日本語",L"ニホンゴ"}}, {0});
        model.apply(Action::cancel);
        require(model.text() == L"にほんご", "cancel restores original dynamic reading");
        model.load({{L"日本語"}}, {0}); model.apply(Action::backspace);
        require(model.text() == L"にほんご", "conversion backspace restores reading without deleting");
        model = type(L"k"); require(model.apply(Action::accept) == L"k", "unfinished consonant is not lost");
        model = type(L"a"); model.apply(Action::backspace);
        require(model.mode == wnn::Mode::idle, "empty reading becomes idle");
        require(type(L"z3z#zhzjzkzl").text() == L"△▲←↓↑→", "z numeric shifted symbols and arrows");
        require(type(L"zf zF zx zX").text() == L"〃 → :- :-)", "z rules preserve second letter case");
        require(type(L"zqzQzwzW").text() == L"《〈》〉", "z brackets take priority over mode switches");
        require(type(L"zazizuzezo").text() == L"ざじずぜぞ", "z kana rules remain available");
        require(type(L"nihongoz.").text() == L"にほんご…", "symbols in reading");
        model = type(L"z"); require(model.symbol_continuation(L'q') && model.symbol_continuation(L'Q'), "pending symbol selection");
        model.apply(Action::backspace); require(!model.symbol_continuation(L'q'), "deleted symbol prefix does not capture q");
        model.clear(); model.mode = wnn::Mode::reading; model.reading.assign(254, L'あ'); model.cursor = 254;
        require(model.input(L'z') && !model.input(L'X') && model.reading.size() == 255, "expanded symbol cannot exceed reading limit");
        require(type(L"Z3ZAZaZqZQZZ").text() == L"３ＡａｑＱＺ", "Z emits one fullwidth literal including mode letters");
        require(type(L"Z\\Z~Z'Z\"Z-").text() == L"￥￣’”−", "Z prefix punctuation differs from Q mode");
        require(type(L"Zaika").text() == L"ａいか", "Z returns to kana immediately");
        require(type(L"~q~Q~N~Za").text() == L"qQNZあ", "halfwidth escape protects mode letters");
        model = type(L"Z"); require(model.literal_continuation(L'q') && model.literal_continuation(L' '), "Z protects q and space");
        model.input(L' '); require(model.text() == L"　", "Z space is literal fullwidth space");
        model = type(L"Z"); model.apply(Action::backspace); require(model.mode == wnn::Mode::idle, "Z prefix can be deleted");
        require(type(L"Z").apply(Action::accept) == L"Z", "unfinished Z is not lost");
        puts("READING_EDITOR_OK"); return 0;
    } catch (const std::exception& error) { printf("FAIL %s\n", error.what()); return 1; }
}
