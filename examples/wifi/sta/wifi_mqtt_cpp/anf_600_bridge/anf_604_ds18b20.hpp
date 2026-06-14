/**
 * @file DS18B20Service.hpp
 * @brief DS18B20 温度传感器服务类 - 无锁版本
 */

#pragma once

#include "anf.hpp"
#include "anf_def.hpp"
#include "anf_ec.hpp"

extern "C" {
    #include "bflb_gpio.h"
    #include "bflb_mtd.h"
    #include "bflb_mtimer.h"
    #include "FreeRTOS.h"
    #include "task.h"
}

// ==================== 默认配置 ====================
#define DS18B20_DEFAULT_GPIO_PIN        15
#define DS18B20_DEFAULT_INTERVAL_MS     10000

// ==================== DS18B20 服务类 ====================
class DS18B20Service : public Singleton<DS18B20Service> {
    friend class Singleton<DS18B20Service>;
private:
    DS18B20Data data_;
    bool initialized_;
    bool running_;
    
    // GPIO 资源
    bflb_device_s* gpio_dev_;
    int gpio_pin_;
    
    // 任务句柄
    TaskHandle_t sensor_task_;
    
    // 搜索状态
    uint8_t last_discrepancy_;
    uint8_t last_family_discrepancy_;
    uint8_t last_device_flag_;
    
    // ==================== 私有方法 ====================
    
    DS18B20Service()
        : initialized_(false)
        , running_(false)
        , gpio_dev_(nullptr)
        , gpio_pin_(DS18B20_DEFAULT_GPIO_PIN)
        , sensor_task_(nullptr)
        , last_discrepancy_(0)
        , last_family_discrepancy_(0)
        , last_device_flag_(0) {}
    
    ~DS18B20Service() {
        destroy();
    }    
    
    void publishDataUpdate() {
        AnyCustomData data(data_.toJson());
        ec_pub("ds18b20.data", nullptr, data);
    }
    
    // ==================== GPIO 操作 ====================
    void setOutput() { 
        bflb_gpio_init(gpio_dev_, (uint8_t)gpio_pin_, GPIO_OUTPUT); 
    }
    
    void setInput() { 
        bflb_gpio_init(gpio_dev_, (uint8_t)gpio_pin_, GPIO_INPUT | GPIO_PULLUP); 
    }
    
    void writeLow() { 
        bflb_gpio_reset(gpio_dev_, (uint8_t)gpio_pin_); 
    }
    
    void writeHigh() { 
        bflb_gpio_set(gpio_dev_, (uint8_t)gpio_pin_); 
    }
    
    uint8_t readPin() { 
        return bflb_gpio_read(gpio_dev_, (uint8_t)gpio_pin_); 
    }
    
    void delayUs(uint32_t us) { 
        bflb_mtimer_delay_us(us); 
    }
    
    // ==================== 1-Wire 协议 ====================
    bool reset() {
        taskENTER_CRITICAL();
        setOutput();
        writeLow();
        delayUs(480);
        setInput();
        delayUs(70);
        uint8_t presence = !readPin();
        delayUs(410);
        taskEXIT_CRITICAL();
        return presence;
    }
    
    void writeBit(uint8_t bit) {
        taskENTER_CRITICAL();
        setOutput();
        writeLow();
        delayUs(2);
        if (bit) {
            setInput();
            delayUs(60);
        } else {
            delayUs(60);
            setInput();
        }
        taskEXIT_CRITICAL();
    }
    
    uint8_t readBit() {
        taskENTER_CRITICAL();
        setOutput();
        writeLow();
        delayUs(2);
        setInput();
        delayUs(10);
        uint8_t bit = readPin();
        delayUs(50);
        taskEXIT_CRITICAL();
        return bit;
    }
    
    void writeByte(uint8_t data) {
        for (int i = 0; i < 8; i++) {
            writeBit(data & 0x01);
            data >>= 1;
        }
    }
    
    uint8_t readByte() {
        uint8_t data = 0;
        for (int i = 0; i < 8; i++) {
            if (readBit()) data |= (1 << i);
        }
        return data;
    }
    
