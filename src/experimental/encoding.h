#pragma once
#include <wchar.h>
#ifdef _WIN32
#include <windows.h>
#endif
#ifdef __cplusplus
extern "C" {
#endif
/* UTF-16 から Wnn 内部表現へ。変換できない文字を代替文字で送らない。 */
int wnn_encode_reading(const wchar_t *text, unsigned length, unsigned short *output, unsigned capacity);

/* Wnn内部表現を損失なくUnicode BMPへ戻す。capacityは終端込み。 */
int wnn_decode_text(const unsigned short *text, wchar_t *output, unsigned capacity);

#ifdef __cplusplus
}
#endif
