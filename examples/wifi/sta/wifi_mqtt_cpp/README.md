wifi_mqtt_cpp 示例（C++ / pthread）

简介
- 基于 wifi_mqtt_old，main 已改为 C++（main.cpp）。
- 发布/订阅程序已改写为 C++，使用 POSIX pthread（FreeRTOS POSIX 实现）。

构建（本地）
- 在 PowerShell 设置环境并构建：
  $env:BL_SDK_BASE='G:\\ai-m62-12f\\bouffalo_sdk'; $env:PATH='G:\\ai-m62-12f\\bouffalo_sdk\\tools;'+$env:PATH; make -C examples\wifi\sta\wifi_mqtt_cpp CHIP=bl616 -j8

注意
- Windows 环境下若没有 python3，会使用 tools/python3.bat shim（已添加本地修复）。
- 线程使用 pthread_create/pthread_cancel/pthread_join；FreeRTOS POSIX 的行为与标准 Linux pthread 有差异，请在设备上验证取消和清理逻辑。

刷写（示例）
- make -C examples\wifi\sta\wifi_mqtt_cpp flash CHIP=bl616 COMX=COM3

问题/下一步
- 可在设备上运行并验证 MQTT 发布/订阅，或要求对线程取消处理做更严格的清理（我可以继续）。