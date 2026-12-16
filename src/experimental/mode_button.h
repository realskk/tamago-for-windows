// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "LangBarButton.h"
#include "TextService.h"
#include <ctffunc.h>
#include <stdexcept>
namespace wnn::tray {
constexpr UINT toggle=0x574e0101,settings=0x574e0102;
class ModeButton final:public Ime::LangBarButton {
    HICON owned_=nullptr;HWND owner_;
public:
    ModeButton(Ime::ComPtr<Ime::TextService> service,HWND owner):Ime::LangBarButton(std::move(service),GUID_LBI_INPUTMODE,toggle,L"あ",TF_LBI_STYLE_BTN_BUTTON|TF_LBI_STYLE_BTN_MENU|TF_LBI_STYLE_TEXTCOLORICON),owner_(owner) {
        auto popup=CreatePopupMenu();
        if(!popup)throw std::runtime_error("Input mode menu");
        if(!AppendMenuW(popup,MF_STRING,settings,L"設定…")){DestroyMenu(popup);throw std::runtime_error("Input mode menu item");}
        setMenu(popup);setStyle(TF_LBI_STYLE_BTN_BUTTON|TF_LBI_STYLE_BTN_MENU|TF_LBI_STYLE_TEXTCOLORICON);setTooltip(L"Tamago for Windows（右クリックで設定）");set_open(true);
    }
    ~ModeButton()override{if(owned_)DestroyIcon(owned_);}
    void set_open(bool open) {
        const wchar_t* text=open?L"あ":L"A";
        auto mask=CreateBitmap(32,64,1,1,nullptr);auto dc=CreateCompatibleDC(nullptr);
        if(!mask||!dc){if(mask)DeleteObject(mask);if(dc)DeleteDC(dc);return;}
        auto previous=SelectObject(dc,mask);PatBlt(dc,0,0,32,64,BLACKNESS);PatBlt(dc,0,0,32,32,WHITENESS);
        auto font=CreateFontW(-27,0,0,0,FW_NORMAL,FALSE,FALSE,FALSE,DEFAULT_CHARSET,OUT_DEFAULT_PRECIS,CLIP_DEFAULT_PRECIS,NONANTIALIASED_QUALITY,DEFAULT_PITCH,L"Yu Gothic UI");
        auto old_font=font?SelectObject(dc,font):nullptr;
        SetTextColor(dc,RGB(0,0,0));SetBkColor(dc,RGB(255,255,255));SetBkMode(dc,TRANSPARENT);
        RECT rectangle{0,0,32,32};DrawTextW(dc,text,-1,&rectangle,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
        if(old_font)SelectObject(dc,old_font);if(font)DeleteObject(font);
        SelectObject(dc,previous);DeleteDC(dc);
        ICONINFO info{TRUE,0,0,mask,nullptr};auto icon=CreateIconIndirect(&info);DeleteObject(mask);
        if(!icon)return;
        auto old=owned_;owned_=icon;setText(text);setIcon(icon);if(old)DestroyIcon(old);
    }
    STDMETHODIMP OnClick(TfLBIClick click,POINT point,const RECT* area) override {
        if(click!=TF_LBI_CLK_RIGHT)return Ime::LangBarButton::OnClick(click,point,area);
        if(!owner_)return E_FAIL;
        const auto chosen=TrackPopupMenuEx(menu(),TPM_RETURNCMD|TPM_NONOTIFY|TPM_RIGHTBUTTON,point.x,point.y,owner_,nullptr);
        if(chosen==settings)return OnMenuSelect(chosen);
        return S_OK;
    }
};
}
