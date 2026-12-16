// SPDX-License-Identifier: LGPL-2.1-or-later
#include "word_calculator.h"
#include <cstdio>
#include <stdexcept>
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(){try{
    using namespace wnn::word_calculator;
    size_t target=999;
    require(calculate(L"日本語を入力する",0,1,target)==S_OK&&target==4,"Japanese forward through real calculator");
    require(calculate(L"日本語を入力する",8,-1,target)==S_OK&&target==4,"Japanese backward");
    require(calculate(L"abc日本語def123かな",6,1,target)==S_OK&&target==12,"mixed scripts");
    require(calculate(L"",0,-1,target)==S_OK&&target==0,"empty text");
    require(calculate(L"\xd842\xdfb7野家と心香",0,1,target)==S_OK&&target==5,"UTF16 supplementary");
    require(FAILED(calculate(L"\xd842\xdfb7野",1,1,target)),"surrogate interior refused");
    require(FAILED(calculate(L"\xd800",0,1,target)),"unpaired surrogate refused");
    require(calculate(std::wstring(65535,L'a'),0,1,target)==S_OK&&target==65535,"large private pipe payload bounded and complete");
    require(FAILED(calculate(std::wstring(65536,L'a'),0,1,target)),"oversized payload refused");
    wchar_t path[32768]{};GetModuleFileNameW(nullptr,path,32768);std::wstring folder(path);folder.resize(folder.find_last_of(L"\\/")+1);
    require(FAILED(calculate_with(folder+L"missing-word-calculator.exe",L"abc",0,1,target)),"missing executable is not approximated");
    const auto started=GetTickCount64();
    require(FAILED(calculate_with(folder+L"wnn_word_stall.exe",L"abc",0,1,target,100))&&GetTickCount64()-started<2000,"stalled child is bounded and terminated");
    require(FAILED(calculate_with(folder+L"wnn_word_extra.exe",L"abc",0,1,target)),"extra output rejected");
    std::puts("WORD_CALCULATOR_OK binary_private_pipe_unicode_bound_timeout_missing_extra synthetic_only");return 0;
}catch(const std::exception& error){std::printf("WORD_CALCULATOR_FAILED %s\n",error.what());return 1;}}
