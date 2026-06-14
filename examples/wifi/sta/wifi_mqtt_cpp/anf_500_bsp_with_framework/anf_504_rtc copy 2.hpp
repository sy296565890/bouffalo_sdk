// anf_504_rtc.hpp
#pragma once

#include <cstdio>
#include <cstring>
#include <string>

extern "C" {
    #include "bflb_mtimer.h"
    #include "bflb_rtc.h"
    #include "bflb_uart.h"
    #include "board.h"
}

class RtcService : public Singleton<RtcService> {
    friend class Singleton<RtcService>;
    
private:
    struct bflb_device_s* rtc_dev_;
    struct bflb_tm tm_;
    int8_t timezone_;      // 时区（-12 到 +12）
    bool is_initialized_;
    
    // 私有构造函数
    RtcService() : rtc_dev_(nullptr), timezone_(8), is_initialized_(false) {}
    ~RtcService() = default;
    
    // 将时间戳转换为 tm 结构（简化版）
    void timestampToTm(uint64_t timestamp, struct bflb_tm& tm) {
        time_t time = (time_t)timestamp;
        struct tm* sys_tm = localtime(&time);
        
        tm.tm_sec = sys_tm->tm_sec;
        tm.tm_min = sys_tm->tm_min;
        tm.tm_hour = sys_tm->tm_hour;
        tm.tm_mday = sys_tm->tm_mday;
        tm.tm_mon = sys_tm->tm_mon;
        tm.tm_year = sys_tm->tm_year;
        tm.tm_wday = sys_tm->tm_wday;
    }
    
public:    
    // ========== 初始化 ==========
    void init() {
        rtc_dev_ = bflb_device_get_by_name("rtc");
        if (rtc_dev_) {
            bflb_rtc_set_time(rtc_dev_, 0);
            is_initialized_ = true;
            printf("[RTC] Initialized\n");
        } else {
            printf("[RTC] Failed to get RTC device\n");
            is_initialized_ = false;
        }
    }
    
    bool isInitialized() const {
        return is_initialized_;
    }
    
    // ========== 时区管理 ==========
    void setTimezone(int8_t tz) {
        if (tz >= -12 && tz <= 12) {
            timezone_ = tz;
            printf("[RTC] Timezone set to GMT%+d\n", timezone_);
        } else {
            printf("[RTC] Invalid timezone: %d\n", tz);
        }
    }
    
    int8_t getTimezone() const {
        return timezone_;
    }
    
    // ========== 时间设置 ==========
    void setTime(uint16_t year, uint8_t month, uint8_t day, 
                 uint8_t hour, uint8_t minute, uint8_t second) {
        if (!rtc_dev_) return;
        
        tm_.tm_year = year - 1900;
        tm_.tm_mon = month - 1;
        tm_.tm_mday = day;
        tm_.tm_hour = hour;
        tm_.tm_min = minute;
        tm_.tm_sec = second;
        tm_.tm_wday = 0;
        bflb_rtc_set_utc_time(&tm_);
    }
    
    // 通过字符串设置时间（本地时间）
    bool setTimeByString(const std::string& time_str) {
        int year, month, day, hour, minute, second;
        
        // 解析格式: "2025-06-13 22:30:00"
        if (sscanf(time_str.c_str(), "%d-%d-%d %d:%d:%d", 
                   &year, &month, &day, &hour, &minute, &second) == 6) {
            setTime(year, month, day, hour, minute, second);
            printf("[RTC] Time set by string: %s\n", time_str.c_str());
            return true;
        }
        // 解析格式: "2025-06-13T22:30:00"
        else if (sscanf(time_str.c_str(), "%d-%d-%dT%d:%d:%d", 
                        &year, &month, &day, &hour, &minute, &second) == 6) {
            setTime(year, month, day, hour, minute, second);
            printf("[RTC] Time set by string: %s\n", time_str.c_str());
            return true;
        }
        // 解析格式: "2025-06-13"
        else if (sscanf(time_str.c_str(), "%d-%d-%d", &year, &month, &day) == 3) {
            setTime(year, month, day, 0, 0, 0);
            printf("[RTC] Time set by string: %s\n", time_str.c_str());
            return true;
        }
        // 解析格式: "22:30:00"
        else if (sscanf(time_str.c_str(), "%d:%d:%d", &hour, &minute, &second) == 3) {
            // 只设置时间，不改变日期
            if (rtc_dev_) {
                bflb_rtc_get_utc_time(&tm_);
                tm_.tm_hour = hour;
                tm_.tm_min = minute;
                tm_.tm_sec = second;
                bflb_rtc_set_utc_time(&tm_);
                printf("[RTC] Time set by string: %s\n", time_str.c_str());
            }
            return true;
        }
        
        printf("[RTC] Failed to parse time string: %s\n", time_str.c_str());
        return false;
    }
    
    // ========== 时间获取 ==========
    void printTime() {
        if (!rtc_dev_) return;
        
        bflb_rtc_get_utc_time(&tm_);
        printf("%04d-%02d-%02d %02d:%02d:%02d\n",
               tm_.tm_year + 1900, tm_.tm_mon + 1, tm_.tm_mday,
               tm_.tm_hour, tm_.tm_min, tm_.tm_sec);
    }
    