    // ==================== CRC8 ====================
    uint8_t crc8(const uint8_t* data, uint8_t len) {
        uint8_t crc = 0;
        while (len--) {
            uint8_t inbyte = *data++;
            for (uint8_t i = 8; i; i--) {
                uint8_t mix = (crc ^ inbyte) & 0x01;
                crc >>= 1;
                if (mix) crc ^= 0x8C;
                inbyte >>= 1;
            }
        }
        return crc;
    }
    
    // ==================== Search ROM ====================
    void resetSearch() {
        last_discrepancy_ = 0;
        last_family_discrepancy_ = 0;
        last_device_flag_ = 0;
    }
    
    bool search(uint8_t* rom) {
        uint8_t id_bit_number = 1;
        uint8_t last_zero = 0;
        uint8_t rom_byte_number = 0;
        uint8_t rom_byte_mask = 1;
        
        if (last_device_flag_) {
            resetSearch();
            return false;
        }
        
        if (!reset()) {
            resetSearch();
            return false;
        }
        
        writeByte(0xF0);  // SEARCH ROM
        
        do {
            uint8_t id_bit = readBit();
            uint8_t cmp_id_bit = readBit();
            uint8_t search_direction;
            
            if (id_bit == 1 && cmp_id_bit == 1) break;
            
            if (id_bit != cmp_id_bit) {
                search_direction = id_bit;
            } else {
                if (id_bit_number < last_discrepancy_) {
                    search_direction = (rom[rom_byte_number] & rom_byte_mask) ? 1 : 0;
                } else {
                    search_direction = (id_bit_number == last_discrepancy_) ? 1 : 0;
                }
                
                if (search_direction == 0) {
                    last_zero = id_bit_number;
                    if (last_zero < 9) last_family_discrepancy_ = last_zero;
                }
            }
            
            if (search_direction) {
                rom[rom_byte_number] |= rom_byte_mask;
            } else {
                rom[rom_byte_number] &= ~rom_byte_mask;
            }
            
            writeBit(search_direction);
            
            id_bit_number++;
            rom_byte_mask <<= 1;
            if (rom_byte_mask == 0) {
                rom_byte_number++;
                rom_byte_mask = 1;
            }
        } while (rom_byte_number < 8);
        
        if (id_bit_number >= 65) {
            last_discrepancy_ = last_zero;
            if (last_discrepancy_ == 0) last_device_flag_ = 1;
            return true;
        }
        return false;
    }
    
    // ==================== 扫描传感器 ====================
    uint8_t scanSensors() {
        uint8_t rom[8];
        uint8_t count = 0;
        DS18B20SensorData found[DS18B20Data::MAX_SENSORS];
        resetSearch();
        
        while (count < DS18B20Data::MAX_SENSORS) {
            if (!search(rom)) break;
            
            if (rom[0] != 0x28) continue;
            if (crc8(rom, 7) != rom[7]) continue;
            
            bool exists = false;
            for (int i = 0; i < count; i++) {
                if (memcmp(found[i].rom, rom, 8) == 0) {
                    exists = true;
                    break;
                }
            }
            
            if (!exists) {
                found[count].setRom(rom);
                count++;
            }
        }
        
        if (count > 0) {
            data_.sensors.clear();
            for (int i = 0; i < count; i++) {
                data_.sensors.push_back(found[i]);
            }
            printf("[DS18B20] Found %d sensors\n", count);
        }
        
        return count;
    }
    
    // ==================== 读取温度 ====================
    float readTemperature(const uint8_t* rom) {
        uint8_t sp[9];
        
        for (int attempt = 0; attempt < 3; attempt++) {
            if (!reset()) continue;
            
            writeByte(0x55);  // MATCH ROM
            for (int i = 0; i < 8; i++) writeByte(rom[i]);
            writeByte(0x44);  // CONVERT T
            
            vTaskDelay(pdMS_TO_TICKS(750));
            
            if (!reset()) continue;
            
            writeByte(0x55);  // MATCH ROM
            for (int i = 0; i < 8; i++) writeByte(rom[i]);
            writeByte(0xBE);  // READ SCRATCHPAD
            for (int i = 0; i < 9; i++) sp[i] = readByte();
            
            if (crc8(sp, 8) != sp[8]) continue;
            
            int16_t raw = (sp[1] << 8) | sp[0];
            float temp = raw * 0.0625f;
            if (temp >= -55.0f && temp <= 125.0f) return temp;
        }
        
        return -999.0f;
    }
    
