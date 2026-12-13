import SwiftUI
import ThinCubeCore

struct DevicePane: View {
    @ObservedObject var model: DeviceModel
    @ObservedObject var discovery: Discovery
    let pair: () -> Void
    let enterAddress: () -> Void
    let configureNetwork: () -> Void
    @State private var calibrating = false
    @State private var pendingChange: ConnectionChange?

    private enum ConnectionChange: Identifiable {
        case disconnect, mode(ConnectionMode)
        var id: String {
            switch self {
            case .disconnect: return "断开连接"
            case .mode(let mode): return "切换至" + mode.label
            }
        }
    }

    var body: some View {
        MicrophoneStatusCard(model: model, compact: false, pair: pair)
        AudioNotice(model: model, inSoundPane: false)
        connection
            .alert(item: $pendingChange) { change in
                Alert(title: Text(change.id + "？"), message: Text("这会结束本次传音。"),
                      primaryButton: .destructive(Text(change.id)) { perform(change) },
                      secondaryButton: .cancel(Text("取消")))
            }
            .onChange(of: model.connectionProgress.attempt) { _ in pendingChange = nil }
        if model.connected { displaySettings }
    }

    private func request(_ change: ConnectionChange) {
        if case .mode(let mode) = change {
            guard mode != model.connectionMode else { return }
            if mode == .automatic || mode.rawValue == model.currentTransport { perform(change); return }
        }
        if model.canStopVoice { pendingChange = change } else { perform(change) }
    }

    private func perform(_ change: ConnectionChange) {
        guard !model.updating else { return }
        switch change {
        case .disconnect: model.disconnect()
        case .mode(let mode): Task { await model.selectConnectionMode(mode) }
        }
    }

    private var connection: some View {
        WindowSection {
            WindowRow(title: "连接模式", icon: "antenna.radiowaves.left.and.right") {
                Picker("连接模式", selection: Binding(get: { model.connectionMode }, set: { request(.mode($0)) })) {
                    ForEach(ConnectionMode.allCases, id: \.self) { Text($0.label).tag($0) }
                }
                .pickerStyle(.segmented).labelsHidden().frame(width: 195)
                .disabled(!model.canSelectConnectionMode)
            }
            if model.connected {
                Divider()
                WindowRow(title: "Wi-Fi 网络", icon: "wifi",
                          detail: model.currentTransport == "ble" && model.status?.wifiProvisioning != true
                              ? "蓝牙配网需要升级设备固件。" : nil) {
                    HelpPopover(title: "网络帮助") {
                        HelpParagraph("配置网络", "通过已配对的蓝牙或 Wi-Fi 连接提交新网络。验证成功后使用新 Wi-Fi，Mac 接入同一局域网后自动恢复，无需重新配对。")
                        HelpParagraph("验证失败", "新版设备会恢复原连接和原网络。配置期间停止语音输入；暂时断开属于正常验证过程。")
                    }
                    Button("配置网络…", action: configureNetwork).disabled(!model.canConfigureWiFi)
                }
            } else {
                Divider()
                devicePicker
            }
            if !model.networkConfigurationNote.isEmpty {
                Text(model.networkConfigurationNote).font(.callout).foregroundStyle(.secondary)
                    .fixedSize(horizontal: false, vertical: true).padding(.bottom, 12)
            }
            if model.bluetoothPairingHelp != nil || model.switching || model.connecting || model.reconnecting || model.pairingRequired {
                Divider()
                connectionProgress
            }
        } header: {
            Text("设备连接")
            HelpPopover(title: "连接帮助") {
                HelpParagraph("连接模式", "自动模式会跟随设备当前的 Wi-Fi 或蓝牙方式。已连接时选择 Wi-Fi 或蓝牙，会同步切换设备。")
                HelpParagraph("首次配对", "先连接信道，再由弹窗引导输入设备 PAIR PIN。蓝牙无需系统验证码；若 macOS 显示配对确认，请点击配对。有效配对会自动复用。")
                HelpParagraph("设备列表", "已发现表示当前扫描或局域网发现的设备；上次选择但暂未发现属于历史记录。系统忽略蓝牙设备后，仍在广播的设备仍可被发现，ThinCube 的应用授权也会保留。")
                HelpParagraph("首次连接", "设备首次开机可选 A 蓝牙或 B Wi-Fi 热点。蓝牙无需先配网；选择热点时，按屏幕密码连接 ThinCube-Setup，在 192.168.4.1 配置网络，再在同一局域网配对。")
                HelpParagraph("手机升级入口", "按住设备正面 A 键，再单击电源/复位键，看到手机升级提示后松开 A。也可连接本机后，在“固件”页点击“用手机升级…”。设备会临时开启无需 Wi-Fi 密码的升级热点；网页输入屏幕上的 6 位升级码，选择固件后按设备 A 键确认。配对、网络和校准会保留。")
                HelpParagraph("恢复出厂设置", "设备固件 v0.4.38 起，按住 B，再单击电源/复位键，松开 B 后进入恢复出厂确认页。A 确认清空全部设备配置，包括 Wi-Fi、蓝牙绑定、应用配对、校准、亮度和声音，重启后重新选择连接方式；B 取消并保留原配置。较早固件的此入口仅重设网络和应用授权。")
                HelpParagraph("设备按键", "对讲机内 B 为自定义快捷键，长按不切换连接。其他模式短按 B 静音，长按 B 3 秒并松开切换模式。所选模式会保存，未连接也不会回退。空闲时同时按住 A+B 3 秒并松开可重新配对。")
                HelpParagraph("电量与休眠", "红色 LOW 表示电压持续偏低，请及时充电。插拔电源后短暂显示 --% 是重新采样。" + model.sleepPolicyDescription)
            }
            Spacer()
            if model.connected && model.bluetoothPairingHelp == nil {
                Button("断开连接") { request(.disconnect) }
                    .buttonStyle(.link).font(.callout).disabled(model.updating)
            }
        }
    }

