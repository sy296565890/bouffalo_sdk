/**
 * @file anf_502_blufi.hpp
 * @brief BluFi 蓝牙配网模块 - C++封装
 * 
 * 功能说明：
 * 1. 封装底层 C 接口，提供 C++ 风格的 BluFi 配网服务
 * 2. 管理配网状态机：空闲(IDLE) -> 激活(ACTIVE) -> 蓝牙已连接(CONNECTED) -> 配网完成(CONFIG_DONE)
 * 3. 自动响应按键事件（长按3秒启动配网）
 * 4. 监听 WiFi 事件，WiFi 连接成功后自动完成配网
 */

#pragma once

#include "anf.hpp"
#include "anf_ec.hpp"
#include "anf_easyflash.hpp"
#include "anf_501_wifi.hpp"
#include "anf_502_blufi.h"

#include <string>

/**
 * @brief BluFi 配网状态枚举
 */
enum class BluFiState : uint8_t {
    IDLE = 0,           // 空闲状态，未启动配网
    ACTIVE,             // 配网已激活，BLE 广播中
    CONNECTED,          // 手机 BLE 已连接
    CONFIG_DONE         // WiFi 配置已完成
};

/**
 * @brief BluFi 配网服务类
 * 
 * 使用流程：
 * 1. 调用 init() 初始化（自动注册事件监听）
 * 2. 长按按键自动调用 start() 启动配网
 * 3. 手机通过 BLE 发送 SSID 和密码
 * 4. 设备自动连接 WiFi
 * 5. WiFi 连接成功后自动完成配网并停止 BLE 服务
 */
class BluFiService : public Singleton<BluFiService> {
private:
    BluFiState state_;              // 当前配网状态
    WifiConfig temp_config_;        // 临时存储从手机接收的 WiFi 配置
    bool wifi_connected_;           // WiFi 是否已连接成功
    TaskHandle_t event_task_;       // 事件处理任务句柄
    
    /**
     * @brief 私有构造函数（单例模式）
     * 注册 C 层回调函数
     */
    BluFiService() 
        : state_(BluFiState::IDLE)
        , wifi_connected_(false)
        , event_task_(nullptr)
    {
        // 注册 C 层回调，将 C++ 对象指针作为 user_data 传递
        anf_blufi_set_wifi_config_callback(onWifiConfigReceivedStatic, this);
        anf_blufi_set_connected_callback(onConnectedStatic, this);
        anf_blufi_set_disconnected_callback(onDisconnectedStatic, this);
    }
    
    /**
     * @brief 私有析构函数
     */
    ~BluFiService() { 
        stop();
        anf_blufi_set_wifi_config_callback(NULL, NULL);
        anf_blufi_set_connected_callback(NULL, NULL);
        anf_blufi_set_disconnected_callback(NULL, NULL);
    }
    
    friend class Singleton<BluFiService>;
    
    /**
     * @brief 设置配网状态
     * @param new_state 新状态
     */
    void setState(BluFiState new_state) {
        if (state_ != new_state) {
            state_ = new_state;
            printf("[BluFi] State: %d\n", (int)state_);
        }
    }
    
    // ==================== C 层静态回调函数（转发到成员函数） ====================
    
    /**
     * @brief WiFi 配置接收回调（静态转发）
     */
    static void onWifiConfigReceivedStatic(const char* ssid, const char* password, void* user_data) {
        auto* self = static_cast<BluFiService*>(user_data);
        if (self) {
            self->onWifiConfigReceived(ssid, password);
        }
    }
    
    /**
     * @brief BLE 连接成功回调（静态转发）
     */
    static void onConnectedStatic(void* user_data) {
        auto* self = static_cast<BluFiService*>(user_data);
        if (self) {
            self->onConnected();
        }
    }
    
    /**
     * @brief BLE 断开连接回调（静态转发）
     */
    static void onDisconnectedStatic(void* user_data) {
        auto* self = static_cast<BluFiService*>(user_data);
        if (self) {
            self->onDisconnected();
        }
    }
    
public:
    /**
     * @brief 初始化 BluFi 服务
     * 
     * 注册事件监听：
     * - key.event：长按按键启动配网
     * - wifi.event：WiFi 连接成功后完成配网
     */
    void init() {
        anf_blufi_init();
        
        // 创建事件处理任务（避免在 ISR 中直接处理）
        xTaskCreate([](void* param) {
            auto* self = (BluFiService*)param;
            
            // 订阅按键事件：长按3秒启动配网
            ec_sub("key.event", [self](void* sender, const KeyEventData& data) {
                if (data.event_type == "long_press" && data.press_duration >= 3000) {
                    printf("[BluFi] Long press detected, state=%d\n", (int)self->getState());
                    // IDLE 状态或配网完成后都支持重新配网
                    if (self->getState() == BluFiState::IDLE || 
                        self->getState() == BluFiState::CONFIG_DONE) {
                        self->start();
                    }
                    // // 如果配网已激活，可在此处理停止逻辑（如长按取消）
                    // else if (self->getState() == BluFiState::ACTIVE) {
                    //     self->stop();
                    // }
                }
            });
            
            // 订阅 WiFi 事件：code=7 表示已获取 IP 地址
            ec_sub("wifi.event", [self](void* sender, const AnyCustomData& data) {
                uint32_t code = data.get<uint32_t>(0);
                if (code == 7) {
                    self->onWifiConnected();
                }
            });
            
            vTaskDelete(NULL);
        }, "blufi_evt", 4096, this, 10, &event_task_);
        
        printf("[BluFi] C++ wrapper initialized\n");
    }
    
