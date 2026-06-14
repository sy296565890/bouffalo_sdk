/**
 * @file anf_502_blufi.c
 * @brief BluFi 蓝牙配网模块 - C实现
 */

#include "anf_502_blufi.h"
#include <string.h>
#include <stdio.h>

#include "bluetooth.h"
#include "conn.h"
#include "hci_driver.h"
#include "hci_core.h"
#include "gatt.h"
#include "btble_lib_api.h"
#include "wifi_mgmr_ext.h"
#include "FreeRTOS.h"
#include "task.h"

// ==================== BluFi UUID定义 ====================
#define BLUFI_SERVICE_UUID         0xFFFF
#define BLUFI_WRITE_UUID           0xFF01
#define BLUFI_NOTIFY_UUID          0xFF02

// ==================== BluFi 协议常量 ====================
#define BLUFI_TYPE_CTRL            0x00
#define BLUFI_TYPE_DATA            0x01

#define BLUFI_SUBTYPE_WIFI_STA     0x01
#define BLUFI_SUBTYPE_WIFI_SOFTAP  0x02
#define BLUFI_SUBTYPE_WIFI_CONN    0x03
#define BLUFI_SUBTYPE_WIFI_REP     0x0F

// ==================== 全局变量 ====================
static struct bt_conn* s_conn = NULL;
static uint8_t s_send_seq = 0;
static bool s_blufi_active = false;
static bool s_ble_connected = false;
static bool s_bt_initialized = false;

static char s_wifi_ssid[33] = {0};
static char s_wifi_password[65] = {0};
static bool s_wifi_configured = false;

// 缓存接收的SSID和密码
static uint8_t s_cached_ssid[33] = {0};
static uint8_t s_cached_ssid_len = 0;
static uint8_t s_cached_pwd[65] = {0};
static uint8_t s_cached_pwd_len = 0;

// 回调函数
static blufi_wifi_config_cb_t s_wifi_config_cb = NULL;
static void* s_wifi_config_user_data = NULL;
static blufi_connected_cb_t s_connected_cb = NULL;
static void* s_connected_user_data = NULL;
static blufi_disconnected_cb_t s_disconnected_cb = NULL;
static void* s_disconnected_user_data = NULL;

// 通知特征值的句柄
static uint16_t s_notify_handle = 0;

// ==================== 函数声明 ====================
static void send_data(uint8_t type, uint8_t sub_type, uint8_t* data, uint16_t data_len);
static void start_adv(void);
static void blufi_send_wifi_report(void);
static void wifi_connect(void);
static void start_adv_from_task(void);
static void adv_start_task(void* param);
static void disconnected_reboot_task(void* param);

// ==================== CRC16 ====================
static uint16_t anf_crc16(const uint8_t* data, uint16_t len) {
    uint16_t crc = 0xFFFF;
    for (uint16_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (int j = 0; j < 8; j++) {
            if (crc & 1) {
                crc = (crc >> 1) ^ 0x8408;
            } else {
                crc >>= 1;
            }
        }
    }
    return crc ^ 0xFFFF;
}

// ==================== WiFi连接 ====================
static void wifi_connect(void) {
    if (s_cached_ssid_len == 0 || s_cached_pwd_len == 0) {
        printf("[BluFi] Cannot connect: SSID or password missing\n");
        return;
    }
    
    printf("\n");
    printf("╔═══════════════════════════════════════════════════════════╗\n");
    printf("║           Connecting to WiFi...                          ║\n");
    printf("║           SSID: %-36s║\n", s_cached_ssid);
    printf("║           Password: %-36s║\n", s_cached_pwd);
    printf("╚═══════════════════════════════════════════════════════════╝\n");
    
    // 保存到全局变量
    memcpy(s_wifi_ssid, s_cached_ssid, s_cached_ssid_len);
    s_wifi_ssid[s_cached_ssid_len] = '\0';
    memcpy(s_wifi_password, s_cached_pwd, s_cached_pwd_len);
    s_wifi_password[s_cached_pwd_len] = '\0';
    
    // 调用回调
    if (s_wifi_config_cb) {
        s_wifi_config_cb(s_wifi_ssid, s_wifi_password, s_wifi_config_user_data);
    }
    
    // 连接WiFi
    wifi_mgmr_sta_connect_params_t params = {0};
    strncpy((char*)params.ssid, s_wifi_ssid, sizeof(params.ssid) - 1);
    strncpy((char*)params.key, s_wifi_password, sizeof(params.key) - 1);
    params.ssid_len = s_cached_ssid_len;
    params.key_len = s_cached_pwd_len;
    params.use_dhcp = 1;
    
    int ret = wifi_mgmr_sta_connect(&params);
    if (ret == 0) {
        printf("[WiFi] Connection initiated\n");
    } else {
        printf("[WiFi] Connection failed: %d\n", ret);
    }
}

