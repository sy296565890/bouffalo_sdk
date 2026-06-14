#pragma once

#include "anf.hpp"

class ModeManualService: public Singleton<ModeManualService> {
    friend class Singleton<ModeManualService>;
public:
    TaskHandle_t manual_task_;
    void init() {
        manual_task_ = nullptr;
        printf("[手动模式] 服务已启动...\n");
        ec_sub("mode.changed", [](void* sender, const AnyCustomData& data) {
            std::string oldMode = data.get<std::string>(0);
            std::string newMode = data.get<std::string>(1);
            if(oldMode != newMode) {
                if(newMode == "manual") {
                    xTaskCreate(manual_task, "manual_task", 512, NULL, 5, &manual_task_);
                } else {
                    if (manual_task_) {
                        vTaskDelete(manual_task_);
                        manual_task_ = nullptr;
                    }
                }
            }
        });
    }
    void stop() {
        
    }
private:
    static std::string map_to_json() {

    }
    static std::string get_all_status() {
        const auto& devices_ = GpioService::GetInstance()->getDevices();
        Aht20Data aht20_data = AHT20Service::GetInstance()->getData();
        const auto& ds18b20_data = DS18B20Service::GetInstance()->getData();
        
        // 估算大小并预分配
        size_t estimated_size = 128;
        estimated_size += devices_.size() * 32;
        estimated_size += ds18b20_data.sensors.size() * 64;
        
        std::string json;
        json.reserve(estimated_size);
        json = "{";
        
        // GPIO 部分：使用 snprintf 到临时缓冲区，然后追加
        // json += "\"gpio\":{";
        for (size_t i = 0; i < devices_.size(); ++i) {
            if (i > 0) json += ",";
            char buf[64];
            snprintf(buf, sizeof(buf), "\"%s\":%d", 
                    devices_[i].name.c_str(), devices_[i].state ? 1 : 0);
            json += buf;
        }
        // json += "}";
        
        // AHT20：使用 snprintf
        char aht20_buf[96];
        snprintf(aht20_buf, sizeof(aht20_buf),
                ",\"aht20\":{\"temp\":%.2f,\"hum\":%.2f,\"valid\":%d}",
                aht20_data.temperature, aht20_data.humidity, aht20_data.valid);
        json += aht20_buf;
        
        // DS18B20：数组部分
        json += ",\"ds18b20\":[";
        for (size_t i = 0; i < ds18b20_data.sensors.size(); ++i) {
            if (i > 0) json += ",";
            char buf[128];
            const auto& sensor = ds18b20_data.sensors[i];
            snprintf(buf, sizeof(buf),
                    "{\"romId\":\"%s\",\"temp\":%.2f,\"valid\":%s}",
                    sensor.rom_str.c_str(), sensor.temperature,
                    sensor.valid ? "true" : "false");
            json += buf;
        }
        json += "]";
        json += "}";
        
        return json;
    }
    static void mqtt_msg_handler_repair(std::string& topic, std::string& payload) {
        // /m62_6947322e/cmd/query/all
        size_t action_pos = topic.rfind("/");
        if(action_pos == std::string::npos) return;
        std::string action_name = topic.substr(action_pos + 1);
        printf("[SmartCooler] /cmd/query: action=%s, payload=%s\n", action_name.c_str(), payload.c_str());
        if(action_name == "test") {
            BuzzerService::GetInstance()->start(std::stoi(payload));
        }
    }
    static void mqtt_msg_handler_query(std::string& topic, std::string& payload) {
        // /m62_6947322e/cmd/query/all
        size_t action_pos = topic.rfind("/");
        if(action_pos == std::string::npos) return;
        std::string action_name = topic.substr(action_pos + 1);
        printf("[SmartCooler] /cmd/query: action=%s, payload=%s\n", action_name.c_str(), payload.c_str());
        if(action_name == "all") {
            std::string jsonStr = get_all_status();
            MqttService::GetInstance()->publish("ask/resp", jsonStr);
        }
    }
    static void mqtt_msg_handler_mode(std::string& topic, std::string& payload) {
        // /m62_6947322e/cmd/mode/set/timer
        size_t action_pos = topic.rfind("/");
        if(action_pos == std::string::npos) return;
        std::string action_name = topic.substr(action_pos + 1);
        printf("[SmartCooler] /cmd/mode: mode=%s, payload=%s\n", action_name.c_str(), payload.c_str());
        MqttService::GetInstance()->publish("ask/resp", "{\"mode\":\"" + action_name + "\"}");
    }
    static void mqtt_msg_handler(void* sender, const AnyCustomData& data) {        
        std::string topic = data.get<std::string>(0);
        std::string payload = data.get<std::string>(1);
        if(topic.find("/cmd/mode/set/") != std::string::npos) mqtt_msg_handler_mode(topic, payload);
        else if(topic.find("/cmd/query/") != std::string::npos) mqtt_msg_handler_query(topic, payload);
        else if(topic.find("/cmd/repair/") != std::string::npos) mqtt_msg_handler_repair(topic, payload);
    }
    static void manual_task(void* param) {
        uint32_t pCount = 0;
        while (1) {
            printf("[SmartCooler] Toggling cooler state, count: %d\n", ++pCount);
            // 模拟开关冷却器，例如控制 GPIO 输出
            // 这里我们只是打印日志，实际应用中应该控制硬件
            vTaskDelay(5000 / portTICK_PERIOD_MS); // 每5秒切换一次状态
        }
    }
};