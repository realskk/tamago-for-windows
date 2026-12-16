// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include "broker_runtime.h"
#include <algorithm>
#include "line_command.h"
namespace wnn::browser_line {
constexpr uint32_t operation=broker::logical_line;
constexpr UINT permit_message=WM_APP+69;
constexpr LPARAM permit_signature=0x574C5031;
constexpr ULONG_PTR delete_signature=0x574C0000,delete_mask=0xFFFF0000;
inline bool delete_tag(LPARAM extra){const auto value=static_cast<ULONG_PTR>(extra);return value<=0xFFFFFFFFu&&(value&delete_mask)==delete_signature;}
inline ULONG_PTR delete_extra(uint32_t token){return delete_signature|(token&0xFFFFu);}
struct Request {DWORD process=0,thread=0,token=0;HWND owner=nullptr,focus=nullptr,notice=nullptr;line::Command command=line::Command::home;ULONGLONG started=0;};
inline std::vector<BYTE> pack(const Request& r){
    const auto owner=reinterpret_cast<uintptr_t>(r.owner),focus=reinterpret_cast<uintptr_t>(r.focus),notice=reinterpret_cast<uintptr_t>(r.notice);
    uint32_t data[14]{1,static_cast<uint32_t>(r.command),r.process,r.thread,r.token,static_cast<uint32_t>(owner),static_cast<uint32_t>(static_cast<uint64_t>(owner)>>32),static_cast<uint32_t>(focus),static_cast<uint32_t>(static_cast<uint64_t>(focus)>>32),static_cast<uint32_t>(notice),static_cast<uint32_t>(static_cast<uint64_t>(notice)>>32),static_cast<uint32_t>(r.started),static_cast<uint32_t>(r.started>>32),0};
    const auto bytes=reinterpret_cast<const BYTE*>(data);return {bytes,bytes+sizeof(data)};
}
inline bool parse(const std::vector<BYTE>& data,Request& r){
    r={};if(data.size()!=56)return false;uint32_t h[14];memcpy(h,data.data(),sizeof(h));
    if(h[0]!=1||h[1]>4||!h[2]||!h[3]||!h[4]||h[13])return false;
    auto handle=[&](size_t index,HWND& value){const auto raw=static_cast<uint64_t>(h[index])|(static_cast<uint64_t>(h[index+1])<<32);if(!raw||raw>UINTPTR_MAX)return false;value=reinterpret_cast<HWND>(static_cast<UINT_PTR>(raw));return true;};
    if(!handle(5,r.owner)||!handle(7,r.focus)||!handle(9,r.notice))return false;
    r.command=static_cast<line::Command>(h[1]);r.process=h[2];r.thread=h[3];r.token=h[4];r.started=static_cast<uint64_t>(h[11])|(static_cast<uint64_t>(h[12])<<32);return true;
}
// Keep stalled accessibility providers from occupying all broker connections.
class Slot {
    std::atomic<unsigned>& count_;
    bool held_;
public:
    explicit Slot(std::atomic<unsigned>& count):count_(count),held_(count.fetch_add(1)<2){if(!held_)--count_;}
    ~Slot(){if(held_)--count_;}
    explicit operator bool()const{return held_;}
    Slot(const Slot&)=delete;Slot& operator=(const Slot&)=delete;
};
// Claim each exact request once, including across pipe connections. Metadata only.
class ReplayGuard {
    std::vector<Request> recent_;
public:
    bool claim(const Request& request,ULONGLONG now){
        if(!request.started||now<request.started||now-request.started>3000)return false;
        recent_.erase(std::remove_if(recent_.begin(),recent_.end(),[&](const Request& r){return now>=r.started&&now-r.started>4000;}),recent_.end());
        for(const auto& old:recent_)if(old.process==request.process&&old.notice==request.notice&&old.token==request.token&&old.started==request.started)return false;
        if(recent_.size()>=128)return false;
        recent_.push_back(request);return true;
    }
};
struct Response {HRESULT status=E_FAIL;uint32_t stage=0;};
inline Response request(const Request& r){
    broker::Identity who;broker::Handle pipe;
    if(!broker::current_identity(who))return {E_ACCESSDENIED,0};
    const auto deadline=r.started+3500;
    if(!broker::connect_runtime(pipe,who,deadline))return {HRESULT_FROM_WIN32(GetLastError()),0};
    if(!broker::write(pipe.value,{operation,1,pack(r)},deadline))return {E_FAIL,0};
    broker::Frame reply;
    if(!broker::read(pipe.value,reply,true,deadline)||reply.operation!=(operation|broker::response)||reply.id!=1||reply.data.size()!=8)return {E_FAIL,0};
    Response result;memcpy(&result.status,reply.data.data(),4);memcpy(&result.stage,reply.data.data()+4,4);
    // The edit may already be complete; an acknowledgment failure must not replay it.
    broker::write(pipe.value,{broker::goodbye,2,{}},deadline);return result;
}
HRESULT perform(const Request& request,DWORD client_process,uint32_t& stage);
}