    // 获取本地时间字符串（带时区）
    std::string getTimeString(const char* format = "%04d-%02d-%02d %02d:%02d:%02d") {
        if (!rtc_dev_) return "";
        
        bflb_rtc_get_utc_time(&tm_);
        
        // 应用时区偏移
        uint64_t utc_sec = bflb_rtc_get_time(rtc_dev_);
        uint64_t local_sec = utc_sec + timezone_ * 3600;
        
        // 临时设置 RTC 为本地时间读取
        uint64_t orig = bflb_rtc_get_time(rtc_dev_);
        bflb_rtc_set_time(rtc_dev_, local_sec);
        
        struct bflb_tm local_tm;
        bflb_rtc_get_utc_time(&local_tm);
        
        // 恢复 UTC 时间
        bflb_rtc_set_time(rtc_dev_, orig);
        
        char buf[64];
        snprintf(buf, sizeof(buf), format,
                 local_tm.tm_year + 1900,
                 local_tm.tm_mon + 1,
                 local_tm.tm_mday,
                 local_tm.tm_hour,
                 local_tm.tm_min,
                 local_tm.tm_sec);
        return std::string(buf);
    }
    
    // 获取日期字符串
    std::string getDateString() {
        return getTimeString("%04d-%02d-%02d");
    }
    
    // 获取时间字符串（HH:MM:SS）
    std::string getTimeOnlyString() {
        return getTimeString("%02d:%02d:%02d");
    }
    
    // 获取 UTC 时间戳（秒）
    uint64_t getUTCTimestamp() {
        if (!rtc_dev_) return 0;
        return bflb_rtc_get_time(rtc_dev_);
    }
    
    // 获取本地时间戳（秒，带时区）
    uint64_t getLocalTimestamp() {
        return getUTCTimestamp() + timezone_ * 3600;
    }
    
    // ========== 获取时间分量 ==========
    uint16_t getYear() {
        bflb_rtc_get_utc_time(&tm_);
        return tm_.tm_year + 1900;
    }
    
    uint8_t getMonth() {
        bflb_rtc_get_utc_time(&tm_);
        return tm_.tm_mon + 1;
    }
    
    uint8_t getDay() {
        bflb_rtc_get_utc_time(&tm_);
        return tm_.tm_mday;
    }
    
    uint8_t getHour() {
        bflb_rtc_get_utc_time(&tm_);
        return tm_.tm_hour;
    }
    
    uint8_t getMinute() {
        bflb_rtc_get_utc_time(&tm_);
        return tm_.tm_min;
    }
    
    uint8_t getSecond() {
        bflb_rtc_get_utc_time(&tm_);
        return tm_.tm_sec;
    }
    
    uint8_t getWeekday() {
        bflb_rtc_get_utc_time(&tm_);
        return tm_.tm_wday;
    }
    
    const char* getWeekdayName() {
        const char* weekdays[] = {"Sunday", "Monday", "Tuesday", "Wednesday", 
                                  "Thursday", "Friday", "Saturday"};
        return weekdays[getWeekday()];
    }
    
    // ========== 默认时间设置 ==========
    void setDefaultTime() {
        // 使用编译时间作为默认时间
        const char* compile_date = __DATE__;
        const char* compile_time = __TIME__;
        
        static const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                       "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        
        char month_str[4];
        int day, year, hour, minute, second;
        
        sscanf(compile_date, "%3s %d %d", month_str, &day, &year);
        sscanf(compile_time, "%d:%d:%d", &hour, &minute, &second);
        
        int month = 1;
        for (int i = 0; i < 12; i++) {
            if (strcmp(month_str, months[i]) == 0) {
                month = i + 1;
                break;
            }
        }
        
        setTime(year, month, day, hour, minute, second);
        printf("[RTC] Default time set to: %s\n", getTimeString().c_str());
    }
};

// // 便捷宏
// #define RTC() RtcService::GetInstance()

/*
#include "anf_504_rtc.hpp"

void test_rtc() {
    // 初始化
    RTC().init();
    
    // 设置时区（东八区）
    RTC().setTimezone(8);
    
    // 设置时间
    RTC().setTime(2025, 6, 13, 22, 30, 0);
    // 或使用字符串
    RTC().setTimeByString("2025-06-13 22:30:00");
    
    // 获取时间字符串
    printf("Current time: %s\n", RTC().getTimeString().c_str());
    printf("Date: %s\n", RTC().getDateString().c_str());
    printf("Time: %s\n", RTC().getTimeOnlyString().c_str());
    
    // 获取时间戳
    printf("UTC timestamp: %llu\n", RTC().getUTCTimestamp());
    printf("Local timestamp: %llu\n", RTC().getLocalTimestamp());
    
    // 获取时间分量
    printf("Year: %d, Month: %d, Day: %d\n", 
           RTC().getYear(), RTC().getMonth(), RTC().getDay());
    printf("Hour: %d, Minute: %d, Second: %d\n",
           RTC().getHour(), RTC().getMinute(), RTC().getSecond());
    printf("Weekday: %s\n", RTC().getWeekdayName());
    
    // 打印时间
    RTC().printTime();
}
*/

/*
#include "anf_504_rtc.hpp"

void test_rtc() {
    // 初始化
    RTC().init();
    
    // 设置时区（东八区）
    RTC().setTimezone(8);
    
    // 设置 UTC 时间
    RTC().setTime(2025, 6, 13, 14, 30, 0);  // UTC 时间 14:30
    
    // 获取 UTC 时间
    printf("UTC: %s\n", RTC().getTimeString().c_str());
    
    // 获取本地时间（UTC + 8 = 22:30）
    printf("Local: %s\n", RTC().getLocalTimeString().c_str());
    
    // 获取时间戳
    printf("Timestamp: %llu\n", RTC().getUTCTimestamp());
    
    // 打印时间
    RTC().printTime();
}
*/