// ==================== 发送WiFi配置成功报告 ====================
static void blufi_send_wifi_report(void) {
    uint8_t report[3] = {0x01, 0x00, 0x00};  // status: success
    send_data(BLUFI_TYPE_DATA, BLUFI_SUBTYPE_WIFI_REP, report, 3);
}

// ==================== GATT 写入回调（核心协议解析）====================
static ssize_t write_cb(struct bt_conn* conn, const struct bt_gatt_attr* attr,
                        const void* buf, uint16_t len, uint16_t offset, uint8_t flags) {
    uint8_t* data = (uint8_t*)buf;
    (void)attr; (void)offset; (void)flags;
    
    printf("[BluFi] GATT write: len=%d\n", len);
    printf("[BluFi] RAW: ");
    for (int i = 0; i < len && i < 32; i++) {
        printf("%02X ", data[i]);
    }
    printf("\n");
    
    if (!s_conn) {
        s_conn = conn;
        s_send_seq = 0;
        s_ble_connected = true;
        // 重置缓存
        s_cached_ssid_len = 0;
        s_cached_pwd_len = 0;
        memset(s_cached_ssid, 0, sizeof(s_cached_ssid));
        memset(s_cached_pwd, 0, sizeof(s_cached_pwd));
        if (s_connected_cb) {
            s_connected_cb(s_connected_user_data);
        }
        printf("[BluFi] BLE connected!\n");
    }
    
    // 解析标准 BluFi 帧
    // 帧格式: [type+subtype(1)] [ctrl(1)] [seq(1)] [data_len(1)] [data(N)] [crc(2)]
    if (len >= 4) {
        uint8_t type_byte = data[0];
        uint8_t type = type_byte & 0x03;
        uint8_t subtype = (type_byte >> 2) & 0x3F;
        uint8_t seq = data[2];
        uint8_t data_len = data[3];
        
        printf("[BluFi] type=%d, subtype=0x%02X, seq=%d, data_len=%d\n", 
            type, subtype, seq, data_len);
        
        if (data_len > 0 && data_len <= (len - 4)) {
            uint8_t* payload = data + 4;
            
            if (type == BLUFI_TYPE_DATA) {
                switch (subtype) {
                    case 0x02:  // SSID
                        printf("[BluFi] Received SSID (len=%d): %.*s\n", data_len, data_len, payload);
                        s_cached_ssid_len = (data_len < 32) ? data_len : 32;
                        memcpy(s_cached_ssid, payload, s_cached_ssid_len);
                        break;
                        
                    case 0x03:  // Password
                        printf("[BluFi] Received Password (len=%d): %.*s\n", data_len, data_len, payload);
                        s_cached_pwd_len = (data_len < 64) ? data_len : 64;
                        memcpy(s_cached_pwd, payload, s_cached_pwd_len);
                        break;
                        
                    default:
                        printf("[BluFi] Unknown data subtype: 0x%02X\n", subtype);
                        break;
                }
            } 
            else if (type == BLUFI_TYPE_CTRL) {
                switch (subtype) {
                    case 0x03:  // Connect to AP
                        printf("[BluFi] Received WiFi connect command\n");
                        if (s_cached_ssid_len > 0 && s_cached_pwd_len > 0) {
                            printf("[BluFi] Connecting with SSID=%s, PWD=%s\n", 
                                s_cached_ssid, s_cached_pwd);
                            wifi_connect();
                        } else {
                            printf("[BluFi] Missing SSID or password\n");
                        }
                        break;
                        
                    default:
                        printf("[BluFi] Unknown control subtype: 0x%02X\n", subtype);
                        break;
                }
            }
        } else {
            // data_len == 0 的情况，处理控制帧
            if (type == BLUFI_TYPE_CTRL && subtype == 0x03) {
                printf("[BluFi] Received WiFi connect command (no data)\n");
                if (s_cached_ssid_len > 0 && s_cached_pwd_len > 0) {
                    printf("[BluFi] Connecting with SSID=%s, PWD=%s\n", 
                        s_cached_ssid, s_cached_pwd);
                    wifi_connect();
                }
            }
        }
    }
    
    return len;
}

