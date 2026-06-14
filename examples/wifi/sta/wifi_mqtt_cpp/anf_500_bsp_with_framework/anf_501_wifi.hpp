#pragma once

#include "anf_easyflash.hpp"
#include "anf_ec.hpp"

extern "C" {
    #include "wifi_mgmr_ext.h"
    #include "fhost.h"
    #include "async_event.h"
    #include "FreeRTOS.h"
    #include "task.h"
}

// ==================== 类型定义 ====================
enum class WifiState : uint8_t {
    DISCONNECTED = 0,
    CONNECTING,      // 连接中
    CONNECTED,       // 已连接（未获取IP）
    GOT_IP           // 已获取IP
};

// ==================== WiFi 服务类 ====================
class WifiService : public Singleton<WifiService> {
private:
    WifiConfig config_;
    WifiState state_;
    TaskHandle_t auto_connect_task_;
    bool config_start_mode_;  // 配网模式（配网期间不自动连接）
    
    WifiService() 
        : state_(WifiState::DISCONNECTED)
        , auto_connect_task_(nullptr)
        , config_start_mode_(false) 
    {}
    
    ~WifiService() {
        destroy();
    }
    
    friend class Singleton<WifiService>;
    
    // ========== 内部方法 ==========
    
    void publishEvent(uint32_t code) {
        AnyCustomData data(code);
        ec_pub("wifi.event", nullptr, data);
    }
    
    void publishStateChange(WifiState old_state, WifiState new_state) {
        AnyCustomData data(old_state, new_state);
        ec_pub("wifi.state", nullptr, data);
    }
    
    void setState(WifiState new_state) {
        if (state_ != new_state) {
            WifiState old_state = state_;
            state_ = new_state;
            publishStateChange(old_state, state_);
        }
    }
    
    // 执行连接
    int doConnect(const std::string& ssid, const std::string& password) {
        printf("[WIFI] Connecting to: %s\n", ssid.c_str());
        setState(WifiState::CONNECTING);
        
        wifi_mgmr_sta_connect_params_t params = {0};
        strncpy((char*)params.ssid, ssid.c_str(), sizeof(params.ssid) - 1);
        params.ssid_len = ssid.length();
        strncpy((char*)params.key, password.c_str(), sizeof(params.key) - 1);
        params.key_len = password.length();
        params.use_dhcp = 1;
        
        return wifi_mgmr_sta_connect(&params);
    }
    
    // 自动连接任务
    static void autoConnectTask(void* param) {
        auto* self = static_cast<WifiService*>(param);
        
        printf("[WIFI] Auto connect task started\n");
        vTaskDelay(pdMS_TO_TICKS(500));
        
        if (self->config_.get<bool>("enabled") == true && !self->config_start_mode_) {
            self->doConnect(self->config_.get<std::string>("ssid"), 
                            self->config_.get<std::string>("password"));
        } else {
            printf("[WIFI] No valid config or in config mode\n");
        }
        
        self->auto_connect_task_ = nullptr;
        vTaskDelete(NULL);
    }
    
    void startAutoConnect() {
        if (auto_connect_task_ == nullptr && !config_start_mode_ && config_.get<bool>("enabled")) {
            xTaskCreate(autoConnectTask, "wifi_auto", 2048, this, 5, &auto_connect_task_);
        }
    }
    
public:
    // ========== 初始化 ==========
    
    void init() {
        printf("[WIFI] Initializing...\n");
        
        // 加载保存的配置
        config_.loadFromFlash();
        
        printf("[WIFI] Config loaded: enabled=%d, ssid=%s\n", 
               config_.get<bool>("enabled"), config_.get<std::string>("ssid").c_str());
        
        // 注册事件过滤器
        async_register_event_filter(EV_WIFI, wifiEventHandler, this);
        
        // 启动 WiFi 固件任务
        xTaskCreate(startFirmwareTask, "wifi_fw", 4096, this, 10, nullptr);
        
        printf("[WIFI] Initialization started\n");
    }
    
    void destroy() {
        if (auto_connect_task_) {
            vTaskDelete(auto_connect_task_);
            auto_connect_task_ = nullptr;
        }
        state_ = WifiState::DISCONNECTED;
        config_start_mode_ = false;
        printf("[WIFI] Destroyed\n");
    }
    
    // ========== 配置管理 ==========
    
    WifiConfig& getConfig() {
        return config_;
    }
    
