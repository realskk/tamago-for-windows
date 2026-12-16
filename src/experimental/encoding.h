#pragma once
#include <windows.h>
/* UTF-16 から Wnn 内部表現へ。変換できない文字を代替文字で送らない。 */
int wnn_encode_reading(const wchar_t *text, unsigned length, unsigned short *output, unsigned capacity);
