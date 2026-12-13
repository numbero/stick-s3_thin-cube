import SwiftUI
import ThinCubeCore

/// The device page shows the full card. The sound page uses just the signal strip.
struct MicrophoneStatusCard: View {
    @ObservedObject var model: DeviceModel
    @Environment(\.controlSize) private var size
    let compact: Bool
    let pair: () -> Void

    private var state: MicrophoneMenu { model.microphoneMenu }
    private var playing: Bool { model.audioState == .playing && model.menuNotice == nil }
    private var color: Color {
        if model.connected && (!model.microphoneEnabled || model.status?.allowed == false) { return .red }
        return state.icon == .live ? .outputMint : state.icon.tint
    }

    var body: some View {
        VStack(alignment: .leading, spacing: size == .small ? 10 : 15) {
            if !compact {
                identity
                Divider()
            }
            HStack(spacing: 15) {
                HStack(spacing: 9) {
                    Circle().fill(color).frame(width: 7, height: 7)
                        .background(Circle().fill(color.opacity(0.18)).padding(-4))
                        .padding(.leading, 4).accessibilityHidden(true)
                    Text(model.menuNotice ?? state.outputLabel)
                        .font(.system(size: 13, weight: .semibold))
                        .fixedSize(horizontal: false, vertical: true)
                }
                if playing {
                    OutputTrace(meter: model.audioMeter)
                } else {
                    if let hint { Text(hint).font(.callout).foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true) }
                    Spacer(minLength: 0)
                }
                action.fixedSize()
            }.frame(minHeight: 32)
        }
        .padding(.horizontal, 21).padding(.vertical, size == .small ? 10 : compact ? 15 : 17)
        .background {
            let card = RoundedRectangle(cornerRadius: 16, style: .continuous)
            card.fill(Color.controlSurface)
            card.fill(LinearGradient(colors: [color.opacity(0.16), .blue.opacity(0.09)],
                                     startPoint: .topLeading, endPoint: .bottomTrailing))
            card.strokeBorder(.primary.opacity(0.11))
        }
    }

    private var identity: some View {
        HStack(spacing: 18) {
            DeviceDisplay(icon: state.icon == .liveWarning && !playing ? .warning : state.icon,
                          level: playing ? model.audioMeter.level : 0,
                          inverted: model.connected && model.status?.inverted == true)
                .scaleEffect(1.55).frame(width: 42, height: 70)
            VStack(alignment: .leading, spacing: 7) {
                Text(verbatim: model.connected ? model.name : "ThinCube")
                    .font(.system(size: 21, weight: .semibold, design: .rounded))
                    .lineLimit(1).truncationMode(.middle).minimumScaleFactor(0.8)
                HStack(spacing: 6) {
                    if model.connected {
                        Image(systemName: model.currentTransport == "ble" ? "antenna.radiowaves.left.and.right" : "wifi")
                            .foregroundStyle(Color.windowBlue).accessibilityHidden(true)
                        Text(model.transportLabel + "已连接")
                        if let source = state.source { Text("·"); Text(source.rawValue) }
                    } else {
                        Text("无线麦克风")
                    }
                }.font(.system(size: 12.5, weight: .medium)).foregroundStyle(.secondary)
            }
            Spacer(minLength: 0)
            if model.connected, let power = model.status?.power {
                BatteryGauge(battery: .init(power)).scaleEffect(1.12, anchor: .trailing)
                    .padding(.leading, 12)
            }
        }
    }

    private var hint: String? {
        guard model.menuNotice == nil, model.audioState == .idle, model.canStartVoice else { return nil }
        switch model.status?.voiceBlock {
        case "calibration": return "请先完成姿态校准"
        case "rearm": return "平放后再次倒立，或点击开始传音"
        case "invert", nil: return "倒立设备或点击右侧按钮开始传音"
        default: return model.status?.voiceHint
        }
    }

    @ViewBuilder private var action: some View {
        if model.phoneUpgradeActive || model.requestingPhoneUpgrade || model.updating {
            Button("查看固件") { model.pane = .firmware }
        } else if model.pairingRequired {
            Button("完成配对…", action: pair)
        } else if model.bluetoothPairingHelp != nil {
            if compact { Button("恢复蓝牙连接…") { model.pane = .device } }
        } else if !model.connected {
            if compact { Button("查看设备") { model.pane = .device } }
            else if model.connecting || model.reconnecting {
                Button("取消连接") { model.disconnect() }
            } else {
                Button("连接设备") { Task { await model.connect() } }
                    .buttonStyle(.borderedProminent).disabled(model.switching)
            }
        } else if state.action == .stop {
            VoiceActionButton(model: model).buttonStyle(VoiceButtonStyle(stopping: true, prominent: true))
        } else if model.status?.muted == true {
            Button("启用麦克风") { Task { await model.setMicrophoneEnabled(true) } }
                .buttonStyle(.borderedProminent).disabled(!model.canEditDeviceSettings)
        } else if model.status?.allowed == false {
            Button("允许传音") { Task { await model.apply(["allowed": true]) } }
                .buttonStyle(.borderedProminent).disabled(!model.canToggleVoiceTransmission)
        } else {
            VoiceActionButton(model: model).buttonStyle(VoiceButtonStyle(stopping: false, prominent: true))
        }
    }
}

