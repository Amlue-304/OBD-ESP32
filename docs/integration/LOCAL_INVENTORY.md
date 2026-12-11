# 本机 OBD 工程盘点（2026-12-11）

> 2026-12-11 清理后：只保留 `esp32-obd`（主仓库）和 worktree `esp32-obd-integrate`（`integrate/unified`）。下表的 `obd-dashboard`、`esp32-obd-accel-timer`、`esp32-obd-maze-game` 已删除；旧分支在 `refs/legacy-archive/*`，完整历史在 `records/obd-dashboard-history.bundle`。

扫描范围：`/Users/mu/Documents/Projects`。与 OBD 相关的只有下面这些，其余目录（learning-site、neu、home-ai-gateway、resale-valuation）无关。

| 路径 | 性质 | 分支 / 状态 | 说明 |
|---|---|---|---|
| `esp32-obd/` | Git 仓库，remote `Amlue-304/OBD-ESP32`（开源版） | 检出 `fuel-auto-log-p0`；17 个提交；`.gitignore` 有 1 处未提交修改 | 2026-12-07 从私有仓库整理出的公开版本，非商业许可。固件 + iPhone App。 |
| `esp32-obd-accel-timer/` | `esp32-obd` 的 worktree | 分支 `main` | 加速计时功能已合入 main，只是 main 的检出。 |
| `esp32-obd-maze-game/` | `esp32-obd` 的 worktree | 分支 `maze-game`（比 main 多 2 个提交） | 停车时倾斜迷宫小游戏。已合入整合分支。 |
| `obd-dashboard/repository/` | Git 仓库，remote `Amlue-304/obd-dashboard`（私有） | 检出 `codex/car-usb-power`；201 个提交，约 60 个分支 | 10-11 月的完整开发历史，包括地图导航、多台车实测记录、iPhone 安装记录。 |
| `esp32-obd-unified/` | （已删除）`esp32-obd` 的临时整合副本 | 分支 `integrate/unified` | 2026-12-11 合并回 `esp32-obd` 后删除；整合主干现为 `esp32-obd` 的 `integrate/unified` 分支。 |
| `obd-dashboard/*-worktree/`（26 个） | `obd-dashboard` 的 worktree | 各 `codex/*` 功能分支 | 大部分已合入 legacy main；未合入的见 PORTING_BACKLOG.md。 |

## 两个仓库的关系
- 两者**没有共同 Git 历史**（根提交不同）：`esp32-obd` 的首个提交 “Initial open-source release” 是 `obd-dashboard` 某个状态的整理快照，
  去掉了地图导航、个人素材和车型品牌（`MINIMonitor` → `OBDMonitor`）。
- 因此 legacy 分支不能直接 merge，只能按功能**手工移植**（参考 diff 重写到新文件结构）。

## 核心能力（以 esp32-obd main 为准）
- ESP-IDF 5.5 + LVGL 9.5，ESP32-S3 + 1.75" 466×466 圆形 AMOLED（CO5300 / CST9217 / AXP2101 / ES8311 / QMI8658）。
- BLE ELM327 适配器：CAN 11-bit 500k、ISO9141、KWP2000 自动探测；PID 0x05/0B/0C/0D/0F/2F/33/42/46/5C 等。
- 仪表、像素小车首页、设置、油耗估算与校准、0-100 加速计时、开机动画、Wi-Fi、防烧屏、iPhone 校时/油量同步。
- iPhone App：直连 OBD 仪表、油耗记录、圆屏伴侣。
- 主机单测约 20 个（`firmware/mini-gauge/tests`）。
