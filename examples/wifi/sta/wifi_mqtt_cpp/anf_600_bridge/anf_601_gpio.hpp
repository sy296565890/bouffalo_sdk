/**
 * @file GpioService.hpp
 * @brief GPIO 服务类 - 独立版本（不依赖 anf_601_gpio.h）
 */

#pragma once

#include "anf.hpp"
#include "anf_ec.hpp"
#include "anf_easyflash.hpp"

#include <string>
#include <vector>
#include <unordered_map>
#include <functional>

extern "C" {
    #include "bflb_gpio.h"
    #include "bflb_mtd.h"
}

//=============================================================================
// 引脚定义（硬件相关）
//=============================================================================
#define GPIO_PIN_LED1       GPIO_PIN_17
#define GPIO_PIN_BUZZER1    GPIO_PIN_29
#define GPIO_PIN_K1         GPIO_PIN_11
#define GPIO_PIN_K2         GPIO_PIN_12

//=============================================================================
// 设备 ID 定义
//=============================================================================
#define GPIO_DEV_LED1        1
#define GPIO_DEV_BUZZER1     2
#define GPIO_DEV_K1          3
#define GPIO_DEV_K2          4
#define GPIO_DEV_MAX         4

//=============================================================================
// 类型定义
//=============================================================================

/**
 * @brief 设备信息
 */
struct GpioDeviceInfo {
    uint8_t id;
    std::string name;
    std::string desc;
    bool state;
    bool active_high;
    
    GpioDeviceInfo() : id(0), state(false), active_high(false) {}
};

/**
 * @brief GPIO 代理服务类
 */
class GpioService : public Singleton<GpioService> {
private:
    struct protect_record_t {
        uint32_t last_off_time;
        uint32_t last_on_time;
        uint32_t min_interval_sec;
        protect_record_t() : last_off_time(0), last_on_time(0), min_interval_sec(0) {}
    };
    
    struct device_config_t {
        uint8_t pin;
        bool active_high;
        bool state;
        std::string name;
        std::string desc;
    };
    
    device_config_t devices_[GPIO_DEV_MAX] = {
        { GPIO_PIN_LED1,    false, false, "led1",    "LED指示灯" },
        { GPIO_PIN_BUZZER1, true,  false, "buzzer1", "蜂鸣器" },
        { GPIO_PIN_K1,      true,  false, "k1",      "继电器1" },
        { GPIO_PIN_K2,      true,  false, "k2",      "继电器2" }
    };
    
    protect_record_t protect_[GPIO_DEV_MAX + 1];
    struct bflb_device_s* gpio_dev_;
    bool initialized_;
    TaskHandle_t event_task_;
    
    // 回调函数
    using StateCallback = std::function<void(const GpioEventData&)>;
    std::vector<StateCallback> state_callbacks_;
    
    GpioService() 
        : gpio_dev_(nullptr)
        , initialized_(false)
        , event_task_(nullptr) {
        memset(protect_, 0, sizeof(protect_));
    }
    
    ~GpioService() { destroy(); }
    
    friend class Singleton<GpioService>;
    
    uint32_t getTimeSec() {
        return xTaskGetTickCount() * portTICK_PERIOD_MS / 1000;
    }
    
    int levelToState(uint8_t dev_id, int level) {
        return devices_[dev_id - 1].active_high ? (level == 1) : (level == 0);
    }
    
    int stateToLevel(uint8_t dev_id, bool state) {
        return devices_[dev_id - 1].active_high ? (state ? 1 : 0) : (state ? 0 : 1);
    }
    
    void writeHardware(uint8_t dev_id, bool state) {
        int level = stateToLevel(dev_id, state);
        if (level) {
            bflb_gpio_set(gpio_dev_, devices_[dev_id - 1].pin);
        } else {
            bflb_gpio_reset(gpio_dev_, devices_[dev_id - 1].pin);
        }
    }
    
