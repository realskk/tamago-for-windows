/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "encoding.h"
#include "backend_protocol.h"
#include "euc_jp_table.h"
int wnn_encode_reading(const wchar_t *text, unsigned length, unsigned short *output, unsigned capacity) {
    unsigned i,value;
    if(!text||!output||!length||length>WNN_READING_LIMIT||capacity<length+1)return 0;
    for(i=0;i<length;i++) {
        value=WNN_EUC_LOOKUP(unicode,(unsigned)text[i]);if(!value)return 0;
        output[i]=(unsigned short)value;
    }
    output[length]=0;return 1;
}
int wnn_decode_text(const unsigned short *text,wchar_t *output,unsigned capacity) {
    unsigned i,value;
    if(!text||!output||capacity<2)return 0;
    for(i=0;i<capacity-1&&text[i];i++) {
        value=WNN_EUC_LOOKUP(wnn,text[i]);if(!value)return 0;
        output[i]=(wchar_t)value;
    }
    if(!i||text[i])return 0;output[i]=0;return (int)i;
}