// ==================== CCC配置变更回调 ====================
static void ccc_cfg_changed(const struct bt_gatt_attr* attr, uint16_t value) {
    printf("[BluFi] CCC changed: handle=%d, value=0x%04x\n", attr->handle, value);
    if (value == 0x0001 || value == 0x0002) {
        s_notify_handle = attr->handle;
        printf("[BluFi] Notify enabled, handle=%d\n", s_notify_handle);
    }
}

// ==================== GATT 属性表 ====================
static const struct bt_uuid_16 blufi_svc_uuid = BT_UUID_INIT_16(BLUFI_SERVICE_UUID);
static const struct bt_uuid_16 blufi_write_uuid = BT_UUID_INIT_16(BLUFI_WRITE_UUID);
static const struct bt_uuid_16 blufi_notify_uuid = BT_UUID_INIT_16(BLUFI_NOTIFY_UUID);

static struct bt_gatt_attr blufi_attrs[] = {
    BT_GATT_PRIMARY_SERVICE((struct bt_uuid*)&blufi_svc_uuid.uuid),
    BT_GATT_CHARACTERISTIC((struct bt_uuid*)&blufi_write_uuid.uuid,
                           BT_GATT_CHRC_WRITE,
                           BT_GATT_PERM_WRITE,
                           NULL, write_cb, NULL),
    BT_GATT_CHARACTERISTIC((struct bt_uuid*)&blufi_notify_uuid.uuid,
                           BT_GATT_CHRC_NOTIFY,
                           BT_GATT_PERM_READ,
                           NULL, NULL, NULL),
    BT_GATT_CCC(ccc_cfg_changed, BT_GATT_PERM_READ | BT_GATT_PERM_WRITE),
};

static struct bt_gatt_service blufi_svc = BT_GATT_SERVICE(blufi_attrs);

// ==================== 发送数据 ====================
static void send_data(uint8_t type, uint8_t sub_type, uint8_t* data, uint16_t data_len) {
    if (!s_conn) return;
    
    uint8_t buffer[256];
    int idx = 0;
    
    buffer[idx++] = (type & 0x03) | ((sub_type & 0x3F) << 2);
    buffer[idx++] = 0x00;
    buffer[idx++] = s_send_seq++;
    buffer[idx++] = data_len & 0xFF;
    buffer[idx++] = (data_len >> 8) & 0xFF;
    
    if (data && data_len > 0) {
        memcpy(buffer + idx, data, data_len);
        idx += data_len;
    }
    
    uint16_t crc = anf_crc16(buffer, idx);
    buffer[idx++] = crc & 0xFF;
    buffer[idx++] = (crc >> 8) & 0xFF;
    
    printf("[BluFi] Send data len=%d\n", idx);
    
    // 遍历找到通知属性
    for (int i = 0; i < sizeof(blufi_attrs)/sizeof(blufi_attrs[0]); i++) {
        if (blufi_attrs[i].uuid && 
            bt_uuid_cmp(blufi_attrs[i].uuid, (struct bt_uuid*)&blufi_notify_uuid.uuid) == 0) {
            bt_gatt_notify(s_conn, &blufi_attrs[i], buffer, idx);
            break;
        }
    }
}

// ==================== 任务函数实现 ====================
static void adv_start_task(void* param) {
    (void)param;
    vTaskDelay(pdMS_TO_TICKS(10));
    printf("[BluFi] Starting advertising from task\n");
    start_adv();
    vTaskDelete(NULL);
}

static void disconnected_reboot_task(void* param) {
    (void)param;
    vTaskDelay(pdMS_TO_TICKS(10));
    start_adv();
    vTaskDelete(NULL);
}

