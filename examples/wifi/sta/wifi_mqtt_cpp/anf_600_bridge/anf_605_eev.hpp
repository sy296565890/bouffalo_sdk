/**
 * @file EevService.hpp
 * @brief 电子膨胀阀(EEV)服务类 - 极简版
 * @version 3.0
 * 
 * @description 封装28BYJ-48 + ULN2003步进电机驱动
 *              极简设计：只提供步数调节，不记录位置
 * 
 * 硬件连接：
 *   BL602/616 GPIO27 -> ULN2003 IN1 -> 28BYJ-48 线圈 A+
 *   BL602/616 GPIO30 -> ULN2003 IN2 -> 28BYJ-48 线圈 A-
 *   BL602/616 GPIO3  -> ULN2003 IN3 -> 28BYJ-48 线圈 B+
 *   BL602/616 GPIO28 -> ULN2003 IN4 -> 28BYJ-48 线圈 B-
 */

#pragma once

#include "anf.hpp"
#include "anf_def.hpp"
#include "anf_ec.hpp"

extern "C" {
    #include "bflb_gpio.h"
    #include "bflb_mtimer.h"
    #include "FreeRTOS.h"
    #include "task.h"
}

// ==================== 引脚定义 ====================
#define EEV_STEP_PIN1        27
#define EEV_STEP_PIN2        30
#define EEV_STEP_PIN3        3
#define EEV_STEP_PIN4        28

// ==================== 运动方向 ====================
#define EEV_DIR_OPEN         0
#define EEV_DIR_CLOSE        1

// ==================== 参数配置 ====================
#define EEV_STEP_DELAY_MS    3
#define EEV_MOTION_TASK_STACK_SIZE  256
#define EEV_MOTION_TASK_PRIORITY    5

// ==================== EEV 服务类 ====================
class EevService : public Singleton<EevService> {
    friend class Singleton<EevService>;
private:
    bool initialized_;
    bool running_;
    
    // GPIO 资源
    struct bflb_device_s* gpio_dev_;
    
    // 任务句柄
    TaskHandle_t motion_task_;
    
    // 步进状态
    uint8_t step_index_;
    int pending_steps_;         // 待执行的步数（正=开大，负=关小）
    bool stop_requested_;
    
    // 8拍步进序列
    static const uint8_t STEP_SEQ[8];
    
    // ==================== 私有方法 ====================
    
    EevService()
        : initialized_(false)
        , running_(false)
        , gpio_dev_(nullptr)
        , motion_task_(nullptr)
        , step_index_(0)
        , pending_steps_(0)
        , stop_requested_(false) {}
    
    ~EevService() {
        destroy();
    }
    
    // ==================== GPIO 操作 ====================
    
    void setPin(uint8_t pin, uint8_t value) {
        if (value) {
            bflb_gpio_set(gpio_dev_, (uint8_t)pin);
        } else {
            bflb_gpio_reset(gpio_dev_, (uint8_t)pin);
        }
    }
    
    void setPins(uint8_t pattern) {
        setPin(EEV_STEP_PIN1, (pattern & 0b0001) ? 1 : 0);
        setPin(EEV_STEP_PIN2, (pattern & 0b0010) ? 1 : 0);
        setPin(EEV_STEP_PIN3, (pattern & 0b0100) ? 1 : 0);
        setPin(EEV_STEP_PIN4, (pattern & 0b1000) ? 1 : 0);
    }
    
    void step(uint8_t direction) {
        if (direction == EEV_DIR_OPEN) {
            step_index_ = (step_index_ + 1) & 0x07;
        } else {
            step_index_ = (step_index_ - 1) & 0x07;
        }
        setPins(STEP_SEQ[step_index_]);
    }
    
    void stopMotor() {
        setPins(0);
    }
    
    void delayMs(uint32_t ms) {
        bflb_mtimer_delay_ms(ms);
    }
    
    // ==================== 运动执行（阻塞）====================
    
    void runSteps(int steps, uint8_t direction) {
        if (steps == 0) return;
        
        const char* dir_name = (direction == EEV_DIR_OPEN) ? "OPEN" : "CLOSE";
        
        printf("[EEV] Running %d steps %s\n", steps, dir_name);
        
        for (int i = 0; i < steps; i++) {
            if (stop_requested_) {
                printf("[EEV] Stopped at step %d/%d\n", i, steps);
                break;
            }
            step(direction);
            delayMs(EEV_STEP_DELAY_MS);
        }
        
        stopMotor();
        printf("[EEV] Motion complete\n");
    }
    
    // ==================== 运动任务 ====================
    
