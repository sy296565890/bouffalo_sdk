#pragma once

#include <string>
#include <any>
#include <unordered_map>
#include <vector>
#include <functional>
#include <type_traits>
#include <any>
#include <map>
#include <typeinfo>
#include <algorithm>  // 添加这个头文件
#include <cstdio>
// ==================== 单例基类 ====================
template<typename T>
class Singleton {
protected:
    Singleton() = default;
    ~Singleton() = default;
private:
    static T* instance_;
    
public:
    Singleton(const Singleton&) = delete;
    Singleton& operator=(const Singleton&) = delete;
    Singleton(Singleton&&) = delete;
    Singleton& operator=(Singleton&&) = delete;
    static T* getInstance() {
        if (!instance_) {
            // 确保在调度器启动后分配
            if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED) {
                instance_ = new T();
            } else {
                // 不应该在 main() 前调用
                return nullptr;
            }
        }
        return instance_;
    }
    
    // // 可选：提供显式初始化
    // static void Create() {
    //     if (!instance_) {
    //         instance_ = new T();
    //     }
    // }
};

template<typename T>
T* Singleton<T>::instance_ = nullptr;
class Utils {
public:
    static std::string GetVersion() {
        return "1.0.0";
    }
    // 计算CRC16校验和
    static uint16_t CalculateCRC16(const uint8_t* data, size_t len) {
        uint16_t crc = 0xFFFF;
        for (size_t i = 0; i < len; i++) {
            crc ^= data[i];
            for (int j = 0; j < 8; j++) {
                if (crc & 1) {
                    crc = (crc >> 1) ^ 0x8408;  // 标准 CRC16-CCITT
                } else {
                    crc >>= 1;
                }
            }
        }
        return crc;
    }
    /**
     * @brief 计算 CRC32 校验和
     */
    static uint32_t CalculateCRC32(const uint8_t* data, size_t length) {
        // 简单的 CRC32 实现（实际项目应使用标准 CRC32）
        uint32_t crc = 0xFFFFFFFF;
        
        for (size_t i = 0; i < length; i++) {
            crc ^= data[i];
            for (int j = 0; j < 8; j++) {
                if (crc & 1) {
                    crc = (crc >> 1) ^ 0xEDB88320;
                } else {
                    crc >>= 1;
                }
            }
        }
        
        return ~crc;
    }
};

/**
 * @brief GPIO 事件数据
 */
struct GpioEventData {
    std::string device_name;
    bool state;
    uint8_t device_id;
    
    GpioEventData() : state(false), device_id(0) {}
    GpioEventData(const std::string& name, bool st, uint8_t id = 0)
        : device_name(name), state(st), device_id(id) {}
};
// ==================== 按键事件数据（用于 any 传递）====================
struct KeyEventData {
    std::string event_type; // KeyEventType 字符串表示
    uint8_t click_count;
    uint32_t press_duration;
    
    KeyEventData() : event_type("none"), click_count(0), press_duration(0) {}
    KeyEventData(const std::string& t, uint8_t count = 0, uint32_t duration = 0) : event_type(t), click_count(count), press_duration(duration) {}
};
struct Aht20Data {
    float temperature = 0;
    float humidity = 0;
    bool valid = false;
    uint32_t timestamp = 0;
    
    Aht20Data() : temperature(-273.15), humidity(0.0), valid(true), timestamp(0) {}
    Aht20Data(float temp, float hum, bool v, uint32_t ts) : temperature(temp), humidity(hum), valid(v), timestamp(ts) {}
};
// 单个 DS18B20 传感器数据
struct DS18B20SensorData {
    uint8_t rom[8] = {0};           // ROM 地址（8字节）
    std::string rom_str;             // ROM 字符串表示，如 "28-3c01b607a2b0"
    float temperature = -999.0f;     // 温度值（摄氏度）
    bool valid = false;              // 数据是否有效
    uint32_t timestamp = 0;          // 最后更新时间戳（ms）
    
    DS18B20SensorData() = default;
    
    // 从 ROM 地址构造
    explicit DS18B20SensorData(const uint8_t* rom_addr) {
        setRom(rom_addr);
    }
    
    // 设置 ROM 地址
    void setRom(const uint8_t* rom_addr) {
        if (rom_addr) {
            memcpy(rom, rom_addr, 8);
            // 生成 ROM 字符串，格式：家族码-序列号
            // 例如：28-3c01b607a2b0
            char buf[32];
            snprintf(buf, sizeof(buf), "%02x-%02x%02x%02x%02x%02x%02x%02x",
                     rom[0], rom[1], rom[2], rom[3], rom[4], rom[5], rom[6], rom[7]);
            rom_str = buf;
        }
    }
    
