/**
 * @file anf_502_blufi.h
 * @brief BluFi 蓝牙配网模块 - C接口
 */

#ifndef _ANF_502_BLUFI_H_
#define _ANF_502_BLUFI_H_

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>
#include <stdint.h>

// ==================== 回调函数类型定义 ====================

typedef void (*blufi_wifi_config_cb_t)(const char* ssid, const char* password, void* user_data);
typedef void (*blufi_connected_cb_t)(void* user_data);
typedef void (*blufi_disconnected_cb_t)(void* user_data);

// ==================== 初始化和控制接口 ====================

void anf_blufi_init(void);
void anf_blufi_reset_config(void);
int anf_blufi_start(void);
void anf_blufi_stop(void);
bool anf_blufi_is_wifi_configured(void);
bool anf_blufi_is_connected(void);

// ==================== WiFi配置接口 ====================

void anf_blufi_set_wifi_config(const char* ssid, const char* password);
void anf_blufi_connect_wifi(void);
void anf_blufi_on_wifi_connected(void);

// ==================== 回调注册接口 ====================

void anf_blufi_set_wifi_config_callback(blufi_wifi_config_cb_t cb, void* user_data);
void anf_blufi_set_connected_callback(blufi_connected_cb_t cb, void* user_data);
void anf_blufi_set_disconnected_callback(blufi_disconnected_cb_t cb, void* user_data);

#ifdef __cplusplus
}
#endif

#endif