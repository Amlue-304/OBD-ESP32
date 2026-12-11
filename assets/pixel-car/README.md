# 像素风 MINI 车模资源归档

2026-12-11 从旧私有仓库 `obd-dashboard`（各 worktree、build/host/artifacts）和 `esp32-obd` 收集。
车模原图是项目原创像素画（见 `THIRD_PARTY_NOTICES.md`）。不包含 iOS 的 `SportOwner.usdz`（CC BY-NC-SA 派生）。

## 当前固件实际使用的版本（不在本目录，改车模请改这些）
| 文件 | 说明 |
|---|---|
| `firmware/mini-gauge/assets/pixel-mini-car-source.png` | 源图 2172×724 RGBA，透明底（blob c50f742，来自 466d653） |
| `tools/generate_pixel_mini_asset.py` | 生成器（需 Pillow）：中段 760–1350 px 横向缩到 90%，高度缩到 138 px，轮毂 48 px、4 帧旋转；输出 RGB565 + 1 bit alpha |
| `firmware/mini-gauge/main/pixel_mini_car.c/.h` | 生成出来的 LVGL 精灵（约 1 MB，放在 flash 里） |
| `firmware/mini-gauge/main/pixel_home.c` | 首页场景：时钟、READY、车模动画（最新版 53e34f5） |

重新生成：`python3 tools/generate_pixel_mini_asset.py`，再跑 `python3 tools/run_firmware_tests.py` 看预览（`build/host/artifacts/mini-home-pixel.ppm`）。

## 历史版本（legacy 提交，2026-11-15 ~ 11-25）
| 文件 | 来源 | 说明 |
|---|---|---|
| `sources/pixel-mini-car-source_v1_83399c0.png` | 83399c0 “Add pixel MINI home…” | 第一版源图 2172×724 |
| `tools/generate_pixel_mini_asset_v1_83399c0.py` | 83399c0 | 第一版生成器 |
| `tools/generate_pixel_mini_asset_v2_466d653.py` | 466d653 “Shorten selected pixel MINI center by ten percent”（codex/pixel-mini-door-proportion） | 加了中段缩短 |
| `generated/pixel_mini_car_v1_83399c0.c/.h` | 83399c0 | v1 生成结果 |
| `generated/pixel_mini_car_v2_466d653.c` | 466d653 | v2 生成结果 |
| `scene/pixel_home_v1_83399c0.c` | 83399c0 | 首页场景 v1 |
| `scene/pixel_home_v2_ebf12ec.c` | ebf12ec “Preserve original pixel MINI wheel artwork” | 保留原始轮毂画法 |
| `scene/pixel_home_v3_eb4dd41.c` | eb4dd41 “Enlarge pixel Home clock and dim Ready yellow” | 时钟放大 |

当前版本：源图 466d653，生成器和 `.c` ce0109f（“Simplify pixel Home with READY and two-way swipes”），`pixel_home.c` 53e34f5（codex/pixel-clock-layout）。

## 预览（466×466 主机渲染截图）
| 文件 | 来源 |
|---|---|
| `previews/mini-home-pixel_v1_pixel-mini-home.png` | obd-dashboard/pixel-mini-home-worktree 的 build/host/artifacts |
| `previews/mini-home-pixel_v2_pixel-mini-door.png` | obd-dashboard/pixel-mini-door-worktree |
| `previews/mini-home-pixel_v3_pixel-home-ready.png`、`mini-home-moving_v3_pixel-home-ready.png` | obd-dashboard/pixel-home-ready-worktree |
| `previews/mini-home-{pixel,moving,live}_current_esp32-obd.png` | esp32-obd 当前主机测试渲染（ppm 转 png） |

所有 legacy 提交在本仓库都以 `refs/legacy-archive/*` 永久保留，可用 `git show <提交>:<路径>` 取任意版本。
