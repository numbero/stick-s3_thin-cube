import SwiftUI
import ThinCubeCore

struct SoundPane: View {
    @ObservedObject var model: DeviceModel
    let pair: () -> Void
    let diagnose: () -> Void

    var body: some View {
        MicrophoneStatusCard(model: model, compact: true, pair: pair)
        AudioNotice(model: model, inSoundPane: true)
        microphone
        speaker
        output.id("audio-route")
    }

    private var microphone: some View {
        WindowSection {
            WindowRow(title: "启用麦克风", icon: "mic",
                      detail: model.status?.muted == true ? "采音和环境声音互动已暂停，原有设置保留。" : nil) {
                Toggle("启用麦克风", isOn: Binding(get: { model.microphoneEnabled },
                    set: { value in Task { await model.setMicrophoneEnabled(value) } })).labelsHidden()
            }
            Divider()
            WindowRow(title: "允许向 Mac 传音", icon: "antenna.radiowaves.left.and.right") {
                Toggle("允许向 Mac 传音", isOn: Binding(get: { model.status?.allowed ?? false },
                    set: { value in Task { await model.apply(["allowed": value]) } })).labelsHidden()
            }.disabled(!model.canToggleVoiceTransmission)
            Divider()
            SettingsSliderRow(title: "输入增益", icon: "waveform", value: $model.gain, range: 0.1...4, step: 0.1,
                              valueLabel: String(format: "%.1f×", model.gain), savedValue: model.status?.gain) {
                Task { await model.apply(["gain": model.gain]) }
            }.disabled(!model.canAdjustInputGain)
            meterFeedback
            Divider()
            WindowRow(title: "环境声音互动", icon: "hand.tap") {
                Toggle("环境声音互动", isOn: Binding(get: { model.status?.localSound ?? false },
                    set: { value in Task { await model.apply(["localSound": value]) } })).labelsHidden()
                    .help("设备根据环境声音作出反应，与向 Mac 传音独立。")
            }.disabled(!model.canToggleAmbientSound)
            if model.connected && model.status?.streaming == false && model.status?.localSound == true && model.microphoneEnabled {
                HStack {
                    Text("设备本地电平").font(.callout).foregroundStyle(.secondary)
                    ProgressView(value: model.status?.level ?? 0).accessibilityLabel("设备本地电平")
                }.padding(.bottom, 12)
            }
        } header: {
            Text("麦克风")
            HelpPopover(title: "麦克风帮助") {
                HelpParagraph("麦克风总开关", "关闭后停止设备采音、向 Mac 传音及环境声音互动；下方设置保留。重新开启后，已停止的传音需要重新开始。")
                HelpParagraph("输出电平", "显示 Mac 送往 BlackHole 的峰值，未计入系统音量和接收应用的处理。正常停顿时电平可以归零，音频中断会单独提示。")
                HelpParagraph("允许向 Mac 传音", "开启后，可倒立传音，或从这里和菜单栏手动开始持续传音。停止本次传音会立即停止 Mac 输出，保留麦克风设置。关闭此项仍可独立使用环境声音互动。")
                HelpParagraph("姿态与按键", "完成校准后，屏幕朝上平放，再倒立并稍作停稳可开始传音。对讲机内 A/B 只控制各自快捷键，松开不会停止持续语音。")
                HelpParagraph("环境声音互动", "麦克风开启时，设备在空闲主页根据环境声音显示声纹并作出反应；不向 Mac 发送环境音频。")
                HelpParagraph("输入增益", "调整麦克风输入幅度后点击保存。")
            }
        }.disabled(!model.canEditDeviceSettings)
    }

    @ViewBuilder private var meterFeedback: some View {
        Group {
            if model.audioState == .interrupted {
                Text(model.lastAudioInterruption ?? "正在等待设备恢复传音。")
            } else if model.audioState == .playing && model.audioMeter.high {
                Text("电平接近上限，若声音失真请调低输入增益。").foregroundStyle(.red)
            } else if model.audioState == .playing && model.audioMeter.low && model.blackHole?.warning == nil {
                Text("电平偏低，请检查麦克风距离和输入增益。")
            } else if model.connected && model.status?.transportAudioReady == false {
                Text("当前连接无法传输音频，请重连或切换连接模式。")
            } else if model.audioState == .preparing, let hint = model.status?.voiceHint {
                Text(hint)
            }
        }.font(.callout).foregroundStyle(.orange).padding(.bottom, 10)
    }

