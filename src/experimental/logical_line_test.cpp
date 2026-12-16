// SPDX-License-Identifier: LGPL-2.1-or-later
#include "logical_line_fixture.h"
int main() {
    using wnn::line::Command;
    try {
        for(const auto& separator:{L"\n",L"\r\n",L"\r",L"\u2028",L"\u2029"}) {
            for(ULONG chunk:{1u,256u}) {
                State state;Document doc;doc.chunk=chunk;
                const std::wstring first=L"  にほんご";doc.text=first+separator+L"次の行";
                doc.start=doc.end=4;
                require(apply(state,doc,Command::home)==S_OK&&doc.start==0&&doc.end==0,"home precedes indentation");
                require(apply(state,doc,Command::end)==S_OK&&doc.start==static_cast<LONG>(first.size()),"end stops before hard break");
                require(doc.writes==0&&doc.copies==0,"movement keeps clipboard and text");
                require(apply(state,doc,Command::kill)==S_OK&&doc.text==first+L"次の行"&&doc.copied==separator,"kill at end joins next line, complete newline");
            }
        }
        for(LONG cursor:{0L,1L,257L,899L,900L}) {
            State state;Document doc;doc.text=L"x\n"+std::wstring(900,L'あ')+L"\nlast";doc.start=doc.end=cursor+2;
            require(apply(state,doc,Command::home)==S_OK&&doc.start==2,"soft wrapping ignored, multi-chunk backward scan");
            doc.start=doc.end=cursor+2;
            require(apply(state,doc,Command::end)==S_OK&&doc.start==902,"multi-chunk forward scan");
        }
        for(bool reversed:{false,true}) {
            State state;Document doc;doc.text=L"abcde\nnext";doc.start=1;doc.end=3;doc.active=reversed?TF_AE_START:TF_AE_END;
            require(apply(state,doc,Command::kill)==S_OK,"selected text kill succeeds");
            require(doc.text==(reversed?L"a\nnext":L"abc\nnext")&&doc.copied==(reversed?L"bcde":L"de"),"kill uses active end, ignores selection extent");
        }
        for(bool reversed:{false,true}) {
            State state;Document doc;doc.text=L"abcde";doc.start=1;doc.end=3;doc.active=reversed?TF_AE_START:TF_AE_END;
            require(apply(state,doc,Command::home)==S_OK&&doc.start==0&&doc.end==(reversed?3:1)&&doc.active==TF_AE_START,"home retains opposite selection anchor");
            require(apply(state,doc,Command::end)==S_OK&&doc.start==(reversed?3:1)&&doc.end==5&&doc.active==TF_AE_END,"end crosses anchor and reverses selection");
        }
        for(auto stage:{"get-selection","clone","collapse","read","shift","write"}) {
            State state;state.fail=stage;Document doc;doc.text=L"abc";doc.start=doc.end=1;
            require(FAILED(apply(state,doc,Command::kill))&&doc.text==L"abc"&&doc.writes==0,"failed query/save/write never deletes text");
        }
        {
            State state;Document doc;doc.text=L"abc";doc.start=doc.end=1;doc.clipboard_ok=false;
            require(FAILED(apply(state,doc,Command::kill))&&doc.text==L"abc"&&doc.writes==0,"clipboard busy prevents deletion");
            doc.clipboard_ok=true;doc.start=doc.end=3;
            require(apply(state,doc,Command::kill)==S_FALSE&&doc.copies==1,"EOF kill leaves clipboard unchanged");
        }
        {
            State state;Document doc;doc.text=L"abc\nnext";doc.start=doc.end=1;doc.region=2;
            require(FAILED(apply(state,doc,Command::kill))&&doc.copies==0&&doc.writes==0,"region boundary is not document end");
            doc.region=-1;doc.interim=true;
            require(FAILED(apply(state,doc,Command::kill))&&doc.copies==0,"interim selection not edited");
            doc.interim=false;doc.chunk=0;
            require(FAILED(apply(state,doc,Command::kill))&&doc.writes==0,"incomplete text read not guessed");
        }
        {
            State state;Document doc;doc.text=std::wstring(wnn::line::limit+1,L'x');
            require(FAILED(apply(state,doc,Command::kill))&&doc.writes==0&&doc.copies==0,"oversized logical line never truncated");
        }
        std::puts("LOGICAL_LINE_OK hard_breaks/selection_direction/clipboard_failure/regions/limits no_real_clipboard_or_dictionary");return 0;
    }catch(const std::exception& error){std::printf("FAIL %s\n",error.what());return 1;}
}
