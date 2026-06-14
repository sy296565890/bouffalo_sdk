/**
 * @file MqttAgent.hpp
 * @brief MQTT 代理类 - 重构版（参考 WifiService 风格）
 */

#pragma once

#include "anf.hpp"
#include "anf_ec.hpp"
#include "anf_easyflash.hpp"
#include "anf_501_wifi.hpp"

#include <string>
#include <functional>
#include <cstring>
#include <cstdio>

extern "C" {
    #include "lwip/sockets.h"
    #include "lwip/netdb.h"
    #include "unistd.h"
    #include "fcntl.h"
    #include "mqtt.h"
    #include "bflb_sec_trng.h"
    #include "FreeRTOS.h"
    #include "task.h"
    #include "timers.h"
    #include "queue.h"
}

// ==================== 任务栈大小 ====================
#define MQTT_CLIENT_STACK_SIZE     4096
#define MQTT_REFRESH_STACK_SIZE    2048
#define MQTT_PUBLISH_STACK_SIZE    2048
#define MQTT_MANAGER_STACK_SIZE    2048

#define MQTT_SEND_BUF_SIZE          4096
#define MQTT_RECV_BUF_SIZE          4096
#define MQTT_PUBLISH_QUEUE_SIZE     10

#define TOPIC_SIZE_MAX              128
#define PAYLOAD_SIZE_MAX            1024

// ==================== 类型定义 ====================
enum class MqttState : uint8_t {
    DISCONNECTED = 0,
    CONNECTING,
    CONNECTED,
    ERROR
};

// ==================== MQTT 服务类 ====================
class MqttService : public Singleton<MqttService> {
private:
    MqttConfig config_;
    MqttState state_;
    bool initialized_;  // 添加初始化标志
    
    // MQTT 资源
    struct mqtt_client client_;
    int sockfd_;
    uint8_t sendbuf_[MQTT_SEND_BUF_SIZE];
    uint8_t recvbuf_[MQTT_RECV_BUF_SIZE];
    
    // 任务句柄
    TaskHandle_t client_task_;
    TaskHandle_t refresh_task_;
    TaskHandle_t publish_task_;
    TaskHandle_t manager_task_;
    TaskHandle_t event_task_;  // 添加事件任务句柄
    
    // 发布队列
    QueueHandle_t publish_queue_;    
    // ==================== 私有方法 ====================
    
    MqttService() 
        : state_(MqttState::DISCONNECTED)
        , initialized_(false)
        , sockfd_(-1)
        , client_task_(nullptr)
        , refresh_task_(nullptr)
        , publish_task_(nullptr)
        , manager_task_(nullptr)
        , event_task_(nullptr)
        , publish_queue_(nullptr) {
        memset(&client_, 0, sizeof(client_));
        memset(sendbuf_, 0, sizeof(sendbuf_));
        memset(recvbuf_, 0, sizeof(recvbuf_));
    }
    
    ~MqttService() {
        destroy();
    }
    
    friend class Singleton<MqttService>;
    
    // ==================== 事件发布 ====================
    
    void publishEvent(uint32_t code) {
        AnyCustomData data(code);
        ec_pub("mqtt.event", nullptr, data);
    }
    
    void publishStateChange(MqttState old_state, MqttState new_state) {
        AnyCustomData data(old_state, new_state);
        ec_pub("mqtt.state", nullptr, data);
    }
    
    void setState(MqttState new_state) {
        if (state_ != new_state) {
            MqttState old_state = state_;
            state_ = new_state;
            publishStateChange(old_state, state_);
            printf("[MQTT] State: %d -> %d\n", (int)old_state, (int)new_state);
        }
    }
    
    // ==================== Socket 操作 ====================
    
