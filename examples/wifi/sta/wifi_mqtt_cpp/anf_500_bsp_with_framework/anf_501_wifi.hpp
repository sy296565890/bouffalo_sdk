#pragma once

#include "anf_easyflash.hpp"
#include "anf_ec.hpp"
#include "anf_log.hpp"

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
        LOG_I("WIFI", "Connecting to: %s", ssid.c_str());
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
        
        LOG_I("WIFI", "Auto connect task started");
        vTaskDelay(pdMS_TO_TICKS(500));
        
        if (self->config_.get<bool>("enabled") == true && !self->config_start_mode_) {
            self->doConnect(self->config_.get<std::string>("ssid"), 
                            self->config_.get<std::string>("password"));
        } else {
            LOG_W("WIFI", "No valid config or in config mode");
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
        LOG_I("WIFI", "Initializing...");
        
        // 加载保存的配置
        config_.loadFromFlash();
        
        LOG_I("WIFI", "Config loaded: enabled=%d, ssid=%s", 
              config_.get<bool>("enabled"), config_.get<std::string>("ssid").c_str());
        
        // 注册事件过滤器
        async_register_event_filter(EV_WIFI, wifiEventHandler, this);
        
        // 启动 WiFi 固件任务
        xTaskCreate(startFirmwareTask, "wifi_fw", 4096, this, 10, nullptr);
        
        LOG_I("WIFI", "Initialization started");
    }
    
    void destroy() {
        if (auto_connect_task_) {
            vTaskDelete(auto_connect_task_);
            auto_connect_task_ = nullptr;
        }
        state_ = WifiState::DISCONNECTED;
        config_start_mode_ = false;
        LOG_I("WIFI", "Destroyed");
    }
    
    // ========== 配置管理 ==========
    
    WifiConfig& getConfig() {
        return config_;
    }
    
    void saveConfig() {
        config_.saveToFlash();
        LOG_I("WIFI", "Config saved");
    }
    
    void loadConfig() {
        config_.loadFromFlash();
        LOG_I("WIFI", "Config loaded");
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
        LOG_I("WIFI", "Disconnecting...");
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
        LOG_I("WIFI", "Config start mode: %s", enable ? "ON" : "OFF");
        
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
        LOG_D("WIFI", "Raw event: %u", code);
        LOG_D("WIFI", "CODE_WIFI_ON_INIT_DONE = %u", CODE_WIFI_ON_INIT_DONE);
        publishEvent(code);
        
        switch (code) {
            case CODE_WIFI_ON_INIT_DONE:
                LOG_I("WIFI", "Init done");
                wifi_mgmr_task_start();
                LOG_I("WIFI", "wifi_mgmr_task_start called");
                break;
                
            case CODE_WIFI_ON_MGMR_DONE:
                LOG_I("WIFI", "MGMR done");
                if (config_.get<bool>("enabled") == true && !config_start_mode_) {
                    startAutoConnect();
                }
                break;
                
            case CODE_WIFI_ON_SCAN_DONE:
                break;
                
            case CODE_WIFI_ON_CONNECTED:
                LOG_I("WIFI", "Connected to AP");
                setState(WifiState::CONNECTED);
                break;
                
            case CODE_WIFI_ON_GOT_IP:
                if (!config_start_mode_) {
                    LOG_I("WIFI", "Got IP address");
                    setState(WifiState::GOT_IP);
                }
                break;
                
            case CODE_WIFI_ON_DISCONNECT:
                LOG_W("WIFI", "Disconnected");
                setState(WifiState::DISCONNECTED);
                
                if (config_.get<bool>("enabled") == true && !config_start_mode_) {
                    LOG_I("WIFI", "Auto reconnecting...");
                    startAutoConnect();
                }
                break;
                
            case CODE_WIFI_ON_AP_STARTED:
                LOG_I("WIFI", "AP mode started");
                break;
                
            case CODE_WIFI_ON_AP_STOPPED:
                LOG_I("WIFI", "AP mode stopped");
                break;
                
            default:
                LOG_W("WIFI", "Unknown event code: %u", code);
                break;
        }
    }
    
    static void startFirmwareTask(void* param) {
        (void)param;
        
        LOG_I("WIFI", "Starting firmware...");
        wifi_task_create();
        
        LOG_I("WIFI", "Starting fhost...");
        fhost_init();
        
        LOG_I("WIFI", "Firmware started");
        vTaskDelete(NULL);
    }
};