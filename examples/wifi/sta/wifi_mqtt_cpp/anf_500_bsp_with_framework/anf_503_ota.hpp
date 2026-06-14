/**
 * @file anf_503_ota.hpp
 * @brief OTA 空中升级模块 - C++封装
 * 
 * 功能说明：
 * 1. 封装底层 OTA 接口，提供 C++ 风格的 OTA 升级服务
 * 2. 管理 OTA 状态机：空闲(IDLE) -> 启动(STARTING) -> 下载中(DOWNLOADING) -> 验证中(VERIFYING) -> 成功(SUCCESS)/失败(FAILED)
 * 3. 自动响应 MQTT 命令（/cmd/sys/ota）
 * 4. 支持双击按键启动 OTA 升级，单击按键重启系统
 * 5. OTA 升级期间禁用按键操作，防止升级中断
 */

#pragma once

#include "anf.hpp"
#include "anf_ec.hpp"
#include "anf_easyflash.hpp"
#include "anf_501_wifi.hpp"

#include <string>
#include <cstring>
#include <unistd.h>

extern "C" {
    #include "https_fota.h"
    #include "bl616_glb.h"
    #include "FreeRTOS.h"
    #include "task.h"
    extern void bl_sys_reset_por(void);
}

//=============================================================================
// CA 证书（HTTPS需要）
//=============================================================================
static const char OTA_CA_CERT[] =
    "-----BEGIN CERTIFICATE-----\n"
    "MIIDAzCCAeugAwIBAgIUSIynf9c+C4TGvBNrpOGW0EsWKRUwDQYJKoZIhvcNAQEL\n"
    "BQAwETEPMA0GA1UEAwwGTXlDQV8xMB4XDTI0MDUyMzAxNTIzOFoXDTI1MDUyMzAx\n"
    "NTIzOFowETEPMA0GA1UEAwwGTXlDQV8xMIIBIjANBgkqhkiG9w0BAQEFAAOCAQ8A\n"
    "MIIBCgKCAQEAj7Xp94L7VLyo6m4AdvKIa1pOjZQUzPnfgkAJhdHmupIMhdx8/L/i\n"
    "Yn55tZhPOzk7S+CYuYoH1Bx/tvmP+HJ9J8qeNOPm+QbiYNUSJcs2vXkKMFgiSqh4\n"
    "zE6B80+clSSR0de80s7td0PTL9k/emQSu+mV1q2JrXyhcP6/fumt1TzrmTb2SxiB\n"
    "rMQh76v8NfV0a0Y78QDd+S0JIhJ27S610DCSnl+B1pgI8sMuwtSSNOyNYFbym2PO\n"
    "LYUYaN9Lup7i2pxPi/p/tIwBq3mbs01JawBMFArTkidxIK+xkf4NVUT1weurw+s8\n"
    "3yC+pomUtvKpCNxdgSslnCxNhoUYxxCrawIDAQABo1MwUTAdBgNVHQ4EFgQUz1kI\n"
    "khTZxHjVYlOk16H7v57pJCowHwYDVR0jBBgwFoAUz1kIkhTZxHjVYlOk16H7v57p\n"
    "JCowDwYDVR0TAQH/BAUwAwEB/zANBgkqhkiG9w0BAQsFAAOCAQEASyul5PoQ8V0M\n"
    "+lKOCxeL8qbYTTLJzcIGcN7FQzTWHYqfmdlc+9IZ7mHk1RR+fxNll3EpHaqA/U9J\n"
    "bRUiBIzsMRWaCl0g3NCcZOILQ/hfgh6TgFyo5bOUKNOjBKGrV4/mnOOyPvPc5n/H\n"
    "BW3LjqmfE2CFeUruXutOPIkY8YDiPRFwCSaNapO4Bc6+kgYQz7dPEWOF0b2IcJ7O\n"
    "vD2JPeKSoUxPs71TUNzGBQx+mbXxULrhFkSs9jRdPUJQpJqaq+SVLLXOU+RsQab0\n"
    "dqud+4N3VgjA1tI/Oi23sF4xMotaWH4VrWIxuu0O8I3GYx+ZhFyhRa33ma7JxZtu\n"
    "VlA0gHsH5Q==\n"
    "-----END CERTIFICATE-----\n";