private struct OutputTrace: View {
    let meter: AudioMeter
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    var body: some View {
        let reading = meter.dBFS.map { String(format: "%.1f dBFS", $0) } ?? "— dBFS"
        let color: Color = meter.high ? .red : meter.low ? .orange : .outputMint
        HStack(spacing: 12) {
            if reduceMotion {
                ProgressView(value: meter.level).tint(color).transaction { $0.animation = nil }
            } else {
                Canvas { context, size in
                    let count = min(AudioMeter.historyLimit, max(1, Int(size.width / 4)))
                    let spacing = size.width / CGFloat(count)
                    let width = min(3, spacing * 0.62)
                    for (index, level) in meter.levels.reversed().prefix(count).enumerated() {
                        let x = size.width - spacing * (CGFloat(index) + 0.5)
                        let height = max(2, size.height * CGFloat(level * level))
                        let rect = CGRect(x: x - width / 2, y: (size.height - height) / 2,
                                          width: width, height: height)
                        context.fill(Path(roundedRect: rect, cornerRadius: width / 2), with: .color(color))
                    }
                }
                .frame(height: 31)
            }
            Text(reading).font(.callout.monospacedDigit()).foregroundStyle(.secondary)
                .frame(width: 78, alignment: .trailing)
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("送往 BlackHole 的电平").accessibilityValue(reading)
    }
}

/// Keep the remedy next to the warning. Changing shared volume is always explicit.
struct AudioNotice: View {
    @ObservedObject var model: DeviceModel
    let inSoundPane: Bool

    var body: some View {
        if model.connected && !model.preparingAudio {
            if let warning = model.blackHole?.warning {
                let offerRestore = model.audioPrepared && (model.blackHole?.canRestoreVolume == true || model.restoringVolume)
                HStack(spacing: 10) {
                    Image(systemName: "exclamationmark.triangle").foregroundStyle(.orange)
                    VStack(alignment: .leading, spacing: 2) {
                        Text(warning)
                        if offerRestore {
                            Text("恢复至 100% 会影响所有使用 BlackHole 的应用。")
                                .font(.caption).foregroundStyle(.secondary)
                        }
                    }.fixedSize(horizontal: false, vertical: true)
                    Spacer(minLength: 0)
                    if !model.audioPrepared {
                        if !inSoundPane { Button("检查音频…") { model.pane = .voice } }
                    } else if offerRestore {
                        RestoreVolumeButton(model: model)
                    } else {
                        Button("声音设置…") {
                            NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.Sound-Settings.extension?input")!)
                        }
                    }
                }
                .font(.callout).padding(12)
                .background(.orange.opacity(0.11), in: RoundedRectangle(cornerRadius: 10))
            } else if !model.audioPrepared && !inSoundPane {
                HStack {
                    Text("Mac 音频输入尚未就绪。").font(.callout)
                    Spacer()
                    Button("检查音频…") { model.pane = .voice }
                }
            }
        }
    }
}

struct RestoreVolumeButton: View {
    @ObservedObject var model: DeviceModel
    var body: some View {
        Button(model.restoringVolume ? "正在确认…" : "恢复标准音量") { model.restoreStandardVolume() }
            .disabled(!model.canRestoreStandardVolume)
            .help("将共享音量恢复至 0 dB（100%），所有使用 BlackHole 的应用都会受到影响。")
    }
}
