#pragma once

#undef bind
#include "anf.hpp"
#include "anf_500_key.hpp"
#include "anf_501_wifi.hpp"
#include "anf_502_blufi.hpp"
#include "anf_503_ota.hpp"
#include "anf_504_rtc.hpp"
#include "anf_601_gpio.hpp"
#include "anf_602_mqtt.hpp"
#include "anf_603_aht20.hpp"
#include "anf_604_ds18b20.hpp"
#include "anf_605_eev.hpp"
#include "anf_606_buzzer.hpp"
#include "anf_700_main.hpp"

extern "C" {
    #include "FreeRTOS.h"
    #include "task.h"
    #include "board.h"
    #include "bl616_glb.h"
    #include "bflb_irq.h"
    #include "bflb_uart.h"
    #include "rfparam_adapter.h"
    #include "shell.h"
    #include "log.h"
    #include "mm.h"
}

class App {
public:
    void sayHello() {

        {
            
            WifiConfig loaded;
            loaded.loadFromFlash();
            std::string ssid = loaded.get<std::string>("ssid");
            std::string password = loaded.get<std::string>("password");
            printf("SSID: %s, Password: %s\n", ssid.c_str(), password.c_str());
        }
        WifiConfig config;
        config.set("ssid", std::string("TianFuChuanCaiGuan"));
        config.set("password", std::string("tf123456"));
        config.saveToFlash();
        {
            
            WifiConfig loaded;
            loaded.loadFromFlash();
            std::string ssid = loaded.get<std::string>("ssid");
            std::string password = loaded.get<std::string>("password");
            printf("SSID: %s, Password: %s\n", ssid.c_str(), password.c_str());
        }
    }
};
extern "C" {
    void free_task(void *param)
    {
        uint32_t pCount = 0;
        while (1) {
            EevService::getInstance()->move(pCount%2 == 0 ? 1024 : -1024);
            Aht20Data data = AHT20Service::getInstance()->getData();            
            const auto& ds18b20 = DS18B20Service::getInstance()->getData();
            printf("\r\n\r\n=======================【%d】START==========================\r\n", ++pCount);
            // printf("[SYS] Memory left is %d Bytes\r\n", kfree_size(0));
            size_t free_mem = kfree_size(0);
            printf("[系统] 剩余内存: %zu 字节 (约 %.2f KB)\r\n", free_mem, free_mem / 1024.0);
            printf("[%s]\t%.2f°C, %.2f%%RH\r\n", RtcService::getInstance()->getTimeString().c_str(), data.temperature, data.humidity);            
            for (const auto& sensor : ds18b20.sensors) {
                if (sensor.valid) {
                    printf("\t\t%s: %.2f°C\r\n", sensor.rom_str.c_str(), sensor.temperature);
                }
            }
            printf("\r\n=======================【%d】END==========================\r\n", pCount);
            vTaskDelay(10000 / portTICK_PERIOD_MS);
        }
        vTaskDelete(NULL);
    }
    void anf_900_app_task(void *param)
    {
        // printf("App task started\n");
        // UBaseType_t startWaterMark = uxTaskGetStackHighWaterMark(NULL);
        // printf("Initial stack free: %d\n", startWaterMark);
        // App app;
        // app.sayHello();
        // UBaseType_t afterWaterMark = uxTaskGetStackHighWaterMark(NULL);
        // printf("After App operations stack free: %d\n", afterWaterMark);
        // printf("Stack used: %d\n", startWaterMark - afterWaterMark);

        EventCenter::getInstance()->init();
        WifiService::getInstance()->init();
        BluFiService::getInstance()->init();
        OtaService::getInstance()->init();
        RtcService::getInstance()->init();
    RtcService::getInstance()->setTimeByString("2026-06-13 23:55:00");
        App_201_KeyService::getInstance()->add_key("key", 20);
        
        GpioService::getInstance()->init();
        MqttService::getInstance()->init();
        AHT20Service::getInstance()->init();
        DS18B20Service::getInstance()->init();
        EevService::getInstance()->init();
        BuzzerService::getInstance()->init();
        SmartCoolerService::getInstance()->init();
            
        // afterWaterMark = uxTaskGetStackHighWaterMark(NULL);
        // printf("Stack used: %d\n", startWaterMark - afterWaterMark);
        ec_sub("key.event", [](void* sender, const KeyEventData& data) {
            if (data.event_type == "click") {
                printf("Key button clicked\n");
            } else if (data.event_type == "long_press") {
                printf("Key button pressed for %d ms\n", data.press_duration);
            } else if (data.event_type == "n_click") {
                printf("Key button %d-clicked\n", data.click_count);
            }
        });
        ec_sub("key.AnyCustomDataV1", [](void* sender, const AnyCustomData& data) {
            printf("AnyCustomDataV1: %s, %d, %d\n", data.get<std::string>(0).c_str(), data.get<uint8_t>(1), data.get<uint32_t>(2));
        });
        ec_sub("key.AnyCustomDataV2", [](void* sender, const std::string& data) {
            printf("AnyCustomDataV2: %s\n", data.c_str());
        });
        ec_sub("key.AnyCustomDataV3", [](void* sender, const AnyCustomDataCopy& data) {
            printf("AnyCustomDataV3: %s, %d, %d\n", data.get<std::string>(0).c_str(), data.get<uint8_t>(1), data.get<uint32_t>(2));
        });
        // while (1) {
        //     vTaskDelay(pdMS_TO_TICKS(5000));  // 增加延迟
        //     afterWaterMark = uxTaskGetStackHighWaterMark(NULL);
        //     printf("Stack used: %d\n", startWaterMark - afterWaterMark);            
        // }
        
        vTaskDelete(NULL);
        // vTaskDelay(pdMS_TO_TICKS(500));  // 增加延迟
        
        // // 最简单的测试 - 只打印，不操作 flash
        // printf("App task started, testing printf only...\n");
        
        // // 如果这个不崩溃，说明 printf 本身没问题
        // // 再逐步添加功能
        
        // vTaskDelete(NULL);
        // // printf("App task started, testing printf only...\n");
        // // // 给系统一点时间稳定
        // // vTaskDelay(pdMS_TO_TICKS(100));
        // // App app;
        // // app.sayHello();
        // // vTaskDelete(NULL);
    }

    void anf_900_app_init(void)
    {
        xTaskCreate(anf_900_app_task, "app_task", 2048, NULL, 16, NULL);
        xTaskCreate(free_task, "free_task", 512, NULL, 16, NULL);
    }
}