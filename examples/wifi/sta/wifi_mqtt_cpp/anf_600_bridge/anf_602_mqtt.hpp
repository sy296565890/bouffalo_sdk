/**
 * @file MqttAgent.hpp
 * @brief MQTT 代理类 - 重构版（参考 WifiService 风格）
 */

#pragma once

#include "anf.hpp"
#include "anf_ec.hpp"
#include "anf_easyflash.hpp"
#include "anf_log.hpp"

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
            LOG_I("MQTT", "State: %d -> %d", (int)old_state, (int)new_state);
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
            LOG_E("MQTT", "getaddrinfo failed: %s", addr);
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
        LOG_I("MQTT", "Disconnected");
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
        
        LOG_I("MQTT", "Received [%s]: %s", topic.c_str(), payload.c_str());
        
        AnyCustomData data(topic, payload);
        ec_pub("mqtt.message", nullptr, data);
    }
    
    static void refreshTask(void* param) {
        auto* self = MqttService::GetInstance();
        
        LOG_I("MQTT", "Refresh task started");
        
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
        
        LOG_I("MQTT", "Publish task started");
        
        while (self->initialized_ && self->publish_queue_) {
            if (xQueueReceive(self->publish_queue_, &msg, portMAX_DELAY) == pdTRUE) {
                if (self->sockfd_ >= 0 && self->state_ == MqttState::CONNECTED) {
                    int ret = mqtt_publish(&self->client_, msg.topic,
                                           (const void*)msg.message,
                                           msg.msg_len, 0);
                    if (ret == MQTT_OK) {
                        LOG_I("MQTT", "Published [%s]: %s", msg.topic, msg.message);
                    } else {
                        LOG_E("MQTT", "Publish failed: %d", ret);
                    }
                }
            }
        }
        
        self->publish_task_ = nullptr;
        vTaskDelete(NULL);
    }
    
    static void clientTask(void* param) {
        auto* self = MqttService::GetInstance();
        
        LOG_I("MQTT", "=== Client task started, self=%p ===", self);
        
        // 检查 self 有效性
        if (!self) {
            LOG_E("MQTT", "ERROR: self is NULL!");
            vTaskDelete(NULL);
            return;
        }
        
        LOG_D("MQTT", "Step 1: Checking config enabled...");
        
        // 检查配置 - 使用 try-catch 保护
        bool enabled = false;
        try {
            enabled = self->config_.get<bool>("enabled");
            LOG_D("MQTT", "config.enabled = %d", enabled);
        } catch (const std::exception& e) {
            LOG_E("MQTT", "EXCEPTION getting enabled: %s", e.what());
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        } catch (...) {
            LOG_E("MQTT", "UNKNOWN EXCEPTION getting enabled");
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        if (!enabled) {
            LOG_I("MQTT", "MQTT disabled, exiting");
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        LOG_D("MQTT", "Step 2: Getting broker address...");
        
        std::string broker;
        try {
            broker = self->config_.get<std::string>("broker");
            LOG_D("MQTT", "broker = '%s'", broker.c_str());
        } catch (const std::exception& e) {
            LOG_E("MQTT", "EXCEPTION getting broker: %s", e.what());
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        } catch (...) {
            LOG_E("MQTT", "UNKNOWN EXCEPTION getting broker");
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        if (broker.empty()) {
            LOG_I("MQTT", "No broker configured, exiting");
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        LOG_D("MQTT", "Step 3: Getting port...");
        
        int port = 1883;
        try {
            port = self->config_.get<int>("port");
            LOG_D("MQTT", "port = %d", port);
        } catch (const std::exception& e) {
            LOG_E("MQTT", "EXCEPTION getting port: %s", e.what());
            // 使用默认值继续
        }
        
        LOG_D("MQTT", "Step 4: Opening socket to %s:%d...", broker.c_str(), port);
        
        // 打开 TCP 连接
        self->sockfd_ = self->openSocket(broker.c_str(), port);
        LOG_D("MQTT", "openSocket returned: %d", self->sockfd_);
        
        if (self->sockfd_ < 0) {
            LOG_E("MQTT", "Socket open failed, exiting");
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        LOG_D("MQTT", "Step 5: Initializing MQTT client...");
        LOG_D("MQTT", "sendbuf=%p, recvbuf=%p, size=%d/%d", 
            self->sendbuf_, self->recvbuf_, MQTT_SEND_BUF_SIZE, MQTT_RECV_BUF_SIZE);
        
        // 初始化 MQTT 客户端
        mqtt_init(&self->client_, (mqtt_pal_socket_handle)(intptr_t)self->sockfd_,
                self->sendbuf_, MQTT_SEND_BUF_SIZE,
                self->recvbuf_, MQTT_RECV_BUF_SIZE,
                publishCallback);
        
        LOG_D("MQTT", "Step 6: Getting connection parameters...");
        
        // 获取连接参数
        uint8_t connect_flags = 0;
        try {
            bool clean_session = self->config_.get<bool>("clean_session");
            connect_flags = clean_session ? MQTT_CONNECT_CLEAN_SESSION : 0;
            LOG_D("MQTT", "clean_session = %d, flags = %d", clean_session, connect_flags);
        } catch (const std::exception& e) {
            LOG_E("MQTT", "EXCEPTION getting clean_session: %s", e.what());
        }
        
        std::string client_id;
        try {
            client_id = self->config_.get<std::string>("client_id");
            LOG_D("MQTT", "client_id = '%s'", client_id.c_str());
        } catch (const std::exception& e) {
            LOG_E("MQTT", "EXCEPTION getting client_id: %s", e.what());
            client_id = "mqtt_client_default";
        }
        
        std::string username;
        try {
            username = self->config_.get<std::string>("username");
            LOG_D("MQTT", "username = '%s'", username.c_str());
        } catch (const std::exception& e) {
            LOG_E("MQTT", "EXCEPTION getting username: %s", e.what());
        }
        
        std::string password;
        try {
            password = self->config_.get<std::string>("password");
            LOG_D("MQTT", "password = '***'");
        } catch (const std::exception& e) {
            LOG_E("MQTT", "EXCEPTION getting password: %s", e.what());
        }
        
        int keep_alive = MQTT_DEFAULT_KEEP_ALIVE;
        try {
            keep_alive = self->config_.get<int>("keep_alive");
            LOG_D("MQTT", "keep_alive = %d", keep_alive);
        } catch (const std::exception& e) {
            LOG_E("MQTT", "EXCEPTION getting keep_alive: %s", e.what());
        }
        
        LOG_D("MQTT", "Step 7: Calling mqtt_connect...");
        
        int ret = mqtt_connect(&self->client_,
                            client_id.c_str(),
                            nullptr, nullptr, 0,
                            username.c_str(),
                            password.c_str(),
                            connect_flags,
                            keep_alive);
        
        LOG_D("MQTT", "mqtt_connect returned: %d, client.error = %d (%s)", 
            ret, self->client_.error, mqtt_error_str(self->client_.error));
        
        if (ret != MQTT_OK || self->client_.error != MQTT_OK) {
            LOG_E("MQTT", "Connect failed, disconnecting...");
            self->disconnect();
            self->client_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        LOG_D("MQTT", "Step 8: Connection successful, setting state...");
        
        self->setState(MqttState::CONNECTED);
        self->publishEvent(1);
        
        LOG_I("MQTT", "Connected to %s:%d, client_id=%s",
            broker.c_str(), port, client_id.c_str());
        
        LOG_D("MQTT", "Step 9: Starting refresh task...");
        
        // 启动刷新任务
        BaseType_t task_created = xTaskCreate(refreshTask, "mqtt_refresh",
                            MQTT_REFRESH_STACK_SIZE, self,
                            9, &self->refresh_task_);
        LOG_D("MQTT", "refresh task created: %s", task_created == pdPASS ? "SUCCESS" : "FAILED");
        
        LOG_D("MQTT", "Step 10: Subscribing to topic...");
        
        // 订阅主题
        std::string sub_topic;
        try {
            sub_topic = self->config_.get<std::string>("sub_topic");
            LOG_D("MQTT", "sub_topic = '%s'", sub_topic.c_str());
        } catch (const std::exception& e) {
            LOG_E("MQTT", "EXCEPTION getting sub_topic: %s", e.what());
        }
        
        if (!sub_topic.empty()) {
            ret = mqtt_subscribe(&self->client_, sub_topic.c_str(), 0);
            LOG_D("MQTT", "mqtt_subscribe returned: %d", ret);
            if (ret == MQTT_OK) {
                LOG_I("MQTT", "Subscribed: %s", sub_topic.c_str());
            } else {
                LOG_E("MQTT", "Subscribe failed: %d", ret);
            }
        } else {
            LOG_W("MQTT", "No subscribe topic configured");
        }
        
        LOG_D("MQTT", "Step 11: Entering main loop...");
        
        int loop_count = 0;
        // 主循环 - 等待断开
        while (self->initialized_ && self->sockfd_ >= 0 && self->client_.error == MQTT_OK) {
            if (++loop_count % 60 == 0) {  // 每分钟打印一次
                LOG_D("MQTT", "Main loop alive, error=%d, sockfd=%d", 
                    self->client_.error, self->sockfd_);
            }
            vTaskDelay(pdMS_TO_TICKS(1000));
            
            if (self->client_.error != MQTT_OK) {
                LOG_E("MQTT", "Connection error detected: %s", mqtt_error_str(self->client_.error));
                break;
            }
            
            // 检查 WiFi 状态
            auto* wifi = WifiService::GetInstance();
            if (!wifi) {
                LOG_E("MQTT", "WifiService instance is NULL!");
                break;
            }
            
            if (!wifi->isConnected()) {
                LOG_W("MQTT", "WiFi disconnected, breaking main loop");
                break;
            }
        }
        
        LOG_D("MQTT", "Step 12: Exiting main loop, disconnecting...");
        
        self->disconnect();
        self->client_task_ = nullptr;
        
        LOG_I("MQTT", "Client task exiting");
        vTaskDelete(NULL);
    }
    static void managerTask(void* param) {
        auto* self = static_cast<MqttService*>(param);
        
        LOG_I("MQTT", "Manager task started");
        
        while (self->initialized_) {
            bool wifi_connected = false;
            auto* wifi = WifiService::GetInstance();
            if (wifi) {
                wifi_connected = wifi->isConnected();
            }
            
            if (wifi_connected && self->config_.get<bool>("enabled")) {
                // WiFi 已连接，MQTT 未连接，启动客户端
                if (self->client_task_ == nullptr && self->state_ != MqttState::CONNECTED) {
                    LOG_I("MQTT", "WiFi connected, starting MQTT client...");
                    self->setState(MqttState::CONNECTING);
                    // vTaskDelay(pdMS_TO_TICKS(500));
                    
                    xTaskCreate(clientTask, "mqtt_client",
                                MQTT_CLIENT_STACK_SIZE, self,
                                10, &self->client_task_);
                }
            } else {
                // WiFi 断开，停止 MQTT
                if (self->client_task_ != nullptr || self->state_ == MqttState::CONNECTED) {
                    LOG_I("MQTT", "WiFi disconnected, stopping MQTT...");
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
        
        LOG_I("MQTT", "Event task started");
        
        // 订阅 WiFi 事件
        ec_sub("wifi.event", [self](void* sender, const AnyCustomData& data) {
            if (!self->initialized_) return;
            
            uint32_t code = data.get<uint32_t>(0);
            
            if (code == 7) {  // CODE_WIFI_ON_GOT_IP
                LOG_I("MQTT", "WiFi got IP");
            } else if (code == 26) {  // CODE_WIFI_ON_DISCONNECT
                LOG_W("MQTT", "WiFi disconnected");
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
            LOG_W("MQTT", "Already initialized");
            return;
        }
        
        LOG_I("MQTT", "Initializing...");
        
        // 加载保存的配置
        config_.loadFromFlash();
        // LOG_I("MQTT", "Config loadedAAAAAAAA: enabled=%d, broker=%s, client_id=%s",
        //        config_.get<bool>("enabled"), config_.get<std::string>("broker").c_str(), config_.get<std::string>("client_id").c_str());
        
        config_.generateClientId();
        config_.generateTopics();
        
        LOG_I("MQTT", "Config loaded: enabled=%d, broker=%s, client_id=%s",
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
        LOG_I("MQTT", "Initialization started");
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
        
        LOG_I("MQTT", "Destroyed");
    }
    
    // ==================== 配置管理 ====================
    
    MqttConfig& getConfig() {
        return config_;
    }
    
    // ==================== 连接控制 ====================
    
    void mqttReconnect() {
        if (config_.get<bool>("enabled")) {
            LOG_I("MQTT", "Reconnecting...");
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
            LOG_W("MQTT", "Not connected, cannot publish");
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