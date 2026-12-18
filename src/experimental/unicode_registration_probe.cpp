// SPDX-License-Identifier: LGPL-2.1-or-later
// Explicit isolated test only; never installed with the IME.
#include "registration_model.h"
#include "session_view.h"
#include "model.h"
#include <filesystem>
#include <cstdio>
namespace s=wnn::session;namespace r=wnn::registration;namespace u=wnn::unicode_escape;
void require(bool value,const char* why){if(!value)throw std::runtime_error(why);}
s::Reply request(s::Client& client,uint32_t op,uint32_t gen,s::Bytes data={}){
    require(client.submit(op,gen,std::move(data)),"submit");auto deadline=GetTickCount64()+15000;
    while(GetTickCount64()<deadline){if(auto out=client.take()){require(out->ok(),"backend response");return std::move(*out);}Sleep(2);}
    throw std::runtime_error("backend deadline");
}
int wmain(int argc,wchar_t** argv){try{
    if(argc!=4||std::wstring(argv[1])!=L"--private")return 64;
    const std::wstring mode=argv[2],root=argv[3];
    if((mode!=L"add"&&mode!=L"duplicate"&&mode!=L"convert"&&mode!=L"emacs")||root.find(L"/exp/home/skk/tmp/codex/wnn-register-")!=0||root.find(L"..")!=root.npos)return 64;
    wchar_t appdata[32768]{};if(!GetEnvironmentVariableW(L"APPDATA",appdata,32768)||std::wstring(appdata).find(L"\\tmp\\codex\\unicode-")==std::wstring::npos)return 64;
    std::vector<std::pair<std::wstring,std::wstring>> samples={
        {L"よしの",u::decode(L"<TUE1><U+20BB7>野</TUE1>")},
        {L"さかきばら",u::decode(L"<TUE1>榊<U+E0100>原</TUE1>")},
        {L"きほう",L"<TUE1><U+20BB7></TUE1>"},
        {L"えがお",u::decode(L"<TUE1><U+1F600></TUE1>")},
        {L"きょうかい",L"\u2014\u301c\uff5e\u00a1"}
    };
    if(mode==L"emacs")samples={{L"ほっけ",u::decode(L"<TUE1><U+29E3D></TUE1>")}};
    wchar_t executable[32768];require(GetModuleFileNameW(nullptr,executable,32768)!=0,"module");
    const auto backend=(std::filesystem::path(executable).parent_path()/L"wnn_backend.exe").wstring();
    for(const auto& sample:samples){
        const auto stored=r::storage_surface(sample.second);
        if(mode!=L"convert"&&mode!=L"emacs"){
            char error[512]{};std::unique_ptr<wnn_registration,decltype(&wnn_registration_close)> context(wnn_registration_open(error,sizeof(error)),wnn_registration_close);
            require(context!=nullptr,"private registration open");wnn_registration_target target{};
            require(wnn_registration_target_info(context.get(),0,&target)!=0,"private target");
            require(std::string(target.server)=="127.0.0.1:21016"&&std::wstring(target.body,target.body+std::strlen(target.body))==root+L"/ud.dic","refuse non-private target");
            require(wnn_registration_prepare(context.get(),0)!=0,"private POS");unsigned noun=WNN_REG_POS_ROOT;
            for(unsigned p=0;p<wnn_registration_pos_count(context.get(),0);++p)if(std::wstring(wnn_registration_pos(context.get(),0,p).name)==L"名詞")noun=p;
            require(noun!=WNN_REG_POS_ROOT,"noun POS");auto result=wnn_registration_add(context.get(),0,noun,sample.first.c_str(),stored.c_str());
            require(result.status==(mode==L"add"?WNN_REG_SAVED:WNN_REG_EXISTS),"register/duplicate");
        }
        s::Client client(backend,L"--session-readonly",true);
        auto reply=request(client,s::readonly_convert,0,s::reading(sample.first));
        require(reply.snapshot&&reply.snapshot->segments.size()==1,"single word conversion");
        auto view=s::make_view(reply.snapshot);require(view.has_value(),"view");
        bool found=false;
        for(size_t i=0;i<view->choices[0].size();i++){
            const auto slot=view->slots[0][i];const auto& raw=reply.snapshot->segments[0].candidates[slot];
            if(raw.text!=stored)continue;found=true;
            require(view->choices[0][i]==sample.second,"display original Unicode");
            require(raw.dictionary!=UINT32_MAX&&raw.entry!=UINT32_MAX,"original dictionary identity");
            wnn::Model model;model.reading=sample.first;require(model.load(view->choices,{i},view->reading_lengths),"model");
            require(model.commit_all()==sample.second,"exact Unicode commit");
            require(view->selection({i})->at(0)==slot,"original learning slot");break;
        }
        require(found,"stored candidate found");request(client,s::cancel,reply.generation);
    }
    std::printf("UNICODE_PRIVATE_REGISTRATION_AND_CONVERSION_OK samples=%zu original_IDs Unicode_exact production_used=false\n",samples.size());return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}
