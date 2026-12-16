// SPDX-License-Identifier: LGPL-2.1-or-later
#include "latency_sample.h"
#include <stdexcept>
#include <cstdio>
void require(bool value,const char* message){if(!value)throw std::runtime_error(message);}
int main(){
    try {
        const uint64_t second=1000000;
        wnn::latency::Sample sample;sample.frequency=second;sample.id=1;sample.begin=second;
        sample.worker={second,second,second,2*second};sample.observed=2*second;sample.applied=2*second;
        sample.popup_requested=10*second;sample.popup_draw=11*second;sample.popup_done=11*second;
        auto row=sample.line();
        require(row.find("\"conversion_us\":1000000")!=row.npos,"conversion ends at application");
        require(row.find("\"popup_wait_us\":1000000")!=row.npos,"eight second user pause excluded from popup wait");
        sample.popup_requested=0;sample.popup_draw=0;sample.popup_done=0;
        require(sample.line().find("\"popup_wait_us\":-1")!=row.npos,"unopened popup marked unknown rather than zero");
        require(wnn::latency::micros(second,second-1,second)==-1,"invalid timestamp order remains unknown");
        require(row.find("reading")==row.npos&&row.find("candidate")==row.npos,"measurement contains no input or candidates");
        puts("LATENCY_MEASUREMENT_OK user_pause_excluded_unknown_distinguished_no_input_fields");return 0;
    }catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
}
