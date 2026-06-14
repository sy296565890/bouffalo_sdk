#pragma once

#include <unordered_map>
#include <vector>
#include <string>
#include <functional>
#include <algorithm>
#include <any>
#include <cstdio>
#include <type_traits>

// ==================== 类型定义 ====================
typedef uint32_t sub_id_t;

// ==================== 辅助类型萃取 ====================
namespace detail {
    // 提取 Callable 的第二个参数类型（假设签名是 void(void*, const T&)）
    template<typename Callable>
    struct ExtractHandlerType;
    
    // Lambda 的 operator() 可能是 const 或非 const
    template<typename R, typename C, typename Arg1, typename Arg2>
    struct ExtractHandlerType<R(C::*)(Arg1, Arg2) const> {
        using sender_type = Arg1;
        using data_type = std::remove_reference_t<Arg2>;
    };
    
    template<typename R, typename C, typename Arg1, typename Arg2>
    struct ExtractHandlerType<R(C::*)(Arg1, Arg2)> {
        using sender_type = Arg1;
        using data_type = std::remove_reference_t<Arg2>;
    };
    
    // 对于 std::function 类型
    template<typename R, typename Arg1, typename Arg2>
    struct ExtractHandlerType<std::function<R(Arg1, Arg2)>> {
        using sender_type = Arg1;
        using data_type = std::remove_reference_t<Arg2>;
    };
}

// ==================== 事件中心（简化 C++20 版本）====================
class EventCenter : public Singleton<EventCenter> {
private:
    struct Subscription {
        sub_id_t id;
        std::function<void(void* sender, std::any data)> handler;
        bool once;
        
        Subscription(sub_id_t sid, std::function<void(void* sender, std::any data)>&& h, bool one_time = false)
            : id(sid), handler(std::move(h)), once(one_time) {}
        
        Subscription(const Subscription&) = delete;
        Subscription& operator=(const Subscription&) = delete;
        
        Subscription(Subscription&& other) noexcept
            : id(other.id), handler(std::move(other.handler)), once(other.once) {}
        
        Subscription& operator=(Subscription&& other) noexcept {
            if (this != &other) {
                id = other.id;
                handler = std::move(other.handler);
                once = other.once;
            }
            return *this;
        }
    };
    
    std::unordered_map<std::string, std::vector<Subscription>> subscribers_;
    sub_id_t next_id_;
    bool initialized_;
    
public:
    EventCenter() 
        : next_id_(1)
        , initialized_(false) 
    {}
    
    ~EventCenter() {
        destroy();
    }
    
    void init() {
        if (initialized_) return;
        subscribers_.clear();
        next_id_ = 1;
        initialized_ = true;
        printf("[EventCenter] Initialized\n");
    }
    
    void destroy() {
        if (initialized_) {
            subscribers_.clear();
            next_id_ = 1;
            initialized_ = false;
            printf("[EventCenter] Destroyed\n");
        }
    }
    
    bool isInitialized() const {
        return initialized_;
    }
    
    // ========== 订阅（自动类型推导）==========
    
    template<typename Callable>
    sub_id_t subscribe(const std::string& event_name, Callable&& handler) {
        if (!initialized_) {
            printf("[EventCenter] Not initialized\n");
            return 0;
        }
        
        if (event_name.empty()) {
            printf("[EventCenter] Invalid subscription: empty event name\n");
            return 0;
        }
        
        // 自动推导数据类型
        using CleanCallable = std::decay_t<Callable>;
        using T = typename detail::ExtractHandlerType<decltype(&CleanCallable::operator())>::data_type;
        
        auto wrapped = [h = std::forward<Callable>(handler)](void* sender, std::any data) {
            try {
                const T& typed_data = std::any_cast<const T&>(data);
                h(sender, typed_data);
            } catch (const std::bad_any_cast& e) {
                printf("[EventCenter] Type mismatch in subscription\n");
            }
        };
        
        sub_id_t id = next_id_++;
        subscribers_[event_name].emplace_back(id, std::move(wrapped), false);
        
        printf("[EventCenter] Subscribed: '%s', id=%u\n", event_name.c_str(), id);
        return id;
    }
    
    template<typename Callable>
    sub_id_t subscribeOnce(const std::string& event_name, Callable&& handler) {
        if (!initialized_) {
            printf("[EventCenter] Not initialized\n");
            return 0;
        }
        
        if (event_name.empty()) {
            printf("[EventCenter] Invalid subscription: empty event name\n");
            return 0;
        }
        
        using CleanCallable = std::decay_t<Callable>;
        using T = typename detail::ExtractHandlerType<decltype(&CleanCallable::operator())>::data_type;
        
        auto wrapped = [h = std::forward<Callable>(handler)](void* sender, std::any data) {
            try {
                const T& typed_data = std::any_cast<const T&>(data);
                h(sender, typed_data);
            } catch (const std::bad_any_cast& e) {
                printf("[EventCenter] Type mismatch in subscription\n");
            }
        };
        
        sub_id_t id = next_id_++;
        subscribers_[event_name].emplace_back(id, std::move(wrapped), true);
        
        printf("[EventCenter] Subscribed (once): '%s', id=%u\n", event_name.c_str(), id);
        return id;
    }
    