    static void motionTask(void* param) {
        auto* self = static_cast<EevService*>(param);
        
        if (!self) {
            printf("[EEV] ERROR: self is NULL!\n");
            vTaskDelete(NULL);
            return;
        }
        
        printf("[EEV] Motion task started\n");
        
        while (1) {
            // 等待有任务
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            
            if (self->stop_requested_) {
                self->stop_requested_ = false;
                self->pending_steps_ = 0;
                continue;
            }
            
            // 获取待执行的步数
            int steps = self->pending_steps_;
            self->pending_steps_ = 0;
            
            if (steps > 0) {
                self->runSteps(steps, EEV_DIR_OPEN);
            } else if (steps < 0) {
                self->runSteps(-steps, EEV_DIR_CLOSE);
            }
        }
    }
    
public:
    void init() {
        if (initialized_) {
            printf("[EEV] Already initialized\n");
            return;
        }
        
        printf("[EEV] Initializing...\n");
        
        // 获取 GPIO 设备
        gpio_dev_ = bflb_device_get_by_name("gpio");
        if (!gpio_dev_) {
            printf("[EEV] ERROR: GPIO device not found\n");
            return;
        }
        
        // 初始化 GPIO 引脚
        bflb_gpio_init(gpio_dev_, (uint8_t)EEV_STEP_PIN1, GPIO_OUTPUT);
        bflb_gpio_init(gpio_dev_, (uint8_t)EEV_STEP_PIN2, GPIO_OUTPUT);
        bflb_gpio_init(gpio_dev_, (uint8_t)EEV_STEP_PIN3, GPIO_OUTPUT);
        bflb_gpio_init(gpio_dev_, (uint8_t)EEV_STEP_PIN4, GPIO_OUTPUT);
        
        stopMotor();
        
        // 创建运动任务
        if (xTaskCreate(motionTask, "eev_motion",
                        EEV_MOTION_TASK_STACK_SIZE, this,
                        EEV_MOTION_TASK_PRIORITY, &motion_task_) != pdPASS) {
            printf("[EEV] ERROR: Failed to create motion task\n");
            return;
        }
        
        initialized_ = true;
        running_ = true;
        printf("[EEV] Initialization complete\n");
    }
    
    void destroy() {
        if (!initialized_) {
            return;
        }
        
        initialized_ = false;
        running_ = false;
        
        // 紧急停止
        stop_requested_ = true;
        stopMotor();
        
        if (motion_task_) {
            // 唤醒任务以便退出
            xTaskNotifyGive(motion_task_);
            vTaskDelay(pdMS_TO_TICKS(100));
            vTaskDelete(motion_task_);
            motion_task_ = nullptr;
        }
        
        printf("[EEV] Destroyed\n");
    }
    
    bool isRunning() const { return running_; }
    
    /**
     * @brief 调节步数（异步非阻塞）
     * 
     * @param steps 步数（正数=开大，负数=关小，0=立即停止）
     * @return 0=成功，负数=失败
     * 
     * @example 
     *   EevService::instance().move(100);   // 开大100步
     *   EevService::instance().move(-50);   // 关小50步
     *   EevService::instance().move(0);     // 紧急停止
     */
    int move(int steps) {
        if (!initialized_) {
            printf("[EEV] Not initialized\n");
            return -1;
        }
        
        if (steps == 0) {
            // 紧急停止
            printf("[EEV] Emergency stop\n");
            stop_requested_ = true;
            stopMotor();
            pending_steps_ = 0;
            if (motion_task_) {
                xTaskNotifyGive(motion_task_);  // 唤醒任务处理停止
            }
            return 0;
        }
        
        // 设置待执行的步数
        pending_steps_ = steps;
        
        // 唤醒运动任务
        if (motion_task_) {
            xTaskNotifyGive(motion_task_);
        }
        
        return 0;
    }
    
    /**
     * @brief 获取当前步进索引
     */
    uint8_t getStepIndex() const {
        return step_index_;
    }
};

// 静态成员初始化
const uint8_t EevService::STEP_SEQ[8] = {
    0b0001,  // A+
    0b0011,  // A+ B+
    0b0010,  // B+
    0b0110,  // B+ A-
    0b0100,  // A-
    0b1100,  // A- B-
    0b1000,  // B-
    0b1001,  // B- A+
};

/*
为啥电子膨胀阀一般是512步  八拍一圈是4096

好问题！这是因为**电子膨胀阀用的不是28BYJ-48这种玩具步进电机**。

---

**本质区别：**

| 类型 | 28BYJ-48 | 电子膨胀阀专用电机 |
|------|----------|-------------------|
| 步距角 | 5.625°（64步/圈） | **7.5°**（48步/圈）或更大 |
| 减速比 | **1:64** 齿轮减速 | **无减速**（直驱）或很小减速比 |
| 总步数/圈 | 4096步（8拍） | **48~576步**（取决于驱动模式） |
| 特点 | 自锁、大力矩、慢 | 响应快、精度高、无需自锁 |

---

**电子膨胀阀的常见规格：**

1. **直驱式**：步距角 7.5°，8拍驱动 = 48步/圈
2. **小减速比**：比如 1:10.67，48步 × 10.67 ≈ **512步/圈**
3. **其他规格**：480步、576步、640步也常见

---

**所以：**

你说的512步是**电子膨胀阀专用的步进电机**，它设计成512步走完整个行程（而不是一圈），直接驱动阀针，不需要28BYJ-48那种大减速比。

如果你的项目是控制真实电子膨胀阀，建议：
1. 确认你用的电机实际参数
2. 将 `move()` 的步数范围适配到阀的行程（比如0~512）
3. 步进延时可以调小（比如1-2ms），响应更快

需要我根据实际电子膨胀阀参数调整代码吗？
*/