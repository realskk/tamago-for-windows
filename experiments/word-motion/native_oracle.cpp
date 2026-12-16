// SPDX-License-Identifier: GPL-3.0-or-later
// Synthetic binary test harness: little-endian request/response, no diagnostic text.
#include "word_core.h"
#include <cstdio>
#include <cstring>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
bool number(uint32_t& value){
    unsigned char bytes[4];if(std::fread(bytes,1,4,stdin)!=4)return false;
    value=bytes[0]|uint32_t(bytes[1])<<8|uint32_t(bytes[2])<<16|uint32_t(bytes[3])<<24;return true;
}
int main(){
#ifdef _WIN32
    _setmode(_fileno(stdin),_O_BINARY);_setmode(_fileno(stdout),_O_BINARY);
#endif
    uint32_t length=0,origin=0,direction=0;
    while(number(length)){
        if(length>wnn_word::maximum_units||!number(origin)||!number(direction))return 64;
        std::u16string text; text.reserve(length);
        for(uint32_t i=0;i<length;++i){unsigned char bytes[2];if(std::fread(bytes,1,2,stdin)!=2)return 64;text.push_back(char16_t(bytes[0]|uint16_t(bytes[1])<<8));}
        size_t target=0;const uint32_t result=wnn_word::destination(text,origin,direction==1?1:direction==2?-1:0,target)?static_cast<uint32_t>(target):0xffffffffu;
        const unsigned char bytes[]{static_cast<unsigned char>(result),static_cast<unsigned char>(result>>8),static_cast<unsigned char>(result>>16),static_cast<unsigned char>(result>>24)};
        if(std::fwrite(bytes,1,4,stdout)!=4)return 74;
    }
    return std::ferror(stdin)?74:0;
}
