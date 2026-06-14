#pragma once
#include "anf_easyflash.hpp"
extern "C" {
    #include "bflb_sec_trng.h"
}


// WifiConfig 子类
class WifiConfig : public Config {
public:
    WifiConfig() {
        fields_["enabled"] = true;
        fields_["ssid"] = std::string("TianFuChuanCaiGuan");
        fields_["password"] = std::string("tf123456");
        changed_flags_["enabled"] = false;
        changed_flags_["ssid"] = false;
        changed_flags_["password"] = false;
    }
    
    const char* getKey() const override { 
        return "wifi"; 
    }
};
//=============================================================================
// OTA 配置类
//=============================================================================
class OTAConfig : public Config {
public:
    OTAConfig() {
        fields_["auto"] = true;
        fields_["url"] = std::string("http://192.168.31.222:3000/wifi_mqtt_bl616.bin.ota");
        fields_["enabled"] = true;
        changed_flags_["auto"] = false;
        changed_flags_["url"] = false;
        changed_flags_["enabled"] = false;
    }
    
    const char* getKey() const override { 
        return "ota"; 
    }
    
    bool isEnabled() const { return get<bool>("enabled"); }
    std::string getUrl() const { return get<std::string>("url"); }
    bool isAutoReboot() const { return get<bool>("auto"); }
};


//=============================================================================
// MQTT 默认配置
//=============================================================================

#define MQTT_DEFAULT_BROKER        "iot2026.egdmail.cn"
#define MQTT_DEFAULT_PORT          1883
#define MQTT_DEFAULT_CLIENT_ID     "m62_%08lx"
#define MQTT_DEFAULT_USERNAME      "test_m62"
#define MQTT_DEFAULT_PASSWORD      "test_pwd"
#define MQTT_DEFAULT_SUB_TOPIC     "/%s/cmd/#"
#define MQTT_DEFAULT_PUB_TOPIC     "/%s/ask/#"
#define MQTT_DEFAULT_KEEP_ALIVE    400

class MqttConfig : public Config {
public:
    MqttConfig() {
        fields_["enabled"] = true;
        fields_["broker"] = std::string(MQTT_DEFAULT_BROKER);
        fields_["port"] = static_cast<int>(MQTT_DEFAULT_PORT);
        fields_["client_id"] = std::string(MQTT_DEFAULT_CLIENT_ID);
        fields_["username"] = std::string(MQTT_DEFAULT_USERNAME);
        fields_["password"] = std::string(MQTT_DEFAULT_PASSWORD);
        fields_["sub_topic"] = std::string(MQTT_DEFAULT_SUB_TOPIC);
        fields_["pub_topic"] = std::string(MQTT_DEFAULT_PUB_TOPIC);
        fields_["keep_alive"] = static_cast<int>(MQTT_DEFAULT_KEEP_ALIVE);
        fields_["clean_session"] = true;

        changed_flags_["enabled"] = false;
        changed_flags_["broker"] = false;
        changed_flags_["port"] = false;
        changed_flags_["client_id"] = false;
        changed_flags_["username"] = false;
        changed_flags_["password"] = false;
        changed_flags_["sub_topic"] = false;
        changed_flags_["pub_topic"] = false;
        changed_flags_["keep_alive"] = false;
        changed_flags_["clean_session"] = false;
    }

    const char* getKey() const override {
        return "mqtt";
    }
    
    // 生成随机 client_id
    void generateClientId() {
        if(get<std::string>("client_id") != MQTT_DEFAULT_CLIENT_ID) {
            return; // 已经设置过了，不覆盖
        }
        uint32_t random_num;
        bflb_trng_readlen((uint8_t*)&random_num, sizeof(random_num));
        char client_id[64];
        snprintf(client_id, sizeof(client_id), MQTT_DEFAULT_CLIENT_ID, random_num);
        set("client_id", std::string(client_id), true);
        saveToFlash();
    }
    
    // 生成主题（基于 client_id）
    void generateTopics() {
        std::string client_id = get<std::string>("client_id");
        char sub_topic[128], pub_topic[128];
        snprintf(sub_topic, sizeof(sub_topic), MQTT_DEFAULT_SUB_TOPIC, client_id.c_str());
        snprintf(pub_topic, sizeof(pub_topic), MQTT_DEFAULT_PUB_TOPIC, client_id.c_str());
        set("sub_topic", std::string(sub_topic), false);
        set("pub_topic", std::string(pub_topic), false);
    }
};

class AppConfig : public Config {
public:
    AppConfig() {
        fields_["k1_name"] = std::string("继电器1");
        fields_["k2_name"] = std::string("继电器2");
        fields_["mode"] = std::string("manual");
        
        changed_flags_["k1_name"] = false;
        changed_flags_["k2_name"] = false;
        changed_flags_["mode"] = false;
    }
    
    const char* getKey() const override { 
        return "app"; 
    }
};