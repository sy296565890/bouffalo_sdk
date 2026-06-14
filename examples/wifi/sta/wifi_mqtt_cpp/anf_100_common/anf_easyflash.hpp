#pragma once
extern "C" {
    #include "bflb_mtd.h"
    #include "easyflash.h"
}
#include "anf_def.hpp"
#include <map>
#include <any>
#include <vector>
#include <string>
#include <cstring>

// 错误码定义
enum class FlashError {
    SUCCESS = 0,
    KEY_NOT_FOUND = -1,
    BUFFER_TOO_SMALL = -2,
    SAVE_FAILED = -3,
    INVALID_PARAM = -4
};

class AnfEasyFlash {
private:
    AnfEasyFlash() = delete;
    ~AnfEasyFlash() = delete;
    
    static EfErrCode foreach_cb(const char* name, void* arg) {
        auto* keys = static_cast<std::vector<std::string>*>(arg);
        if (name) {
            keys->push_back(std::string(name));
        }
        return EF_NO_ERR;
    }
    
public:
    static int saveBlob(const std::string& key, const void* value, size_t len) {
        if (key.empty() || !value || len == 0) return -1;
        if (ef_set_env_blob(key.c_str(), value, len) != EF_NO_ERR) return -1;
        return (ef_save_env() == EF_NO_ERR) ? 0 : -1;
    }
    
    static int loadBlob(const std::string& key, void* buf, size_t buf_len, size_t* saved_len = nullptr) {
        if (key.empty()) return -1;
        size_t len = 0;
        int ret = ef_get_env_blob(key.c_str(), buf, buf_len, &len);
        if (saved_len) *saved_len = len;
        return (ret > 0) ? 0 : -1;
    }
    
    static size_t getBlobSize(const std::string& key) {
        size_t len = 0;
        ef_get_env_blob(key.c_str(), nullptr, 0, &len);
        return len;
    }
    
    static int saveString(const std::string& key, const std::string& value) {
        return saveBlob(key, value.c_str(), value.size());
    }
    
    static int loadString(const std::string& key, std::string& value) {
        size_t size = getBlobSize(key);
        if (size == 0) return -1;
        
        std::vector<char> buf(size + 1);
        if (loadBlob(key, buf.data(), size) != 0) return -1;
        
        buf[size] = '\0';
        value = buf.data();
        return 0;
    }
    
    static std::string loadStringOrDefault(const std::string& key, const std::string& default_value) {
        std::string value;
        return (loadString(key, value) == 0) ? value : default_value;
    }
    
    template<typename T>
    static int save(const std::string& key, const T& value) {
        return saveBlob(key, &value, sizeof(T));
    }
    
    template<typename T>
    static int load(const std::string& key, T& value) {
        return loadBlob(key, &value, sizeof(T));
    }
    
    template<typename T>
    static T loadOrDefault(const std::string& key, const T& default_value) {
        T value;
        return (load(key, value) == 0) ? value : default_value;
    }
    
    static bool exists(const std::string& key) {
        return getBlobSize(key) > 0;
    }
    
    static bool del(const std::string& key) {
        return ef_del_env(key.c_str()) == EF_NO_ERR;
    }
    
    static std::vector<std::string> getAllKeys() {
        std::vector<std::string> keys;
        ef_foreach_env(foreach_cb, &keys);
        return keys;
    }
};

// ========== Config 基类 ==========
class Config {
public:
    virtual ~Config() = default;
    virtual const char* getKey() const = 0;
    
    // 公共接口
    virtual bool saveToFlash() {
        bool ok = true;
        std::string prefix = std::string(getKey()) + ".";
        
        for (auto& [field_name, changed] : changed_flags_) {
            if (!changed) continue;
            
            std::string full_key = prefix + field_name;
            auto it = fields_.find(field_name);
            if (it == fields_.end()) continue;
            
            if (saveAny(full_key, it->second)) {
                changed_flags_[field_name] = false;
            } else {
                ok = false;
            }
        }
        
        return ok;
    }
    
