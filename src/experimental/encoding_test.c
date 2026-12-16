#include "encoding.h"
#include "backend_protocol.h"
#include <stdio.h>
int main(void) {
    unsigned short output[WNN_READING_LIMIT + 1];
    const wchar_t nihon[] = {0x306b,0x307b,0x3093,0};
    const wchar_t invalid[] = {0xd800};
    const wchar_t emoji[] = {0xd83d,0xde00};
    const wchar_t embedded[] = {L'a',0,L'b'};
    if (!wnn_encode_reading(nihon, 3, output, WNN_READING_LIMIT + 1)
        || output[0] != 0xa4cb || output[1] != 0xa4db || output[2] != 0xa4f3 || output[3]) return 1;
    if (!wnn_encode_reading(L"ASCII", 5, output, WNN_READING_LIMIT + 1) || output[0] != 'A' || output[4] != 'I') return 2;
    if (!wnn_encode_reading(L"\xff71", 1, output, WNN_READING_LIMIT + 1) || output[0] != 0xb1) return 3;
    if (wnn_encode_reading(invalid, 1, output, WNN_READING_LIMIT + 1)
        || wnn_encode_reading(emoji, 2, output, WNN_READING_LIMIT + 1)
        || wnn_encode_reading(embedded, 3, output, WNN_READING_LIMIT + 1)
        || wnn_encode_reading(L"", 0, output, WNN_READING_LIMIT + 1)
        || wnn_encode_reading(nihon, 3, output, 3)) return 4;
    puts("READING_ENCODING_OK"); return 0;
}
