# 地图与导航模块（已下线，留档）

2026-12-07 起，圆盘上的地图和导航功能下线：导航直接用手机，圆盘只做 OBD 仪表。
代码没有删掉历史，完整保存在 git 里，随时可以接着做。

## 代码在哪里

| 位置 | 内容 |
|---|---|
| 标签 `archive/map-navigation`（提交 `99ee6bc`） | 下线前的最后状态，所有地图和导航代码都在这里 |
| 分支 `feat/map-engine` | 同一个提交，方便直接切过去继续开发 |

> 这个标签和分支目前只在本机。若要防止丢失，推送到远端：
> `git push origin feat/map-engine archive/map-navigation`

## 下线时做到哪一步

- **圆盘固件**：手机生成的调色板瓦片经 BLE 传给圆盘显示；有路线、转弯箭头、中文语音提示、离线区域。
  新的“车头朝上”地图引擎（6×6 瓦片环 + 双核逐行采样）已接入显示，可在设置里切换新旧引擎，
  但**没有在车上实测帧率**。设计见该标签里的 `docs/map-engine-design.md`。
- **iPhone App**：用 OpenFreeMap 的 OpenStreetMap 矢量瓦片在手机上渲染；
  路线用 FOSSGIS 的 OSRM（常规）和 Valhalla（避开高速）；
  最后一个提交加了 Apple 地图 MKDirections 作为算路备选（转向由路线形状推算）。
- 主机测试全部通过：`python3 tools/run_firmware_tests.py --swift`（在该标签上运行）。

## 接手方法

```sh
git switch feat/map-engine        # 或：git switch -c map-resume archive/map-navigation
python3 tools/run_firmware_tests.py --swift
```

在这个分支上，主线之后的改动（下线地图时的整理）不存在。要合回主线，需要把下面这些“保留下来的改动”
重新对上：

- 手机蓝牙链路仍叫 `map_ble`，设备名仍是 `OBD MAP`，服务 UUID 和两个特征值都没变，
  只是不再处理定位、瓦片和路线报文（旧版 App 写入会被忽略）。
- 圆盘「设置 › 蓝牙」新增了「手机 App 连接」按钮，取代了原来地图页上的自动连接。
- iPhone 端 `MapCompanion` 换成了只管连接、校时、油量的 `RoundCompanion`；
  `MapLinkPolicy.swift` 改名为 `RoundLinkPolicy.swift`。
- 首页去掉了「地图」按钮；设置里去掉了「定位模式」页；`device_services` 去掉了导航语音和地图页闲置返回。

## 当初为什么做、为什么停

- 在国外用不了高德/百度 SDK，所以地图和路线全部基于 OpenStreetMap 生态自己做。
- 实际用下来，手机导航已经够用，在圆盘上再做一套地图投入大、收益小，于是停掉。
- 如果以后重启，先想清楚圆盘地图相比手机导航的独特价值（比如只显示转弯箭头的极简模式，
  可能比完整地图划算得多）。
