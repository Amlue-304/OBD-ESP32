# GitHub 开源 ESP32 OBD 工程调研（2026-12-11）

数据来自 GitHub 搜索（星数与最后推送日期为调研当天）。本项目是**非商业许可**，只能复用宽松许可代码；GPL 只作参考。

| 工程 | ★ | 许可 | 框架 | 要点 | 对我们的用途 |
|---|---|---|---|---|---|
| [PowerBroker2/ELMduino](https://github.com/PowerBroker2/ELMduino) | 961 | MIT | Arduino | 最流行的 ELM327 库，PID 公式全、非阻塞状态机 | 对照补全 PID 换算公式和 ELM 初始化命令；不直接引入（Arduino 依赖） |
| [meatpiHQ/wican-fw](https://github.com/meatpiHQ/wican-fw) | 880 | GPL-3.0 | ESP-IDF | ESP32 原生 CAN 适配器，WiFi/BLE、ELM327 仿真、MQTT/HA | 仅参考架构（TWAI + ELM 仿真）；不可复制 |
| [lahirunirmalx/esp-obd-ii](https://github.com/lahirunirmalx/esp-obd-ii) | 8 | MIT | ESP-IDF 组件 | 读 PID、支持位图、DTC | 候选：DTC（Mode 03/07/0A）解析参考或引入 |
| [Kostovite/TWAI_ISO-TP](https://github.com/Kostovite/TWAI_ISO-TP) | 5 | MIT | ESP32 TWAI | ISO-TP 多帧收发 | 候选：将来加原生 CAN 直连时的传输层 |
| [erdemerciyas/ESP32-S3-OBD2](https://github.com/erdemerciyas/ESP32-S3-OBD2) | 24 | MIT | ESP-IDF + LVGL | Waveshare 2.1" 圆屏 + ELM327，和我们最像 | UI/适配器兼容性参考 |
| [erdemerciyas/K-line-Ecu](https://github.com/erdemerciyas/K-line-Ecu) | 5 | MIT | ESP-IDF | KWP2000 / ISO9141 直连 K 线 | 将来做无适配器 K 线时参考 |
| [Gnzlt/ESP32-S3-Touch-OBD2](https://github.com/Gnzlt/ESP32-S3-Touch-OBD2) | 52 | MIT | Arduino/LVGL | Waveshare 触摸屏 + BLE ELM327 | BLE 适配器（Veepeak/Vgate 等）UUID 兼容表参考 |
| [codingABI/id3esp32obd2](https://github.com/codingABI/id3esp32obd2) | 37 | BSD-2 | Arduino | ESP32 自制 OBD 加密狗 + App | UDS 厂商 PID 读取思路 |
| [limiter121/esp32-obd2-emulator](https://github.com/limiter121/esp32-obd2-emulator) | 509 | MPL-2.0 | ESP-IDF | ESP32 + CAN 收发器的 OBD 仿真器 | 台架测试：不上车也能跑 CAN 回归 |
| [muki01/OBD2_CAN_Bus_Library](https://github.com/muki01/OBD2_CAN_Bus_Library) / [OBD2_KLine_Library](https://github.com/muki01/OBD2_KLine_Library) | 50/110 | GPL-3.0 | Arduino | TWAI / K 线库，较完整 | 仅参考 |
| [VaAndCob/ESP32-Bluetooth-OBD2-Gauge](https://github.com/VaAndCob/ESP32-Bluetooth-OBD2-Gauge) | 487 | 未声明 | Arduino (CYD) | 流行的 DIY 仪表 | 无许可，不能复用代码 |

## 结论
1. 本机代码在完整度上已超过上述所有开源项目（多协议探测、单测、iPhone 伴侣），**不需要换底座**，也不需要改用 Arduino。
2. 值得吸收的是“能力”而不是“整套代码”：
   - **DTC 故障码**（legacy 已有 iPhone 端实现；固件端可参考 esp-obd-ii，MIT）。
   - **PID 换算表补全**（对照 ELMduino，MIT）。
   - **更多 BLE 适配器兼容**（Vgate / Veepeak / 通用 FFE0/FFF0 服务，对照 Gnzlt 与 ELMduino 文档）。
   - **可选原生 CAN（TWAI）直连**：去掉 ELM327 适配器，需加 CAN 收发器（如 SN65HVD230）；传输层参考 TWAI_ISO-TP（MIT）。
   - **台架仿真**：用 esp32-obd2-emulator（MPL-2.0，可作为独立工具使用）做不上车回归。
