# ThinCube 充电管理的开源范例

2026-12-07 核查。StickS3 的充电开关参考 M5Unified，双阈值和设置持久化参考 System76 EC，插电暂停充电参考 ChromiumOS EC，“本次充满”参考 TLP。

## M5Unified 的 StickS3 充电控制

仓库固定版本的 `M5.Power.M5pm1.setBatteryCharge(bool)` 对 M5PM1 的 `PWR_CFG`（`0x06`）做读改写，只修改 bit 0 `CHG_EN`。`getBatteryCharge(bool*)` 可回读使能，两个接口均返回 I²C 操作是否成功。M5PM1 手册分别定义了充电、DCDC 和 LDO 使能。M5Unified 当前固定版本采用 MIT 许可证。[M5Unified 固定版本源码](https://github.com/m5stack/M5Unified/blob/8b63555e7bd9ac71978c55ad868fd1d1d3b2ef3e/src/utility/power/M5PM1_Class.inl#L262-L274) · [许可证](https://github.com/m5stack/M5Unified/blob/8b63555e7bd9ac71978c55ad868fd1d1d3b2ef3e/LICENSE) · [M5PM1 手册寄存器说明](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/M5PM1_Datasheet_CN.pdf#page=6)

StickS3 V0.6 原理图中，外部输入经 U6、U13 接入 `VBUS_L0`，电池经 U14 接入同一供电轨。`CHG_EN` 接 LGS4056 的 `CE`，控制独立的充电支路。按该拓扑，USB 输入充足时，暂停充电后设备可以继续用 USB 供电，拔线时由硬件切回电池。USB 供电裕量、负载峰值及切换是否重启仍需在本机验证。GPIO0 的 `CHG_STAT` 反映充电活动，原理图上的独立 `DONE` 输出未接入主控。[StickS3 V0.6 原理图第 2 页](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/K150_Stick_S3_PRJ_V0.6_20251111_2025_11_17_16_10_24.pdf#page=2)

## System76 EC 的双阈值与设置存储

`battery_charger_configure()` 保留上一轮的 `should_charge`。启用双阈值时，电量超过停止阈值则关闭充电，低于开始阈值则恢复，区间内沿用先前决定。代码同时检查外部电源和智能电池的充满标志，通过 SMBus 读取电量和状态。阈值成对保存到 EC flash，读回时检查有效标记，设定值有变化时才写入。固件采用 GPL-3.0-only，可参考状态转换与持久化做法。[System76 双阈值源码](https://github.com/system76/ec/blob/8faf1c2c16e54dd1ea0b605de7bd5684f5e77931/src/app/main/battery.c#L70-L112) · [阈值存储源码](https://github.com/system76/ec/blob/8faf1c2c16e54dd1ea0b605de7bd5684f5e77931/src/app/main/battery.c#L129-L162) · [许可证说明](https://github.com/system76/ec#legal)

## ChromiumOS EC 的插电停充

ChromiumOS EC 的 Battery Sustainer 在检测到外部电源与电池后才执行阈值控制。兼容 `IDLE` 的机型充到上限时可以暂停充电并继续从外部取电，低于下限后恢复。源码也有主动放电分支，例如启用策略时电量已高于上限，或设置了 `NO_IDLE`。ThinCube 可采用其中的 `NORMAL` 与 `IDLE` 转换。处在上限以上时，只关闭充电支路并维持现有外供路径。EC 源码使用 BSD 许可证。[EC 充电状态机](https://chromium.googlesource.com/chromiumos/platform/ec/+/main/common/charge_state.c#853) · [EC 模式切换](https://chromium.googlesource.com/chromiumos/platform/ec/+/main/common/charge_state.c#570) · [许可证](https://chromium.googlesource.com/chromiumos/platform/ec/+/HEAD/LICENSE)

## TLP 的本次充满

Linux 电源管理项目 TLP 的 `fullcharge` 暂时把阈值设回厂商默认值，以允许充至满电。重启或显式恢复动作会重新应用用户设定，启用 `RESTORE_THRESHOLDS_ON_BAT` 时拔掉外部电源也会恢复。ThinCube 可采用这个临时覆盖的生命周期，由固件管理用户策略和本次插电的充满请求。TLP 的 `tlp.in` 标注 GPL-2.0-or-later。[TLP fullcharge 实现](https://github.com/linrunner/TLP/blob/231b6b1a27d07b09b8a1fbb00c44410232dc74ac/tlp.in#L499-L512) · [拔线时恢复阈值](https://github.com/linrunner/TLP/blob/231b6b1a27d07b09b8a1fbb00c44410232dc74ac/tlp.in#L356-L364) · [TLP 命令文档](https://linrunner.de/tlp/usage/tlp.html#charge-battery-to-full-capacity) · [拔线恢复选项](https://linrunner.de/tlp/settings/battery.html#restore-thresholds-on-bat)

## ThinCube 的设计取舍

1. 以约 80% 暂停、稳定低于约 70% 恢复作为首轮真机目标。现有 `BatteryGauge` 由电压估计显示百分比，充电和负载变化都会影响读数。阈值决策应使用已确认的外供和连续有效的电压样本，停充后留出电压稳定时间。区间内保持现有决定。具体阈值和稳定时间由真机数据确定。[电量估算源码](../firmware/src/battery_gauge.h) · [电源采样源码](../firmware/src/power_status.cpp) · [现有电量核查](battery-primary-sources-2026-10-13.md)
2. 持久化用户选择的策略。恢复或重启时先读回 `CHG_EN`，再根据当前供电与已保存策略重算目标，修改后确认回读。手册说明 `CHG_EN` 在 PM1 关机、复位或下载流程中可保持，因此应实测已停充时复位，以及主控关机后重新插线的行为。[M5PM1 手册充电控制时序](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/M5PM1_Datasheet_CN.pdf#page=27)
3. “本次充满”在当前插电会话内暂停上限策略，由充电芯片执行原有终止流程。拔线或重启后恢复已保存的策略。充满自动结束覆盖需要可独立验证的终止条件。`CHG_STAT` 变为未充电及界面显示 100% 各自只能反映充电活动和估算电量。[StickS3 充电电路](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/K150_Stick_S3_PRJ_V0.6_20251111_2025_11_17_16_10_24.pdf#page=2) · [电量估算源码](../firmware/src/battery_gauge.h)
4. 分别记录外部输入、`CHG_EN` 实际回读、`CHG_STAT` 和策略状态。只有策略主动暂停且回读已关闭，才显示“已达设定上限”。此前卡在显示 66% 的排查曾在外供有效、`CHG_EN` 仍开启时读到未充电，这类状态应显示“外接电源已接入，当前未充电”。其根因仍待查。先用稳定 5 V 供电验证普通充电。停充后测轻载与峰值负载下的电池支路电流，确认设备由 USB 运行时电池电流接近零。再验证拔线时设备能继续运行，以及一次充满后能恢复原策略。