    // 获取 ROM 字符串
    const std::string& getRomString() const {
        return rom_str;
    }
    
    // 获取温度值
    float getTemperature() const {
        return temperature;
    }
    
    // 检查数据是否有效
    bool isValid() const {
        return valid;
    }
    
    // 获取时间戳
    uint32_t getTimestamp() const {
        return timestamp;
    }
    
    // 转换为字符串
    std::string toString() const {
        if (!valid) {
            return "Invalid";
        }
        char buf[32];
        snprintf(buf, sizeof(buf), "%.2f°C", temperature);
        return std::string(buf);
    }
    
    // 转换为 JSON
    std::string toJson() const {
        return "{\"rom\":\"" + rom_str + 
               "\",\"temperature\":" + std::to_string(temperature) +
               ",\"valid\":" + std::string(valid ? "true" : "false") +
               ",\"timestamp\":" + std::to_string(timestamp) + "}";
    }
    
    // 比较两个传感器是否相同（比较 ROM）
    bool operator==(const DS18B20SensorData& other) const {
        return memcmp(rom, other.rom, 8) == 0;
    }
    
    bool operator!=(const DS18B20SensorData& other) const {
        return !(*this == other);
    }
};

// DS18B20 设备数据（包含多个传感器）
struct DS18B20Data {
    std::vector<DS18B20SensorData> sensors;  // 所有传感器列表
    uint32_t scan_time_ms = 0;                // 扫描耗时（毫秒）
    uint32_t last_update = 0;                 // 最后更新时间戳
    static constexpr size_t MAX_SENSORS = 10; // 最大传感器数量
    
    // 默认构造函数
    DS18B20Data() = default;
    
    // 根据 ROM 地址查找传感器（线性查找，适用于小数量）
    DS18B20SensorData* findSensor(const uint8_t* rom) {
        if (!rom) return nullptr;
        for (auto& sensor : sensors) {
            if (memcmp(sensor.rom, rom, 8) == 0) {
                return &sensor;
            }
        }
        return nullptr;
    }
    
    // 根据 ROM 字符串查找传感器
    DS18B20SensorData* findSensor(const std::string& rom_str) {
        for (auto& sensor : sensors) {
            if (sensor.rom_str == rom_str) {
                return &sensor;
            }
        }
        return nullptr;
    }
    
    // 根据 ROM 地址查找传感器（const 版本）
    const DS18B20SensorData* findSensor(const uint8_t* rom) const {
        if (!rom) return nullptr;
        for (const auto& sensor : sensors) {
            if (memcmp(sensor.rom, rom, 8) == 0) {
                return &sensor;
            }
        }
        return nullptr;
    }
    
    // 更新或添加传感器
    void updateSensor(const uint8_t* rom, float temperature, bool valid, uint32_t timestamp) {
        if (!rom) return;
        
        auto* sensor = findSensor(rom);
        if (sensor) {
            // 更新已存在的传感器
            sensor->temperature = temperature;
            sensor->valid = valid;
            sensor->timestamp = timestamp;
        } else if (sensors.size() < MAX_SENSORS) {
            // 添加新传感器
            DS18B20SensorData new_sensor(rom);
            new_sensor.temperature = temperature;
            new_sensor.valid = valid;
            new_sensor.timestamp = timestamp;
            sensors.push_back(new_sensor);
        } else {
            printf("[DS18B20] Warning: Max sensors reached (%zu), ignoring new sensor\n", MAX_SENSORS);
        }
        last_update = timestamp;
    }
    
    // 更新传感器（使用字符串 ROM）
    void updateSensor(const std::string& rom_str, float temperature, bool valid, uint32_t timestamp) {
        auto* sensor = findSensor(rom_str);
        if (sensor) {
            sensor->temperature = temperature;
            sensor->valid = valid;
            sensor->timestamp = timestamp;
        } else if (sensors.size() < MAX_SENSORS) {
            // 需要从字符串解析 ROM
            DS18B20SensorData new_sensor;
            // 解析 ROM 字符串（格式：28-3c01b607a2b0）
            uint8_t rom[8];
            if (parseRomString(rom_str, rom)) {
                new_sensor.setRom(rom);
                new_sensor.temperature = temperature;
                new_sensor.valid = valid;
                new_sensor.timestamp = timestamp;
                sensors.push_back(new_sensor);
            }
        }
        last_update = timestamp;
    }
    
    // 移除无效传感器
    void removeInvalid() {
        for (auto it = sensors.begin(); it != sensors.end(); ) {
            if (!it->valid) {
                it = sensors.erase(it);
            } else {
                ++it;
            }
        }
    }
    
