// anf_504_rtc.hpp
#pragma once
extern "C" {
    #include "bflb_mtimer.h"
    #include "bflb_rtc.h"
    #include "bflb_uart.h"
}

class RtcService : public Singleton<RtcService> {
    friend class Singleton<RtcService>;
private:
    struct bflb_device_s* rtc_dev_;
    struct bflb_tm tm_;
    
public:    
    void init() {
        rtc_dev_ = bflb_device_get_by_name("rtc");
        if (rtc_dev_) {
            bflb_rtc_set_time(rtc_dev_, 0);
        }
    }
    
    void setTime(uint16_t year, uint8_t month, uint8_t day, 
                 uint8_t hour, uint8_t minute, uint8_t second) {
        tm_.tm_year = year - 1900;
        tm_.tm_mon = month - 1;
        tm_.tm_mday = day;
        tm_.tm_hour = hour;
        tm_.tm_min = minute;
        tm_.tm_sec = second;
        bflb_rtc_set_utc_time(&tm_);
    }
    
    void printTime() {
        bflb_rtc_get_utc_time(&tm_);
        printf("%04d-%02d-%02d %02d:%02d:%02d\r\n",
               tm_.tm_year + 1900, tm_.tm_mon + 1, tm_.tm_mday,
               tm_.tm_hour, tm_.tm_min, tm_.tm_sec);
    }
};
