#pragma once

extern "C" {
    #include <stdio.h>
    #include "bflb_mtd.h"
    #include <string.h>
    #include "FreeRTOS.h"
    #include "task.h"
    #include "timers.h"
    #include "bflb_gpio.h"
    // #include "bflb_mtimer.h"
}

#include "anf_def.hpp"
#include <vector>

// ==================== 按键配置 ====================
#define BUTTON_ACTIVE_LEVEL         0
#define BUTTON_LONG_PRESS_TIME      800
#define BUTTON_CLICK_INTERVAL       300
#define BUTTON_SCAN_PERIOD_MS       10
#define BUTTON_MAX_CLICKS           5
#define MAX_BUTTONS                 8
#define MAX_KEY_NAME_LEN            16   // 按键名称最大长度

// ==================== 按键状态机 ====================
typedef enum {
    KEY_STATE_RELEASED,
    KEY_STATE_PRESSED,
    KEY_STATE_LONG_PRESS_WAIT
} KeyState;

// ==================== 按键检测器结构体 ====================
typedef struct {
    char key_name[MAX_KEY_NAME_LEN];  // 按键名称（固定数组）
    uint8_t pin;
    KeyState state;
    uint32_t press_time;
    uint32_t release_time;
    uint8_t click_count;
    uint8_t last_click_count;
    uint8_t long_press_ready;
    struct bflb_device_s* gpio_dev;
} KeyDetector;

// ==================== 按键服务类 ====================
class App_201_KeyService : public Singleton<App_201_KeyService>
{
    // Logger logger;
    std::vector<KeyDetector> m_buttons;
    TimerHandle_t m_scan_timer;
    const char* m_sender = "KeyService";
    
    // 读取按键引脚状态
    int key_read_pin(KeyDetector* btn)
    {
        if (!btn->gpio_dev) return 1;
        return bflb_gpio_read(btn->gpio_dev, btn->pin);
    }
    
    // 发布按键事件
    void publish_key_event(KeyDetector* btn, const std::string event_type, 
                           uint8_t click_count = 0, uint32_t press_duration = 0)
    {
        // 构建事件数据
        // KeyEventData data(event_type, click_count, press_duration);
        // 或者更高效地使用移动构造
        
        ec_pub("key.event", (void*)m_sender, KeyEventData{event_type, click_count, press_duration});
        // AnyCustomData data(event_type, click_count, press_duration);
        // ec_pub("key.AnyCustomDataV1", nullptr, data);
        // char buf[128];
        // snprintf(buf, sizeof(buf), "{\"type\":\"%s\",\"clicks\":%d,\"duration\":%d}",
        //          event_type.c_str(), click_count, press_duration);
        // ec_pub("key.AnyCustomDataV2", nullptr, std::string(buf));
        // AnyCustomDataCopy dataCopy(event_type, click_count, press_duration);
        // ec_pub("key.AnyCustomDataV3", nullptr, dataCopy);

        // EventArgs args("key", data);
        // ec_pub("key", (void*)m_sender, args);
        
        // // 发布特定按键事件：key_{name}
        // char topic[MAX_KEY_NAME_LEN + 8];
        // snprintf(topic, sizeof(topic), "key_%s", btn->key_name);
        // ec_pub(topic, (void*)m_sender, args);
        
        // // 日志输出
        // if (event_type == "click") {
        //     // logger.info("Key [%s]: click", btn->key_name);
        // } else if (event_type == "long_press") {
        //     // logger.info("Key [%s]: long press, duration=%d ms", btn->key_name, press_duration);
        // } else if (event_type == "n_click") {
        //     // logger.info("Key [%s]: %d-click", btn->key_name, click_count);
        // }
    }
    
    // 静态定时器回调
    static void button_scan_callback(TimerHandle_t xTimer)
    {
        App_201_KeyService* instance = (App_201_KeyService*)pvTimerGetTimerID(xTimer);
        if (instance) {
            instance->scan_all_buttons();
        }
    }
    
    // 扫描所有按键
    void scan_all_buttons(void)
    {
        static uint32_t last_time = 0;
        uint32_t current_time = xTaskGetTickCount() * portTICK_PERIOD_MS;
        
        if (last_time > current_time) {
            last_time = current_time;
        }
        
        for (auto& btn : m_buttons) {
            scan_single_button(&btn, current_time);
        }
        
        last_time = current_time;
    }
    