    int openSocket(const char* addr, uint16_t port) {
        char port_str[8];
        snprintf(port_str, sizeof(port_str), "%d", port);
        
        struct addrinfo hints = {0};
        struct addrinfo *servinfo = nullptr, *p = nullptr;
        int sockfd = -1;
        
        hints.ai_family = AF_UNSPEC;
        hints.ai_socktype = SOCK_STREAM;
        
        if (getaddrinfo(addr, port_str, &hints, &servinfo) != 0) {
            printf("[MQTT] getaddrinfo failed: %s\n", addr);
            return -1;
        }
        
        for (p = servinfo; p != nullptr; p = p->ai_next) {
            sockfd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
            if (sockfd == -1) continue;
            
            if (connect(sockfd, p->ai_addr, p->ai_addrlen) == -1) {
                close(sockfd);
                sockfd = -1;
                continue;
            }
            break;
        }
        
        freeaddrinfo(servinfo);
        
        if (sockfd != -1) {
            int mode = 1;
            ioctl(sockfd, FIONBIO, &mode);
        }
        
        return sockfd;
    }
    
    void disconnect() {
        if (refresh_task_) {
            vTaskDelete(refresh_task_);
            refresh_task_ = nullptr;
        }
        
        if (sockfd_ >= 0) {
            close(sockfd_);
            sockfd_ = -1;
        }
        
        memset(&client_, 0, sizeof(client_));
        setState(MqttState::DISCONNECTED);
        publishEvent(0); // MQTT_EVENT_DISCONNECTED
        printf("[MQTT] Disconnected\n");
    }
    
    // ==================== 静态任务函数 ====================
    
    static void publishCallback(void** unused, struct mqtt_response_publish* published) {
        (void)unused;
        
        if (!published || !published->topic_name || !published->application_message) {
            return;
        }
        
        std::string topic(static_cast<const char*>(published->topic_name), 
                          published->topic_name_size);
        std::string payload(static_cast<const char*>(published->application_message), 
                            published->application_message_size);
        
        printf("[MQTT] Received [%s]: %s\n", topic.c_str(), payload.c_str());
        
        AnyCustomData data(topic, payload);
        ec_pub("mqtt.message", nullptr, data);
    }
    
    static void refreshTask(void* param) {
        auto* self = MqttService::GetInstance();
        
        printf("[MQTT] Refresh task started\n");
        
        while (self->initialized_ && self->sockfd_ >= 0 && self->state_ == MqttState::CONNECTED) {
            mqtt_sync(&self->client_);
            vTaskDelay(pdMS_TO_TICKS(50));
        }
        
        self->refresh_task_ = nullptr;
        vTaskDelete(NULL);
    }
    
    static void publishTask(void* param) {
        auto* self = MqttService::GetInstance();
        
        struct {
            char topic[128];
            char message[1024];
            size_t msg_len;
        } msg;
        
        printf("[MQTT] Publish task started\n");
        
        while (self->initialized_ && self->publish_queue_) {
            if (xQueueReceive(self->publish_queue_, &msg, portMAX_DELAY) == pdTRUE) {
                if (self->sockfd_ >= 0 && self->state_ == MqttState::CONNECTED) {
                    int ret = mqtt_publish(&self->client_, msg.topic,
                                           (const void*)msg.message,
                                           msg.msg_len, 0);
                    if (ret == MQTT_OK) {
                        printf("[MQTT] Published [%s]: %s\n", msg.topic, msg.message);
                    } else {
                        printf("[MQTT] Publish failed: %d\n", ret);
                    }
                }
            }
        }
        
        self->publish_task_ = nullptr;
        vTaskDelete(NULL);
    }
    
