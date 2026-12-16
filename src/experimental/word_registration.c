/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "config.h"
#include "jslib.h"
#include "jllib.h"
#include "commonhd.h"
#include "wnn_string.h"
#include "runtime_catalog.h"
#include "dictionary_policy.h"
#include "encoding.h"
#include "word_registration.h"
extern struct wnn_buf *jl_open_lang(char *,char *,char *,char *,int (*)(),int (*)(),int);
extern void jl_close(struct wnn_buf *);
extern int jl_hinsi_list_e(struct wnn_env *,int,w_char *,w_char ***);
extern int jl_hinsi_number_e(struct wnn_env *,w_char *);
extern int jl_word_search_e(struct wnn_env *,int,w_char *,struct wnn_jdata **);
extern int jl_word_add_e(struct wnn_env *,int,w_char *,w_char *,w_char *,int,int);
extern int js_dic_info(struct wnn_env *,int,WNN_DIC_INFO *);
extern int js_file_write(struct wnn_env *,int,char *);
struct pos_node {unsigned parent;wchar_t name[128];};
struct pos_tree {unsigned count;struct pos_node nodes[WNN_REG_POS_LIMIT];};
struct wnn_registration {
    struct wnn_runtime_catalog catalog;
    struct wnn_buf *buf;
    unsigned count,rows[WNN_CATALOG_LIMIT];
    struct pos_tree *trees[WNN_CATALOG_LIMIT];
    int consumed;
};
unsigned wnn_registration_pos_count(const struct wnn_registration *state,unsigned target) {
    return state&&target<state->count&&state->trees[target]?state->trees[target]->count:0;
}
struct wnn_registration_pos wnn_registration_pos(const struct wnn_registration *state,unsigned target,unsigned index) {
    struct wnn_registration_pos result={WNN_REG_POS_ROOT,NULL};
    if(index<wnn_registration_pos_count(state,target)) {
        result.parent=state->trees[target]->nodes[index].parent;result.name=state->trees[target]->nodes[index].name;
    }
    return result;
}
/* Copy jlib's shared return buffer before any further RPC. */
static int copy_name(const w_char *text,wchar_t *wide) {
    char euc[384];w_char roundtrip[128];unsigned i,count=0;int length;
    if(!text)return 0;
    for(i=0;i<127&&text[i];i++) {
        unsigned value=text[i],mask=value&0x8080;
        if(value<0x80)euc[count++]=(char)value;
        else if(mask==0x8080){euc[count++]=(char)(value>>8);euc[count++]=(char)value;}
        else if(mask==0x0080){euc[count++]=(char)(unsigned char)0x8e;euc[count++]=(char)value;}
        else if(mask==0x8000){euc[count++]=(char)(unsigned char)0x8f;euc[count++]=(char)((value>>8)|0x80);euc[count++]=(char)(value|0x80);}
        else return 0;
    }
    if(!i||text[i])return 0;
    length=MultiByteToWideChar(20932,0,euc,count,wide,127);
    if(length<=0)return 0;wide[length]=0;
    if(!wnn_encode_reading(wide,length,roundtrip,128)||wnn_Strcmp(roundtrip,text))return 0;
    return 1;
}
static int load_branch(struct wnn_env *env,int dictionary,struct pos_tree *tree,
                       const wchar_t *branch,unsigned parent,unsigned depth) {
    w_char name[128],**list;int count,i;unsigned start=tree->count,end,index,j;
    if(depth>16||!wnn_encode_reading(branch,(unsigned)wcslen(branch),name,128))return 0;
    count=jl_hinsi_list_e(env,dictionary,name,&list);
    /* FreeWnn captures its unloaded global tree before lazy initialization.
       Only the first root read may need repeating; no write request is retried. */
    if(depth==0&&count<0&&wnn_errorno==WNN_BAD_HINSI_NAME)
        count=jl_hinsi_list_e(env,dictionary,name,&list);
    if(count<=0||wnn_errorno||count>(int)(WNN_REG_POS_LIMIT-tree->count)||!list)return 0;
    for(i=0;i<count;i++) {
        struct pos_node *node=&tree->nodes[tree->count++];node->parent=parent;
        if(!copy_name(list[i],node->name))return 0;
        /* Reject cycles and duplicate siblings before descending. */
        for(j=start;j<tree->count-1;j++)if(!wcscmp(tree->nodes[j].name,node->name))return 0;
        for(index=parent;index!=WNN_REG_POS_ROOT;index=tree->nodes[index].parent)
            if(!wcscmp(tree->nodes[index].name,node->name))return 0;
    }
    end=tree->count;
    for(index=start;index<end;index++) {
        const wchar_t *value=tree->nodes[index].name;
        if(value[wcslen(value)-1]==L'/'&&!load_branch(env,dictionary,tree,value,index,depth+1))return 0;
    }
    return 1;
}
int wnn_registration_prepare(struct wnn_registration *state,unsigned target) {
    struct probe_dictionary *row;struct wnn_dictionary_policy source;struct wnn_policy_dictionary policy;
    struct pos_tree *tree;char environment[64];
    if(!state||state->consumed||target>=state->count)return 0;
    if(state->trees[target])return 1;
    sprintf(environment,"wnnReg-%08lx-%08lx",(unsigned long)GetCurrentProcessId(),(unsigned long)GetTickCount());
    if(!state->buf)state->buf=jl_open_lang(environment,state->catalog.server,"ja_JP",NULL,NULL,NULL,3);
    if(!state->buf||!state->buf->env)return 0;
    row=&state->catalog.rows[state->rows[target]];
    source.body=row->body;source.frequency=row->frequency;source.priority=row->priority;
    source.body_writable=row->body_writable;source.frequency_writable=row->frequency_writable;
    /* Metadata opens the target read-only; no add, frequency update or save. */
    if(!wnn_policy_open(state->buf->env,&source,0,&policy))return 0;
    tree=calloc(1,sizeof(*tree));if(!tree)return 0;
    if(!load_branch(state->buf->env,policy.dictionary,tree,L"/",WNN_REG_POS_ROOT,0)){free(tree);return 0;}
    state->trees[target]=tree;return 1;
}
static int valid_text(const wchar_t *value,int surface) {
    unsigned i,length;int meaningful=0;if(!value)return 0;length=(unsigned)wcslen(value);
    if(!length||length>WNN_REG_TEXT_LIMIT)return 0;
    for(i=0;i<length;i++) {
        if(value[i]<L' '||value[i]==0x7f||(value[i]>=0xd800&&value[i]<=0xdfff))return 0;
        if(value[i]==L' '||value[i]==0x3000){if(!surface)return 0;}else meaningful=1;
    }
    return meaningful;
}
struct wnn_registration *wnn_registration_open(char *error,unsigned capacity) {
    struct wnn_registration *state=calloc(1,sizeof(*state));unsigned i;
    if(!state)return NULL;
    if(!wnn_catalog_load(&state->catalog,NULL,error,capacity)){free(state);return NULL;}
    for(i=0;i<state->catalog.count;i++)if(state->catalog.rows[i].body_writable)state->rows[state->count++]=i;
    if(!state->count){snprintf(error,capacity,"No body-writable dictionary in TSV.");free(state);return NULL;}
    if(wnn_win32_startup()){snprintf(error,capacity,"Socket startup failed.");free(state);return NULL;}
    return state;
}
unsigned wnn_registration_dictionary_count(const struct wnn_registration *state){return state?state->count:0;}
const char *wnn_registration_dictionary(const struct wnn_registration *state,unsigned index) {
    return state&&index<state->count?state->catalog.rows[state->rows[index]].id:NULL;
}
int wnn_registration_target_info(const struct wnn_registration *state,unsigned target,struct wnn_registration_target *info) {
    const struct probe_dictionary *row;
    if(!state||!info||target>=state->count)return 0;
    row=&state->catalog.rows[state->rows[target]];
    info->id=row->id;info->server=state->catalog.server;info->body=row->body;info->user=state->catalog.user;return 1;
}
void wnn_registration_close(struct wnn_registration *state) {
    unsigned i;if(!state)return;if(state->buf)jl_close(state->buf);
    for(i=0;i<state->count;i++)free(state->trees[i]);wnn_win32_cleanup();free(state);
}
struct wnn_registration_result wnn_registration_add(struct wnn_registration *state,unsigned target,unsigned position,
    const wchar_t *reading,const wchar_t *surface) {
    struct wnn_registration_result result={WNN_REG_REJECTED,0,-1,0,0};
    struct probe_dictionary *row;struct wnn_dictionary_policy source;struct wnn_policy_dictionary policy;
    WNN_DIC_INFO info;struct wnn_jdata *words;int count,i,hinsi;char environment[64];
    w_char yomi[WNN_REG_TEXT_LIMIT+1],kanji[WNN_REG_TEXT_LIMIT+1],name[128],comment[]={0};
    if(!state||state->consumed||target>=state->count||position>=wnn_registration_pos_count(state,target)
        ||!valid_text(reading,0)||!valid_text(surface,1)
        ||!wnn_encode_reading(reading,(unsigned)wcslen(reading),yomi,WNN_REG_TEXT_LIMIT+1)
        ||!wnn_encode_reading(surface,(unsigned)wcslen(surface),kanji,WNN_REG_TEXT_LIMIT+1)
        ||state->trees[target]->nodes[position].name[wcslen(state->trees[target]->nodes[position].name)-1]==L'/'
        ||!wnn_encode_reading(state->trees[target]->nodes[position].name,(unsigned)wcslen(state->trees[target]->nodes[position].name),name,128))return result;
    row=&state->catalog.rows[state->rows[target]];
    /* UI\u3092\u958b\u3044\u305f\u6642\u306e\u4e00\u89a7\u306b\u56fa\u5b9a\u3059\u308b\u3002\u767b\u9332\u524d\u306e\u5931\u6557\u3067\u306f\u518d\u7de8\u96c6\u3092\u8a31\u3059\u3002 */
    sprintf(environment,"wnnReg-%08lx-%08lx",(unsigned long)GetCurrentProcessId(),(unsigned long)GetTickCount());
    if(!state->buf)state->buf=jl_open_lang(environment,state->catalog.server,"ja_JP",NULL,NULL,NULL,3);
    if(!state->buf||!state->buf->env)goto rejected;
    hinsi=jl_hinsi_number_e(state->buf->env,name);if(hinsi<0||wnn_errorno)goto rejected;
    source.body=row->body;source.frequency=row->frequency;source.priority=row->priority;
    source.body_writable=row->body_writable;source.frequency_writable=row->frequency_writable;
    /* \u660e\u793a\u767b\u9332\u306e\u6a29\u9650\u306fTSV\u3067\u6c7a\u3081\u308b\u3002\u81ea\u52d5\u5b66\u7fd2\u30b9\u30a4\u30c3\u30c1\u3092\u53c2\u7167\u3057\u306a\u3044\u3002 */
    if(!wnn_policy_open(state->buf->env,&source,1,&policy))goto rejected;
    count=jl_word_search_e(state->buf->env,policy.dictionary,yomi,&words);
    if(count<0||count>65536||wnn_errorno)goto rejected;
    for(i=0;i<count;i++)if(words[i].hinshi==hinsi&&!wnn_Strcmp(words[i].kanji,kanji)) {
        result.status=WNN_REG_EXISTS;result.entry=words[i].serial;return result;
    }
    state->consumed=1;wnn_errorno=0;
    result.entry=jl_word_add_e(state->buf->env,policy.dictionary,yomi,kanji,comment,hinsi,0);
    if(result.entry<0||wnn_errorno) {
        result.error=wnn_errorno;result.status=wnn_errorno==WNN_JSERVER_DEAD?WNN_REG_UNKNOWN:WNN_REG_REJECTED;return result;
    }
    /* \u4fdd\u5b58\u5bfe\u8c61\u3092\u518d\u7167\u5408\u3002jl_dic_save_e\u306e\u672c\u6587\u4fdd\u5b58\u30a8\u30e9\u30fc\u306e\u53d6\u308a\u3053\u307c\u3057\u3092\u907f\u3051\u308b\u3002 */
    if(js_dic_info(state->buf->env,policy.dictionary,&info)<0||wnn_errorno||info.body!=policy.body
        ||info.dic_no!=policy.dictionary||!info.enablef||info.rev||info.nice!=row->priority
        ||info.hindo!=policy.frequency||info.hindo_rw!=policy.frequency_rw||info.rw!=WNN_DIC_RW||strcmp(info.fname,row->body)
        ||(row->frequency?(strcmp(info.hfname,row->frequency)||info.hindo_rw!=policy.frequency_rw):info.hindo!=-1))goto save_failed;
    wnn_errorno=0;if(js_file_write(state->buf->env,info.body,"")<0||wnn_errorno)goto save_failed;
    result.body_saved=1;
    if(info.hindo!=-1&&row->frequency_writable) {
        wnn_errorno=0;if(js_file_write(state->buf->env,info.hindo,"")<0||wnn_errorno)goto save_failed;
        result.frequency_saved=1;
    }
    result.status=WNN_REG_SAVED;return result;
rejected:
    result.error=wnn_errorno;return result;
save_failed:
    result.error=wnn_errorno;result.status=wnn_errorno==WNN_JSERVER_DEAD?WNN_REG_UNKNOWN:WNN_REG_SAVE_FAILED;return result;
}

