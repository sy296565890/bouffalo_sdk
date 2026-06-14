/**
 * @file BuzzerService.hpp
 * @brief 蜂鸣器服务类 - 纯通知版（极简无锁）
 * @version 2.0
 * 
 * @description 封装蜂鸣器驱动，支持脉冲/急促/长鸣/音乐等多种报警模式
 *              任务异步执行，新命令直接打断旧命令
 *              使用 TaskNotify 唤醒任务，零额外内存开销
 */

#pragma once

#include "anf.hpp"
#include "anf_def.hpp"
#include "anf_ec.hpp"

extern "C" {
    #include "FreeRTOS.h"
    #include "task.h"
}

#define GPIO_PIN_BUZZER1    GPIO_PIN_29
// ==================== 报警类型定义 ====================
#define BUZZER_ALARM_NONE       0   // 无报警
#define BUZZER_ALARM_PULSE      1   // 脉冲报警（嘀-嘀-嘀）
#define BUZZER_ALARM_URGENT     2   // 急促报警（嘀嘀嘀）
#define BUZZER_ALARM_CONTINUOUS 3   // 长鸣报警
#define BUZZER_ALARM_MUSIC      4   // 音乐报警

// ==================== 命令类型 ====================
#define BUZZER_CMD_STOP         0
#define BUZZER_CMD_PULSE        1
#define BUZZER_CMD_ALARM        2
#define BUZZER_CMD_MUSIC        3

// ==================== 参数配置 ====================
#define BUZZER_TASK_STACK_SIZE      2048
#define BUZZER_TASK_PRIORITY        5

// ==================== 蜂鸣器服务类 ====================
class BuzzerService : public Singleton<BuzzerService> {
    friend class Singleton<BuzzerService>;
    
public:
    enum class AlarmType : uint8_t {
        NONE       = BUZZER_ALARM_NONE,
        PULSE      = BUZZER_ALARM_PULSE,
        URGENT     = BUZZER_ALARM_URGENT,
        CONTINUOUS = BUZZER_ALARM_CONTINUOUS,
        MUSIC      = BUZZER_ALARM_MUSIC,
    };
    
    enum class Song : uint8_t {
        JINGLE_BELLS   = 0,
        HAPPY_BIRTHDAY = 1,
    };
    
private:
    struct bflb_device_s* gpio_dev_;
    bool initialized_;
    
    TaskHandle_t buzzer_task_;
    bool task_running_;
    
    // 命令参数（通知唤醒后读取）
    uint8_t cmd_type_;      // BUZZER_CMD_STOP/PULSE/ALARM/MUSIC
    int cmd_param1_;        // on_ms / alarm_type / song
    int cmd_param2_;        // off_ms / times
    int cmd_param3_;        // 预留
    
    // 铃儿响叮当
    static const uint16_t JINGLE_BELLS[];
    static const uint8_t JINGLE_BELLS_NOTE_COUNT;
    
    // 生日快乐
    static const uint16_t HAPPY_BIRTHDAY[];
    static const uint8_t HAPPY_BIRTHDAY_NOTE_COUNT;
    
    // ==================== 私有方法 ====================
    
    BuzzerService()
        : gpio_dev_(nullptr)
        , initialized_(false)
        , buzzer_task_(nullptr)
        , task_running_(false)
        , cmd_type_(0)
        , cmd_param1_(0)
        , cmd_param2_(0)
        , cmd_param3_(0) {}
    
    ~BuzzerService() {
        destroy();
    }
    
    void setGpio(bool on) {
        if (on) {
            bflb_gpio_set(gpio_dev_, GPIO_PIN_BUZZER1);
        } else {
            bflb_gpio_reset(gpio_dev_, GPIO_PIN_BUZZER1);
        }
    }
    
    /**
     * @brief 发送命令（直接覆盖全局变量 + 通知唤醒）
     */
    void sendCmd(uint8_t type, int p1 = 0, int p2 = 0, int p3 = 0) {
        cmd_type_   = type;
        cmd_param1_ = p1;
        cmd_param2_ = p2;
        cmd_param3_ = p3;
        
        // 唤醒任务
        if (buzzer_task_) {
            xTaskNotifyGive(buzzer_task_);
        }
    }
    
    // ==================== 蜂鸣器任务 ====================
    
