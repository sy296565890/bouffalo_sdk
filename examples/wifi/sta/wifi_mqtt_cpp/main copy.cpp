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

#define DBG_TAG "MAIN"
#include "log.h"

struct bflb_device_s *gpio;

#define WIFI_STACK_SIZE  (1536)
#define TASK_PRIORITY_FW (16)

static struct bflb_device_s *uart0;
static TaskHandle_t wifi_fw_task __attribute__((unused));

extern void shell_init_with_task(struct bflb_device_s *shell);
extern void wifi_event_handler(async_input_event_t ev, void *priv);
extern "C" void mm_sec_keydump();
#ifdef BL602
extern void wifi_task_create(void);
extern int fhost_init(void);
extern int wifi_mgmr_task_start(void);
#endif

void wifi_start_firmware_task(void *param)
{
    LOG_I("Starting wifi ...\r\n");

    async_register_event_filter(EV_WIFI, wifi_event_handler, NULL);

    wifi_task_create();

    LOG_I("Starting fhost ...\r\n");
    fhost_init();

    vTaskDelete(NULL);
}

volatile uint32_t wifi_state = 0;
void wifi_event_handler(async_input_event_t ev, void *priv)
{
    uint32_t code = ev->code;

    switch (code) {
        case CODE_WIFI_ON_INIT_DONE: {
            LOG_I("[APP] [EVT] %s, CODE_WIFI_ON_INIT_DONE\r\n", __func__);
            wifi_mgmr_task_start();
        } break;
        case CODE_WIFI_ON_MGMR_DONE: {
            LOG_I("[APP] [EVT] %s, CODE_WIFI_ON_MGMR_DONE\r\n", __func__);
        } break;
        case CODE_WIFI_ON_SCAN_DONE: {
            LOG_I("[APP] [EVT] %s, CODE_WIFI_ON_SCAN_DONE\r\n", __func__);
            wifi_mgmr_sta_scanlist();
        } break;
        case CODE_WIFI_ON_CONNECTED: {
            LOG_I("[APP] [EVT] %s, CODE_WIFI_ON_CONNECTED\r\n", __func__);
            mm_sec_keydump();
        } break;
        case CODE_WIFI_ON_GOT_IP: {
            wifi_state = 1;
            LOG_I("[APP] [EVT] %s, CODE_WIFI_ON_GOT_IP\r\n", __func__);
            LOG_I("[SYS] Memory left is %d Bytes\r\n", kfree_size(0));
        } break;
        case CODE_WIFI_ON_DISCONNECT: {
            wifi_state = 0;
            LOG_I("[APP] [EVT] %s, CODE_WIFI_ON_DISCONNECT\r\n", __func__);
        } break;
        case CODE_WIFI_ON_AP_STARTED: {
            LOG_I("[APP] [EVT] %s, CODE_WIFI_ON_AP_STARTED\r\n", __func__);
        } break;
        case CODE_WIFI_ON_AP_STOPPED: {
            LOG_I("[APP] [EVT] %s, CODE_WIFI_ON_AP_STOPPED\r\n", __func__);
        } break;
        case CODE_WIFI_ON_AP_STA_ADD: {
            LOG_I("[APP] [EVT] [AP] [ADD] %lld\r\n", xTaskGetTickCount());
        } break;
        case CODE_WIFI_ON_AP_STA_DEL: {
            LOG_I("[APP] [EVT] [AP] [DEL] %lld\r\n", xTaskGetTickCount());
        } break;
        default: {
            LOG_I("[APP] [EVT] Unknown code %u \r\n", code);
        }
    }
}
#ifdef __cplusplus
extern "C" {
#endif
#include "FreeRTOS_POSIX.h"
#include "FreeRTOS_POSIX/pthread.h"
#ifdef __cplusplus
}
#endif

#include <string>
class Ok {
public:
    static Ok& GetInstance() {
        static Ok instance;
        return instance;
    }

    void sayHello() {
        std::string hello = "Hello from Ok!";
        printf("Hello from Ok!\n");
    }
    void sayHelloWithCount(int count) {
        std::string hello = "Hello from Ok! Count: " + std::to_string(count);
        printf("%s\n", hello.c_str());
    }
};

class Hello {
public:
    Hello() {
        printf("Hello constructor called!\n");
    }
    ~Hello() {
        printf("Hello destructor called!\n");
    }
};
static Hello g_hello;
void test_cpp() {
    Ok::GetInstance().sayHello();
    Hello hello;
}
void test_cpp_task(void *param) {
    (void*)param;
    static int count = 0;
    while (1) {
        Ok::GetInstance().sayHelloWithCount(count++);
        Hello hello;
        vTaskDelay(1000 / portTICK_PERIOD_MS);
    }
}
int main(void)
{
    board_init();

    uart0 = bflb_device_get_by_name("uart0");
    shell_init_with_task(uart0);

    if (0 != rfparam_init(0, NULL, 0)) {
        LOG_I("PHY RF init failed!\r\n");
        return 0;
    }

    LOG_I("PHY RF init success!\r\n");

    tcpip_init(NULL, NULL);

    test_cpp();

    xTaskCreate(wifi_start_firmware_task, "wifi init", 1024, NULL, 10, NULL);
    xTaskCreate(test_cpp_task, "test_cpp", 2048, NULL, 10, NULL);

    vTaskStartScheduler();

    while (1) {
    }
}
