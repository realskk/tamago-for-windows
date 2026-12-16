// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <windows.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <stdexcept>
namespace wnn::registration_settings {
enum class Mode : unsigned { local=0, wnn_sync=1 };
struct Snapshot {std::wstring path;bool exists=false;std::string bytes;Mode mode=Mode::wnn_sync;};
inline Mode parse(std::string text) {
    if(text.empty()||text.size()>4096||text.find('\0')!=text.npos)throw std::runtime_error("Invalid registration.conf");
    if(text.compare(0,3,"\xef\xbb\xbf")==0)text.erase(0,3);
    auto trim=[](std::string s){auto a=s.find_first_not_of(" \t\r");return a==s.npos?std::string{}:s.substr(a,s.find_last_not_of(" \t\r")-a+1);};
    unsigned seen=0;Mode result=Mode::wnn_sync;std::istringstream input(text);std::string line;
    while(std::getline(input,line)) {
        line=trim(line);if(line.empty()||line.front()=='#')continue;
        auto pos=line.find('=');if(pos==line.npos)throw std::runtime_error("Expected key=value in registration.conf");
        auto key=trim(line.substr(0,pos)),value=trim(line.substr(pos+1));
        if(key=="version"&&!(seen&1)&&value=="1")seen|=1;
        else if(key=="word_registration"&&!(seen&2)&&(value=="local"||value=="wnn-sync")) {seen|=2;result=value=="local"?Mode::local:Mode::wnn_sync;}
        else throw std::runtime_error("Invalid or duplicate registration.conf setting");
    }
    if(seen!=3)throw std::runtime_error("Missing registration.conf setting");return result;
}
inline std::string serialize(Mode mode) {
    if(mode!=Mode::local&&mode!=Mode::wnn_sync)throw std::runtime_error("Invalid registration mode");
    return std::string("version=1\nword_registration=")+(mode==Mode::local?"local\n":"wnn-sync\n");
}
inline std::wstring default_path() {
    wchar_t appdata[32768];auto n=GetEnvironmentVariableW(L"APPDATA",appdata,32768);
    if(!n||n>=32768)throw std::runtime_error("APPDATA unavailable");
    return (std::filesystem::path(appdata)/L"wnn-win-ime"/L"registration.conf").wstring();
}
inline Snapshot load(const std::wstring& path,Mode missing=Mode::wnn_sync) {
    Snapshot out{path,false,{},missing};auto attributes=GetFileAttributesW(path.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES) {
        const auto error=GetLastError();
        if(error==ERROR_FILE_NOT_FOUND||error==ERROR_PATH_NOT_FOUND)return out;
        throw std::runtime_error("Cannot read registration.conf");
    }
    out.exists=true;std::ifstream file(std::filesystem::path(path),std::ios::binary);
    if(!file)throw std::runtime_error("Cannot open registration.conf");
    char buffer[4097];file.read(buffer,sizeof(buffer));auto count=file.gcount();
    if(file.bad()||count<1||count>4096)throw std::runtime_error("Empty or oversized registration.conf");
    out.bytes.assign(buffer,static_cast<size_t>(count));out.mode=parse(out.bytes);return out;
}
}
