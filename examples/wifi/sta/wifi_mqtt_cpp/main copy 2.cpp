extern "C" {
    #include "FreeRTOS.h"
    #include "task.h"
    #include "timers.h"

    #include <lwip/tcpip.h>

    #include "board.h"
    #include "shell.h"
    
    #include "bflb_mtimer.h"
    #include "bflb_rtc.h"
    #include "bflb_uart.h"
}
class RtcService {
private:
    struct bflb_device_s* rtc_dev_;
    struct bflb_tm tm_;
    
public:
    RtcService() : rtc_dev_(nullptr) {}
    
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
static struct bflb_device_s *rtc = NULL;
static struct bflb_tm g_time;

static RtcService g_rtc_service;
// 简单任务
void simple_task(void *param) {
    RtcService *rtc_service = (RtcService *)param;
    while(1) {
        
        rtc_service->printTime();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

int main(void)
{
    board_init();
    
    // 初始化串口
    struct bflb_device_s *uart0 = bflb_device_get_by_name("uart0");
    shell_init_with_task(uart0);
    
    printf("System starting...\r\n");
    
    
    g_rtc_service.init();
    g_rtc_service.setTime(2025, 6, 13, 22, 30, 0);
    g_rtc_service.printTime();
    
    // 创建任务
    xTaskCreate(simple_task, "rtc_test", 1024, &g_rtc_service, 5, NULL);
    
    vTaskStartScheduler();
    
    while(1) {}
}