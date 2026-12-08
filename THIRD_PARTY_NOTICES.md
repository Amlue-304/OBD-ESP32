# 第三方声明 / Third-party notices

本项目自身内容使用非商业许可（见 `LICENSE`）。以下内容来自第三方，按各自许可使用。
Project content is licensed for non-commercial use only. The following parts keep their own licences.

## 随仓库分发 / Included in this repository

| 内容 | 位置 | 许可 |
|---|---|---|
| The Badge 固件中的部分改编代码（键盘） | `firmware/mini-gauge/main/keypad.c` | MIT，© 2026 curisama，见 `firmware/mini-gauge/third_party/THE_BADGE_LICENSE` |
| 3D 车辆模型改编版 | `ios/OBDMonitor/Models/SportOwner.usdz` | 原模型 “2018 Mini John Cooper Works” © Ddiaz Design（<https://sketchfab.com/3d-models/2018-mini-john-cooper-works-512f4b36c4204ebc99670c936bdf7566>），CC BY-NC-SA 4.0；本项目改编版沿用 CC BY-NC-SA 4.0 |
| Waveshare ESP32-S3 Touch AMOLED 1.75C 板级支持代码改编部分 | `firmware/mini-gauge/main/display_setup.c`、`panel_start.c` | Apache-2.0，见 `firmware/mini-gauge/third_party/WAVESHARE_BSP_LICENSE` |
| ESP32Watch-Maze 迷宫游戏中的部分改编代码（迷宫生成、碰撞与小球物理） | `firmware/mini-gauge/main/maze_logic.c` | MIT，© 2026 Alex Navarro（<https://github.com/Sethyrus/ESP32Watch-Maze>，提交 428433f），见 `firmware/mini-gauge/third_party/ESP32WATCH_MAZE_LICENSE` |
| Noto Sans CJK SC 字体子集（由 lv_font_conv 转成 LVGL 字体） | `firmware/mini-gauge/main/fonts/mini_ui_cjk_*.c` | SIL Open Font License 1.1，见 `firmware/mini-gauge/main/fonts/NotoSansCJK-OFL.txt` |

## 编译时下载 / Fetched at build time

固件第一次编译时，ESP-IDF 组件管理器会按 `firmware/mini-gauge/dependencies.lock` 下载以下组件，
它们的许可文件随组件一起下载：

- ESP-IDF 及 Espressif 组件（`esp_lcd_co5300`、`esp_lcd_panel_io_additions`、`esp_codec_dev`、`esp_lvgl_adapter`、`zlib` 等）— Apache-2.0；zlib 为 zlib 许可
- LVGL 9 — MIT
- Waveshare `esp32_s3_touch_amoled_1_75c` BSP — Apache-2.0

## 本项目原创素材 / Project artwork

- App 图标、车辆与背景图片、发动机图、像素小车和开机动画由本项目制作，按 `LICENSE` 使用。

## 不随仓库分发 / Not included

- 开机动画：仓库内为原创的通用动画；使用他人角色或作品的动画请只作为本地覆盖文件自用，不要提交。

## 已下线的地图模块 / Retired map module

地图与导航代码（含改编自 MotoNav 的 `map_view`、`map_frame`，OpenStreetMap 示例数据，
OpenFreeMap / FOSSGIS 在线服务的使用）已从主线移除，留档在 git 标签 `archive/map-navigation`；
那里的文件仍按当时的声明和许可使用。
