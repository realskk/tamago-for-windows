// SPDX-License-Identifier: LGPL-2.1-or-later
#include <windows.h>
#include "backend_timing.h"
#include <filesystem>
#include <string>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <cstdio>
namespace fs=std::filesystem;
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
std::wstring environment(const wchar_t* name){wchar_t value[32768];auto n=GetEnvironmentVariableW(name,value,32768);require(n&&n<32768,"environment variable available");return value;}
int main(){
    HKEY key=nullptr;fs::path root;std::wstring keyName,previous;bool changed=false;
    try{
        uint64_t points[WT_COUNT];for(unsigned i=0;i<WT_COUNT;i++)points[i]=1000+100*i;
        char row[800];auto n=wnn_timing_format(row,sizeof(row),points,1000,123,1);
        require(n>0,"numeric report generated");std::string text(row);
        require(text.find("\"backend_total_us\":1000000")!=text.npos&&text.find("\"candidates_us\":100000")!=text.npos,"phase units and total correct");
        require(!wnn_timing_format(row,20,points,1000,123,1),"truncated report rejected");
        points[WT_CONFIG]=0;require(!wnn_timing_format(row,sizeof(row),points,1000,123,1),"missing phase rejected");
        points[WT_CONFIG]=2000;require(!wnn_timing_format(row,sizeof(row),points,1000,123,1),"out of order phase rejected");
        auto suffix=std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
        root=fs::path(environment(L"USERPROFILE"))/L"tmp"/L"codex"/(L"wnn-backend-timing-"+suffix);
        fs::create_directories(root);previous=environment(L"LOCALAPPDATA");
        require(SetEnvironmentVariableW(L"LOCALAPPDATA",root.c_str())!=0,"private log directory");changed=true;
        keyName=L"Software\\wnn-win-ime-test\\backend-timing\\"+suffix;
        require(RegCreateKeyExW(HKEY_CURRENT_USER,keyName.c_str(),0,nullptr,0,KEY_SET_VALUE|KEY_WOW64_64KEY,nullptr,&key,nullptr)==ERROR_SUCCESS,"private settings key");
        DWORD enabled=0;require(RegSetValueExW(key,L"LatencyDiagnostics",0,REG_DWORD,reinterpret_cast<const BYTE*>(&enabled),sizeof(enabled))==ERROR_SUCCESS,"disable fixture");
        wnn_timing_start(keyName.c_str());for(unsigned i=1;i<WT_COUNT;i++)wnn_timing_mark(static_cast<wnn_timing_point>(i));wnn_timing_finish(1);
        const auto file=root/L"wnn-win-ime"/L"diagnostics"/L"backend-latency.jsonl";
        require(!fs::exists(file),"disabled measurement creates no log");
        enabled=1;require(RegSetValueExW(key,L"LatencyDiagnostics",0,REG_DWORD,reinterpret_cast<const BYTE*>(&enabled),sizeof(enabled))==ERROR_SUCCESS,"enable fixture");
        wnn_timing_start(keyName.c_str());for(unsigned i=1;i<WT_COUNT-1;i++)wnn_timing_mark(static_cast<wnn_timing_point>(i));wnn_timing_finish(1);
        require(fs::exists(file),"enabled report written after response");
        const auto size=fs::file_size(file);wnn_timing_finish(1);require(fs::file_size(file)==size,"one report per backend session");
        std::ifstream input(file);text.assign(std::istreambuf_iterator<char>(input),{});input.close();
        require(text.find("\"request_id\":1")!=text.npos&&text.find("dictionaries_us")!=text.npos,"request and phases recorded");
        require(text.find("reading")==text.npos&&text.find("body")==text.npos&&text.find("Software")==text.npos,"report contains no input or settings path");
        wnn_timing_reuse();
        for(unsigned i=WT_REQUEST;i<WT_COUNT-1;i++)wnn_timing_mark(static_cast<wnn_timing_point>(i));wnn_timing_finish(2);
        require(fs::file_size(file)>size,"reused conversion emits its own timing");
        enabled=0;require(RegSetValueExW(key,L"LatencyDiagnostics",0,REG_DWORD,reinterpret_cast<const BYTE*>(&enabled),sizeof(enabled))==ERROR_SUCCESS,"disable retained process measurement");
        const auto after=fs::file_size(file);wnn_timing_reuse();
        for(unsigned i=WT_REQUEST;i<WT_COUNT-1;i++)wnn_timing_mark(static_cast<wnn_timing_point>(i));wnn_timing_finish(3);
        require(fs::file_size(file)==after,"retained process respects disabled measurement");
        RegCloseKey(key);key=nullptr;RegDeleteKeyExW(HKEY_CURRENT_USER,keyName.c_str(),KEY_WOW64_64KEY,0);
        SetEnvironmentVariableW(L"LOCALAPPDATA",previous.c_str());changed=false;fs::remove_all(root);
        puts("BACKEND_TIMING_OK numeric_phases_private_settings_opt_in_no_input_no_duplicate");return 0;
    }catch(const std::exception& error){
        if(key)RegCloseKey(key);
        if(!keyName.empty())RegDeleteKeyExW(HKEY_CURRENT_USER,keyName.c_str(),KEY_WOW64_64KEY,0);
        if(changed)SetEnvironmentVariableW(L"LOCALAPPDATA",previous.c_str());
        if(!root.empty()){std::error_code ignored;fs::remove_all(root,ignored);}
        fprintf(stderr,"%s\n",error.what());return 1;
    }
}
