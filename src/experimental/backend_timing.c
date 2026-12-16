/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "backend_timing.h"
static uint64_t points[WT_COUNT], frequency;
static int active, emitted;
static wchar_t settings_key[512];
void wnn_timing_start(const wchar_t *settings) {
    LARGE_INTEGER tick, rate;
    if(settings!=settings_key) {
        if(!settings||wcslen(settings)>=512)return;
        wcscpy(settings_key,settings);
    }
    DWORD value=0, size=sizeof(value);
    active=0;emitted=0;memset(points,0,sizeof(points));
    if(!QueryPerformanceCounter(&tick)||!QueryPerformanceFrequency(&rate))return;
    if(RegGetValueW(HKEY_CURRENT_USER,settings,L"LatencyDiagnostics",RRF_RT_REG_DWORD|RRF_SUBKEY_WOW6464KEY,
                   NULL,&value,&size)!=ERROR_SUCCESS||value!=1)return;
    frequency=(uint64_t)rate.QuadPart;points[WT_MAIN]=(uint64_t)tick.QuadPart;active=1;
}
void wnn_timing_reuse(void) {
    LARGE_INTEGER tick;unsigned i;
    wnn_timing_start(settings_key);
    if(!active||!QueryPerformanceCounter(&tick))return;
    emitted=0;memset(points,0,sizeof(points));
    for(i=WT_MAIN;i<=WT_VERIFIED;i++)points[i]=(uint64_t)tick.QuadPart;
}
void wnn_timing_mark(enum wnn_timing_point point) {
    LARGE_INTEGER tick;
    if(active&&point>WT_MAIN&&point<WT_COUNT&&QueryPerformanceCounter(&tick))points[point]=(uint64_t)tick.QuadPart;
}
static long long elapsed(uint64_t from,uint64_t to,uint64_t rate) {
    return (long long)((to-from)*1000000/rate);
}
int wnn_timing_format(char *output,size_t capacity,const uint64_t *p,uint64_t rate,uint32_t pid,uint32_t request_id) {
    unsigned i;int count;
    if(!output||!capacity||!p||!rate||!p[0]||!pid||!request_id)return 0;
    for(i=1;i<WT_COUNT;i++)if(!p[i]||p[i]<p[i-1])return 0;
    count=snprintf(output,capacity,
        "{\"version\":1,\"pid\":%u,\"request_id\":%u,\"backend_total_us\":%lld,\"config_us\":%lld,"
        "\"server_connect_us\":%lld,\"parameters_us\":%lld,\"dictionaries_us\":%lld,\"verification_us\":%lld,"
        "\"request_wait_us\":%lld,\"convert_us\":%lld,\"candidates_us\":%lld,\"serialize_us\":%lld,\"write_us\":%lld}\n",
        pid,request_id,elapsed(p[WT_MAIN],p[WT_SENT],rate),elapsed(p[WT_MAIN],p[WT_CONFIG],rate),
        elapsed(p[WT_CONFIG],p[WT_CONNECTED],rate),elapsed(p[WT_CONNECTED],p[WT_PARAMETERS],rate),
        elapsed(p[WT_PARAMETERS],p[WT_DICTIONARIES],rate),elapsed(p[WT_DICTIONARIES],p[WT_VERIFIED],rate),
        elapsed(p[WT_VERIFIED],p[WT_REQUEST],rate),elapsed(p[WT_REQUEST],p[WT_CONVERTED],rate),
        elapsed(p[WT_CONVERTED],p[WT_CANDIDATES],rate),elapsed(p[WT_CANDIDATES],p[WT_SERIALIZED],rate),
        elapsed(p[WT_SERIALIZED],p[WT_SENT],rate));
    return count>0&&(size_t)count<capacity?count:0;
}
void wnn_timing_finish(uint32_t request_id) {
    wchar_t folder[32768], path[32768];DWORD n,written;HANDLE file;
    LARGE_INTEGER size;char row[800];int count;
    if(!active||emitted)return;
    wnn_timing_mark(WT_SENT);emitted=1;
    count=wnn_timing_format(row,sizeof(row),points,frequency,GetCurrentProcessId(),request_id);
    if(!count)return;
    n=GetEnvironmentVariableW(L"LOCALAPPDATA",folder,32768);
    if(!n||n>32000)return;
    if(swprintf(path,32768,L"%ls\\wnn-win-ime",folder)<0)return;
    CreateDirectoryW(path,NULL);
    if(swprintf(path,32768,L"%ls\\wnn-win-ime\\diagnostics",folder)<0)return;
    CreateDirectoryW(path,NULL);
    if(swprintf(path,32768,L"%ls\\wnn-win-ime\\diagnostics\\backend-latency.jsonl",folder)<0)return;
    file=CreateFileW(path,FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE)return;
    if(GetFileSizeEx(file,&size)&&size.QuadPart<4*1024*1024)WriteFile(file,row,(DWORD)count,&written,NULL);
    CloseHandle(file);
}