//=============================================================================
// OTA 状态枚举
//=============================================================================
enum class OtaState : uint8_t {
    IDLE = 0,           // 空闲状态
    STARTING,           // 正在启动
    DOWNLOADING,        // 正在下载
    VERIFYING,          // 正在验证
    SUCCESS,            // 升级成功
    FAILED              // 升级失败
};

//=============================================================================
// OTA 服务类
//=============================================================================
class OtaService : public Singleton<OtaService> {
private:
    OTAConfig config_;          // OTA 配置
    OtaState state_;            // 当前 OTA 状态
    uint8_t progress_;          // 下载进度 (0-100)
    bool in_progress_;          // 是否正在进行 OTA
    TaskHandle_t ota_task_;     // OTA 任务句柄
    TaskHandle_t event_task_;   // 事件处理任务句柄
    uint32_t start_time_;       // OTA 开始时间（用于超时检测）
    
    /**
     * @brief 私有构造函数（单例模式）
     */
    OtaService() 
        : state_(OtaState::IDLE)
        , progress_(0)
        , in_progress_(false)
        , ota_task_(nullptr)
        , event_task_(nullptr)
        , start_time_(0) {}
    
    /**
     * @brief 私有析构函数
     */
    ~OtaService() { 
        stop();
    }
    
    friend class Singleton<OtaService>;
    
    //=========================================================================
    // 内部方法
    //=========================================================================
    
    /**
     * @brief 打印内存信息
     */
    void printMemoryInfo() {
        size_t free_mem = kfree_size(0);
        if (free_mem < 1024) {
            printf("[系统] 剩余内存: %zu 字节\n", free_mem);
        } else {
            printf("[系统] 剩余内存: %.2f KB\n", free_mem / 1024.0);
        }
    }
    
    /**
     * @brief 设置 OTA 状态
     */
    void setState(OtaState new_state) {
        if (state_ != new_state) {
            OtaState old_state = state_;
            state_ = new_state;
            printf("[OTA] State: %d -> %d\n", (int)old_state, (int)state_);
            publishStateChange(old_state, state_);
        }
    }
    
    /**
     * @brief 设置下载进度
     */
    void setProgress(uint8_t progress) {
        if (progress_ != progress) {
            progress_ = progress;
            printf("[OTA] Progress: %d%%\n", progress_);
            publishProgress(progress_);
        }
    }
    
    /**
     * @brief 发布事件
     */
    void publishEvent(const char* event) {
        AnyCustomData data(event);
        ec_pub("ota.event", nullptr, data);
    }
    
    /**
     * @brief 发布事件（带数据）
     */
    void publishEvent(const char* event, const std::string& data) {
        AnyCustomData evt(event, data);
        ec_pub("ota.event", nullptr, evt);
    }
    
    /**
     * @brief 发布状态变更事件
     */
    void publishStateChange(OtaState old_state, OtaState new_state) {
        AnyCustomData data((uint8_t)old_state, (uint8_t)new_state);
        ec_pub("ota.state", nullptr, data);
    }
    
    /**
     * @brief 发布进度事件
     */
    void publishProgress(uint8_t progress) {
        AnyCustomData data(progress);
        ec_pub("ota.progress", nullptr, data);
    }
    
    /**
     * @brief OTA 状态回调（静态）
     */
    static void onOtaStatusCallback(void *arg, https_fota_status_t event) {
        auto* self = static_cast<OtaService*>(arg);
        if (self) {
            self->handleOtaStatus(event);
        }
    }
    
