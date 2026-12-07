# 第三方声明 / Third-party notices

本项目自身内容使用非商业许可（见 `LICENSE`）。以下内容来自第三方，按各自许可使用。
Project content is licensed for non-commercial use only. The following parts keep their own licences.

## 随仓库分发 / Included in this repository

| 内容 | 位置 | 许可 |
|---|---|---|
| The Badge 固件中的部分改编代码（键盘、地图块缓存、地图绘制、导航界面、手机地图链路） | `firmware/mini-gauge/main/{keypad,map_block_cache,map_render,nav_ui,map_phone}.c` | MIT，© 2026 curisama，见 `firmware/mini-gauge/third_party/THE_BADGE_LICENSE` |
| 地图位姿预测与旋转逐行采样（改编自 MotoNav 1.75 固件 v7.8.11，修改内容见文件头） | `firmware/mini-gauge/main/{map_view,map_frame}.{c,h}` | MotoNav 非商业使用条款，见 `firmware/mini-gauge/third_party/MOTONAV_LICENSE`；来源 <https://github.com/CharlesXu/MotoNav> |
| 3D 车辆模型改编版 | `ios/OBDMonitor/Models/SportOwner.usdz` | 原模型 “2018 Mini John Cooper Works” © Ddiaz Design（<https://sketchfab.com/3d-models/2018-mini-john-cooper-works-512f4b36c4204ebc99670c936bdf7566>），CC BY-NC-SA 4.0；本项目改编版沿用 CC BY-NC-SA 4.0 |
| Waveshare ESP32-S3 Touch AMOLED 1.75C 板级支持代码改编部分 | `firmware/mini-gauge/main/display_setup.c`、`panel_start.c` | Apache-2.0，见 `firmware/mini-gauge/third_party/WAVESHARE_BSP_LICENSE` |
| Noto Sans CJK SC 字体子集（由 lv_font_conv 转成 LVGL 字体） | `firmware/mini-gauge/main/fonts/mini_ui_cjk_*.c` | SIL Open Font License 1.1，见 `firmware/mini-gauge/main/fonts/NotoSansCJK-OFL.txt` |
| 东京示例道路与测试夹具（由 OpenStreetMap 数据生成） | `firmware/mini-gauge/main/map_tokyo.h`、`firmware/mini-gauge/tests/map_*_fixture.h` | © OpenStreetMap contributors，ODbL 1.0；矢量瓦片结构来自 OpenMapTiles（经 OpenFreeMap 提供） |

## 编译时下载 / Fetched at build time

固件第一次编译时，ESP-IDF 组件管理器会按 `firmware/mini-gauge/dependencies.lock` 下载以下组件，
它们的许可文件随组件一起下载：

- ESP-IDF 及 Espressif 组件（`esp_lcd_co5300`、`esp_lcd_panel_io_additions`、`esp_codec_dev`、`esp_lvgl_adapter`、`zlib` 等）— Apache-2.0；zlib 为 zlib 许可
- LVGL 9 — MIT
- Waveshare `esp32_s3_touch_amoled_1_75c` BSP — Apache-2.0

## 在线服务 / Online services used by the iPhone app

- 地图瓦片：OpenFreeMap（`tiles.openfreemap.org`），数据 © OpenStreetMap contributors（ODbL），
  瓦片结构 © OpenMapTiles。请遵守 <https://openfreemap.org/tos/>。
- 路线规划：FOSSGIS 提供的 OSRM（`routing.openstreetmap.de`）与 Valhalla（`valhalla1.openstreetmap.de`）
  公共演示服务器，仅适合少量个人使用；大量使用请自建服务。

在任何展示地图的界面都应保留 “© OpenStreetMap contributors” 署名。

## 本项目原创素材 / Project artwork

- App 图标、车辆与背景图片、发动机图、像素小车和开机动画由本项目制作，按 `LICENSE` 使用。

## 不随仓库分发 / Not included

- 导航语音：仓库内为静音占位文件，可用 `tools/generate_nav_audio.py` 在自己的 Mac 上生成（macOS 系统语音仅限个人使用）。
- 开机动画：仓库内为原创的通用动画；使用他人角色或作品的动画请只作为本地覆盖文件自用，不要提交。
