#pragma once
#include <Windows.h>
#include <cstring>

namespace wnn {
inline bool alt_key(UINT code) {
    return code == VK_MENU || code == VK_LMENU || code == VK_RMENU;
}
inline bool alt_down(const BYTE* state, LPARAM parameter) {
    return (state[VK_MENU] & 0x80) || (state[VK_LMENU] & 0x80)
        || (state[VK_RMENU] & 0x80) || (parameter & (1LL << 29));
}
// Ctrl/Alt の制御文字化を除き、配列と Shift/CapsLock は維持する。
inline UINT shortcut_character(UINT code, LPARAM parameter, const BYTE* state, HKL layout) {
    BYTE plain[256]; std::memcpy(plain, state, sizeof(plain));
    plain[VK_CONTROL] = plain[VK_LCONTROL] = plain[VK_RCONTROL] = 0;
    plain[VK_MENU] = plain[VK_LMENU] = plain[VK_RMENU] = 0;
    wchar_t text[4]{};
    const UINT scan = static_cast<UINT>((parameter >> 16) & 0xff);
    // フラグ4は dead key の内部状態を変更しない（Windows 10 以降）。
    if (ToUnicodeEx(code, scan, plain, text, 4, 4, layout) != 1) return 0;
    UINT result = text[0];
    if (result >= 'A' && result <= 'Z') result += 'a' - 'A';
    return result;
}
}
