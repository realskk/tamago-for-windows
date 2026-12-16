/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "config.h"
#include "jslib.h"
#include "jllib.h"
#include "commonhd.h"
#include "dictionary_policy.h"
#include <stdio.h>
#include <string.h>
int wnn_errorno;
static int scenario, calls, additions;
int jl_dic_add_e(struct wnn_env *env, char *body, char *frequency, int rev, int priority,
                int rw, int hrw, char *pw, char *hpw, int (*refuse)(), int (*message)()) {
    (void)env;(void)body;(void)frequency;(void)rev;(void)priority;(void)rw;(void)hrw;(void)pw;(void)hpw;(void)message;
    ++additions;
    if (!refuse || refuse("do not create") != 0) return -1;
    return scenario == 10 ? -1 : 7;
}
int js_dic_info(struct wnn_env *env, int id, WNN_DIC_INFO *info) {
    (void)env; ++calls; memset(info, 0, sizeof(*info));
    info->dic_no=id; info->body=11; info->hindo=12;
    info->rw=WNN_DIC_RDONLY;info->hindo_rw=WNN_DIC_RW;info->nice=5;info->enablef=1;
    strcpy(info->fname,"/private/body"); strcpy(info->hfname,"/private/frequency");
    switch (scenario) {
    case 1: ++info->dic_no; break;
    case 2: info->rw=WNN_DIC_RW; break;
    case 3: info->hindo_rw=WNN_DIC_RDONLY; break;
    case 4: ++info->nice; break;
    case 5: info->enablef=0; break;
    case 6: info->rev=1; break;
    case 7: strcpy(info->fname,"/private/other"); break;
    case 8: strcpy(info->hfname,"/private/other"); break;
    case 9: wnn_errorno=WNN_BAD_ENV;return -1;
    }
    return id;
}
int js_dic_list(struct wnn_env *env, struct wnn_ret_buf *out) {(void)env;(void)out;return -1;}
int js_file_write(struct wnn_env *env, int fid, char *name) {(void)env;(void)fid;(void)name;return -1;}
int js_hindo_set(struct wnn_env *env, int id, int word, int ima, int hindo) {(void)env;(void)id;(void)word;(void)ima;(void)hindo;return -1;}
int main(void) {
    struct wnn_env env;
    struct wnn_dictionary_policy row={"/private/body","/private/frequency",5,0,1};
    struct wnn_policy_dictionary item;
    memset(&env,0,sizeof(env));
    for(scenario=0;scenario<=10;++scenario) {
        calls=additions=0;memset(&item,0,sizeof(item));
        if(wnn_policy_open(&env,&row,1,&item)!=(scenario==0) || additions!=1 || calls!=(scenario==10?0:1)) {
            printf("FAIL policy open scenario=%d calls=%d\n",scenario,calls);return 1;
        }
        if(!scenario&&(item.dictionary!=7||item.body!=11||item.frequency!=12))return 1;
    }
    puts("POLICY_OPEN_OK one_info_per_dictionary strict_metadata_and_errors no_network");return 0;
}