    // 清除所有传感器
    void clear() {
        sensors.clear();
        scan_time_ms = 0;
        last_update = 0;
    }
    
    // 获取传感器数量
    size_t count() const {
        return sensors.size();
    }
    
    // 获取有效传感器数量
    size_t getValidCount() const {
        size_t count = 0;
        for (const auto& sensor : sensors) {
            if (sensor.valid) count++;
        }
        return count;
    }
    
    // 获取无效传感器数量
    size_t getInvalidCount() const {
        return sensors.size() - getValidCount();
    }
    
    // 获取所有有效传感器
    std::vector<DS18B20SensorData> getValidSensors() const {
        std::vector<DS18B20SensorData> result;
        for (const auto& sensor : sensors) {
            if (sensor.valid) {
                result.push_back(sensor);
            }
        }
        return result;
    }
    
    // 检查是否有有效传感器
    bool hasValidSensor() const {
        return getValidCount() > 0;
    }
    
    // 获取平均温度（仅有效传感器）
    float getAverageTemperature() const {
        float sum = 0.0f;
        int count = 0;
        for (const auto& sensor : sensors) {
            if (sensor.valid) {
                sum += sensor.temperature;
                count++;
            }
        }
        return count > 0 ? sum / count : -999.0f;
    }
    
    // 获取最低温度
    float getMinTemperature() const {
        float min_temp = 999.0f;
        for (const auto& sensor : sensors) {
            if (sensor.valid && sensor.temperature < min_temp) {
                min_temp = sensor.temperature;
            }
        }
        return min_temp != 999.0f ? min_temp : -999.0f;
    }
    
    // 获取最高温度
    float getMaxTemperature() const {
        float max_temp = -999.0f;
        for (const auto& sensor : sensors) {
            if (sensor.valid && sensor.temperature > max_temp) {
                max_temp = sensor.temperature;
            }
        }
        return max_temp;
    }
    
    // 转换为 JSON
    std::string toJson() const {
        std::string json = "{\"sensors\":[";
        for (size_t i = 0; i < sensors.size(); i++) {
            if (i > 0) json += ",";
            json += sensors[i].toJson();
        }
        json += "],\"count\":" + std::to_string(sensors.size());
        json += ",\"valid_count\":" + std::to_string(getValidCount());
        json += ",\"scan_time_ms\":" + std::to_string(scan_time_ms);
        json += ",\"last_update\":" + std::to_string(last_update);
        json += ",\"avg_temp\":" + std::to_string(getAverageTemperature());
        json += ",\"min_temp\":" + std::to_string(getMinTemperature());
        json += ",\"max_temp\":" + std::to_string(getMaxTemperature());
        json += "}";
        return json;
    }
    
    // 转换为简化 JSON（只包含温度值）
    std::string toSimpleJson() const {
        std::string json = "{\"count\":" + std::to_string(getValidCount());
        if (getValidCount() == 1) {
            for (const auto& sensor : sensors) {
                if (sensor.valid) {
                    json += ",\"temperature\":" + std::to_string(sensor.temperature);
                    break;
                }
            }
        } else if (getValidCount() > 1) {
            json += ",\"avg\":" + std::to_string(getAverageTemperature());
            json += ",\"min\":" + std::to_string(getMinTemperature());
            json += ",\"max\":" + std::to_string(getMaxTemperature());
        }
        json += "}";
        return json;
    }
    
    // 打印所有传感器信息
    void printAll() const {
        printf("=== DS18B20 Sensors ===\n");
        printf("  Total: %zu, Valid: %zu, Invalid: %zu\n", 
               sensors.size(), getValidCount(), getInvalidCount());
        printf("  Scan time: %u ms\n", scan_time_ms);
        printf("  Last update: %u\n", last_update);
        printf("  Avg Temp: %.2f°C, Min: %.2f°C, Max: %.2f°C\n",
               getAverageTemperature(), getMinTemperature(), getMaxTemperature());
        
        for (const auto& sensor : sensors) {
            printf("  [%s] %.2f°C, %s, timestamp=%u\n",
                   sensor.rom_str.c_str(),
                   sensor.temperature,
                   sensor.valid ? "Valid" : "Invalid",
                   sensor.timestamp);
        }
    }
    
private:
    // 解析 ROM 字符串（格式：28-3c01b607a2b0）
    static bool parseRomString(const std::string& rom_str, uint8_t* rom) {
        if (rom_str.length() != 23) return false; // 格式: 28-3c01b607a2b0 (2+1+16=19? 实际需要验证)
        
        // 简化实现：跳过家族码后面的连字符
        std::string hex_str = rom_str;
        size_t dash_pos = hex_str.find('-');
        if (dash_pos != std::string::npos) {
            hex_str.erase(dash_pos, 1);
        }
        
        // 需要16进制转换，这里简化处理
        // 实际使用时建议从实际硬件读取 ROM，不需要解析字符串
        return false;
    }
};