// ==================== BLE 连接回调 ====================
static void connected(struct bt_conn* conn, u8_t err) {
    if (err) {
        printf("[BLE] Connect failed: %d\n", err);
        return;
    }
    printf("[BLE] Connected!\n");
    s_conn = conn;
    s_send_seq = 0;
    s_ble_connected = true;
    if (s_connected_cb) {
        s_connected_cb(s_connected_user_data);
    }
}

static void disconnected(struct bt_conn* conn, u8_t reason) {
    printf("[BLE] Disconnected! reason=%d\n", reason);
    s_conn = NULL;
    s_ble_connected = false;
    s_notify_handle = 0;
    // 重置缓存
    s_cached_ssid_len = 0;
    s_cached_pwd_len = 0;
    if (s_disconnected_cb) {
        s_disconnected_cb(s_disconnected_user_data);
    }
    // 仅在 WiFi 未配置时才重启广播（通过任务）
    if (!s_wifi_configured && s_blufi_active) {
        printf("[BluFi] WiFi not configured, restarting advertising from task\n");
        xTaskCreate(disconnected_reboot_task, "blufi_adv_restart", 2048, NULL, 10, NULL);
    } else {
        printf("[BluFi] WiFi already configured or inactive, not restarting advertising\n");
        s_blufi_active = false;
    }
}

static struct bt_conn_cb conn_cbs = {
    .connected = connected,
    .disconnected = disconnected,
};

// ==================== 广播 ====================
static void printf_Ready(void) {    
    printf("\n");
    printf("╔═══════════════════════════════════════════════════════════╗\n");
    printf("║     BluFi Ready!                                         ║\n");
    printf("║     Device: BLUFI_BL616                                  ║\n");
    printf("║     Service: 0xFFFF, Write: 0xFF01, Notify: 0xFF02      ║\n");
    printf("╚═══════════════════════════════════════════════════════════╝\n");
}

static void start_adv(void) {
    static const uint8_t flags_data[] = { BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR };
    static const uint8_t uuid_data[] = { 0xFF, 0xFF };
    static const uint8_t name_data[] = { 'B', 'L', 'U', 'F', 'I' };
    static const uint8_t fullname_data[] = { 'a', 'i', '-', 'm', '6', '2', '-', '1', '2', 'f' };
    
    static const struct bt_data ad[] = {
        { .type = BT_DATA_FLAGS, .data_len = sizeof(flags_data), .data = flags_data },
        { .type = BT_DATA_UUID16_ALL, .data_len = sizeof(uuid_data), .data = uuid_data },
        { .type = BT_DATA_NAME_SHORTENED, .data_len = sizeof(name_data), .data = name_data },
    };
    
    static const struct bt_data sd[] = {
        { .type = BT_DATA_NAME_COMPLETE, .data_len = sizeof(fullname_data), .data = fullname_data },
    };
    
    struct bt_le_adv_param param = {
        .options = BT_LE_ADV_OPT_CONNECTABLE,
        .interval_min = 0x30,
        .interval_max = 0x30,
    };
    
    int err = bt_le_adv_start(&param, ad, sizeof(ad)/sizeof(ad[0]), sd, sizeof(sd)/sizeof(sd[0]));
    if (err) {
        printf("[BLE] Adv start failed: %d\n", err);
        s_blufi_active = false;
    } else {
        printf("[BLE] Advertising started\n");
        printf_Ready();
        s_blufi_active = true;
    }
}

// 通过任务启动广播，避免在中断/timer上下文中调用
static void start_adv_from_task(void) {
    xTaskCreate(adv_start_task, "blufi_adv_start", 2048, NULL, 10, NULL);
}

// ==================== 蓝牙初始化回调 ====================
static void bt_enable_cb(int err) {
    if (err) {
        printf("[BLE] Enable failed: %d\n", err);
        return;
    }
    
    printf("[BLE] Enabled\n");
    s_bt_initialized = true;
    bt_conn_cb_register(&conn_cbs);
    bt_gatt_service_register(&blufi_svc);
    start_adv();
}

// ==================== 对外接口实现 ====================

void anf_blufi_init(void) {
    printf("[BluFi] Module initialized\n");
    s_cached_ssid_len = 0;
    s_cached_pwd_len = 0;
}

