extern "C" {
    #include "FreeRTOS.h"
    #include "task.h"
    #include "timers.h"

    #include <lwip/tcpip.h>
    #include <lwip/sockets.h>
    #include <lwip/netdb.h>

    #include "wifi_mgmr_ext.h"

    #include "bflb_irq.h"
    #include "bflb_uart.h"

    #include "rfparam_adapter.h"

    #include "board.h"
    #include "shell.h"

    #ifndef BL602
    #include "fhost_api.h"
    #include "wifi_mgmr.h"
    #endif
    #include "async_event.h"
    #include "mm.h"
}
#ifdef __cplusplus
extern "C" {
#endif
#include "FreeRTOS_POSIX.h"
#include "FreeRTOS_POSIX/pthread.h"
#ifdef __cplusplus
}
#endif

#include "log.h"
#include "anf_app.hpp"
#include "anf_504_rtc.hpp"

int main(void)
{
    board_init();

    if (0 != rfparam_init(0, NULL, 0)) {
        LOG_I("PHY RF init failed!\r\n");
        return 0;
    }

    LOG_I("PHY RF init success!\r\n");
    RtcService::GetInstance()->init();
    
    // tcpip_init(NULL, NULL);
    // anf_900_app_init();

    vTaskStartScheduler();

    while (1) {
    }
}