    static void buzzerTask(void* param) {
        auto* self = static_cast<BuzzerService*>(param);
        
        if (!self) {
            printf("[Buzzer] ERROR: self is NULL!\n");
            vTaskDelete(NULL);
            return;
        }
        
        printf("[Buzzer] Task started\n");
        
        while (self->task_running_) {
            // 等待通知
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            
            // 先关闭GPIO（新命令打断旧命令）
            self->setGpio(false);
            
            // 读取命令参数
            uint8_t type = self->cmd_type_;
            int p1 = self->cmd_param1_;
            int p2 = self->cmd_param2_;
            
            switch (type) {
                case BUZZER_CMD_STOP:
                    printf("[Buzzer] Stop\n");
                    break;
                    
                case BUZZER_CMD_PULSE:
                    printf("[Buzzer] Pulse: on=%dms off=%dms times=%d\n", p1, p2, self->cmd_param3_);
                    self->executePulse(p1, p2, self->cmd_param3_);
                    break;
                    
                case BUZZER_CMD_ALARM:
                    printf("[Buzzer] Alarm: type=%d times=%d\n", p1, p2);
                    self->executeAlarm(p1, p2);
                    break;
                    
                case BUZZER_CMD_MUSIC:
                    printf("[Buzzer] Music: song=%d times=%d\n", p1, p2);
                    self->executeSong(p1, p2);
                    break;
            }
            
            // 执行完毕，关闭GPIO
            self->setGpio(false);
        }
        
        self->setGpio(false);
        printf("[Buzzer] Task exited\n");
        self->buzzer_task_ = nullptr;
        vTaskDelete(NULL);
    }
    
    /**
     * @brief 延时并检查是否有新命令
     * @return true=被新命令打断, false=延时完成
     */
    bool delayWithCheck(uint32_t ms) {
        const uint32_t chunk_ms = 50;
        uint32_t remaining = ms;
        
        while (remaining > 0 && task_running_) {
            uint32_t wait = (remaining > chunk_ms) ? chunk_ms : remaining;
            vTaskDelay(pdMS_TO_TICKS(wait));
            remaining -= wait;
            
            // 检查是否有新通知
            uint32_t notified = ulTaskNotifyTake(pdFALSE, 0);
            if (notified > 0) {
                return true;  // 被打断
            }
        }
        
        return false;  // 正常完成
    }
    
    // ==================== 执行函数 ====================
    
    void executePulse(int on_ms, int off_ms, int times) {
        for (int i = 0; i < times && task_running_; i++) {
            setGpio(true);
            if (delayWithCheck(on_ms)) return;
            
            setGpio(false);
            if (i < times - 1 && off_ms > 0) {
                if (delayWithCheck(off_ms)) return;
            }
        }
    }
    
    void executeAlarm(uint8_t alarm_type, int times) {
        switch (alarm_type) {
            case BUZZER_ALARM_PULSE:
                for (int i = 0; i < times && task_running_; i++) {
                    setGpio(true);
                    if (delayWithCheck(100)) return;
                    setGpio(false);
                    if (delayWithCheck(200)) return;
                }
                break;
                
            case BUZZER_ALARM_URGENT:
                for (int i = 0; i < times && task_running_; i++) {
                    setGpio(true);
                    if (delayWithCheck(50)) return;
                    setGpio(false);
                    if (delayWithCheck(50)) return;
                }
                break;
                
            case BUZZER_ALARM_CONTINUOUS:
                printf("[Buzzer] Continuous mode\n");
                setGpio(true);
                for (int i = 0; i < 1000000 && task_running_; i++) {
                    if (delayWithCheck(100)) return;
                }
                break;
                
            default:
                printf("[Buzzer] Unknown alarm: %d\n", alarm_type);
                break;
        }
    }
    
    void executeSong(uint8_t song, int times) {
        const uint16_t* notes = nullptr;
        uint8_t note_count = 0;
        
        switch (song) {
            case 0:
                notes = JINGLE_BELLS;
                note_count = JINGLE_BELLS_NOTE_COUNT;
                break;
            case 1:
                notes = HAPPY_BIRTHDAY;
                note_count = HAPPY_BIRTHDAY_NOTE_COUNT;
                break;
            default:
                return;
        }
        
        if (!notes) return;
        
        for (int t = 0; t < times && task_running_; t++) {
            for (int i = 0; i < note_count && task_running_; i++) {
                int on_ms = notes[i * 2];
                int off_ms = notes[i * 2 + 1];
                
                if (on_ms == 0) break;
                
                setGpio(true);
                if (delayWithCheck(on_ms)) return;
                
                setGpio(false);
                if (off_ms > 0) {
                    if (delayWithCheck(off_ms)) return;
                }
            }
            
            if (t < times - 1) {
                if (delayWithCheck(500)) return;
            }
        }
    }
    
public:
    // ==================== 生命周期 ====================
    