    private var devicePicker: some View {
        WindowRow(title: "设备", icon: "rectangle.portrait") {
            let options = model.deviceOptions
            if options.isEmpty {
                Text("正在查找 ThinCube…").foregroundStyle(.secondary)
            } else {
                Picker("设备", selection: Binding(get: { model.selectedDeviceID }, set: { model.selectDevice($0) })) {
                    if model.selectedDeviceID.isEmpty { Text("请选择设备").tag("") }
                    ForEach(options) { Text($0.label).tag($0.id) }
                }.pickerStyle(.menu).labelsHidden().frame(maxWidth: 300)
                    .disabled(model.connecting || model.switching || model.updating)
            }
            if model.connectionMode == .wifi {
                Button("通过 IP 连接…", action: enterAddress).disabled(model.connecting || model.switching || model.updating)
            }
        }
    }

    private var connectionProgress: some View {
        VStack(alignment: .leading, spacing: 9) {
            if let help = model.bluetoothPairingHelp {
                Label(help.title, systemImage: "exclamationmark.circle.fill").foregroundStyle(.orange)
                Text(help.instructions).font(.callout).foregroundStyle(.secondary)
                HStack {
                    Button("打开蓝牙设置…") {
                        NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.BluetoothSettings")!)
                    }
                    Button("重试蓝牙") { Task { await model.connect() } }
                    Button("取消恢复") { model.disconnect() }
                }
            } else if model.switching {
                ProgressView(model.transportPhase)
            } else if model.connecting || model.pairingRequired {
                ConnectionSteps(stage: model.connectionProgress.stage, transport: model.transportLabel)
                if model.pairingRequired { Button("取消配对") { model.disconnect() } }
            } else if model.reconnecting {
                ProgressView("正在等待设备重新连接…")
            }
        }.padding(.vertical, 12)
    }

    private var displaySettings: some View {
        WindowSection {
            SettingsSliderRow(title: "屏幕亮度", icon: "sun.max", value: $model.brightness,
                              range: 8...255, step: 1, valueLabel: "\(Int(model.brightness))",
                              savedValue: model.status.map { Double($0.brightness) }) {
                Task { await model.apply(["brightness": Int(model.brightness)]) }
            }
            Divider()
            WindowRow(title: "姿态校准", icon: "cube") {
                Text(model.status?.poseDescription ?? "等待设备状态")
                    .font(.callout).foregroundStyle(.secondary).lineLimit(1)
                if model.status?.calibrated == true && model.status?.faceCalibrated == true {
                    Label("已校准", systemImage: "checkmark.circle").font(.callout).foregroundStyle(Color.outputMint)
                }
                Button(model.calibrationBusy ? "校准中…" : "校准…") { calibrating = true }
                    .popover(isPresented: $calibrating) { calibration }
            }
        } header: {
            Text("显示与姿态")
            HelpPopover(title: "校准帮助") {
                HelpParagraph("首次使用校准一次", "竖向倒立时让屏幕面向你、A 键在上、显示屏在下，USB 线从顶部引出；平放校准时屏幕朝上。")
                HelpParagraph("开始语音", "校准后先屏幕朝上平放，再倒立并稍作停稳即可进入语音。屏幕朝下平放会进入休息。")
            }
        }
        .disabled(!model.canEditDeviceSettings)
    }

    private var calibration: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("姿态校准").font(.headline)
            Text("按提示摆放并保持设备静止。校准时会停止本次传音。")
                .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            calibrationRow("竖向倒立，A 键在上", "calibrate_inverted", model.status?.calibrated == true)
            calibrationRow("屏幕朝上平放", "calibrate_faceup", model.status?.faceCalibrated == true)
        }.padding(18).frame(width: 320)
    }

    private func calibrationRow(_ title: String, _ command: String, _ completed: Bool) -> some View {
        HStack {
            Label(title, systemImage: completed ? "checkmark.circle.fill" : "circle")
                .accessibilityValue(completed ? "已校准" : "未校准")
            Spacer()
            Button("校准") {
                calibrating = false
                Task { await model.calibrate(command) }
            }.disabled(!model.canEditDeviceSettings).accessibilityLabel("校准" + title)
        }
    }
}