    // 扫描单个按键
    void scan_single_button(KeyDetector* btn, uint32_t current_time)
    {
        uint8_t current_level = key_read_pin(btn);
        uint8_t is_pressed = (current_level == BUTTON_ACTIVE_LEVEL);
        
        switch (btn->state) {
        case KEY_STATE_RELEASED:
            if (is_pressed) {
                btn->state = KEY_STATE_PRESSED;
                btn->press_time = current_time;
                btn->long_press_ready = 0;
            }
            break;

        case KEY_STATE_PRESSED:
            if (!is_pressed) {
                btn->release_time = current_time;
                uint32_t press_duration = btn->release_time - btn->press_time;
                
                if (press_duration < BUTTON_LONG_PRESS_TIME && !btn->long_press_ready) {
                    btn->click_count++;
                    if (btn->click_count > BUTTON_MAX_CLICKS) {
                        btn->click_count = BUTTON_MAX_CLICKS;
                    }
                    btn->state = KEY_STATE_RELEASED;
                } 
                else if (btn->long_press_ready) {
                    publish_key_event(btn, "long_press", 0, press_duration);
                    btn->click_count = 0;
                    btn->long_press_ready = 0;
                    btn->state = KEY_STATE_RELEASED;
                }
                else {
                    btn->click_count = 0;
                    btn->state = KEY_STATE_RELEASED;
                }
            } else {
                if (!btn->long_press_ready && 
                    (current_time - btn->press_time >= BUTTON_LONG_PRESS_TIME)) {
                    btn->state = KEY_STATE_LONG_PRESS_WAIT;
                    btn->long_press_ready = 1;
                    btn->click_count = 0;
                }
            }
            break;

        case KEY_STATE_LONG_PRESS_WAIT:
            if (!is_pressed) {
                uint32_t press_duration = current_time - btn->press_time;
                publish_key_event(btn, "long_press", 0, press_duration);
                btn->click_count = 0;
                btn->long_press_ready = 0;
                btn->state = KEY_STATE_RELEASED;
            }
            break;
        }
        
        // 处理点击超时
        if (btn->state == KEY_STATE_RELEASED && btn->click_count > 0) {
            if (current_time - btn->release_time >= BUTTON_CLICK_INTERVAL) {
                if (btn->click_count == 1) {
                    publish_key_event(btn, "click");
                } else if (btn->click_count >= 2) {
                    publish_key_event(btn, "n_click", btn->click_count);
                }
                btn->click_count = 0;
            }
        }
    }
    
    // 查找按键
    KeyDetector* find_button(const char* key_name)
    {
        for (auto& btn : m_buttons) {
            if (strcmp(btn.key_name, key_name) == 0) {
                return &btn;
            }
        }
        return nullptr;
    }
    
public:
    App_201_KeyService() 
    {
        m_buttons.reserve(MAX_BUTTONS);
        m_scan_timer = nullptr;
    }
    
    ~App_201_KeyService() 
    {
        stop();
    }
    
    // 添加按键（使用名称）
    int add_key(const char* key_name, int pin)
    {
        // 检查是否已存在相同名称
        if (find_button(key_name)) {
            // logger.error("Key name '%s' already exists", key_name);
            return -1;
        }
        
        // 获取GPIO设备
        auto* gpio_dev = bflb_device_get_by_name("gpio");
        if (!gpio_dev) {
            // logger.error("Failed to get gpio device");
            return -1;
        }
        
        // 初始化GPIO
        bflb_gpio_init(gpio_dev, pin, 
                       GPIO_INPUT | GPIO_PULLUP | GPIO_SMT_EN | GPIO_DRV_0);
        
        // 创建按键实例
        KeyDetector btn;
        strncpy(btn.key_name, key_name, MAX_KEY_NAME_LEN - 1);
        btn.key_name[MAX_KEY_NAME_LEN - 1] = '\0';
        btn.pin = pin;
        btn.gpio_dev = gpio_dev;
        btn.state = KEY_STATE_RELEASED;
        btn.click_count = 0;
        btn.last_click_count = 0;
        btn.long_press_ready = 0;
        
        m_buttons.push_back(btn);
        
        // 如果是第一个按键，创建定时器
        if (m_buttons.size() == 1 && !m_scan_timer) {
            m_scan_timer = xTimerCreate("BtnScanTimer", 
                                        pdMS_TO_TICKS(BUTTON_SCAN_PERIOD_MS), 
                                        pdTRUE,
                                        this,
                                        button_scan_callback);
            
            if (m_scan_timer) {
                xTimerStart(m_scan_timer, 0);
                // logger.info("Button scan timer created");
            } else {
                // logger.error("Failed to create scan timer");
                return -1;
            }
        }
        
        // logger.info("Key added: name='%s', pin=%d, total keys=%d", key_name, pin, (int)m_buttons.size());
        return 0;
    }
    
    // 移除按键
    void remove_key(const char* key_name)
    {
        for (auto it = m_buttons.begin(); it != m_buttons.end(); ++it) {
            if (strcmp(it->key_name, key_name) == 0) {
                m_buttons.erase(it);
                // logger.info("Key removed: name='%s'", key_name);
                break;
            }
        }
        
        if (m_buttons.empty() && m_scan_timer) {
            xTimerStop(m_scan_timer, 0);
            // logger.info("Button scan timer stopped");
        }
    }
    
    // 停止所有按键检测
    void stop(void)
    {
        if (m_scan_timer) {
            xTimerStop(m_scan_timer, 0);
            // logger.info("Key service stopped");
        }
        m_buttons.clear();
    }
    
    // 获取按键数量
    int get_key_count(void)
    {
        return (int)m_buttons.size();
    }
    
    // 检查按键是否存在
    bool has_key(const char* key_name)
    {
        return find_button(key_name) != nullptr;
    }
};

// ==================== 使用示例 ====================
/*
// 初始化按键
App_201_KeyService::get_instance().add_key("power", 20);
App_201_KeyService::get_instance().add_key("volume_up", 21);
App_201_KeyService::get_instance().add_key("volume_down", 22);

// 订阅事件
ec_sub("key_power", [](void* sender, const std::string& data) {
    printf("Power button pressed\n");
});
*/