#ifdef WNN_REGISTRATION_TEST
struct wnn_registration *wnn_registration_test_open(const char *server,const char *folder) {
    struct wnn_registration *state;int offset;size_t prefix=strlen("/exp/home/skk/tmp/codex/wnn-register-");
    if(!server||strncmp(server,"127.0.0.1:",10)||!folder||strncmp(folder,"/exp/home/skk/tmp/codex/wnn-register-",prefix)
        ||strstr(folder,"..")||strlen(folder)>85)return NULL;
    offset=atoi(server+10);if(offset<1024||offset>40000)return NULL;
    state=calloc(1,sizeof(*state));if(!state)return NULL;
    strcpy(state->catalog.server,server);state->catalog.count=2;state->count=1;state->rows[0]=1;
    state->catalog.rows[0].id=state->catalog.ids[0];strcpy(state->catalog.ids[0],"ro");
    state->catalog.rows[1].id=state->catalog.ids[1];strcpy(state->catalog.ids[1],"ud");
    state->catalog.rows[1].body=state->catalog.bodies[1];sprintf(state->catalog.bodies[1],"%s/ud.dic",folder);
    state->catalog.rows[1].body_writable=state->catalog.rows[1].frequency_writable=1;
    state->catalog.rows[1].priority=5;
    if(wnn_win32_startup()){free(state);return NULL;}return state;
}
#endif