    void saveConfig() {
        config_.saveToFlash();
        printf("[WIFI] Config saved\n");
    }
    
    void loadConfig() {
        config_.loadFromFlash();
        printf("[WIFI] Config loaded\n");
    }
    
    // ========== 连接控制 ==========
    
    int wifiConnect(const std::string& ssid, const std::string& password) {
        // 保存到配置
        config_.set("ssid", ssid);
        config_.set("password", password);
        config_.set("enabled", true);
        config_.saveToFlash();
        
        return doConnect(ssid, password);
    }
    
    int wifiDisconnect() {
        printf("[WIFI] Disconnecting...\n");
        return 0;// wifi_mgmr_sta_disconnect();
    }
    
    void wifiReconnect() {
        if (config_.get<bool>("enabled") == true && !config_start_mode_) {
            startAutoConnect();
        }
    }
    
    // ========== 状态查询 ==========
    
    WifiState getState() const {
        return state_;
    }
    
    std::string getSSID() const {
        if (state_ != WifiState::DISCONNECTED) {
            return config_.get<std::string>("ssid");
        }
        return "";
    }

    // const char* getSSID() const {
    //     if (state_ != WifiState::DISCONNECTED) {
    //         return config_.get<std::string>("ssid").c_str();
    //     }
    //     return nullptr;
    // }
    
    bool isConnected() const {
        return state_ == WifiState::GOT_IP;
    }
    
    bool isConnecting() const {
        return state_ == WifiState::CONNECTING;
    }
    
    // ========== 配网模式 ==========
    
    void setConfigStartMode(bool enable) {
        config_start_mode_ = enable;
        printf("[WIFI] Config start mode: %s\n", enable ? "ON" : "OFF");
        
        // 退出配网模式后尝试自动连接
        if (!enable && config_.get<bool>("enabled") == true) {
            startAutoConnect();
        }
    }
    
    bool isConfigStartMode() const {
        return config_start_mode_;
    }
    
    // ========== 静态事件处理 ==========
    
    static void wifiEventHandler(async_input_event_t ev, void* priv) {
        auto* self = static_cast<WifiService*>(priv);
        self->handleWifiEvent(ev);
    }
    
    void handleWifiEvent(async_input_event_t ev) {
        uint32_t code = ev->code;
        
        // 发布原始事件
        printf("[WIFI] Raw event: %u\n", code);
        printf("[WIFI] CODE_WIFI_ON_INIT_DONE = %u\n", CODE_WIFI_ON_INIT_DONE);
        publishEvent(code);
        
        switch (code) {
            case CODE_WIFI_ON_INIT_DONE:
                printf("[WIFI] Init done\n");
                wifi_mgmr_task_start();
                printf("[WIFI] wifi_mgmr_task_start called\n");
                break;
                
            case CODE_WIFI_ON_MGMR_DONE:
                printf("[WIFI] MGMR done\n");
                if (config_.get<bool>("enabled") == true && !config_start_mode_) {
                    startAutoConnect();
                }
                break;
                
            case CODE_WIFI_ON_SCAN_DONE:
                break;
                
            case CODE_WIFI_ON_CONNECTED:
                printf("[WIFI] Connected to AP\n");
                setState(WifiState::CONNECTED);
                break;
                
            case CODE_WIFI_ON_GOT_IP:
                if (!config_start_mode_) {
                    printf("[WIFI] Got IP address\n");
                    setState(WifiState::GOT_IP);
                }
                break;
                
            case CODE_WIFI_ON_DISCONNECT:
                printf("[WIFI] Disconnected\n");
                setState(WifiState::DISCONNECTED);
                
                if (config_.get<bool>("enabled") == true && !config_start_mode_) {
                    printf("[WIFI] Auto reconnecting...\n");
                    startAutoConnect();
                }
                break;
                
            case CODE_WIFI_ON_AP_STARTED:
                printf("[WIFI] AP mode started\n");
                break;
                
            case CODE_WIFI_ON_AP_STOPPED:
                printf("[WIFI] AP mode stopped\n");
                break;
                
            default:
                printf("[WIFI] Unknown event code: %u\n", code);
                break;
        }
    }
    
    static void startFirmwareTask(void* param) {
        (void)param;
        
        printf("[WIFI] Starting firmware...\n");
        wifi_task_create();
        
        printf("[WIFI] Starting fhost...\n");
        fhost_init();
        
        printf("[WIFI] Firmware started\n");
        vTaskDelete(NULL);
    }
};