// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <cstdint>
#include <cstdio>
#include <string>
namespace wnn::session {
struct RequestTiming { uint64_t submitted=0, worker=0, connected=0, ready=0; };
}
namespace wnn::latency {
inline int64_t micros(uint64_t from,uint64_t to,uint64_t frequency) {
    if(!from||to<from||!frequency)return -1;
    return static_cast<int64_t>((to-from)*1000000/frequency);
}
struct Sample {
    uint64_t id=0,begin=0,observed=0,applied=0,popup_requested=0,popup_draw=0,popup_done=0;
    session::RequestTiming worker;
    uint64_t frequency=0;
    bool broker=false,emitted=false;
    // 操作間の利用者の待ち時間をpopup待ち時間に加えない。
    std::string line() const {
        char row[700];
        std::snprintf(row,sizeof(row),"{\"version\":1,\"id\":%llu,\"broker\":%s,\"conversion_us\":%lld,\"ui_before_submit_us\":%lld,\"worker_queue_us\":%lld,\"connect_us\":%lld,\"exchange_us\":%lld,\"poll_us\":%lld,\"apply_us\":%lld,\"popup_wait_us\":%lld,\"popup_draw_us\":%lld}\n",
            static_cast<unsigned long long>(id),broker?"true":"false",
            static_cast<long long>(micros(begin,applied,frequency)),static_cast<long long>(micros(begin,worker.submitted,frequency)),
            static_cast<long long>(micros(worker.submitted,worker.worker,frequency)),static_cast<long long>(micros(worker.worker,worker.connected,frequency)),
            static_cast<long long>(micros(worker.connected,worker.ready,frequency)),static_cast<long long>(micros(worker.ready,observed,frequency)),
            static_cast<long long>(micros(observed,applied,frequency)),static_cast<long long>(micros(popup_requested,popup_draw,frequency)),
            static_cast<long long>(micros(popup_draw,popup_done,frequency)));
        return row;
    }
};
}
