cmake_minimum_required(VERSION 3.15)

find_package(bouffalo_sdk REQUIRED HINTS $ENV{BL_SDK_BASE})

# User
# sdk_add_compile_definitions(-DCONFIG_CLI_CMD_ENABLE)
# sdk_add_compile_options(-DMQTT_USE_CUSTOM_SOCKET_HANDLE)
# Disable LTO to avoid toolchain lto issues in some environments
sdk_add_compile_options(-fno-lto)
sdk_add_link_options(-fno-lto)

# ========== 源文件收集 ==========
# 收集 anf_ 目录下的所有源文件
file(GLOB_RECURSE ANF_C_SOURCES "anf_*/*.c" "anf_*/*/*.c")
file(GLOB_RECURSE ANF_CPP_SOURCES "anf_*/*.cpp" "anf_*/*/*.cpp" "anf_*/*.hpp" "anf_*/*/*.hpp")

# 添加运行时支持文件
target_sources(app PRIVATE 
    ${ANF_C_SOURCES} 
    ${ANF_CPP_SOURCES}
)

# ========== 头文件路径 ==========
# 收集所有 anf_ 目录下的头文件路径（支持 .h 和 .hpp）
foreach(ext IN ITEMS h hpp)
    file(GLOB_RECURSE anf_headers "anf_*/*.${ext}")
    foreach(header ${anf_headers})
        get_filename_component(header_dir ${header} DIRECTORY)
        sdk_add_include_directories(${header_dir})
    endforeach()
endforeach()

# 添加所有 anf_ 开头的顶级目录作为包含路径
file(GLOB anf_dirs CONFIGURE_DEPENDS "anf_*")
foreach(dir ${anf_dirs})
    if(IS_DIRECTORY ${dir})
        sdk_add_include_directories(${dir})
    endif()
endforeach()

# 添加当前目录
sdk_add_include_directories(.)

# ========== 主文件设置 ==========
sdk_set_main_file(main.cpp)

# ========== 项目设置 ==========
project(wifi_mqtt_cpp)