    void publishStateEvent(const std::string& name, bool state, uint8_t dev_id = 0) {
        GpioEventData event(name, state, dev_id);
        ec_pub("gpio.state", this, event);
        
        for (const auto& cb : state_callbacks_) {
            if (cb) cb(event);
        }
    }
    
    int checkProtect(uint8_t dev_id, bool to_on) {
        protect_record_t& p = protect_[dev_id];
        uint32_t now = getTimeSec();
        uint32_t last_time = to_on ? p.last_off_time : p.last_on_time;
        
        if (last_time == 0) return 0;
        
        uint32_t elapsed = now - last_time;
        if (elapsed < p.min_interval_sec) {
            printf("[GpioService] %s 保护中，需等待 %lu 秒\n", 
                   devices_[dev_id - 1].name.c_str(), 
                   p.min_interval_sec - elapsed);
            return -1;
        }
        return 0;
    }
    
    void updateProtect(uint8_t dev_id, bool to_on) {
        protect_record_t& p = protect_[dev_id];
        uint32_t now = getTimeSec();
        
        if (to_on) {
            p.last_on_time = now;
        } else {
            p.last_off_time = now;
        }
    }
    
    int doSetState(uint8_t dev_id, bool state, bool report) {
        if (!initialized_ || dev_id < 1 || dev_id > GPIO_DEV_MAX) return -1;
        if (devices_[dev_id - 1].state == state) return 0;
        
        // if (checkProtect(dev_id, state) != 0) return -2;
        
        writeHardware(dev_id, state);
        devices_[dev_id - 1].state = state;
        updateProtect(dev_id, state);
        
        printf("[GpioService] %s %s\n", 
               devices_[dev_id - 1].name.c_str(), 
               state ? "打开" : "关闭");
        
        if (report) {
            publishStateEvent(devices_[dev_id - 1].name, state, dev_id);
        }
        return 0;
    }
    
public:
    void init() {
        if (initialized_) return;
        
        printf("[GpioService] 正在初始化...\n");
        
        gpio_dev_ = bflb_device_get_by_name("gpio");
        if (!gpio_dev_) {
            printf("[GpioService] 错误: 获取GPIO设备失败\n");
            return;
        }
        
        for (int i = 0; i < GPIO_DEV_MAX; i++) {
            bflb_gpio_init(gpio_dev_, devices_[i].pin, GPIO_OUTPUT);
            writeHardware(i + 1, false);
            devices_[i].state = false;
        }
        
        xTaskCreate([](void* param) {
            auto* self = static_cast<GpioService*>(param);
            ec_sub("mqtt.message", [self](void* sender, const AnyCustomData& data) {
                std::string topic = data.get<std::string>(0);
                std::string payload = data.get<std::string>(1);
                // printf("[GpioService] Received MQTT message: topic=%s, payload=%s\n", topic.c_str(), payload.c_str());
                // [GpioService] Received MQTT message: topic=/m62_a3a7e3b3/cmd/ctrl/led1/toggle, payload=
                const std::string prefix = "/cmd/ctrl/";
                size_t cmd_pos = topic.find(prefix);
                if (cmd_pos == std::string::npos) cmd_pos = topic.find("/cmd/gpio/");
                if (cmd_pos == std::string::npos) return;
                std::string rest = topic.substr(cmd_pos + prefix.length());
                size_t slash_pos = rest.find('/');
                if (slash_pos != std::string::npos) {
                    std::string name = rest.substr(0, slash_pos);
                    std::string action = rest.substr(slash_pos + 1);
                    
                    if (action == "on") self->on(name);
                    else if (action == "off") self->off(name);
                    else if (action == "toggle") self->toggle(name);
                    else if (action == "set" && !payload.empty()) {
                        self->setState(name, payload == "1" || payload == "on");
                    }
                }
            });
            vTaskDelete(NULL);
        }, "gpio_evt", 4096, this, 10, &event_task_);
        
        initialized_ = true;
        printf("[GpioService] 初始化完成，共 %d 个设备\n", GPIO_DEV_MAX);
    }
    
