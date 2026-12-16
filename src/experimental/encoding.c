/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "encoding.h"
#include "backend_protocol.h"
#include <string.h>
int wnn_encode_reading(const wchar_t *text, unsigned length, unsigned short *output, unsigned capacity) {
    char bytes[2048];
    wchar_t roundtrip[1024];
    BOOL substituted = FALSE;
    int size, restored, position = 0;
    unsigned used = 0, i;
    if (!length || length > WNN_READING_LIMIT || capacity < length + 1) return 0;
    for (i = 0; i < length; i++) if (!text[i] || (text[i] >= 0xd800 && text[i] <= 0xdfff)) return 0;
    size = WideCharToMultiByte(20932, 0, text, (int)length, bytes, sizeof(bytes), NULL, &substituted);
    if (!size || substituted) return 0;
    restored = MultiByteToWideChar(20932, 0, bytes, size, roundtrip, 1024);
    if (restored != (int)length || memcmp(text, roundtrip, length * sizeof(wchar_t))) return 0;
    while (position < size) {
        unsigned a = (unsigned char)bytes[position++], b, c;
        if (a < 0x80) output[used++] = (unsigned short)a;
        else if (a == 0x8e) {
            if (position >= size || (b = (unsigned char)bytes[position++]) < 0xa1 || b > 0xdf) return 0;
            output[used++] = (unsigned short)b;
        } else if (a == 0x8f) {
            if (position + 1 >= size) return 0;
            b = (unsigned char)bytes[position++]; c = (unsigned char)bytes[position++];
            if (b < 0xa1 || b > 0xfe || c < 0xa1 || c > 0xfe) return 0;
            output[used++] = (unsigned short)((b << 8) | (c & 0x7f));
        } else {
            if (a < 0xa1 || a > 0xfe || position >= size) return 0;
            b = (unsigned char)bytes[position++];
            if (b < 0xa1 || b > 0xfe) return 0;
            output[used++] = (unsigned short)((a << 8) | b);
        }
    }
    output[used] = 0;
    return used > 0;
}