    void init() {
        if (initialized_) {
            printf("[Buzzer] Already initialized\n");
            return;
        }
        
        printf("[Buzzer] Initializing...\n");
        gpio_dev_ = bflb_device_get_by_name("gpio");
        if (!gpio_dev_) {
            printf("[GpioService] 错误: 获取GPIO设备失败\n");
            return;
        }
        
        task_running_ = true;
        if (xTaskCreate(buzzerTask, "buzzer_task", BUZZER_TASK_STACK_SIZE,
                        this, BUZZER_TASK_PRIORITY, &buzzer_task_) != pdPASS) {
            printf("[Buzzer] Failed to create task\n");
            return;
        }
        
        initialized_ = true;
        printf("[Buzzer] Initialized\n");
    }
    
    void destroy() {
        if (!initialized_) return;
        
        initialized_ = false;
        task_running_ = false;
        setGpio(false);
        
        // 发送停止命令唤醒任务退出
        sendCmd(BUZZER_CMD_STOP);
        
        vTaskDelay(pdMS_TO_TICKS(100));
        
        if (buzzer_task_) {
            vTaskDelete(buzzer_task_);
            buzzer_task_ = nullptr;
        }
        
        printf("[Buzzer] Destroyed\n");
    }
    
    // ==================== 控制接口 ====================
    
    void stop() {
        sendCmd(BUZZER_CMD_STOP);
    }
    void start(int alarm_type, int times = 5) {        
        switch (alarm_type) {
            case 1: BuzzerService::GetInstance()->start(BuzzerService::AlarmType::PULSE, times); break;
            case 2: BuzzerService::GetInstance()->start(BuzzerService::AlarmType::URGENT, times); break;
            case 3: BuzzerService::GetInstance()->start(BuzzerService::AlarmType::CONTINUOUS, times); break;
            case 4: BuzzerService::GetInstance()->start(BuzzerService::AlarmType::MUSIC, times); break;
            default: break;
        }
    }
    void start(AlarmType alarm_type, int times = 5) {
        if (alarm_type == AlarmType::MUSIC) {
            playJingleBells(times);
            return;
        }
        
        int times_ok = (times >= 999) ? 999999 : 
                       ((times > 0 && times < 999) ? times : 5);
        
        sendCmd(BUZZER_CMD_ALARM, (uint8_t)alarm_type, times_ok);
    }
    
    void startPulse(int on_ms, int off_ms, int times) {
        sendCmd(BUZZER_CMD_PULSE, on_ms, off_ms, times);
    }
    
    void playSong(Song song, int times = 1) {
        sendCmd(BUZZER_CMD_MUSIC, (uint8_t)song, times);
    }
    
    void playJingleBells(int times = 1) {
        playSong(Song::JINGLE_BELLS, times);
    }
    
    void playHappyBirthday(int times = 1) {
        playSong(Song::HAPPY_BIRTHDAY, times);
    }
    
    bool isInitialized() const { return initialized_; }
};

// ==================== 静态成员初始化 ====================

const uint16_t BuzzerService::JINGLE_BELLS[] = {
    100, 30, 100, 30, 200, 50,   // 叮叮当, 叮叮当
    100, 30, 100, 30, 200, 50,   // 铃儿响叮当
    80, 30, 80, 30, 80, 30,      // 我们滑雪多快乐
    100, 30, 200, 0,             // 坐在雪橇上
};

const uint8_t BuzzerService::JINGLE_BELLS_NOTE_COUNT = 
    sizeof(BuzzerService::JINGLE_BELLS) / sizeof(BuzzerService::JINGLE_BELLS[0]) / 2;

const uint16_t BuzzerService::HAPPY_BIRTHDAY[] = {
    100, 30, 100, 30, 200, 50,   // Happy Birthday to You
    100, 30, 200, 50, 200, 100,  // Happy Birthday to You
    100, 30, 250, 50, 150, 30,   // Happy Birthday Dear XXX
    100, 30, 200, 50, 100, 30, 200, 0,  // Happy Birthday to You
};

const uint8_t BuzzerService::HAPPY_BIRTHDAY_NOTE_COUNT = 
    sizeof(BuzzerService::HAPPY_BIRTHDAY) / sizeof(BuzzerService::HAPPY_BIRTHDAY[0]) / 2;