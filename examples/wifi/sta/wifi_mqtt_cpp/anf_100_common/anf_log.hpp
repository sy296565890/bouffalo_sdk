#pragma once

#include <cstdio>
#include <cstdarg>

enum class LogLevel {
    DEBUG = 0,
    INFO,
    WARN,
    ERROR,
    NONE
};

class LogManager {
private:
    LogManager() : current_level_(LogLevel::INFO) {}
    LogManager(const LogManager&) = delete;
    LogManager& operator=(const LogManager&) = delete;
    
    LogLevel current_level_;
    
public:
    static LogManager& getInstance() {
        static LogManager instance;
        return instance;
    }
    
    void setLevel(LogLevel level) {
        current_level_ = level;
    }
    
    void log(LogLevel level, const char* tag, const char* format, ...) {
        if (level < current_level_) return;
        
        const char* prefix[] = {"[D]", "[I]", "[W]", "[E]", "[-]"};
        printf("%s[%s] ", prefix[(int)level], tag);
        
        va_list args;
        va_start(args, format);
        vprintf(format, args);
        va_end(args);
        
        printf("\n");
        fflush(stdout);
    }
};

#define LOG_D(tag, ...) LogManager::getInstance().log(LogLevel::DEBUG, tag, __VA_ARGS__)
#define LOG_I(tag, ...) LogManager::getInstance().log(LogLevel::INFO, tag, __VA_ARGS__)
#define LOG_W(tag, ...) LogManager::getInstance().log(LogLevel::WARN, tag, __VA_ARGS__)
#define LOG_E(tag, ...) LogManager::getInstance().log(LogLevel::ERROR, tag, __VA_ARGS__)