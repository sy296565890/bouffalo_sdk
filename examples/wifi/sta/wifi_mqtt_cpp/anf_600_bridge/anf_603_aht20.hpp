/**
 * @file AHT20Service.hpp
 * @brief AHT20 温湿度传感器服务类 - 精简双缓冲无锁版
 */

#pragma once

#include "anf.hpp"

extern "C" {
    #include "bflb_i2c.h"
    #include "bflb_gpio.h"
    #include "FreeRTOS.h"
    #include "task.h"
    #include "semphr.h"
}

class AHT20Service : public Singleton<AHT20Service> {
public:
    int init() {
        return start();
    }

    int stop() {
        running_ = false;
        for (int i = 0; i < 50 && task_; i++) {
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        return 0;
    }

    Aht20Data getData() {
        Aht20Data data{};
        auto* buf = read_ptr_;
        if (!buf || !buf->ready) return data;
        data = buf->data;
        return data.valid ? data : Aht20Data{};
    }
    
    bool isReady() const { return ready_; }

private:
    AHT20Service() = default;
    ~AHT20Service() { stop(); }
    friend class Singleton<AHT20Service>;

    static constexpr uint8_t I2C_ADDR = 0x38;
    static constexpr uint8_t SCL_PIN = 0;
    static constexpr uint8_t SDA_PIN = 1;
    static constexpr uint16_t INTERVAL_MS = 10000;
    static constexpr uint16_t I2C_FREQ_KHZ = 400;
    
    static constexpr uint8_t CMD_TRIGGER = 0xAC;
    static constexpr uint8_t CMD_INIT = 0xBE;
    static constexpr uint8_t CMD_SOFTRESET = 0xBA;

    struct Buffer { Aht20Data data; bool ready = false; };
    
    bflb_device_s* i2c_dev_ = nullptr;
    SemaphoreHandle_t i2c_mutex_ = nullptr;
    TaskHandle_t task_ = nullptr;
    Buffer buffers_[2]{};
    Buffer* volatile read_ptr_ = nullptr;
    bool running_ = false;
    bool ready_ = false;
    uint32_t success_ = 0;
    uint32_t fail_ = 0;

    int start() {
        if (running_) return 0;
        
        success_ = 0;
        fail_ = 0;
        ready_ = false;
        read_ptr_ = nullptr;
        
        if (xTaskCreate(taskEntry, "aht20", 4096, this, 10, &task_) != pdPASS) {
            printf("[AHT20] 创建任务失败\n");
            return -1;
        }
        return 0;
    }

    static void taskEntry(void* param) {
        static_cast<AHT20Service*>(param)->taskMain();
    }

    void taskMain() {
        i2c_mutex_ = xSemaphoreCreateMutex();
        
        if (i2cInit() != 0 || sensorInit() != 0) {
            printf("[AHT20] 初始化失败\n");
            goto cleanup;
        }
        
        running_ = true;
        
        while (running_) {
            Aht20Data data;
            if (readRaw(data) == 0) {
                success_++;
                bufferUpdate(data);
                // printf("[AHT20] T:%.1f°C H:%.1f%%\n", data.temperature, data.humidity);
            } else {
                fail_++;
                if (fail_ % 3 == 0) sensorInit();
            }
            
            for (int i = 0; i < INTERVAL_MS / 100 && running_; i++) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
        }
        
    cleanup:
        if (i2c_mutex_) vSemaphoreDelete(i2c_mutex_);
        running_ = false;
        task_ = nullptr;
        vTaskDelete(nullptr);
    }

    int i2cInit() {
        auto* gpio = bflb_device_get_by_name("gpio");
        bflb_gpio_init(gpio, SDA_PIN, GPIO_FUNC_I2C0 | GPIO_ALTERNATE | GPIO_PULLUP | GPIO_SMT_EN | GPIO_DRV_1);
        bflb_gpio_init(gpio, SCL_PIN, GPIO_FUNC_I2C0 | GPIO_ALTERNATE | GPIO_PULLUP | GPIO_SMT_EN | GPIO_DRV_1);
        
        i2c_dev_ = bflb_device_get_by_name("i2c0");
        bflb_i2c_init(i2c_dev_, I2C_FREQ_KHZ * 1000);
        vTaskDelay(pdMS_TO_TICKS(10));
        return 0;
    }

    int sensorInit() {
        uint8_t cmd = CMD_SOFTRESET;
        bflb_i2c_msg_s msg = {.addr = I2C_ADDR, .flags = 0, .buffer = &cmd, .length = 1};
        bflb_i2c_transfer(i2c_dev_, &msg, 1);
        vTaskDelay(pdMS_TO_TICKS(50));
        
        uint8_t init_cmd[3] = {CMD_INIT, 0x08, 0x00};
        msg.buffer = init_cmd;
        msg.length = 3;
        bflb_i2c_transfer(i2c_dev_, &msg, 1);
        vTaskDelay(pdMS_TO_TICKS(20));
        return 0;
    }

    int readRaw(Aht20Data& data) {
        data = Aht20Data{};
        data.timestamp = xTaskGetTickCount() * portTICK_PERIOD_MS;
        
        if (xSemaphoreTake(i2c_mutex_, pdMS_TO_TICKS(100)) != pdTRUE) return -1;
        
        uint8_t trigger[3] = {CMD_TRIGGER, 0x33, 0x00};
        bflb_i2c_msg_s msg = {.addr = I2C_ADDR, .flags = 0, .buffer = trigger, .length = 3};
        bflb_i2c_transfer(i2c_dev_, &msg, 1);
        xSemaphoreGive(i2c_mutex_);
        
        vTaskDelay(pdMS_TO_TICKS(80));
        
        xSemaphoreTake(i2c_mutex_, pdMS_TO_TICKS(100));
        uint8_t raw[6];
        msg.flags = I2C_M_READ;
        msg.buffer = raw;
        msg.length = 6;
        int ret = bflb_i2c_transfer(i2c_dev_, &msg, 1);
        xSemaphoreGive(i2c_mutex_);
        
        if (ret != 0 || (raw[0] & 0x01)) return -1;
        
        uint32_t rh = ((uint32_t)raw[1] << 12) | ((uint32_t)raw[2] << 4) | (raw[3] >> 4);
        uint32_t t = ((uint32_t)(raw[3] & 0x0F) << 16) | ((uint32_t)raw[4] << 8) | raw[5];
        
        data.humidity = (float)rh / 1048576.0f * 100.0f;
        data.temperature = (float)t / 1048576.0f * 200.0f - 50.0f;
        data.valid = (data.temperature > -150 && data.temperature < 300) && 
                     (data.humidity >= 0 && data.humidity <= 110);
        
        return data.valid ? 0 : -1;
    }

    void bufferUpdate(const Aht20Data& data) {
        auto* write_buf = &buffers_[0];
        write_buf->data = data;
        write_buf->ready = true;
        __asm__ volatile ("fence" ::: "memory");
        read_ptr_ = write_buf;
        ready_ = true;
    }
};