    static void clientTask(void* param) {
        auto* self = MqttService::GetInstance();
        
        printf("[MQTT] === Client task started, self=%p ===\n", self);
        
        // 检查 self 有效性
        if (!self) {
            printf("[MQTT] ERROR: self is NULL!\n");
            vTaskDelete(NULL);
            return;
        }
        
        printf("[MQTT] Step 1: Checking config enabled...\n");
        
        // 检查配置 - 使用 try-catch 保护
        bool enabled = false;
        try {
            enabled = self->config_.get<bool>("enabled");
            printf("[MQTT] config.enabled = %d\n", enabled);
        } catch (const std::exception& e) {
            printf("[MQTT] EXCEPTION getting enabled: %s\n", e.what());
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        } catch (...) {
            printf("[MQTT] UNKNOWN EXCEPTION getting enabled\n");
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        if (!enabled) {
            printf("[MQTT] MQTT disabled, exiting\n");
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        printf("[MQTT] Step 2: Getting broker address...\n");
        
        std::string broker;
        try {
            broker = self->config_.get<std::string>("broker");
            printf("[MQTT] broker = '%s'\n", broker.c_str());
        } catch (const std::exception& e) {
            printf("[MQTT] EXCEPTION getting broker: %s\n", e.what());
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        } catch (...) {
            printf("[MQTT] UNKNOWN EXCEPTION getting broker\n");
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        if (broker.empty()) {
            printf("[MQTT] No broker configured, exiting\n");
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        printf("[MQTT] Step 3: Getting port...\n");
        
        int port = 1883;
        try {
            port = self->config_.get<int>("port");
            printf("[MQTT] port = %d\n", port);
        } catch (const std::exception& e) {
            printf("[MQTT] EXCEPTION getting port: %s\n", e.what());
            // 使用默认值继续
        }
        
        printf("[MQTT] Step 4: Opening socket to %s:%d...\n", broker.c_str(), port);
        
        // 打开 TCP 连接
        self->sockfd_ = self->openSocket(broker.c_str(), port);
        printf("[MQTT] openSocket returned: %d\n", self->sockfd_);
        
        if (self->sockfd_ < 0) {
            printf("[MQTT] Socket open failed, exiting\n");
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        printf("[MQTT] Step 5: Initializing MQTT client...\n");
        printf("[MQTT] sendbuf=%p, recvbuf=%p, size=%d/%d\n", 
            self->sendbuf_, self->recvbuf_, MQTT_SEND_BUF_SIZE, MQTT_RECV_BUF_SIZE);
        
        // 初始化 MQTT 客户端
        mqtt_init(&self->client_, (mqtt_pal_socket_handle)(intptr_t)self->sockfd_,
                self->sendbuf_, MQTT_SEND_BUF_SIZE,
                self->recvbuf_, MQTT_RECV_BUF_SIZE,
                publishCallback);
        
        printf("[MQTT] Step 6: Getting connection parameters...\n");
        
        // 获取连接参数
        uint8_t connect_flags = 0;
        try {
            bool clean_session = self->config_.get<bool>("clean_session");
            connect_flags = clean_session ? MQTT_CONNECT_CLEAN_SESSION : 0;
            printf("[MQTT] clean_session = %d, flags = %d\n", clean_session, connect_flags);
        } catch (const std::exception& e) {
            printf("[MQTT] EXCEPTION getting clean_session: %s\n", e.what());
        }
        
        std::string client_id;
        try {
            client_id = self->config_.get<std::string>("client_id");
            printf("[MQTT] client_id = '%s'\n", client_id.c_str());
        } catch (const std::exception& e) {
            printf("[MQTT] EXCEPTION getting client_id: %s\n", e.what());
            client_id = "mqtt_client_default";
        }
        
        std::string username;
        try {
            username = self->config_.get<std::string>("username");
            printf("[MQTT] username = '%s'\n", username.c_str());
        } catch (const std::exception& e) {
            printf("[MQTT] EXCEPTION getting username: %s\n", e.what());
        }
        
        std::string password;
        try {
            password = self->config_.get<std::string>("password");
            printf("[MQTT] password = '***'\n");
        } catch (const std::exception& e) {
            printf("[MQTT] EXCEPTION getting password: %s\n", e.what());
        }
        
        int keep_alive = MQTT_DEFAULT_KEEP_ALIVE;
        try {
            keep_alive = self->config_.get<int>("keep_alive");
            printf("[MQTT] keep_alive = %d\n", keep_alive);
        } catch (const std::exception& e) {
            printf("[MQTT] EXCEPTION getting keep_alive: %s\n", e.what());
        }
        
        printf("[MQTT] Step 7: Calling mqtt_connect...\n");
        
        int ret = mqtt_connect(&self->client_,
                            client_id.c_str(),
                            nullptr, nullptr, 0,
                            username.c_str(),
                            password.c_str(),
                            connect_flags,
                            keep_alive);
        
        printf("[MQTT] mqtt_connect returned: %d, client.error = %d (%s)\n", 
            ret, self->client_.error, mqtt_error_str(self->client_.error));
        
        if (ret != MQTT_OK || self->client_.error != MQTT_OK) {
            printf("[MQTT] Connect failed, disconnecting...\n");
            self->disconnect();
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        printf("[MQTT] Step 8: Connection successful, setting state...\n");
        
        self->setState(MqttState::CONNECTED);
        self->publishEvent(1);
        
        printf("[MQTT] Connected to %s:%d, client_id=%s\n",
            broker.c_str(), port, client_id.c_str());
        
        printf("[MQTT] Step 9: Starting refresh task...\n");
        
        // 启动刷新任务
        BaseType_t task_created = xTaskCreate(refreshTask, "mqtt_refresh",
                            MQTT_REFRESH_STACK_SIZE, self,
                            9, &self->refresh_task_);
        printf("[MQTT] refresh task created: %s\n", task_created == pdPASS ? "SUCCESS" : "FAILED");
        
        printf("[MQTT] Step 10: Subscribing to topic...\n");
        
        // 订阅主题
        std::string sub_topic;
        try {
            sub_topic = self->config_.get<std::string>("sub_topic");
            printf("[MQTT] sub_topic = '%s'\n", sub_topic.c_str());
        } catch (const std::exception& e) {
            printf("[MQTT] EXCEPTION getting sub_topic: %s\n", e.what());
        }
        
        if (!sub_topic.empty()) {
            ret = mqtt_subscribe(&self->client_, sub_topic.c_str(), 0);
            printf("[MQTT] mqtt_subscribe returned: %d\n", ret);
            if (ret == MQTT_OK) {
                printf("[MQTT] Subscribed: %s\n", sub_topic.c_str());
            } else {
                printf("[MQTT] Subscribe failed: %d\n", ret);
            }
        } else {
            printf("[MQTT] No subscribe topic configured\n");
        }
        
        printf("[MQTT] Step 11: Entering main loop...\n");
        
        int loop_count = 0;
        // 主循环 - 等待断开
        while (self->initialized_ && self->sockfd_ >= 0 && self->client_.error == MQTT_OK) {
            if (++loop_count % 60 == 0) {  // 每分钟打印一次
                printf("[MQTT] Main loop alive, error=%d, sockfd=%d\n", 
                    self->client_.error, self->sockfd_);
            }
            vTaskDelay(pdMS_TO_TICKS(1000));
            
            if (self->client_.error != MQTT_OK) {
                printf("[MQTT] Connection error detected: %s\n", mqtt_error_str(self->client_.error));
                break;
            }
            
            // 检查 WiFi 状态
            auto* wifi = WifiService::GetInstance();
            if (!wifi) {
                printf("[MQTT] WifiService instance is NULL!\n");
                break;
            }
            
            if (!wifi->isConnected()) {
                printf("[MQTT] WiFi disconnected, breaking main loop\n");
                break;
            }
        }
        
        printf("[MQTT] Step 12: Exiting main loop, disconnecting...\n");
        
        self->disconnect();
        self->client_task_ = nullptr;
        
        printf("[MQTT] Client task exiting\n");
        vTaskDelete(NULL);
    }
    static void managerTask(void* param) {
        auto* self = static_cast<MqttService*>(param);
        
        printf("[MQTT] Manager task started\n");
        
        while (self->initialized_) {
            bool wifi_connected = false;
            auto* wifi = WifiService::GetInstance();
            if (wifi) {
                wifi_connected = wifi->isConnected();
            }
            
            if (wifi_connected && self->config_.get<bool>("enabled")) {
                // WiFi 已连接，MQTT 未连接，启动客户端
                if (self->client_task_ == nullptr && self->state_ != MqttState::CONNECTED) {
                    printf("[MQTT] WiFi connected, starting MQTT client...\n");
                    self->setState(MqttState::CONNECTING);
                    // vTaskDelay(pdMS_TO_TICKS(500));
                    
                    xTaskCreate(clientTask, "mqtt_client",
                                MQTT_CLIENT_STACK_SIZE, self,
                                10, &self->client_task_);
                }
            } else {
                // WiFi 断开，停止 MQTT
                if (self->client_task_ != nullptr || self->state_ == MqttState::CONNECTED) {
                    printf("[MQTT] WiFi disconnected, stopping MQTT...\n");
                    self->disconnect();
                    
                    if (self->client_task_) {
                        vTaskDelay(pdMS_TO_TICKS(200));
                        vTaskDelete(self->client_task_);
                        self->client_task_ = nullptr;
                    }
                }
            }
            
            vTaskDelay(pdMS_TO_TICKS(3000));
        }
        
        self->manager_task_ = nullptr;
        vTaskDelete(NULL);
    }
    
    static void eventTask(void* param) {
        auto* self = static_cast<MqttService*>(param);
        
        printf("[MQTT] Event task started\n");
        
        // 订阅 WiFi 事件
        ec_sub("wifi.event", [self](void* sender, const AnyCustomData& data) {
            if (!self->initialized_) return;
            
            uint32_t code = data.get<uint32_t>(0);
            
            if (code == 7) {  // CODE_WIFI_ON_GOT_IP
                printf("[MQTT] WiFi got IP\n");
            } else if (code == 26) {  // CODE_WIFI_ON_DISCONNECT
                printf("[MQTT] WiFi disconnected\n");
                self->disconnect();
            }
        });
        
        // 事件循环
        while (self->initialized_) {
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
        
        self->event_task_ = nullptr;
        vTaskDelete(NULL);
    }
    
public:
    // ==================== 初始化 ====================
    
    void init() {
        if (initialized_) {
            printf("[MQTT] Already initialized\n");
            return;
        }
        
        printf("[MQTT] Initializing...\n");
        
        // 加载保存的配置
        config_.loadFromFlash();
        // printf("[MQTT] Config loadedAAAAAAAA: enabled=%d, broker=%s, client_id=%s\n",
        //        config_.get<bool>("enabled"), config_.get<std::string>("broker").c_str(), config_.get<std::string>("client_id").c_str());
        
        config_.generateClientId();
        config_.generateTopics();
        
        printf("[MQTT] Config loaded: enabled=%d, broker=%s, client_id=%s\n",
               config_.get<bool>("enabled"), config_.get<std::string>("broker").c_str(), config_.get<std::string>("client_id").c_str());
        
        // 创建发布队列
        publish_queue_ = xQueueCreate(MQTT_PUBLISH_QUEUE_SIZE, TOPIC_SIZE_MAX + PAYLOAD_SIZE_MAX + sizeof(size_t));
        if (publish_queue_) {
            xTaskCreate(publishTask, "mqtt_pub",
                        MQTT_PUBLISH_STACK_SIZE, this,
                        8, &publish_task_);
        }
        
        // 创建事件处理任务
        xTaskCreate(eventTask, "mqtt_event",
                    4096, this, 9, &event_task_);
        
        // 创建管理任务
        xTaskCreate(managerTask, "mqtt_mgr",
                    MQTT_MANAGER_STACK_SIZE, this,
                    7, &manager_task_);
        
        initialized_ = true;
        printf("[MQTT] Initialization started\n");
    }
    
    void destroy() {
        if (!initialized_) {
            return;
        }
        
        initialized_ = false;
        
        if (manager_task_) {
            vTaskDelete(manager_task_);
            manager_task_ = nullptr;
        }
        
        if (event_task_) {
            vTaskDelete(event_task_);
            event_task_ = nullptr;
        }
        
        if (client_task_) {
            vTaskDelete(client_task_);
            client_task_ = nullptr;
        }
        
        if (refresh_task_) {
            vTaskDelete(refresh_task_);
            refresh_task_ = nullptr;
        }
        
        if (publish_task_) {
            vTaskDelete(publish_task_);
            publish_task_ = nullptr;
        }
        
        if (publish_queue_) {
            vQueueDelete(publish_queue_);
            publish_queue_ = nullptr;
        }
        
        if (sockfd_ >= 0) {
            close(sockfd_);
            sockfd_ = -1;
        }
        
        state_ = MqttState::DISCONNECTED;
        
        printf("[MQTT] Destroyed\n");
    }
    
    // ==================== 配置管理 ====================
    
    MqttConfig& getConfig() {
        return config_;
    }
    
    // ==================== 连接控制 ====================
    
    void mqttReconnect() {
        if (config_.get<bool>("enabled")) {
            printf("[MQTT] Reconnecting...\n");
            // 管理任务会自动处理重连
        }
    }
    
    void mqttDisconnect() {
        disconnect();
    }
    
    // ==================== 状态查询 ====================
    
    MqttState getState() const {
        return state_;
    }
    
    bool isConnected() const {
        return state_ == MqttState::CONNECTED;
    }
    
    bool isConnecting() const {
        return state_ == MqttState::CONNECTING;
    }
    
    std::string getClientId() const {
        return config_.get<std::string>("client_id");
    }
    
    // ==================== 发布/订阅 ====================
    
    int publish(const std::string& _topic, const std::string& message) {
        if (state_ != MqttState::CONNECTED || sockfd_ < 0 || publish_queue_ == nullptr) {
            printf("[MQTT] Not connected, cannot publish\n");
            return -1;
        }
        
        struct {
            char topic[TOPIC_SIZE_MAX];
            char message[PAYLOAD_SIZE_MAX];
            size_t msg_len;
        } msg;
        
        std::string client_id = config_.get<std::string>("client_id");
        std::string topic = "/" + client_id + "/" + _topic;
        strncpy(msg.topic, topic.c_str(), sizeof(msg.topic) - 1);
        strncpy(msg.message, message.c_str(), sizeof(msg.message) - 1);
        msg.topic[sizeof(msg.topic) - 1] = '\0';
        msg.message[sizeof(msg.message) - 1] = '\0';
        msg.msg_len = message.length();
        
        if (xQueueSend(publish_queue_, &msg, pdMS_TO_TICKS(100)) != pdTRUE) {
            printf("[MQTT] Publish queue full\n");
            return -2;
        }
        
        return 0;
    }
    
    int publishToDefault(const std::string& message) {
        return publish(config_.get<std::string>("pub_topic"), message);
    }
    
    int subscribe(const std::string& topic, int qos = 0) {
        if (state_ != MqttState::CONNECTED || sockfd_ < 0) {
            printf("[MQTT] Not connected, cannot subscribe\n");
            return -1;
        }
        
        int ret = mqtt_subscribe(&client_, topic.c_str(), qos);
        if (ret == MQTT_OK) {
            printf("[MQTT] Subscribed: %s (qos=%d)\n", topic.c_str(), qos);
            return 0;
        }
        
        printf("[MQTT] Subscribe failed: %d\n", ret);
        return -2;
    }
};