    /**
     * @brief 处理 OTA 状态回调
     */
    void handleOtaStatus(https_fota_status_t event) {
        printf("[OTA] Event: %d\n", event);
        
        switch (event) {
            case HTTPS_FOTA_START:
                printf("[OTA] OTA started\n");
                setState(OtaState::DOWNLOADING);
                setProgress(0);
                start_time_ = xTaskGetTickCount();
                break;
                
            case HTTPS_FOTA_SERVER_CONNECTE_FAIL:
                printf("[OTA] Server connect failed\n");
                setState(OtaState::FAILED);
                in_progress_ = false;
                publishEvent("server_connect_fail");
                break;
                
            case HTTPS_FOTA_PROCESS_TRANSFER:
                // 超时检测（60秒）
                if ((xTaskGetTickCount() - start_time_) > pdMS_TO_TICKS(60000)) {
                    printf("[OTA] Download timeout!\n");
                    setState(OtaState::FAILED);
                    in_progress_ = false;
                    publishEvent("timeout");
                }
                break;
                
            case HTTPS_FOTA_TRANSFER_FINISH:
                printf("[OTA] Download finished\n");
                setState(OtaState::VERIFYING);
                break;
                
            case HTTPS_FOTA_IMAGE_VERIFY:
                printf("[OTA] Verifying firmware\n");
                break;
                
            case HTTPS_FOTA_IMAGE_VERIFY_FAIL:
                printf("[OTA] Verify failed\n");
                setState(OtaState::FAILED);
                in_progress_ = false;
                publishEvent("verify_fail");
                break;
                
            case HTTPS_FOTA_SUCCESS:
                printf("[OTA] OTA success!\n");
                setState(OtaState::SUCCESS);
                setProgress(100);
                publishEvent("success");
                
                vTaskDelay(pdMS_TO_TICKS(200));
                
                if (config_.isAutoReboot()) {
                    printf("[OTA] Rebooting system...\n");
                    bl_sys_reset_por();
                }
                break;
                
            case HTTPS_FOTA_ABORT:
                printf("[OTA] OTA aborted\n");
                setState(OtaState::FAILED);
                in_progress_ = false;
                publishEvent("abort");
                break;
                
            default:
                break;
        }
    }
    
    /**
     * @brief OTA 升级任务
     */
    static void otaTask(void* param) {
        auto* self = static_cast<OtaService*>(param);
        self->executeOta();
        self->ota_task_ = nullptr;
        vTaskDelete(NULL);
    }
    
    /**
     * @brief 执行 OTA 升级
     */
    void executeOta() {
        std::string url = config_.getUrl();
        
        printf("[OTA] Task started\n");
        printMemoryInfo();
        
        if (url.empty()) {
            printf("[OTA] URL is empty\n");
            setState(OtaState::FAILED);
            in_progress_ = false;
            publishEvent("failed");
            return;
        }
        
        printf("[OTA] URL: %s\n", url.c_str());
        
        // 配置 OTA 参数
        struct https_fota_config fota_config = {0};
        fota_config.callback = onOtaStatusCallback;
        fota_config.user_arg = this;
        
        // 判断是否是 HTTPS
        if (url.find("https://") == 0) {
            fota_config.ca_pem = OTA_CA_CERT;
            fota_config.ca_len = sizeof(OTA_CA_CERT);
            printf("[OTA] Using HTTPS protocol\n");
        } else {
            fota_config.ca_pem = NULL;
            fota_config.ca_len = 0;
            printf("[OTA] Using HTTP protocol\n");
        }
        
        printf("[OTA] Starting upgrade...\n");
        int ret = https_fota(url.c_str(), &fota_config);
        
        if (ret < 0) {
            printf("[OTA] Upgrade failed: %d\n", ret);
            setState(OtaState::FAILED);
            publishEvent("failed");
            
            switch(ret) {
                case -1:
                    printf("[OTA] General error\n");
                    break;
                case -2:
                    printf("[OTA] Connection failed - check network\n");
                    break;
                case -3:
                    printf("[OTA] Download failed\n");
                    break;
                case -4:
                    printf("[OTA] Verify failed\n");
                    break;
                default:
                    printf("[OTA] Unknown error\n");
                    break;
            }
            in_progress_ = false;
        } else {
            printf("[OTA] Upgrade completed successfully\n");
        }
        
        if (state_ != OtaState::SUCCESS) {
            setState(OtaState::IDLE);
        }
        progress_ = 0;
        in_progress_ = false;
        
        printMemoryInfo();
    }
    
public:
    //=========================================================================
    // 公共接口
    //=========================================================================
    
