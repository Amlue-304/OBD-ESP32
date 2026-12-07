# ESP32-OBD

一个开源的车载圆形仪表 + 导航小屏项目：

- **固件**：Waveshare ESP32-S3 Touch AMOLED 1.75C（466×466 圆形 AMOLED），ESP-IDF 5.5 + LVGL 9。
  通过蓝牙 OBD 适配器读取转速、水温、油量等数据，显示仪表盘；同时接收 iPhone 发来的地图和导航信息。
- **iPhone App**（SwiftUI）：用 OpenStreetMap 开源数据在手机上渲染调色板地图瓦片，通过 BLE 发给圆屏；
  提供路线规划、转弯提示、离线地图、油耗记录等功能。

适合在国外、不能用高德/百度 SDK 的场景，地图与路线全部基于 OpenStreetMap 生态。

> English summary: open-source round dashboard for cars. ESP32-S3 + 1.75" round AMOLED firmware
> (ESP-IDF 5.5, LVGL 9) shows OBD gauges and turn-by-turn navigation; a SwiftUI iPhone app renders
> OpenStreetMap vector tiles into palette tiles and streams them over BLE. Non-commercial licence.

## 目录

```
firmware/mini-gauge/   圆屏主固件（main/ 源码、tests/ 主机单元测试）
firmware/cx-link-probe*/  OBD 蓝牙适配器探测小工具
ios/                   iPhone App（Xcode 工程 + 主机测试）
tools/                 编译、测试、素材生成脚本
docs/                  设计文档
```

## 硬件

- Waveshare ESP32-S3 Touch AMOLED 1.75C（CO5300 屏、CST9217 触摸、AXP2101 电源、ES8311 音频）
- 支持 BLE 的 ELM327 类 OBD 适配器
- iPhone（iOS 17 及以上）

## 编译固件

先安装并激活 ESP-IDF 5.5，然后在仓库根目录运行：

```sh
python3 tools/build_firmware.py
```

第一次编译会按 `dependencies.lock` 下载组件。结果在 `build/releases/pending/mini_gauge.bin`，
脚本**不会**自动烧录。烧录（保留 Wi-Fi、配对等 NVS 数据）：

```sh
firmware/mini-gauge/tools/flash_current.sh /dev/cu.你的串口
```

## 编译 iPhone App

用 Xcode 打开 `ios/OBDMonitor.xcodeproj`。真机安装前请在 Signing 里选择你自己的 Team，
并把 Bundle Identifier（默认 `org.example.esp32obd`）改成你自己的。模拟器编译：

```sh
xcodebuild -project ios/OBDMonitor.xcodeproj -scheme OBDMonitor \
  -configuration Debug -destination 'generic/platform=iOS Simulator' \
  -derivedDataPath build/ios-simulator CODE_SIGNING_ALLOWED=NO build
```

三维车模 `ios/OBDMonitor/Models/SportOwner.usdz` 改编自 Ddiaz Design 的 CC BY-NC-SA 4.0 模型，
署名和许可见 App 内“模型来源与许可”页面和 THIRD_PARTY_NOTICES.md。

## 测试

```sh
python3 tools/run_firmware_tests.py            # 固件主机测试（需要 cmake、zlib）
python3 tools/run_firmware_tests.py --swift    # 另外跑 iPhone 端 Swift 测试
```

## 素材生成

| 脚本 | 作用 |
|---|---|
| `tools/draw_boot_animation.py` + `tools/generate_boot_animation.py` | 用代码画开机动画并打包进固件 |
| `tools/generate_nav_audio.py` | 在自己的 Mac 上生成中文转弯语音（仓库内为静音占位） |
| `firmware/mini-gauge/tools/generate_ui_fonts.py` | 重新生成中文字体子集 |
| `tools/fetch_map_fixtures.py` | 下载测试用的公开地图瓦片 |

## 自己的开机动画和语音（不上传）

仓库里的开机动画和语音都是通用版本。想在自己的设备上用别的素材，把文件按下面的名字放好再编译即可。
这些文件已被 `.gitignore` 忽略，不会被提交或公开：

| 用途 | 放到这里 |
|---|---|
| 开机动画（`generate_boot_animation.py` 生成的 .bin 格式） | `firmware/mini-gauge/main/boot_animation_frames.local.bin` |
| 转弯语音（单声道 16 位 22050 Hz PCM） | `firmware/mini-gauge/main/audio/<名字>.local.pcm`，例如 `left.local.pcm` |

编译日志会显示 `Embedding personal override ...`。

## 地图引擎路线图

计划把圆屏地图改为“6×6 瓦片环 + 双核逐行采样 + 直接 DMA 推屏”的结构，
让行驶中可以车头朝上平滑旋转。设计见 [docs/map-engine-design.md](docs/map-engine-design.md)。
目前已完成纯 C 核心并通过主机测试：瓦片环 `map_ring`、旋转逐行采样 `map_frame`、
位姿预测与平滑相机 `map_view`（后两者改编自 [MotoNav](https://github.com/CharlesXu/MotoNav)）。
**尚未接入圆屏显示流程**，下一步是替换 `nav_ui` 的地图绘制。

## 许可

- 本项目：**非商业许可**，可免费使用、修改和分享，禁止任何商业用途，见 [LICENSE](LICENSE)。
- 改编自 MotoNav 的文件同时遵守 [MotoNav 非商业使用条款](firmware/mini-gauge/third_party/MOTONAV_LICENSE)。
- 第三方代码、字体和地图数据见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
- 地图数据 © OpenStreetMap contributors（ODbL）。

本项目与任何汽车厂商无关。文中出现的车型、品牌名称仅用于说明兼容性，归各自权利人所有。