void anf_blufi_reset_config(void) {
    printf("[BluFi] Resetting WiFi config, ready for new pairing\n");
    s_wifi_configured = false;
    memset(s_wifi_ssid, 0, sizeof(s_wifi_ssid));
    memset(s_wifi_password, 0, sizeof(s_wifi_password));
    s_cached_ssid_len = 0;
    s_cached_pwd_len = 0;
    memset(s_cached_ssid, 0, sizeof(s_cached_ssid));
    memset(s_cached_pwd, 0, sizeof(s_cached_pwd));
}

int anf_blufi_start(void) {
    if (s_blufi_active) return -2;
    
    printf("[BluFi] anf_blufi_start called, bt_initialized=%d\n", s_bt_initialized);
    
    s_blufi_active = true;
    s_conn = NULL;
    s_send_seq = 0;
    s_ble_connected = false;
    s_notify_handle = 0;
    s_cached_ssid_len = 0;
    s_cached_pwd_len = 0;
    // s_wifi_configured 由 anf_blufi_reset_config() 管理，不在此处重置
    
    if (!s_bt_initialized) {
        // 首次启动：完整初始化蓝牙
        btble_controller_init(configMAX_PRIORITIES - 1);
        hci_driver_init();
        bt_enable(bt_enable_cb);
    } else {
        // 非首次启动：通过任务启动广播
        printf("[BluFi] Bluetooth already initialized, scheduling advertising start\n");
        start_adv_from_task();
    }
    
    return 0;
}

void anf_blufi_stop(void) {
    if (!s_blufi_active) return;
    
    printf("[BluFi] Stopping...\n");
    bt_le_adv_stop();
    if (s_conn) {
        bt_conn_disconnect(s_conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
        s_conn = NULL;
    }
    s_blufi_active = false;
    s_ble_connected = false;
    s_notify_handle = 0;
    printf("[BluFi] Stopped\n");
}

bool anf_blufi_is_wifi_configured(void) {
    return s_wifi_configured;
}

bool anf_blufi_is_connected(void) {
    return s_ble_connected;
}

void anf_blufi_set_wifi_config(const char* ssid, const char* password) {
    if (ssid) {
        strncpy(s_wifi_ssid, ssid, sizeof(s_wifi_ssid) - 1);
        s_wifi_ssid[sizeof(s_wifi_ssid) - 1] = '\0';
    }
    if (password) {
        strncpy(s_wifi_password, password, sizeof(s_wifi_password) - 1);
        s_wifi_password[sizeof(s_wifi_password) - 1] = '\0';
    }
    printf("[BluFi] WiFi config saved: SSID=%s\n", s_wifi_ssid);
}

void anf_blufi_connect_wifi(void) {
    if (s_wifi_ssid[0] == '\0') {
        printf("[BluFi] No SSID configured\n");
        return;
    }
    
    printf("[BluFi] Connecting to WiFi: %s\n", s_wifi_ssid);
    
    wifi_mgmr_sta_connect_params_t params = {0};
    strncpy((char*)params.ssid, s_wifi_ssid, sizeof(params.ssid) - 1);
    strncpy((char*)params.key, s_wifi_password, sizeof(params.key) - 1);
    params.ssid_len = strlen(s_wifi_ssid);
    params.key_len = strlen(s_wifi_password);
    params.use_dhcp = 1;
    
    wifi_mgmr_sta_connect(&params);
}

void anf_blufi_on_wifi_connected(void) {
    if (s_wifi_ssid[0] == '\0') return;
    
    printf("[BluFi] WiFi connected successfully!\n");
    s_wifi_configured = true;
    blufi_send_wifi_report();
}

void anf_blufi_set_wifi_config_callback(blufi_wifi_config_cb_t cb, void* user_data) {
    s_wifi_config_cb = cb;
    s_wifi_config_user_data = user_data;
}

void anf_blufi_set_connected_callback(blufi_connected_cb_t cb, void* user_data) {
    s_connected_cb = cb;
    s_connected_user_data = user_data;
}

void anf_blufi_set_disconnected_callback(blufi_disconnected_cb_t cb, void* user_data) {
    s_disconnected_cb = cb;
    s_disconnected_user_data = user_data;
}