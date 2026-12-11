# 待移植清单（legacy = 私有 obd-dashboard）

legacy 与本仓库没有共同历史，需手工移植。查看差异：
`git diff refs/legacy-archive/main...refs/legacy-archive/<分支>`（旧仓库已删除，分支永久保存在 `refs/legacy-archive/*`；remote `legacy` 已移除）。

| 优先级 | legacy 分支 | 内容 | 规模 |
|---|---|---|---|
| P1 | `codex/ios-readonly-fault-codes` | iPhone 只读 OBD 故障码（Mode 03/07/0A）页面与协议解析 | ~3100 行（含无关提交，实际核心为 FaultCodesView / OBDProtocol / OBDConnection） |
| P1 | `codex/round-obd-engine-data` + `codex/adaptive-round-obd` | 圆屏显示发动机负荷、节气门、点火提前角；按车辆/ECU 自适应仪表 | ~1900 行 |
| P2 | `codex/vehicle-fuel-settings` | 油量工具归入车辆状态仪表，一次性导入 App 油量校准 | ~420 行 |
| P2 | `codex/obd-vehicle-entry` / `codex/refuel-after-capture` / `codex/fuel-action-buttons` | iPhone 加油记录流程改进 | 各 ~300-500 行，需对照 main 已有的 fuel-auto-log 改动去重 |
| P3 | `codex/obd-workflow-skill` | 项目工作流说明（可转写进 CLAUDE.md） | 小 |
| 不移植 | 所有地图/离线地图/导航分支 | 已下线 | — |

## 新能力（来自开源调研）
| 优先级 | 能力 | 参考 |
|---|---|---|
| P1 | 固件端 DTC 读取与清除确认 UI | lahirunirmalx/esp-obd-ii (MIT) |
| P2 | 抽象 `obd_transport` 后端，新增 TWAI 原生 CAN 后端 | Kostovite/TWAI_ISO-TP (MIT)，wican-fw 架构（仅参考） |
| P2 | 补全 PID 公式表、增加更多 BLE 适配器 UUID | ELMduino (MIT)，Gnzlt/ESP32-S3-Touch-OBD2 (MIT) |
| P3 | CAN 仿真台架回归 | limiter121/esp32-obd2-emulator (MPL-2.0) |