    virtual bool loadFromFlash() {
        bool ok = true;
        
        std::vector<std::string> all_keys = AnfEasyFlash::getAllKeys();
        std::string prefix = std::string(getKey()) + ".";
        
        for (const auto& full_key : all_keys) {
            if (full_key.find(prefix) == 0) {
                std::string field_name = full_key.substr(prefix.length());
                auto it = fields_.find(field_name);
                
                if (it != fields_.end()) {
                    if (loadAny(full_key, it->second)) {
                        changed_flags_[field_name] = false;
                    } else {
                        ok = false;
                    }
                } else {
                    std::any new_value;
                    if (loadAnyAuto(full_key, new_value)) {
                        fields_[field_name] = new_value;
                        changed_flags_[field_name] = false;
                    } else {
                        ok = false;
                    }
                }
            }
        }
        
        return ok;
    }
    
    // 公共的 Setter/Getter
    void set(const std::string& field_name, const std::any& value, bool mark_changed = true) {
        fields_[field_name] = value;
        changed_flags_[field_name] = true;
    }
    
    template<typename T>
    T get(const std::string& field_name) const {
        auto it = fields_.find(field_name);
        if (it != fields_.end()) {
            return std::any_cast<T>(it->second);
        }
        return T{};
    }
    
    void printAll() const {
        printf("=== %s Config ===\n", getKey());
        for (const auto& [field_name, value] : fields_) {
            printf("  %s: %s\n", field_name.c_str(), anyToString(value).c_str());
        }
    }
    
protected:
    std::map<std::string, std::any> fields_;
    std::map<std::string, bool> changed_flags_;
private:
    bool loadAnyAuto(const std::string& full_key, std::any& value) {
        size_t data_size = AnfEasyFlash::getBlobSize(full_key);
        
        // 尝试作为字符串加载
        std::string str_val;
        if (AnfEasyFlash::loadString(full_key, str_val) == 0) {
            value = str_val;
            return true;
        }
        
        // 根据数据大小判断类型
        if (data_size == sizeof(int)) {
            int val = AnfEasyFlash::loadOrDefault(full_key, 0);
            value = val;
            return true;
        }
        else if (data_size == sizeof(float)) {
            float val = AnfEasyFlash::loadOrDefault(full_key, 0.0f);
            value = val;
            return true;
        }
        else if (data_size == sizeof(double)) {
            double val = AnfEasyFlash::loadOrDefault(full_key, 0.0);
            value = val;
            return true;
        }
        else if (data_size == sizeof(bool)) {
            bool val = AnfEasyFlash::loadOrDefault(full_key, false);
            value = val;
            return true;
        }
        else if (data_size == sizeof(long)) {
            long val = AnfEasyFlash::loadOrDefault(full_key, 0L);
            value = val;
            return true;
        }
        else if (data_size == sizeof(char)) {
            char val = AnfEasyFlash::loadOrDefault(full_key, '\0');
            value = val;
            return true;
        }
        
        return false;
    }
    
    bool loadAny(const std::string& full_key, std::any& value) {
        if (value.type() == typeid(std::string)) {
            std::string val;
            if (AnfEasyFlash::loadString(full_key, val) == 0) {
                value = val;
                return true;
            }
        }
        else if (value.type() == typeid(int)) {
            int val = AnfEasyFlash::loadOrDefault(full_key, 0);
            value = val;
            return true;
        }
        else if (value.type() == typeid(double)) {
            double val = AnfEasyFlash::loadOrDefault(full_key, 0.0);
            value = val;
            return true;
        }
        else if (value.type() == typeid(float)) {
            float val = AnfEasyFlash::loadOrDefault(full_key, 0.0f);
            value = val;
            return true;
        }
        else if (value.type() == typeid(bool)) {
            bool val = AnfEasyFlash::loadOrDefault(full_key, false);
            value = val;
            return true;
        }
        else if (value.type() == typeid(long)) {
            long val = AnfEasyFlash::loadOrDefault(full_key, 0L);
            value = val;
            return true;
        }
        else if (value.type() == typeid(long long)) {
            long long val = AnfEasyFlash::loadOrDefault(full_key, 0LL);
            value = val;
            return true;
        }
        else if (value.type() == typeid(unsigned int)) {
            unsigned int val = AnfEasyFlash::loadOrDefault(full_key, 0U);
            value = val;
            return true;
        }
        else if (value.type() == typeid(unsigned long)) {
            unsigned long val = AnfEasyFlash::loadOrDefault(full_key, 0UL);
            value = val;
            return true;
        }
        else if (value.type() == typeid(short)) {
            short val = AnfEasyFlash::loadOrDefault(full_key, (short)0);
            value = val;
            return true;
        }
        else if (value.type() == typeid(unsigned short)) {
            unsigned short val = AnfEasyFlash::loadOrDefault(full_key, (unsigned short)0);
            value = val;
            return true;
        }
        else if (value.type() == typeid(char)) {
            char val = AnfEasyFlash::loadOrDefault(full_key, '\0');
            value = val;
            return true;
        }
        else if (value.type() == typeid(unsigned char)) {
            unsigned char val = AnfEasyFlash::loadOrDefault(full_key, (unsigned char)0);
            value = val;
            return true;
        }
        else if (value.type() == typeid(const char*)) {
            std::string val = AnfEasyFlash::loadStringOrDefault(full_key, "");
            value = val;
            return true;
        }
        else if (value.type() == typeid(char*)) {
            std::string val = AnfEasyFlash::loadStringOrDefault(full_key, "");
            value = val;
            return true;
        }
        
        return false;
    }
    
