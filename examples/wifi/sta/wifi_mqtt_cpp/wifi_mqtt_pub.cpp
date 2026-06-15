/* C++ MQTT publisher example using pthreads (FreeRTOS POSIX)
 * Fixed version with time display and ENTER key handling
 */

extern "C" {
#include "FreeRTOS_POSIX.h"
#include <unistd.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <lwip/errno.h>
#include <netdb.h>

#include "utils_getopt.h"
#include "mqtt.h"
#include "shell.h"
}

#include <pthread.h>
#include "anf_log.hpp"

static uint8_t sendbuf[2048];
static uint8_t recvbuf[1024];

static shell_sig_func_ptr abort_exec;
static pthread_t client_daemon;
static int test_sockfd;
static const char* addr;
static struct mqtt_client client;
static int is_running = 1;

// 获取当前时间字符串
static void get_current_time(char* time_str, size_t len) {
    time_t now;
    struct tm* tm_info;
    
    time(&now);
    tm_info = localtime(&now);
    strftime(time_str, len, "%Y-%m-%d %H:%M:%S", tm_info);
}

static int open_nb_socket(const char* addr, const char* port)
{
    struct addrinfo hints = {0};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    
    int sockfd = -1;
    int rv;
    struct addrinfo *p, *servinfo;

    rv = getaddrinfo(addr, port, &hints, &servinfo);
    if(rv != 0) {
        LOG_E("MQTT_PUB", "Failed to open socket (getaddrinfo): %s", strerror(rv));
        return -1;
    }

    for(p = servinfo; p != NULL; p = p->ai_next) {
        sockfd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (sockfd == -1) continue;

        rv = connect(sockfd, p->ai_addr, p->ai_addrlen);
        if(rv == -1) {
            close(sockfd);
            sockfd = -1;
            continue;
        }
        break;
    }

    freeaddrinfo(servinfo);

    if (sockfd != -1) {
        int iMode = 1;
        ioctlsocket(sockfd, FIONBIO, &iMode);
    }

    return sockfd;
}

static void publish_callback_1(void** unused, struct mqtt_response_publish *published)
{
    /* not used in this example */
}

static void* client_refresher(void* client_ptr)
{
    struct mqtt_client* mqtt_client = (struct mqtt_client*)client_ptr;
    while(is_running) {
        mqtt_sync(mqtt_client);
        usleep(100 * 1000); // 100 ms
    }
    return NULL;
}

static void test_close(int sig)
{
    is_running = 0;
    
    if (test_sockfd) {
        close(test_sockfd);
    }
    
    LOG_I("MQTT_PUB", "Stop publish to %s", addr);

    if (abort_exec) {
        abort_exec(sig);
    }

    /* cancel and join pthread */
    pthread_cancel(client_daemon);
    pthread_join(client_daemon, NULL);
}