    // ==================== 读取所有传感器 ====================
    void readAllSensors() {
        if (data_.sensors.empty()) {
            return;
        }
        
        uint32_t now = xTaskGetTickCount();
        
        for (size_t i = 0; i < data_.sensors.size(); i++) {
            float temp = readTemperature(data_.sensors[i].rom);
            data_.sensors[i].temperature = temp;
            data_.sensors[i].valid = (temp > -100.0f && temp < 150.0f);
            data_.sensors[i].timestamp = now;
        }
        
        data_.last_update = now;
        publishDataUpdate();
    }
    
    // ==================== 任务函数 ====================
    static void sensorTask(void* param) {
        auto* self = static_cast<DS18B20Service*>(param);
        
        if (!self) {
            printf("[DS18B20] ERROR: self is NULL!\n");
            vTaskDelete(NULL);
            return;
        }
        
        vTaskDelay(pdMS_TO_TICKS(1000));
        
        // 获取 GPIO 设备
        self->gpio_dev_ = bflb_device_get_by_name("gpio");
        if (!self->gpio_dev_) {
            printf("[DS18B20] ERROR: GPIO device not found\n");
            self->sensor_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        // 分步初始化 GPIO 引脚
        printf("[DS18B20] Configuring GPIO pin %d\n", self->gpio_pin_);
        
        // 先设置为输出模式并拉低
        bflb_gpio_init(self->gpio_dev_, (uint8_t)self->gpio_pin_, GPIO_OUTPUT);
        bflb_gpio_reset(self->gpio_dev_, (uint8_t)self->gpio_pin_);
        vTaskDelay(pdMS_TO_TICKS(10));
        
        // 再设置为输入模式，启用内部上拉
        bflb_gpio_init(self->gpio_dev_, (uint8_t)self->gpio_pin_, GPIO_INPUT | GPIO_PULLUP);
        vTaskDelay(pdMS_TO_TICKS(10));
        
        // 检查总线
        bool bus_ok = false;
        for (int i = 0; i < 3; i++) {
            if (self->reset()) {
                bus_ok = true;
                printf("[DS18B20] Bus detected\n");
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        
        if (!bus_ok) {
            printf("[DS18B20] ERROR: No DS18B20 device detected\n");
            self->sensor_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        // 扫描传感器
        int sensor_count = self->scanSensors();
        if (sensor_count == 0) {
            printf("[DS18B20] ERROR: No sensors found\n");
            self->sensor_task_ = nullptr;
            vTaskDelete(NULL);
            return;
        }
        
        printf("[DS18B20] Service started, %d sensor(s)\n", sensor_count);
        self->running_ = true;
        
        // 主循环
        while (self->running_ && self->initialized_) {
            self->readAllSensors();
            
            for (int i = 0; i < DS18B20_DEFAULT_INTERVAL_MS / 100 && self->running_ && self->initialized_; i++) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
        }
        
        self->sensor_task_ = nullptr;
        vTaskDelete(NULL);
    }
    
public:
    void init() {
        if (initialized_) {
            return;
        }
        
        printf("[DS18B20] Initializing...\n");
        
        gpio_pin_ = DS18B20_DEFAULT_GPIO_PIN;
        
        xTaskCreate(sensorTask, "ds18b20_sensor", 4096, this, 8, &sensor_task_);
        
        initialized_ = true;
        printf("[DS18B20] Initialization started\n");
    }
    
    void destroy() {
        if (!initialized_) {
            return;
        }
        
        initialized_ = false;
        running_ = false;
        
        if (sensor_task_) {
            vTaskDelete(sensor_task_);
            sensor_task_ = nullptr;
        }
        
        printf("[DS18B20] Destroyed\n");
    }
    
    bool isRunning() const { return running_; }
    const DS18B20Data& getData() const { return data_; }
    size_t getSensorCount() const { return data_.sensors.size(); }
    size_t getValidCount() const { return data_.getValidCount(); }
    float getAverageTemperature() const { return data_.getAverageTemperature(); }
    
    int scan() {
        if (!running_) return -1;
        return scanSensors();
    }
    
    int readAll() {
        if (!running_) return -1;
        readAllSensors();
        return 0;
    }
    
    std::string toJson() const { return data_.toJson(); }
};