// SPDX-License-Identifier: LGPL-2.1-or-later
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <fcntl.h>
#include <io.h>
int main(){
#ifdef WNN_WORD_STALL
    Sleep(5000);return 0;
#else
    _setmode(_fileno(stdin),_O_BINARY);_setmode(_fileno(stdout),_O_BINARY);
    unsigned char bytes[1024];while(std::fread(bytes,1,sizeof(bytes),stdin)){}
    uint32_t response[2]{};std::fwrite(response,1,sizeof(response),stdout);return 0;
#endif
}