    // ========== 发布（值拷贝版本）==========
    
    template<typename T>
    void publish(const std::string& event_name, void* sender, T data) {
        if (!initialized_) {
            printf("[EventCenter] Not initialized\n");
            return;
        }
        
        if (event_name.empty()) return;
        
        auto it = subscribers_.find(event_name);
        if (it == subscribers_.end()) return;
        
        // https://chat.deepseek.com/a/chat/s/85057d0a-249a-4a6d-bf59-06ff3d7f8ba2
        // // 值拷贝：创建一份数据的副本传递给所有订阅者
        // std::any data_copy = std::make_any<T>(std::move(data));  这样原始数据还有效吗？答案是：无效
        // 值拷贝：创建一份数据的副本传递给所有订阅者
        // 显式拷贝，语义清晰
        std::any data_copy = std::make_any<T>(data);
        // // 移动构造，避免额外拷贝
        // std::any data_copy = std::make_any<T>(std::move(data));
        // 完美转发
        // std::any data_copy = std::make_any<T>(std::forward<T>(data));
        // // 使用
        // KeyEventData data{...};
        // ec_pub("key", sender, data);                    // 左值：拷贝一次
        // ec_pub("key", sender, KeyEventData{...});       // 右值：零拷贝
        
        std::vector<sub_id_t> once_ids;
        for (const auto& sub : it->second) {
            if (sub.once) {
                once_ids.push_back(sub.id);
            }
        }
        
        for (const auto& sub : it->second) {
            if (sub.handler) {
                sub.handler(sender, data_copy);
            }
        }
        
        if (!once_ids.empty()) {
            auto& subs = it->second;
            subs.erase(std::remove_if(subs.begin(), subs.end(),
                [&once_ids](const Subscription& sub) {
                    return std::find(once_ids.begin(), once_ids.end(), sub.id) != once_ids.end();
                }), subs.end());
            
            if (subs.empty()) {
                subscribers_.erase(it);
            }
        }
    }
    
    void publish(const std::string& event_name, void* sender, const std::string& data) {
        publish<std::string>(event_name, sender, data);
    }
    
    bool unsubscribe(const std::string& event_name, sub_id_t id) {
        if (!initialized_) return false;
        if (event_name.empty() || id == 0) return false;
        
        auto it = subscribers_.find(event_name);
        if (it == subscribers_.end()) return false;
        
        auto& subs = it->second;
        auto original_size = subs.size();
        subs.erase(std::remove_if(subs.begin(), subs.end(),
            [id](const Subscription& sub) { return sub.id == id; }), subs.end());
        
        if (subs.empty()) {
            subscribers_.erase(it);
        }
        
        bool removed = subs.size() != original_size;
        if (removed) {
            printf("[EventCenter] Unsubscribed: '%s', id=%u\n", event_name.c_str(), id);
        }
        return removed;
    }
    
    void clear(const std::string& event_name) {
        if (!initialized_) return;
        if (event_name.empty()) return;
        
        subscribers_.erase(event_name);
        printf("[EventCenter] Cleared: '%s'\n", event_name.c_str());
    }
    
    void clearAll() {
        if (!initialized_) return;
        
        subscribers_.clear();
        next_id_ = 1;
        printf("[EventCenter] Cleared all\n");
    }
    
    size_t getSubscriberCount(const std::string& event_name) const {
        if (!initialized_ || event_name.empty()) return 0;
        
        auto it = subscribers_.find(event_name);
        return (it != subscribers_.end()) ? it->second.size() : 0;
    }
    
    bool hasSubscriber(const std::string& event_name) const {
        return getSubscriberCount(event_name) > 0;
    }
    
    size_t getTotalSubscriberCount() const {
        if (!initialized_) return 0;
        
        size_t total = 0;
        for (const auto& pair : subscribers_) {
            total += pair.second.size();
        }
        return total;
    }
};

// ========== 全局便捷函数 ==========
inline void ec_init() { 
    EventCenter::GetInstance()->init(); 
}

inline void ec_destroy() { 
    EventCenter::GetInstance()->destroy(); 
}

// 自动推导类型版本（推荐）
inline auto ec_sub(const std::string& name, auto&& handler) {
    return EventCenter::GetInstance()->subscribe(name, std::forward<decltype(handler)>(handler));
}

inline auto ec_sub_once(const std::string& name, auto&& handler) {
    return EventCenter::GetInstance()->subscribeOnce(name, std::forward<decltype(handler)>(handler));
}

template<typename T>
inline void ec_pub(const std::string& name, void* sender, T data) {
    EventCenter::GetInstance()->publish<T>(name, sender, std::move(data));
}

inline void ec_pub(const std::string& name, void* sender, const std::string& data) {
    EventCenter::GetInstance()->publish(name, sender, data);
}

inline bool ec_unsub(const std::string& name, sub_id_t id) {
    return EventCenter::GetInstance()->unsubscribe(name, id);
}

inline void ec_clear(const std::string& name) {
    EventCenter::GetInstance()->clear(name);
}

inline void ec_clear_all() {
    EventCenter::GetInstance()->clearAll();
}

inline size_t ec_count(const std::string& name) {
    return EventCenter::GetInstance()->getSubscriberCount(name);
}