static int example_mqtt(int argc, const char *argv[])
{
    const char* port = "1883";  // default port
    const char* topic = "mqtt_test";
    char input_char;
    int ret = 0;

    // 解析参数
    if (argc > 1) {
        addr = argv[1];
    } else {
        addr = "test.mosquitto.org";  // default MQTT server
    }

    if (argc > 2) {
        port = argv[2];
    }

    LOG_I("MQTT_PUB", "Connecting to MQTT broker: %s:%s", addr, port);
    LOG_I("MQTT_PUB", "Topic: %s", topic);

    // 注册信号处理函数
    abort_exec = shell_signal(1, test_close);

    // 打开socket连接
    test_sockfd = open_nb_socket(addr, port);
    if (test_sockfd < 0) {
        LOG_E("MQTT_PUB", "Failed to open socket: %d", test_sockfd);
        test_close(SHELL_SIGINT);
        return -1;
    }

    // 设置socket handle
    struct custom_socket_handle handle;
    handle.type = MQTTC_PAL_CONNTION_TYPE_TCP;
    handle.ctx.fd = test_sockfd;

    // 初始化MQTT客户端
    mqtt_init(&client, &handle, sendbuf, sizeof(sendbuf), 
              recvbuf, sizeof(recvbuf), publish_callback_1);
    
    // 连接MQTT服务器
    const char* client_id = "mqtt_pub_client";
    uint8_t connect_flags = MQTT_CONNECT_CLEAN_SESSION;
    ret = mqtt_connect(&client, client_id, NULL, NULL, 0, NULL, NULL, 
                       connect_flags, 400);

    if (ret != MQTT_OK) {
        LOG_E("MQTT_PUB", "MQTT connect failed: %d", ret);
        test_close(SHELL_SIGINT);
        return -1;
    }
    
    if (client.error != MQTT_OK) {
        LOG_E("MQTT_PUB", "MQTT error: %s", mqtt_error_str(client.error));
        test_close(SHELL_SIGINT);
        return -1;
    }

    LOG_I("MQTT_PUB", "MQTT connected successfully!");

    // 启动MQTT刷新线程
    if (pthread_create(&client_daemon, NULL, client_refresher, &client) != 0) {
        LOG_E("MQTT_PUB", "Failed to create pthread for mqtt refresher");
        test_close(SHELL_SIGINT);
        return -1;
    }

    LOG_I("MQTT_PUB", "========== MQTT Publisher Ready ==========");
    LOG_I("MQTT_PUB", "Press ENTER to publish message");
    LOG_I("MQTT_PUB", "Press CTRL-C to exit");
    LOG_I("MQTT_PUB", "===========================================");

    // 主循环：等待ENTER键然后发布消息
    while(is_running) {
        // 等待用户输入
        input_char = getchar();
        
        if (input_char == '\n' || input_char == '\r') {
            char time_str[64];
            char application_message[256];
            
            // 获取当前时间
            get_current_time(time_str, sizeof(time_str));
            
            // 构建JSON格式的消息
            snprintf(application_message, sizeof(application_message),
                     "{\"hello mqtt !\"}\r\nNow time is %s",
                     time_str);
            
            // 发布消息
            LOG_I("MQTT_PUB", "%s published: \"%s\"", argv[0], application_message);
            
            ret = mqtt_publish(&client, topic, application_message, 
                              strlen(application_message), MQTT_PUBLISH_QOS_0);
            
            if (ret != MQTT_OK) {
                LOG_E("MQTT_PUB", "Publish failed: %d", ret);
            }
            
            if (client.error != MQTT_OK) {
                LOG_E("MQTT_PUB", "MQTT error after publish: %s", 
                       mqtt_error_str(client.error));
                test_close(SHELL_SIGINT);
                break;
            }
        }
        
        usleep(10 * 1000); // 10ms delay to prevent busy loop
    }

    test_close(SHELL_SIGINT);
    return 0;
}

#ifdef CONFIG_SHELL
extern "C" {
#include <shell.h>
}

extern uint32_t wifi_state;

static int check_wifi_state(void)
{
    if (wifi_state == 1) {
        return 0;
    } else {
        LOG_W("MQTT_PUB", "WiFi not connected! Please connect first.");
        return 1;
    }
}

static int cmd_mqtt_publisher(int argc, const char **argv)
{
    if (check_wifi_state() != 0) {
        return 0;
    }

    if (argc > 3) {
        LOG_I("MQTT_PUB", "Usage: mqtt_pub [server_ip] [port]");
        LOG_I("MQTT_PUB", "Example: mqtt_pub 192.168.1.143 8883");
        LOG_I("MQTT_PUB", "         mqtt_pub test.mosquitto.org 1883");
        return 0;
    }

    example_mqtt(argc, argv);
    return 0;
}

SHELL_CMD_EXPORT_ALIAS(cmd_mqtt_publisher, mqtt_pub, MQTT publisher with time);
#endif