class AnyCustomData {
    std::vector<std::any> data;
    
public:
    // 默认构造
    AnyCustomData() = default;
    
    // 可变参数构造
    template<typename... Args>
    AnyCustomData(Args... args) {
        (data.emplace_back(args), ...);
    }
    
    // 添加单个元素
    template<typename T>
    void add(T value) {
        data.emplace_back(value);
    }
    
    // 添加多个元素
    template<typename... Args>
    void addAll(Args... args) {
        (data.emplace_back(args), ...);
    }
    
    // 获取元素（可能抛异常）
    template<typename T>
    T get(size_t index) const {
        return std::any_cast<T>(data[index]);
    }
    
    // 安全获取元素
    template<typename T>
    bool tryGet(size_t index, T& value) const {
        if (index >= data.size()) return false;
        const auto* ptr = std::any_cast<T>(&data[index]);
        if (ptr) {
            value = *ptr;
            return true;
        }
        return false;
    }
    
    // 设置元素
    template<typename T>
    void set(size_t index, T value) {
        if (index < data.size()) {
            data[index] = value;
        }
    }
    
    size_t size() const { return data.size(); }
    void clear() { data.clear(); }
    bool empty() const { return data.empty(); }
    
    // 删除元素
    void erase(size_t index) {
        if (index < data.size()) {
            data.erase(data.begin() + index);
        }
    }
};
#include <any>
#include <vector>
#include <type_traits>

class AnyCustomDataCopy {
    std::vector<std::any> data;
    
public:
    // 默认构造
    AnyCustomDataCopy() = default;
    
    // 可变参数构造
    template<typename... Args>
    AnyCustomDataCopy(Args... args) {
        (data.emplace_back(std::make_any<std::decay_t<Args>>(args)), ...);
    }
    
    // 添加单个元素
    template<typename T>
    void add(T value) {
        data.emplace_back(std::make_any<std::decay_t<T>>(value));
    }
    
    // 添加多个元素
    template<typename... Args>
    void addAll(Args... args) {
        (data.emplace_back(std::make_any<std::decay_t<Args>>(args)), ...);
    }
    
    // 获取元素（可能抛异常）
    template<typename T>
    T get(size_t index) const {
        return std::any_cast<T>(data[index]);
    }
    
    // 安全获取元素
    template<typename T>
    bool tryGet(size_t index, T& value) const {
        if (index >= data.size()) return false;
        const auto* ptr = std::any_cast<T>(&data[index]);
        if (ptr) {
            value = *ptr;
            return true;
        }
        return false;
    }
    
    // 设置元素
    template<typename T>
    void set(size_t index, T value) {
        if (index < data.size()) {
            data[index] = std::make_any<std::decay_t<T>>(value);
        }
    }
    
    size_t size() const { return data.size(); }
    void clear() { data.clear(); }
    bool empty() const { return data.empty(); }
    
    // 删除元素
    void erase(size_t index) {
        if (index < data.size()) {
            data.erase(data.begin() + index);
        }
    }
};
/*
// 无 iostream 的使用示例
int main() {
    // 创建并添加数据
    AnyCustomData data;
    data.add(42);
    data.add(3.14159);
    data.add(std::string("hello"));
    data.add(true);
    data.addAll(100, 2.718, std::string("world"));
    
    // 获取数据
    int intVal = data.get<int>(0);
    double doubleVal = data.get<double>(1);
    std::string strVal = data.get<std::string>(2);
    
    // 安全获取
    bool boolVal;
    if (data.tryGet(3, boolVal)) {
        // boolVal = true
    }
    
    // 检查类型
    if (data.isType<int>(0)) {
        // 是 int 类型
    }
    
    // 遍历
    data.forEach([](const std::any& item) {
        if (item.type() == typeid(int)) {
            int val = std::any_cast<int>(item);
            // 处理 int
        } else if (item.type() == typeid(std::string)) {
            std::string val = std::any_cast<std::string>(item);
            // 处理 string
        }
    });
    
    // 修改数据
    data.set(0, 100);
    data.set(2, std::string("modified"));
    
    // 插入和删除
    data.insert(1, 999);
    data.remove(3);
    data.clear();
    
    return 0;
}
*/