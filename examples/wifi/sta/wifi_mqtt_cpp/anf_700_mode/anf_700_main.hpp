#pragma once

#include "anf.hpp"

class SmartCoolerService: public Singleton<SmartCoolerService> {
    friend class Singleton<SmartCoolerService>;
private:
    AppConfig config_;
public:
    void init() {
        // 首次启动 延迟5分钟执行任务？？？？
        printf("[SmartCooler] Initializing...\n");
            vTaskDelay(pdMS_TO_TICKS(200));
        config_.loadFromFlash();
        // 初始化代码，例如配置 GPIO 引脚、创建任务等
        // 这里我们直接创建一个测试任务，模拟开关冷却器
        xTaskCreate(main_task, "main_loop", 2048, NULL, 5, NULL);
        ec_sub("mqtt.message", [](void* sender, const AnyCustomData& data) {
            SmartCoolerService::mqtt_msg_handler(sender, data);
        }); 
        ec_sub("gpio.state", [](void* sender, const GpioEventData& data) {
            char buffer[64];
            snprintf(buffer, sizeof(buffer), "{\"%s\":%d}", 
                    data.device_name.c_str(), data.state ? 1 : 0);
            
            MqttService::GetInstance()->publish("ask/resp", buffer);
        });
        ec_sub("mqtt.event", [](void* sender, const AnyCustomData& data) {
            uint32_t code = data.get<uint32_t>(0);
            if(code == 1) {                
                MqttService::GetInstance()->publish("req/ntp", std::string(""));
            }
        }); 
        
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
        json += "],";
        auto xx = SmartCoolerService::GetInstance();
        std::string k1_name = xx->config_.get<std::string>("k1_name");
        std::string k2_name = xx->config_.get<std::string>("k2_name");
        std::string mode = xx->config_.get<std::string>("mode");
        
        json += "\"k1_name\":\"" + k1_name + "\",";
        json += "\"k2_name\":\"" + k2_name + "\",";
        json += "\"mode\":\"" + mode + "\"";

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
    static void mqtt_msg_handler_sys(std::string& topic, std::string& payload) {
        // 解析 topic: /m62_6947322e/cmd/sys/set_k2_name/下冷藏
        // 格式: /{did}/cmd/sys/{action}/{value?}
        
        // 查找 "/cmd/sys/" 之后的内容
        std::string sys_prefix = "/cmd/sys/";
        size_t sys_pos = topic.find(sys_prefix);
        if (sys_pos == std::string::npos) return;
        
        std::string rest = topic.substr(sys_pos + sys_prefix.length());
        
        // 解析 action 和 value
        size_t slash_pos = rest.find('/');
        std::string action;
        std::string value;
        
        if (slash_pos != std::string::npos) {
            action = rest.substr(0, slash_pos);
            value = rest.substr(slash_pos + 1);
        } else {
            action = rest;
            value = "";
        }
        
        printf("[SmartCooler] /cmd/sys: action=%s, value=%s, payload=%s\n", 
            action.c_str(), value.c_str(), payload.c_str());
        
        // 处理不同的系统命令
        bool success = false;
        std::string response_msg;
        if (action == "set_k1_name") {
            AppConfig cfg;
            cfg.set("k1_name", value);
            cfg.saveToFlash();
            response_msg = "{\"k1_name\":\"" + value + "\"}";
        } else if (action == "set_k2_name") {
            AppConfig cfg;
            cfg.set("k2_name", value);
            cfg.saveToFlash();
            response_msg = "{\"k2_name\":\"" + value + "\"}";
        } else if (action == "set_username") {
            MqttConfig cfg;
            cfg.set("username", value);
            cfg.saveToFlash();
            response_msg = "{\"username\":\"" + value + "\"}";
        } else if (action == "set_password") {
            MqttConfig cfg;
            cfg.set("password", value);
            cfg.saveToFlash();
            response_msg = "{\"password\":\"" + value + "\"}";
        } else if (action == "set_did") {
            MqttConfig cfg;
            cfg.set("client_id", value);
            cfg.saveToFlash();
            response_msg = "{\"client_id\":\"" + value + "\"}";
        } else if (action == "reboot") {
            vTaskDelay(pdMS_TO_TICKS(200));
            bl_sys_reset_por();
        }
        MqttService::GetInstance()->publish("ask/resp", response_msg);

        if(action == "set_did") {
            vTaskDelay(pdMS_TO_TICKS(200));
            bl_sys_reset_por();
        }
    }
    static void mqtt_msg_handler_ntp(std::string& topic, std::string& payload) {
        // /m62_2230/req/ntp
        // [/m62_2230/cmd/ntp]: {"t":1781447499875,"ts":"2026-06-14 22:31:39"}
        std::string dateStr = extract_json_string(payload, "ts");
        RtcService::GetInstance()->setTimeByString(dateStr);
    }
    static void mqtt_msg_handler_sunrise(std::string& topic, std::string& payload) {
        // /m62_2230/req/sunrise
        // [/m62_2230/cmd/sunrise]: 
        // {"currDay":"2026-06-14","sunrise":"2026-06-14 05:04:48","sunset":"2026-06-14 19:38:19","day_length":"14:33:31"}
        std::string currDay = extract_json_string(payload, "currDay");
        std::string sunrise = extract_json_string(payload, "sunrise");
        std::string sunset = extract_json_string(payload, "sunset");        
        std::string day_length = extract_json_string(payload, "day_length");
        
        // 打印解析结果
        printf("\r\n[SmartCooler] Sunrise data:\r\n");
        printf("  Current Day: %s\r\n", currDay.c_str());
        printf("  Sunrise:     %s\r\n", sunrise.c_str());
        printf("  Sunset:      %s\r\n", sunset.c_str());
        printf("  Day Length:  %s\r\n", day_length.c_str());
    }
    
    static void mqtt_msg_handler(void* sender, const AnyCustomData& data) {
        std::string topic = data.get<std::string>(0);
        std::string payload = data.get<std::string>(1);
        if(topic.find("/cmd/mode/set/") != std::string::npos) mqtt_msg_handler_mode(topic, payload);
        else if(topic.find("/cmd/query/") != std::string::npos) mqtt_msg_handler_query(topic, payload);
        else if(topic.find("/cmd/repair/") != std::string::npos) mqtt_msg_handler_repair(topic, payload);
        else if(topic.find("/cmd/sys/") != std::string::npos) mqtt_msg_handler_sys(topic, payload);
        else if(topic.find("/cmd/ntp") != std::string::npos) mqtt_msg_handler_ntp(topic, payload);
        else if(topic.find("/cmd/sunrise") != std::string::npos) mqtt_msg_handler_sunrise(topic, payload);
    }
    static void main_task(void* param) {
        uint32_t pCount = 0;
        while (1) {
            printf("[SmartCooler] Toggling cooler state, count: %d\n", ++pCount);
            // 模拟开关冷却器，例如控制 GPIO 输出
            // 这里我们只是打印日志，实际应用中应该控制硬件
            vTaskDelay(5000 / portTICK_PERIOD_MS); // 每5秒切换一次状态
        }
    }
    
    static std::string extract_json_string(const std::string& json, const std::string& key) {
        std::string search_key = "\"" + key + "\":\"";
        size_t start = json.find(search_key);
        if (start == std::string::npos) return "";
        
        start += search_key.length();
        size_t end = json.find("\"", start);
        if (end == std::string::npos) return "";
        
        return json.substr(start, end - start);
    }
};