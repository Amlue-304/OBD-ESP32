# ESP32-OBD

一个开源的车载圆形仪表项目：

- **固件**：Waveshare ESP32-S3 Touch AMOLED 1.75C（466×466 圆形 AMOLED），ESP-IDF 5.5 + LVGL 9。
  通过蓝牙 OBD 适配器读取转速、水温、油量等数据，显示仪表盘。
  另有停车时可玩的倾斜迷宫小游戏（用板载 QMI8658 陀螺仪，车辆行驶时自动暂停）。
- **iPhone App**（SwiftUI）：手机直连 OBD 的仪表和车辆状态、油耗记录；连接圆屏时同步时间和油量设置。

> 圆屏地图与导航已于 2026-12 下线（导航直接用手机），代码留档在 git 标签 `archive/map-navigation`，
> 说明见 [docs/archive/map-navigation.md](docs/archive/map-navigation.md)。

> English summary: open-source round dashboard for cars. ESP32-S3 + 1.75" round AMOLED firmware
> (ESP-IDF 5.5, LVGL 9) shows OBD gauges; a SwiftUI iPhone app reads OBD directly and syncs clock and
> fuel settings to the display over BLE. The former map/navigation module is archived under the git
> tag `archive/map-navigation`. Non-commercial licence.

## 目录

```
firmware/mini-gauge/   圆屏主固件（main/ 源码、tests/ 主机单元测试）
firmware/cx-link-probe*/  OBD 蓝牙适配器探测小工具
ios/                   iPhone App（Xcode 工程 + 主机测试）
tools/                 编译、测试、素材生成脚本
docs/                  设计文档与留档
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
| `firmware/mini-gauge/tools/generate_ui_fonts.py` | 重新生成中文字体子集 |

## 自己的开机动画（不上传）

仓库里的开机动画是通用版本。想在自己的设备上用别的动画，把 `generate_boot_animation.py` 生成的
.bin 文件放到 `firmware/mini-gauge/main/boot_animation_frames.local.bin` 再编译即可。
这个文件已被 `.gitignore` 忽略，不会被提交或公开。

编译日志会显示 `Embedding personal override ...`。

## 手机与圆屏连接

圆屏「设置 › 蓝牙」里点「手机 App」下的「连接」，再在 iPhone App 首页打开「圆盘」。
连接后会自动校时，并把 App 里的油量设置同步到圆屏。

## 许可

- 本项目：**非商业许可**，可免费使用、修改和分享，禁止任何商业用途，见 [LICENSE](LICENSE)。
- 第三方代码、字体和素材见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。

本项目与任何汽车厂商无关。文中出现的车型、品牌名称仅用于说明兼容性，归各自权利人所有。
