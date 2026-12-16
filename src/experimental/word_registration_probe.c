/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <stdio.h>
#include <string.h>
#include "word_registration.h"
static int check(int ok,const char *message){if(!ok)fprintf(stderr,"FAIL %s\n",message);return ok;}
static unsigned find_pos(struct wnn_registration *state,const wchar_t *name) {
    unsigned i;
    if(!wnn_registration_prepare(state,0))return WNN_REG_POS_ROOT;
    for(i=0;i<wnn_registration_pos_count(state,0);i++)if(!wcscmp(wnn_registration_pos(state,0,i).name,name))return i;
    return WNN_REG_POS_ROOT;
}
int main(int argc,char **argv) {
    struct wnn_registration *state;struct wnn_registration_result result;unsigned noun,sahen;
    if(argc!=5||strcmp(argv[1],"--isolated"))return 64;
    state=wnn_registration_test_open(argv[2],argv[3]);if(!state)return 64;
    if(!check(wnn_registration_dictionary_count(state)==1&&!strcmp(wnn_registration_dictionary(state,0),"ud"),"only writable dictionary"))return 1;
    noun=find_pos(state,L"\u540d\u8a5e");sahen=find_pos(state,L"\u30b5\u884c(\u3059\u308b)&\u540d\u8a5e");
    if(!check(noun!=WNN_REG_POS_ROOT&&sahen!=WNN_REG_POS_ROOT,"server hierarchy includes noun and compound POS"))return 1;
    {unsigned i,group=WNN_REG_POS_ROOT;for(i=0;i<wnn_registration_pos_count(state,0);i++)if(!wcscmp(wnn_registration_pos(state,0,i).name,L"\u666e\u901a\u540d\u8a5e/"))group=i;
    if(!check(group!=WNN_REG_POS_ROOT&&wnn_registration_pos(state,0,sahen).parent==group,"compound under common nouns"))return 1;
    result=wnn_registration_add(state,0,group,L"test",L"test");if(!check(result.status==WNN_REG_REJECTED,"category cannot be registered"))return 1;}
    if(!strcmp(argv[4],"metadata")){wnn_registration_close(state);puts("REGISTRATION_METADATA_READONLY_OK");return 0;}
    if(!strcmp(argv[4],"add")) {
        result=wnn_registration_add(state,1,0,L"test",L"test");if(!check(result.status==WNN_REG_REJECTED,"unknown target refused"))return 1;
        result=wnn_registration_add(state,0,noun,L"bad reading",L"test");if(!check(result.status==WNN_REG_REJECTED,"space reading refused"))return 1;
        result=wnn_registration_add(state,0,noun,L"\u3057\u3051\u3093",L"\u8a66\u9a13");
        if(!check(result.status==WNN_REG_SAVED&&result.body_saved,"new word added and body saved")) {
            fprintf(stderr,"status=%u error=%d entry=%d\n",result.status,result.error,result.entry);return 1;
        }
        result=wnn_registration_add(state,0,noun,L"\u3057\u3051\u3093",L"\u8a66\u9a13");
        if(!check(result.status==WNN_REG_REJECTED,"same context cannot submit twice"))return 1;
    }else if(!strcmp(argv[4],"duplicate")) {
        result=wnn_registration_add(state,0,noun,L"\u3057\u3051\u3093",L"\u8a66\u9a13");
        if(!check(result.status==WNN_REG_EXISTS&&!result.body_saved&&!result.frequency_saved,"duplicate causes no update or save"))return 1;
    }else return 64;
    wnn_registration_close(state);
    state=wnn_registration_test_open(argv[2],argv[3]);if(!state)return 1;
    noun=find_pos(state,L"\u540d\u8a5e");
    result=wnn_registration_add(state,0,noun,L"\u308f\u30fc\u3069",L"Wnn Word");
    if(!check(result.status==(!strcmp(argv[4],"add")?WNN_REG_SAVED:WNN_REG_EXISTS),"surface with internal space"))return 1;
    wnn_registration_close(state);
    state=wnn_registration_test_open(argv[2],argv[3]);if(!state)return 1;
    sahen=find_pos(state,L"\u30b5\u884c(\u3059\u308b)&\u540d\u8a5e");
    result=wnn_registration_add(state,0,sahen,L"\u3079\u3093\u304d\u3087\u3046",L"\u52c9\u5f37");
    if(!check(result.status==(!strcmp(argv[4],"add")?WNN_REG_SAVED:WNN_REG_EXISTS),"compound POS persistence"))return 1;
    wnn_registration_close(state);puts("REGISTRATION_ISOLATED_OK");return 0;
}