    /**
     * @brief 启动 BluFi 配网
     * @return 0=成功, -1=WiFi已配置无需配网, -2=配网已激活
     */
    int start() {
        if (state_ != BluFiState::IDLE && state_ != BluFiState::CONFIG_DONE) {
            printf("[BluFi] Cannot start, current state=%d\n", (int)state_);
            return -2;
        }
        
        // 重新启动配网时，重置 WiFi 配置状态
        anf_blufi_reset_config();
        
        setState(BluFiState::ACTIVE);
        
        // 关键：在独立任务中调用 C 层启动，避免在 timer/中断上下文中执行蓝牙 HCI 命令
        xTaskCreate([](void* param) {
            auto* self = (BluFiService*)param;
            printf("[BluFi] Starting BluFi from task\n");
            int ret = anf_blufi_start();
            if (ret != 0) {
                printf("[BluFi] anf_blufi_start failed: %d\n", ret);
                self->setState(BluFiState::IDLE);
            }
            vTaskDelete(NULL);
        }, "blufi_start", 2048, this, 10, NULL);
        
        return 0;
    }
    
    /**
     * @brief 停止 BluFi 配网
     */
    void stop() {
        if (state_ == BluFiState::IDLE) return;
        anf_blufi_stop();                               // 停止 BLE 广播
        setState(BluFiState::IDLE);
    }
    
    /**
     * @brief BLE 连接成功回调
     */
    void onConnected() {
        setState(BluFiState::CONNECTED);
        printf("[BluFi] Device connected\n");
    }
    
    /**
     * @brief BLE 断开连接回调
     */
    void onDisconnected() {
        printf("[BluFi] Device disconnected, state=%d\n", (int)state_);
        // 如果已经配网成功完成（CONFIG_DONE）或者已经主动停止（IDLE），不要再改变状态
        if (state_ == BluFiState::CONFIG_DONE) {
            printf("[BluFi] WiFi already configured, staying in CONFIG_DONE\n");
            anf_blufi_stop();
        } 
        else if (state_ == BluFiState::IDLE) {
            printf("[BluFi] Already stopped, ignoring disconnect event\n");
            // 什么都不做，保持 IDLE
        }
        else {
            // 只有在 ACTIVE 或 CONNECTED 状态下断开，才回退到 ACTIVE
            setState(BluFiState::ACTIVE);
        }
    }
    
    /**
     * @brief 接收 WiFi 配置（从手机通过 BLE 发送）
     * @param ssid WiFi 名称
     * @param password WiFi 密码
     */
    void onWifiConfigReceived(const std::string& ssid, const std::string& password) {
        temp_config_.set("ssid", ssid);
        temp_config_.set("password", password);
        printf("[BluFi] WiFi config received: %s\n", ssid.c_str());
    }
    
    /**
     * @brief WiFi 连接成功回调
     * 
     * 流程：
     * 1. 检查是否有待配置的 WiFi 信息
     * 2. 检查当前状态是否为 ACTIVE（仅在配网激活状态下处理）
     * 3. 保存 WiFi 配置到 Flash
     * 4. 标记状态为 CONFIG_DONE
     * 5. 调用 C 层报告配网成功
     * 6. 延迟后停止 BLE 服务（让手机有机会收到成功报告）
     */
    void onWifiConnected() {
        printf("[BluFi] WiFi connected, state=%d\n", (int)state_);
        // 检查1：是否有待配置的 WiFi 信息
        if (temp_config_.get<std::string>("ssid").empty()) {
            printf("[BluFi] No pending WiFi config, skip\n");
            return;
        }
        
        // 检查2：仅在配网激活状态下处理（关键！防止重复处理）
        if (state_ != BluFiState::ACTIVE && state_ != BluFiState::CONNECTED) {
            printf("[BluFi] Invalid state (state=%d), skip onWifiConnected\n", (int)state_);
            return;
        }
        
        printf("[BluFi] WiFi connected! Saving config...\n");
        
        // 保存 WiFi 配置到 Flash（如果需要持久化）
        // temp_config_.saveToFlash();
        
        wifi_connected_ = true;
        setState(BluFiState::CONFIG_DONE);
        
        // 在任务上下文中调用，避免在回调中直接调用
        xTaskCreate([](void* param) {
            auto* self = (BluFiService*)param;
            printf("[BluFi] Sending wifi report from task\n");
            // 调用 C 层发送配网成功报告给手机    
            anf_blufi_on_wifi_connected();            
            // 延迟500ms后停止 BLE，确保手机收到成功报告
            vTaskDelay(pdMS_TO_TICKS(500));
            self->stop();
            // 发布配网完成事件（通知上层业务）
            // ec_pub("wifi_config_ok", nullptr, AnyCustomData());
            vTaskDelete(NULL);
        }, "send_report", 2048, this, 5, NULL);
    }
        
    /**
     * @brief 获取当前配网状态
     */
    BluFiState getState() const { return state_; }
};
/*

**工作流程：**
1. 首次配网：IDLE → 长按 → ACTIVE → 配网 → CONFIG_DONE → BLE停止
2. 再次配网：CONFIG_DONE → 长按 → 重置配置 → ACTIVE → 重新配网
3. 重置函数清除所有缓存的SSID/密码和配置标志
*/