    private var speaker: some View {
        WindowSection {
            if model.status?.soundVolume != nil {
                WindowRow(title: "启用扬声器", icon: "speaker.wave.2",
                          detail: model.status?.streaming == true ? "传音期间暂停播放设备声音。" : nil) {
                    Toggle("启用扬声器", isOn: Binding(get: { model.speakerEnabled },
                        set: { value in Task { await model.setSpeakerEnabled(value) } })).labelsHidden()
                }
                if model.speakerEnabled {
                    Divider()
                    SettingsSliderRow(title: "扬声器音量", icon: "speaker.wave.1", value: $model.soundVolume,
                                      range: 0...100, step: 1, valueLabel: "\(Int(model.soundVolume))%")
                        .disabled(!model.canAdjustSpeakerVolume)
                        .onChange(of: model.soundVolume) { value in model.scheduleSoundVolume(Int(value)) }
                }
            } else {
                Text(model.connected ? "此设备固件尚不支持声音设置。" : "连接设备后可调整声音设置。")
                    .foregroundStyle(.secondary).padding(.vertical, 12)
            }
        } header: {
            Text("设备声音")
            HelpPopover(title: "设备声音帮助") {
                HelpParagraph("设备扬声器", "开启后播放唤醒、互动、扫描和发现等声音，并可调节音量和试听。关闭后保留原音量；音量设为 0% 也会停止播放。")
                HelpParagraph("保存与传音", "扬声器音量自动保存到设备，断开 Mac 后仍生效。传音时暂停扬声器播放。")
            }
            Spacer()
            if model.speakerEnabled {
                Button("试听声音") { Task { await model.command("sound_preview") } }
                    .font(.callout).buttonStyle(.link).disabled(!model.canPreviewSpeaker)
            }
        }.disabled(!model.canEditDeviceSettings)
    }

    private var outputDetail: String? {
        guard model.connected else { return "连接设备后准备音频输入。" }
        guard let state = model.blackHole else { return nil }
        var parts: [String] = []
        if let rate = state.rate, rate.isFinite {
            parts.append(String(format: "%g kHz", rate / 1000))
        }
        if let volume = state.volume, volume.isFinite {
            parts.append(String(format: "共享音量 %.0f%%", volume * 100))
        }
        return parts.isEmpty ? nil : parts.joined(separator: " · ")
    }

    private var output: some View {
        WindowSection {
            WindowRow(title: "BlackHole 2ch", icon: "waveform", detail: outputDetail) {
                if model.connected && !model.audioPrepared {
                    if model.blackHole == nil && !model.preparingAudio {
                        Link("安装 BlackHole…", destination: URL(string: "https://github.com/ExistentialAudio/BlackHole")!)
                    }
                    Button(model.preparingAudio ? "准备中…" : "准备音频") { model.prepareAudio() }
                        .disabled(model.preparingAudio || model.updating || model.switching)
                        .help("将 BlackHole 2ch 准备为 48 kHz。若需要切换采样率，会影响共用此设备的应用。")
                } else if model.connected {
                    let route = model.audioRoute
                    Label(route == .ready ? "已就绪" : route.rawValue,
                          systemImage: route == .ready ? "checkmark.circle" : "exclamationmark.circle")
                        .font(.callout).foregroundStyle(route.color)
                    Button("设为系统输入") { model.selectSystemInput() }
                        .disabled(model.updating || model.switching)
                }
            }
            if model.connected, model.audioPrepared, model.blackHole?.warning == nil,
               model.blackHole?.canRestoreVolume == true || model.restoringVolume {
                Divider()
                WindowRow(title: "共享音量", icon: "speaker.wave.2", detail: "恢复到 0 dB（100%）会影响所有使用 BlackHole 的应用。") {
                    RestoreVolumeButton(model: model)
                }
            }
        } header: {
            Text("Mac 音频输入")
            HelpPopover(title: "音频输入帮助") {
                HelpParagraph("BlackHole 2ch", "ThinCube 通过 BlackHole 2ch 虚拟音频驱动向其他 Mac 应用提供音频，采样率为 48 kHz。安装驱动后连接设备，点击准备音频。")
                HelpParagraph("选择输入", "可在语音、会议或录音软件中直接选择 BlackHole 2ch；设为系统输入会修改 Mac 的默认输入设备。")
                HelpParagraph("共享音量", "BlackHole 2ch 输入与输出共用音量。恢复标准音量只在点击时执行，保持设备增益、系统默认输入及静音设置不变。")
                HelpParagraph("诊断", "查看本次或上次传音的首帧、输出空档和缓冲统计，不会开始录音。")
            }
            Spacer()
            Button("音频诊断…", action: diagnose).font(.callout).buttonStyle(.link)
        }
    }
}