    /**
     * @brief 初始化 OTA 服务
     */
    void init() {
        printf("[OTA] Initializing OTA service...\n");
        
        // 加载配置
        config_.loadFromFlash();
        printf("[OTA] Config loaded: enabled=%d, url=%s, auto_reboot=%d\n",
               config_.isEnabled(), config_.getUrl().c_str(), config_.isAutoReboot());
        
        printMemoryInfo();
        
        // 创建事件处理任务
        xTaskCreate([](void* param) {
            auto* self = (OtaService*)param;
            
            // 订阅 MQTT 消息：OTA 命令
            ec_sub("mqtt.message", [self](void* sender, const AnyCustomData& data) {
                std::string topic = data.get<std::string>(0);
                std::string message = data.get<std::string>(1);
                
                if (topic.find("/cmd/sys/ota") != std::string::npos) {
                    printf("[OTA] Received OTA command from MQTT\n");
                    
                    std::string url = message;
                    if (url.empty()) {
                        url = self->config_.getUrl();
                    }
                    
                    if (!url.empty() && !self->in_progress_) {
                        self->start(url);
                    } else if (self->in_progress_) {
                        printf("[OTA] OTA already in progress\n");
                    } else {
                        printf("[OTA] No URL provided\n");
                    }
                }
            });
            
            // 订阅按键事件：单击重启，双击启动 OTA
            ec_sub("key.event", [self](void* sender, const KeyEventData& data) {
                // OTA 进行中，忽略所有按键操作
                if (self->in_progress_) {
                    printf("[OTA] OTA in progress, ignore key event\n");
                    return;
                }
                
                if (data.event_type == "click") {
                    vTaskDelay(pdMS_TO_TICKS(200));
                    bl_sys_reset_por();
                } else if (data.click_count == 2) {
                    printf("[OTA] Double click detected, starting OTA\n");
                    self->start();
                }
            });
            
            vTaskDelete(NULL);
        }, "ota_evt", 4096, this, 10, &event_task_);
        
        printf("[OTA] C++ OTA service initialized\n");
    }
    
    /**
     * @brief 启动 OTA 升级（使用配置中的 URL）
     * @return 0=成功，负数=失败
     */
    int start() {
        return start(config_.getUrl());
    }
    
    /**
     * @brief 启动 OTA 升级（使用指定 URL）
     * @param url 固件下载地址
     * @return 0=成功，负数=失败
     */
    int start(const std::string& url) {
        if (!config_.isEnabled()) {
            printf("[OTA] OTA is disabled\n");
            return -1;
        }
        
        if (in_progress_) {
            printf("[OTA] OTA already in progress\n");
            return -2;
        }
        
        if (url.empty()) {
            printf("[OTA] URL is empty\n");
            return -3;
        }
        
        if (!WifiService::GetInstance()->isConnected()) {
            printf("[OTA] WiFi not connected, cannot start OTA\n");
            return -4;
        }
        
        printf("[OTA] Starting OTA with URL: %s\n", url.c_str());
        
        in_progress_ = true;
        setState(OtaState::STARTING);
        setProgress(0);
        publishEvent("start", url);
        
        if (xTaskCreate(otaTask, "ota_task", 8192, this, 5, &ota_task_) != pdPASS) {
            printf("[OTA] Failed to create OTA task\n");
            in_progress_ = false;
            setState(OtaState::IDLE);
            return -5;
        }
        
        printf("[OTA] OTA task created\n");
        return 0;
    }
    
    /**
     * @brief 停止 OTA 升级
     * @return 0=成功，负数=失败
     */
    int stop() {
        if (!in_progress_) {
            return -1;
        }
        
        printf("[OTA] Stopping OTA...\n");
        in_progress_ = false;
        
        if (ota_task_ != nullptr) {
            vTaskDelay(pdMS_TO_TICKS(100));
            ota_task_ = nullptr;
        }
        
        setState(OtaState::IDLE);
        publishEvent("stopped");
        
        return 0;
    }
    
    /**
     * @brief 获取当前 OTA 状态
     */
    OtaState getState() const { return state_; }
    
    /**
     * @brief 获取下载进度
     */
    uint8_t getProgress() const { return progress_; }
    
    /**
     * @brief 检查是否正在进行 OTA
     */
    bool isBusy() const { return in_progress_; }
    
    /**
     * @brief 获取配置对象
     */
    OTAConfig& getConfig() { return config_; }
    
    /**
     * @brief 保存配置到 Flash
     */
    void saveConfig() { config_.saveToFlash(); }
    
    /**
     * @brief 从 Flash 加载配置
     */
    void loadConfig() { config_.loadFromFlash(); }
};