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
    
    #include "bflb_mtd.h"
    #include "easyflash.h"
}
#ifdef __cplusplus
extern "C" {
#endif
#include "FreeRTOS_POSIX.h"
#include "FreeRTOS_POSIX/pthread.h"
#ifdef __cplusplus
}
#endif

#include "anf_app.hpp"

int main(void)
{
    board_init();
    
    bflb_mtd_init();
    if (easyflash_init() == EF_NO_ERR) {
        printf("easyflash 初始化成功.\n");
    } else {
        printf("errno: %d\r\n", errno);
        printf("easyflash 初始化失败.\n");
    }

    if (0 != rfparam_init(0, NULL, 0)) {
        LOG_I("PHY RF 初始化失败.\r\n");
        return 0;
    }
    
    // 初始化串口
    struct bflb_device_s *uart0 = bflb_device_get_by_name("uart0");
    shell_init_with_task(uart0);
    
    printf("System starting...\r\n");
    
    tcpip_init(NULL, NULL);

    anf_900_app_init();

    vTaskStartScheduler();
    
    while(1) {}
}