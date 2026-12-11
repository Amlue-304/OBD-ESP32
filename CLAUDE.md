# CLAUDE.md — esp32-obd（整合分支 integrate/unified）

本仓库 `/Users/mu/Documents/Projects/esp32-obd` 的 `integrate/unified` 分支是 ESP32 OBD 圆屏仪表的**整合主干**（2026-12-11 建立），以后在 Claude 中继续开发都从这里开始。
整合工作最初在临时副本 `esp32-obd-unified` 中完成，2026-12-11 已合并回本仓库（分支 `integrate/unified`、`port/engine-data`、`port/fault-codes`），该副本文件夹已删除。
用中文和用户沟通。

## 仓库来源
- 基于本仓库（GitHub `Amlue-304/OBD-ESP32`）的 `main`，并已合并本地分支
  `fuel-auto-log-p0`（油耗自动记录）和 `maze-game`（倾斜迷宫）。当前分支：`integrate/unified`。
- 旧私有仓库 `obd-dashboard`（GitHub `Amlue-304/obd-dashboard`）的本机目录已于 2026-12-11 删除。
  它的全部 93 个分支永久保存在本仓库的 `refs/legacy-archive/*`，例如
  `git log refs/legacy-archive/codex/ios-refuel-renewal`、`git diff refs/legacy-archive/main...refs/legacy-archive/<分支>`；
  另有完整 bundle `records/obd-dashboard-history.bundle`（不提交，`git clone` 即可还原）。
  未移植的功能分支清单见 `docs/integration/PORTING_BACKLOG.md`。
- `records/obd-dashboard-salvage/`（不提交）保存了旧目录里的少量独有资料：两个 worktree 的未提交改动补丁、
  开发板出厂 flash 备份 `esp32-1.75c-original-flash.bin`、OBDLink CX 调研资料。
- 像素风 MINI 车模的各历史版本见 `assets/pixel-car/README.md`。

## 技术栈
- 固件：ESP-IDF 5.5 + LVGL 9.5，Bluedroid BLE（NimBLE 关闭），目标板 Waveshare ESP32-S3 Touch AMOLED 1.75C（466×466）。
- 数据源：BLE ELM327 类适配器（主要测试 OBDLink CX，代码里叫 `cx_*`）。支持 CAN 11-bit 500k、ISO9141、KWP2000（K 线）。
- iPhone App：SwiftUI，`ios/OBDMonitor.xcodeproj`，手机直连 OBD，并通过 BLE 与圆屏校时、同步油量。

## ESP-IDF 环境（本机）
- ESP-IDF v5.5.4 在 `~/esp/esp-idf`，工具链在 `~/.espressif`（仅 esp32s3；cmake/ninja 由 `idf_tools.py install cmake ninja` 安装）。
- 每个新终端先执行：`. ~/esp/esp-idf/export.sh`
- 重装：`cd ~/esp/esp-idf && ./install.sh esp32s3 && python3 tools/idf_tools.py install cmake ninja`
- 新 worktree 第一次编译前，可从 `esp32-obd/firmware/mini-gauge/managed_components` 复制组件，省去下载。
- 开发用 worktree：`/Users/mu/Documents/Projects/esp32-obd-integrate`（分支 `integrate/unified`）。

## 常用命令（在 macOS、已激活 ESP-IDF 5.5 的终端）
```sh
python3 tools/build_firmware.py                 # 编译到 build/releases/pending/mini_gauge.bin，不烧录
firmware/mini-gauge/tools/flash_current.sh /dev/cu.xxx   # 保留 NVS 烧录
python3 tools/run_firmware_tests.py             # 固件主机单测（需 cmake、zlib、managed_components）
python3 tools/run_firmware_tests.py --swift     # 加跑 iOS Swift 测试
```
第一次编译会按 `firmware/mini-gauge/dependencies.lock` 下载组件到 `managed_components/`（已 gitignore）。

## 代码地图（firmware/mini-gauge/main）
| 模块 | 作用 |
|---|---|
| `obd.c/.h` | ELM327 响应解析：Mode 01 PID、支持位图、K 线 ECU 识别 |
| `obd_session.c` | 轮询调度、协议探测、按焦点指标调整轮询 |
| `obd_transport.c` | 连接/通知/快照，速度采样环形缓冲 |
| `cx_ble*.c` | BLE 适配器连接（Bluedroid） |
| `telemetry.c` | 指标结构与新鲜度 |
| `dashboard_ui.c`、`settings_ui.c`、`pixel_home.c` | LVGL 界面 |
| `fuel_tracker.c`、`fuel_calibration.c` | 油耗/油量估算 |
| `accel_timer.c`、`accel_ui.c`、`accel_records.c` | 0-100 加速计时 |
| `clock_sync.c`、`map_ble*.c` | 与 iPhone 的 BLE 通道（校时、油量） |
| `wifi_manager.c`、`device_services.c`、`screen_care.c` | Wi-Fi、电源、防烧屏 |

## 工作约定
- 每个任务一个功能分支，基于 `integrate/unified`；保留现有仪表和设置功能。
- 新的解析/调度逻辑必须在 `firmware/mini-gauge/tests/` 加主机单测，并注册到 `tools/run_firmware_tests.py`。
- 许可：本项目为**非商业许可**。只能引入 MIT / BSD / Apache-2.0 / MPL-2.0 等兼容许可的第三方代码，
  并在 `THIRD_PARTY_NOTICES.md` 登记来源；GPL 项目（WiCAN、muki01 系列等）只能参考思路，不能复制代码。
- 不要提交个人开机动画（`*.local.bin`）、日志、车辆采集原始数据或签名信息。
- 地图/导航已下线（标签 `archive/map-navigation`），不要再移植 `refs/legacy-archive` 里的地图分支。
