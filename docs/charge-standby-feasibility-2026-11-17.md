# StickS3 关机插电：充电待机可行性

调研日期：2026-11-17。对象为 StickS3 K150、ThinCube 固件 v0.4.81。本文核查了官方资料与项目代码，未修改固件、未在设备上实测。

**结论：可以做出这个交互。** 首选验证「关机插 USB → 主控短暂上电以辨认启动原因 → M5PM1 切掉主控供电，保留充电 → 拔线后保持关机」。如果插线期间无法稳定保持主控断电，或需要在充电时显示状态，则用独立的最小充电模式，在确认拔线后命令 M5PM1 切断电源。已经正常开机的设备插拔 USB 不进入这个模式。

## 硬件与驱动证据

| 要确认的事 | 证据 |
| --- | --- |
| 为什么已关机仍会在插电时上电？ | USB Type-C 电源经保护进入 `5VIN_L0`，M5PM1 从 `5VIN_ADC` 检测，另外控制 ESP32 的 `3V3_L2_EN` 和独立充电器的 `CHG_EN`。M5PM1 手册列出 5VIN 插入唤醒，低功耗教程说明 M5PM1 开机默认使能 DCDC、LDO 和充电。公开寄存器里未找到禁止 5VIN 插入开机的选项，给系统 IRQ 加屏蔽也不能据此视为禁用冷启动。 [StickS3 原理图，第 2 页](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/K150_Stick_S3_PRJ_V0.6_20251111_2025_11_17_16_10_24.pdf#page=2)，[M5PM1 V1.9 手册，第 27 页](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/M5PM1_Datasheet_CN.pdf#page=29)，[官方低功耗教程](https://docs.m5stack.com/en/arduino/m5sticks3/m5pm1) |
| 能区分插电启动和主动开机吗？ | 能读取 M5PM1 的 `WAKE_SRC`（`0x05`）：bit 1 = 5VIN 插入，bit 6 = 5VIN/OUT 插入（升压关闭时），bit 2 = 电源键开机，bit 3/4 = 按键/命令复位，bit 5 = 外部 GPIO，bit 0 = 定时器。它与 `PWR_SRC`（`0x04`，当前供电来源）分属两件事。地址以寄存器定义和固定驱动为准，手册的 IRQ 说明中另有误写。 [M5PM1 手册，第 12–13 页](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/M5PM1_Datasheet_CN.pdf#page=14)，[固定版本驱动](https://github.com/m5stack/M5Unified/blob/8b63555e7bd9ac71978c55ad868fd1d1d3b2ef3e/src/utility/power/M5PM1_Class.inl#L18-L23) |
| 充电需要 ESP32 保持开机吗？ | 充电由独立芯片承担，`CHG_EN` 和 3.3V DCDC 各有开关。官方手册说明，M5PM1 关机关闭 DCDC 和 `LED_EN`，不改变充电使能；LDO 和升压是否保持由 `HOLD_CFG` 决定。当前 `M5.Power.M5pm1.powerOff()` 发送的是 M5PM1 的关机命令（`SYS_CMD 0x0C ← 0xA1`）。据此可以尝试带电关主控；公开资料没有确认 5VIN 一直为高时，各硬件/PM1 固件版本能否稳定保持关闭。 [M5PM1 手册，第 25 页](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/M5PM1_Datasheet_CN.pdf#page=27)，[关机命令](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/M5PM1_Datasheet_CN.pdf#page=17)，[固定版本关机实现](https://github.com/m5stack/M5Unified/blob/8b63555e7bd9ac71978c55ad868fd1d1d3b2ef3e/src/utility/power/M5PM1_Class.inl#L350-L353) |
| 固件怎么知道拔线？ | 可轮询 `PWR_SRC` 和 `VIN_L/H`（`0x24/25`）。PM1 也提供 `IRQ Status 2`（`0x41`）bit 1 的 5VIN Remove 事件，阈值为 2400 mV；官方示例把 PM1 GPIO1 的 IRQ 接到 ESP32 GPIO13，收到拔线事件后调用关机。示例中的 5 秒倒计时和 10 秒定时开机仅用于演示。充满后 `CHG_STAT` 可变为未充电，不能据此判定拔线。 [M5PM1 手册，第 17–18 页](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/M5PM1_Datasheet_CN.pdf#page=19)，[第 20–21 页](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1207/M5PM1_Datasheet_CN.pdf#page=22)，[M5PM1 官方 USB 插拔示例](https://github.com/m5stack/M5PM1/blob/main/examples/usb_interrupt_sleep/usb_interrupt_sleep.ino) |

## 接入 ThinCube 的建议

1. **只在启动时决定是否进入充电模式。** 尽早读取并保留 `WAKE_SRC`，处理完后再清掉已消费的标记。只把已验证的新鲜、单一 VIN 插入事件视为候选；通过电源键主动开机、A/B 维护或恢复组合、USB 烧录重启、软件复位、OTA 启动验证、动作/定时唤醒和混合或未知事件走已有路径。不能用「现在有 USB」或 ESP32 的复位原因单独判定；本地 v0.4.81 验收日志中，烧录后重启时 `PWR_SRC=5`、`WAKE_SRC=0`（启动时读取成功）。若只因插电而启动、但读取时线已拔掉，应在成功确认电池供电后直接关机。
2. **在完整应用启动前分流。** [`main.cpp`](../firmware/src/main.cpp#L80) 目前先调用 `M5.begin()`，判定 A/B 和 OTA，再处理旧的休眠期限，随后启动界面、IMU、连接服务。在现有 L1 动作深睡中插线也可能产生单独的 VIN 唤醒；若功能仅适用于真正关机的 L0，应在 [`consumeBoot()`](../firmware/src/deep_sleep_timer.h#L40) 清除 PM1 RTC 标记前读取它，识别到原有深睡标记则保留现有唤醒行为。现有代码只对匹配定时器唤醒的标记报告到期，不能用这个结果判定是否来自 L1；还需实测旧标记的生命周期。切电前调用 [`deepSleepDisarm()`](../firmware/src/deep_sleep.cpp#L95) 清掉本项目原有定时器和 IMU 唤醒保持，不给充电模式另设唤醒定时器。OTA 元数据读取失败不能当成无需验证（[`ota.cpp`](../firmware/src/ota.cpp#L236)）。`M5.begin()` 会经 M5GFX 初始化屏幕并打开 L3B；若要求完全不亮屏，应在这步之前用最小 I²C 和按键读取判断，或验证并调整初始化行为。 [固定 M5GFX 版本的 StickS3 初始化](https://github.com/m5stack/M5GFX/blob/0.2.32/src/M5GFX.cpp#L2919-L2950)
3. **先验证插着线也能关主控。** 中等电量时，插充电器、双击物理电源键，检查 Hat2 的 `3V3_L2` 是否归零并保持、充电是否持续、拔线是否仍关机；保持插线时再验证单击可正常开机。该试验无需刷机，随后还要用诊断固件验证实际的 `0xA1` 软件关机路径，确认没有反复上电。若验证通过且不需要充电画面，就采用关主控的方案：充电时不运行 ThinCube，拔线不需要再启动主控来处理。 [官方产品页：按键行为、Hat2 引脚和关机电流参考](https://docs.m5stack.com/zh_CN/core/StickS3)
4. **需要显示或不能带电关机时，单独运行最小充电模式。** 不启动连接和音频服务，按需求提供短时充电画面或保持息屏。沿用 [`power_status.cpp`](../firmware/src/power_status.cpp#L31) 读 I²C 是否成功的做法，用供电来源和 VIN 交叉确认，经短去抖后在拔线时直接关机；目前 [`idle_power.h`](../firmware/src/idle_power.h#L29) 的电池单独供电判定已要求 `PWR_SRC & 7 == 4` 且 VIN < 1000mV。可让 IRQ 提示立即采样，不能把 I²C 失败、ADC 的未知值或满电停止充电当成拔线。保持插线时电源键可切回正常开机；若保留物理单击复位，需验证复位时不会被上次留下的 VIN 标志再次分流。首版可限定 USB Type-C；若覆盖 Grove/Hat EXT_5V 输入，还需按 5VIN/OUT 通道验证来源、唤醒和 `0x26/27` 电压。

真机验收至少覆盖：关机插充电器或 Mac、已经开机时插拔、充满后不断电、充电中按电源键开机再拔线、快速插拔和线材抖动、深睡与定时唤醒、USB 下载及 OTA 试运行。以 `3V3_L2` 和电池侧电流核对真实关机；官方 `4.2V / 14.02µA` 仅作关机参考，不是本机实测值。应同时记录清理前的 `WAKE_SRC`、外部供电状态及复位原因，便于确认实际 PM1 版本的事件顺序。