    bool saveAny(const std::string& full_key, const std::any& value) {
        if (value.type() == typeid(std::string)) {
            return AnfEasyFlash::saveString(full_key, std::any_cast<std::string>(value)) == 0;
        }
        else if (value.type() == typeid(int)) {
            return AnfEasyFlash::save(full_key, std::any_cast<int>(value)) == 0;
        }
        else if (value.type() == typeid(double)) {
            return AnfEasyFlash::save(full_key, std::any_cast<double>(value)) == 0;
        }
        else if (value.type() == typeid(float)) {
            return AnfEasyFlash::save(full_key, std::any_cast<float>(value)) == 0;
        }
        else if (value.type() == typeid(bool)) {
            return AnfEasyFlash::save(full_key, std::any_cast<bool>(value)) == 0;
        }
        else if (value.type() == typeid(long)) {
            return AnfEasyFlash::save(full_key, std::any_cast<long>(value)) == 0;
        }
        else if (value.type() == typeid(long long)) {
            return AnfEasyFlash::save(full_key, std::any_cast<long long>(value)) == 0;
        }
        else if (value.type() == typeid(unsigned int)) {
            return AnfEasyFlash::save(full_key, std::any_cast<unsigned int>(value)) == 0;
        }
        else if (value.type() == typeid(unsigned long)) {
            return AnfEasyFlash::save(full_key, std::any_cast<unsigned long>(value)) == 0;
        }
        else if (value.type() == typeid(short)) {
            return AnfEasyFlash::save(full_key, std::any_cast<short>(value)) == 0;
        }
        else if (value.type() == typeid(unsigned short)) {
            return AnfEasyFlash::save(full_key, std::any_cast<unsigned short>(value)) == 0;
        }
        else if (value.type() == typeid(char)) {
            return AnfEasyFlash::save(full_key, std::any_cast<char>(value)) == 0;
        }
        else if (value.type() == typeid(unsigned char)) {
            return AnfEasyFlash::save(full_key, std::any_cast<unsigned char>(value)) == 0;
        }
        else if (value.type() == typeid(const char*)) {
            return AnfEasyFlash::saveString(full_key, std::any_cast<const char*>(value)) == 0;
        }
        else if (value.type() == typeid(char*)) {
            return AnfEasyFlash::saveString(full_key, std::any_cast<char*>(value)) == 0;
        }
        
        return false;
    }
    
    std::string anyToString(const std::any& data) const {
        if (data.type() == typeid(std::string)) {
            return std::any_cast<std::string>(data);
        } else if (data.type() == typeid(int)) {
            return std::to_string(std::any_cast<int>(data));
        } else if (data.type() == typeid(double)) {
            return std::to_string(std::any_cast<double>(data));
        } else if (data.type() == typeid(float)) {
            return std::to_string(std::any_cast<float>(data));
        } else if (data.type() == typeid(bool)) {
            return std::any_cast<bool>(data) ? "true" : "false";
        } else if (data.type() == typeid(long)) {
            return std::to_string(std::any_cast<long>(data));
        } else if (data.type() == typeid(long long)) {
            return std::to_string(std::any_cast<long long>(data));
        } else if (data.type() == typeid(unsigned int)) {
            return std::to_string(std::any_cast<unsigned int>(data));
        } else if (data.type() == typeid(char)) {
            return std::string(1, std::any_cast<char>(data));
        }
        return "";
    }
};