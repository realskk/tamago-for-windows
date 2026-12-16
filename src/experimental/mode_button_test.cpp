// SPDX-License-Identifier: LGPL-2.1-or-later
#include "mode_button.h"
#include "settings_invocation.h"
#include "ImeModule.h"
#include "ids.h"
#include <cstdio>
#include <filesystem>
namespace {
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
class Module:public Ime::ImeModule {
public:Module():Ime::ImeModule(GetModuleHandleW(nullptr),kWnnClsid,{}){}
    Ime::TextService* createTextService()override{return nullptr;}
};
class Service:public Ime::TextService {
public:UINT command=0;CommandType type=COMMAND_MENU;
    explicit Service(Ime::ImeModule* module):Ime::TextService(module){}
    bool onCommand(UINT id,CommandType action)override{command=id;type=action;return true;}
};
class Menu:public Ime::ComObject<Ime::ComInterface<ITfMenu>> {
public:UINT count=0,id=0;std::wstring text;
    STDMETHODIMP AddMenuItem(UINT value,DWORD,HBITMAP,HBITMAP,const WCHAR* name,ULONG length,ITfMenu** child)override {
        ++count;id=value;text.assign(name,length);if(child)*child=nullptr;return S_OK;
    }
};
}
int main() {
    const auto initialized=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    try {
        auto module=Ime::ComPtr<Module>::make();auto service=Ime::ComPtr<Service>::make(module);
        auto button=Ime::ComPtr<wnn::tray::ModeButton>::make(Ime::ComPtr<Ime::TextService>(service),nullptr);
        TF_LANGBARITEMINFO info{};require(button->GetInfo(&info)==S_OK&&IsEqualGUID(info.guidItem,GUID_LBI_INPUTMODE),"Windows input indicator identity");
        auto menu=Ime::ComPtr<Menu>::make();require(button->InitMenu(menu)==S_OK&&menu->count==1&&menu->id==wnn::tray::settings&&menu->text==L"設定…","Settings menu item");
        require(button->OnMenuSelect(wnn::tray::settings)==S_OK&&service->command==wnn::tray::settings&&service->type==Ime::TextService::COMMAND_MENU,"Settings selection callback");
        require(button->OnClick(TF_LBI_CLK_LEFT,{0,0},nullptr)==S_OK&&service->command==wnn::tray::toggle&&service->type==Ime::TextService::COMMAND_LEFT_CLICK,"Left click remains an input mode action");
        HICON first=nullptr;require(button->GetIcon(&first)==S_OK&&first,"Input mode icon copy");
        button->set_open(false);HICON second=nullptr;require(button->GetIcon(&second)==S_OK&&second&&wcscmp(button->text(),L"A")==0,"Closed input mode indicator");
        ICONINFO icon{};require(GetIconInfo(first,&icon)&&!icon.hbmColor&&icon.hbmMask,"Monochrome theme-aware icon");if(icon.hbmMask)DeleteObject(icon.hbmMask);if(icon.hbmColor)DeleteObject(icon.hbmColor);DestroyIcon(first);DestroyIcon(second);
        wchar_t self[32768];require(GetModuleFileNameW(nullptr,self,32768)!=0,"Test path");
        auto settings=(std::filesystem::path(self).parent_path()/L"wnn_settings.exe").wstring();
        wnn::broker::Handle child;require(wnn::settings_ui::launch(settings,child,true),"Settings child process launch");
        require(WaitForSingleObject(child.value,5000)==WAIT_OBJECT_0,"Settings launch fixture completed");DWORD exit=0;
        require(GetExitCodeProcess(child.value,&exit)&&exit==23,"Fixed settings executable and arguments");
        require(!wnn::settings_ui::launch(L"C:\\fake\\other.exe",child),"Other executable rejected");
        puts("MODE_BUTTON_AND_SETTINGS_LAUNCH_OK no_registry_or_dictionary_changes");
    }catch(const std::exception& error){printf("FAIL %s\n",error.what());if(SUCCEEDED(initialized))CoUninitialize();return 1;}
    if(SUCCEEDED(initialized))CoUninitialize();return 0;
}