    void destroy() {
        if (!initialized_) return;
        state_callbacks_.clear();
        if (event_task_) vTaskDelete(event_task_);
        initialized_ = false;
    }
    
    // 设备控制
    int on(const std::string& name) {
        for (int i = 0; i < GPIO_DEV_MAX; i++) {
            if (devices_[i].name == name) {
                return doSetState(i + 1, true, true);
            }
        }
        return -1;
    }
    
    int off(const std::string& name) {
        for (int i = 0; i < GPIO_DEV_MAX; i++) {
            if (devices_[i].name == name) {
                return doSetState(i + 1, false, true);
            }
        }
        return -1;
    }
    
    int setState(const std::string& name, bool state) {
        return state ? on(name) : off(name);
    }
    
    int toggle(const std::string& name) {
        for (int i = 0; i < GPIO_DEV_MAX; i++) {
            if (devices_[i].name == name) {
                return doSetState(i + 1, !devices_[i].state, true);
            }
        }
        return -1;
    }
    
    bool isOn(const std::string& name) const {
        for (int i = 0; i < GPIO_DEV_MAX; i++) {
            if (devices_[i].name == name) {
                return devices_[i].state;
            }
        }
        return false;
    }
    
    // 批量操作
    uint32_t getStateMask() const {
        uint32_t mask = 0;
        for (int i = 0; i < GPIO_DEV_MAX; i++) {
            if (devices_[i].state) mask |= (1 << i);
        }
        return mask;
    }
    
    int setMask(uint32_t on_mask, uint32_t off_mask) {
        for (int i = 0; i < GPIO_DEV_MAX; i++) {
            uint32_t bit = (1 << i);
            if (on_mask & bit) doSetState(i + 1, true, true);
            else if (off_mask & bit) doSetState(i + 1, false, true);
        }
        return 0;
    }
    
    int resetAll() {
        for (int i = 0; i < GPIO_DEV_MAX; i++) {
            doSetState(i + 1, false, true);
        }
        return 0;
    }
    
    // 保护功能
    void setMinInterval(const std::string& name, uint32_t sec) {
        for (int i = 0; i < GPIO_DEV_MAX; i++) {
            if (devices_[i].name == name) {
                protect_[i + 1].min_interval_sec = sec;
                break;
            }
        }
    }
    
    // 回调
    size_t onStateChange(StateCallback cb) {
        state_callbacks_.push_back(cb);
        return state_callbacks_.size() - 1;
    }
    
    void printAll() const {
        printf("========== GPIO 设备状态 ==========\n");
        for (const auto& dev : devices_) {
            printf("  %s (%s): %s\n", 
                   dev.name.c_str(), dev.desc.c_str(),
                   dev.state ? "开" : "关");
        }
        printf("===================================\n");
    }
    
    std::vector<GpioDeviceInfo> getDevices() const {
        std::vector<GpioDeviceInfo> result;
        for (const auto& dev : devices_) {
            GpioDeviceInfo info;
            info.id = &dev - devices_ + 1;
            info.name = dev.name;
            info.desc = dev.desc;
            info.state = dev.state;
            info.active_high = dev.active_high;
            result.push_back(info);
        }
        return result;
    }
};

// 全局便捷函数
namespace Gpio {
    inline void init() { GpioService::GetInstance()->init(); }
    inline int on(const std::string& name) { return GpioService::GetInstance()->on(name); }
    inline int off(const std::string& name) { return GpioService::GetInstance()->off(name); }
    inline int toggle(const std::string& name) { return GpioService::GetInstance()->toggle(name); }
    inline bool isOn(const std::string& name) { return GpioService::GetInstance()->isOn(name); }
    inline void printAll() { GpioService::GetInstance()->printAll(); }
}