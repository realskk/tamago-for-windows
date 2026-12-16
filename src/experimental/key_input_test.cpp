#include "key_input.h"
#include "registration_shortcut.h"
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
void require(bool value, const char* label) {
    if (!value) { std::printf("FAIL %s\n", label); std::exit(1); }
}
int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "--layout-thread") == 0) {
        const DWORD thread = static_cast<DWORD>(std::strtoul(argv[2], nullptr, 10));
        const HKL target = GetKeyboardLayout(thread);
        std::printf("thread=%lu layout=%p\n", thread, target);
        if (!target) { std::puts("LAYOUT_UNAVAILABLE: cannot diagnose another session"); return 2; }
        BYTE state[256]{}; state[VK_MENU] = state[VK_LMENU] = 0x80;
        for (UINT code : {static_cast<UINT>('F'), static_cast<UINT>('B')}) {
            const LPARAM parameter = (static_cast<LPARAM>(MapVirtualKeyExW(code, MAPVK_VK_TO_VSC, target)) << 16) | (1LL << 29);
            const UINT logical = wnn::shortcut_character(code, parameter, state, target);
            std::printf("synthetic_vk=%u logical=%u alt=%d\n", code, logical, wnn::alt_down(state, parameter));
        }
        return 0;
    }
    const HKL layout = GetKeyboardLayout(0);
    require(layout != nullptr, "current keyboard layout available");
    {
        wnn::registration::Shortcut value;BYTE keys[256]{};keys[VK_CONTROL]=keys[VK_LCONTROL]=keys[VK_MENU]=keys[VK_LMENU]=0x80;
        const auto mapped=VkKeyScanExW(L'd',layout);require(mapped!=-1&&(mapped>>8)==0,"logical d available");
        const auto code=static_cast<UINT>(mapped&0xff);const auto parameter=static_cast<LPARAM>(MapVirtualKeyExW(code,MAPVK_VK_TO_VSC,layout))<<16;
        require(wnn::registration::matches(value,code,parameter,keys,layout),"C-M-d matches logical d");
        keys[VK_RMENU]=0x80;require(!wnn::registration::matches(value,code,parameter,keys,layout),"right Alt is never claimed");keys[VK_RMENU]=0;
        keys[VK_SHIFT]=0x80;require(!wnn::registration::matches(value,code,parameter,keys,layout),"extra Shift does not invoke registration");keys[VK_SHIFT]=0;
        value.enabled=false;require(!wnn::registration::matches(value,code,parameter,keys,layout),"registration can be disabled");
    }
    BYTE state[256]{};
    require(!wnn::alt_down(state, 0), "ordinary key has no Alt");
    require(wnn::alt_down(state, 1LL << 29), "system message context reports Alt");
    state[VK_MENU] = state[VK_LMENU] = 0x80;
    require(wnn::alt_down(state, 0), "keyboard state reports Alt");
    for (wchar_t letter : {L'f', L'b'}) {
        const SHORT mapped = VkKeyScanExW(letter, layout);
        require(mapped != -1 && (mapped >> 8) == 0, "test letter available without modifiers");
        const UINT code = mapped & 0xff;
        const LPARAM parameter = static_cast<LPARAM>(MapVirtualKeyExW(code, MAPVK_VK_TO_VSC, layout)) << 16;
        require(wnn::shortcut_character(code, parameter, state, layout) == static_cast<UINT>(letter), "Alt preserves logical letter");
        state[VK_CONTROL] = state[VK_LCONTROL] = 0x80;
        require(wnn::shortcut_character(code, parameter, state, layout) == static_cast<UINT>(letter), "translation removes Ctrl and Alt state");
        require(state[VK_CONTROL] == 0x80 && state[VK_MENU] == 0x80, "translation does not mutate original state");
    }
    require(wnn::alt_key(VK_MENU) && wnn::alt_key(VK_LMENU) && wnn::alt_key(VK_RMENU), "Alt variants recognized");
    require(!wnn::alt_key('F'), "letter is not modifier");
    std::puts("KEY_INPUT_OK (not a TSF delivery test)");
}
