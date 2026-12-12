import SwiftUI
import AppKit
import UniformTypeIdentifiers
import ThinCubeCore

@main struct ThinCubeApp: App {
    @NSApplicationDelegateAdaptor(ThinCubeAppDelegate.self) private var delegate
    var body: some Scene {
        MenuBarExtra {
            ThinCubeMenu(model: delegate.model, presentation: delegate.presentation)
        } label: {
            MenuBarIndicator(model: delegate.model)
        }
    }
}

private struct MenuBarIndicator: View {
    @ObservedObject var model: DeviceModel
    var body: some View {
        Image(nsImage: MenuBarIcon.image(for: model.microphoneMenu.icon))
            .accessibilityLabel(Text("ThinCube，" + model.menuStatus))
    }
}

private struct VoiceActionButton: View {
    @ObservedObject var model: DeviceModel
    var body: some View {
        let action = model.microphoneMenu.action
        let attempt = model.connectionProgress.attempt
        Button(action.rawValue) {
            Task { @MainActor in
                // Never turn a stale Stop item into Start when the pose changes.
                guard attempt == model.connectionProgress.attempt, action == model.microphoneMenu.action else { return }
                if action == .stop {
                    guard model.canStopVoice else { return }
                    await model.command("stop")
                } else {
                    await model.command("start")
                }
            }
        }
        .disabled(action == .stop ? !model.canStopVoice : !model.canStartVoice)
    }
}

private struct ThinCubeMenu: View {
    @ObservedObject var model: DeviceModel
    @ObservedObject var presentation: AppPresentation
    var body: some View {
        Text(verbatim: MicrophoneMenu.title(name: model.name, power: model.connected ? model.status?.power : nil))
        Text(verbatim: model.menuStatus)
        Divider()
        VoiceActionButton(model: model)
        if model.connected, model.blackHole?.warning != nil {
            Button("检查 BlackHole 音量与状态…") { presentation.showMainWindow(pane: .voice) }
        }
        if model.pairingRequired {
            Button("完成配对…") { presentation.showMainWindow(pane: .device) }
        } else if model.bluetoothPairingHelp != nil {
            Button("恢复蓝牙连接…") { presentation.showMainWindow(pane: .device) }
        }
        Toggle("启用麦克风", isOn: Binding(
            get: { model.microphoneEnabled },
            set: { value in Task { await model.setMicrophoneEnabled(value) } }
        )).disabled(!model.canEditDeviceSettings)
        Button(model.restoringVolume ? "正在确认 BlackHole 音量…" : "恢复标准音量（BlackHole 100%）") {
            model.restoreStandardVolume()
        }
        .disabled(!model.canRestoreStandardVolume)
        .help("将 BlackHole 共享音量恢复到 0 dB（100%），所有使用它的应用都会受到影响。")
        Toggle("启用扬声器", isOn: Binding(
            get: { model.speakerEnabled },
            set: { value in Task { await model.setSpeakerEnabled(value) } }
        )).disabled(!model.canEditDeviceSettings || model.status?.soundVolume == nil)
        Divider()
        Toggle("仅在菜单栏显示", isOn: Binding(get: { presentation.menuBarOnly }, set: { presentation.setMenuBarOnly($0) }))
        LaunchAtLoginToggle(settings: presentation.loginItemSettings) {
            presentation.showMainWindow(pane: .settings)
        }
        Divider()
        Button("详细设置…") { presentation.showMainWindow() }
        Divider()
        Button("退出") { model.shutdown(); NSApp.terminate(nil) }
    }
}

enum MainPane: String, CaseIterable, Identifiable {
    case device, keys, voice, firmware, settings
    var id: String { rawValue }
    var title: String {
        switch self {
        case .device: return "设备"
        case .keys: return "按键"
        case .voice: return "声音"
        case .firmware: return "固件"
        case .settings: return "设置"
        }
    }
    var icon: String {
        switch self {
        case .device: return "rectangle.portrait"
        case .keys: return "keyboard"
        case .voice: return "speaker.wave.2"
        case .firmware: return "arrow.down.circle"
        case .settings: return "gearshape"
        }
    }
}

private enum MainSheet: Equatable, Identifiable {
    case pairing(UUID), manualAddress, changingNetwork, keyboardDiagnostics, audioDiagnostics, tapDiagnostics
    var id: String {
        switch self {
        case .pairing(let id): return "pairing-" + id.uuidString
        case .manualAddress: return "address"
        case .changingNetwork: return "network"
        case .keyboardDiagnostics: return "keyboard"
        case .audioDiagnostics: return "audio"
        case .tapDiagnostics: return "tap"
        }
    }
}

struct MainView: View {
    @ObservedObject var model: DeviceModel
    @ObservedObject var discovery: Discovery
    @ObservedObject var presentation: AppPresentation
    @State private var hoveredPane: MainPane?
    @State private var accessibilityTrusted = false
    @State private var postingAllowed = false
    @State private var activeSheet: MainSheet?
    @State private var presentedPairing: UUID?
    private let amber = Color(red: 0.973, green: 0.690, blue: 0.000)
    private let amberHi = Color(red: 1.000, green: 0.788, blue: 0.302)

    var body: some View {
        NavigationSplitView {
            VStack(alignment: .leading, spacing: 1) {
                ForEach(MainPane.allCases) { pane in sidebarRow(pane) }
                Spacer(minLength: 0)
                VStack(alignment: .leading, spacing: 2) {
                    Text("ThinCube " + (Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? ""))
                    Text("实时注入")
                }
                .font(.system(size: 10.5))
                .foregroundStyle(.tertiary)
                .padding(.horizontal, 9)
                .padding(.top, 10)
            }
            .padding(.horizontal, 8)
            .padding(.top, 6)
            .padding(.bottom, 10)
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
            .navigationSplitViewColumnWidth(min: 180, ideal: 196, max: 220)
        } detail: {
            VStack(alignment: .leading, spacing: 0) {
                switch model.pane {
                case .device: device
                case .keys: keys
                case .voice: audio
                case .firmware: firmware
                case .settings: settings
                }
                Text(model.note).font(.callout).foregroundStyle(.secondary).textSelection(.enabled)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .padding(.horizontal, 28).padding(.vertical, 12)
                    .accessibilityLabel("状态：" + model.note)
            }
            .toolbar {
                ToolbarItem(placement: .status) {
                    Label(model.phoneUpgradeActive ? "手机升级 · 等待重新连接" : model.pairingRequired ? "等待配对" : model.connected ? "在线 · " + model.name : (model.connecting ? "连接中" : (model.reconnecting ? "等待自动重连" : "未连接")),
                          systemImage: model.connected ? (model.currentTransport == "ble" ? "antenna.radiowaves.left.and.right" : "wifi") : "wifi.slash")
                        .font(.system(size: 11.5)).foregroundStyle(model.connected ? .green : .secondary)
                }
            }
        }
        .tint(amber)
        .sheet(item: $activeSheet, onDismiss: sheetDismissed) { sheet in
            switch sheet {
            case .pairing(let id): PairingSheet(model: model).onAppear { presentedPairing = id }
            case .manualAddress: ManualWiFiConnectionSheet(model: model)
            case .changingNetwork: ChangeWiFiSheet(model: model)
            case .keyboardDiagnostics: KeyboardDiagnosticsSheet(model: model)
            case .audioDiagnostics: AudioDiagnosticsSheet(model: model)
            case .tapDiagnostics: TapSettingsPanel(model: model)
            }
        }
        .onAppear { presentPairingIfNeeded() }
        .onChange(of: model.pairingSession?.id) { _ in presentPairingIfNeeded() }
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in presentPairingIfNeeded() }
        .onReceive(NotificationCenter.default.publisher(for: AppPresentation.windowShown)) { _ in presentPairingIfNeeded() }
        .onReceive(NotificationCenter.default.publisher(for: NSWindow.didBecomeKeyNotification)) { _ in presentPairingIfNeeded() }
    }

    private func presentPairingIfNeeded() {
        guard let session = model.pairingSession else {
            if case .pairing = activeSheet { activeSheet = nil }
            return
        }
        guard NSApp.isActive, presentation.mainWindowVisible else { return }
        let desired = MainSheet.pairing(session.id)
        if activeSheet == desired { return }
        // Complete dismissal of an existing sheet before presenting the next.
        if activeSheet != nil { activeSheet = nil }
        else { activeSheet = desired }
    }
    private func sheetDismissed() {
        if let id = presentedPairing, model.pairingSession?.id == id {
            model.disconnect(note: "配对已取消。点击“连接”可重新开始。")
        }
        presentedPairing = nil
        presentPairingIfNeeded()
    }

    private func sidebarRow(_ pane: MainPane) -> some View {
        let selected = model.pane == pane
        let hovered = hoveredPane == pane
        return Button { model.pane = pane } label: {
            HStack(spacing: 9) {
                Image(systemName: pane.icon).font(.system(size: 12)).frame(width: 16)
                Text(pane.title).font(.system(size: 13, weight: selected ? .semibold : .regular))
                Spacer(minLength: 0)
            }
            .padding(.horizontal, 9)
            .frame(height: 30)
            .background(selected ? amber.opacity(0.16) : (hovered ? Color.white.opacity(0.06) : .clear),
                        in: RoundedRectangle(cornerRadius: 6))
            .foregroundStyle(selected ? amberHi : Color.primary.opacity(0.88))
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .onHover { inside in
            if inside { hoveredPane = pane } else if hoveredPane == pane { hoveredPane = nil }
        }
        .accessibilityAddTraits(selected ? [.isSelected] : [])
    }

    private var keys: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 20) {
                HStack {
                    Text("按键").font(.system(size: 21, weight: .bold))
                    Spacer()
                    Button("按键诊断…") { activeSheet = .keyboardDiagnostics }
                        .disabled(model.shortcutRecording || model.connecting || model.updating)
                    HelpPopover(title: "快捷键帮助") {
                        HelpParagraph("设备 A/B 键", "倒置对讲机模式中，A/B 分别触发设置的快捷键，按下保持、松开释放。B 未设置时不执行操作；其他模式 B 保持静音和系统功能。设置为当前设备保存。")
                        HelpParagraph("独立双敲", "倒置对讲时双敲正面面板，执行独立设置的快捷键。绑定按设备独立保存。敲击设置窗口打开或手持实验模式开启时，双敲仅记录，不发送快捷键。")
                        HelpParagraph("录制或选择", "点击录制后按下组合键，松开全部按键即保存，Esc 取消。也可直接选择按键；仅修饰键组合无需主键。")
                        HelpParagraph("按键诊断", "自动记录 A/B 与双敲的设备事件、接受或拦截原因，以及按键提交的时间线。保留权限与设备状态，支持复制、清空日志。")
                    }
                }
                ShortcutEditor(model: model).disabled(model.updating || model.connecting)
                HStack(spacing: 12) {
                    VStack(alignment: .leading, spacing: 4) {
                        Text("敲击识别").font(.system(size: 13))
                        Text("按习惯调整敲击力度、节奏与防误触。")
                            .font(.system(size: 11.5)).foregroundStyle(.secondary)
                            .fixedSize(horizontal: false, vertical: true)
                    }
                    Spacer(minLength: 12)
                    Button("敲击设置…") { activeSheet = .tapDiagnostics }
                        .buttonStyle(.bordered).controlSize(.small)
                        .disabled(!model.connected || model.updating || model.switching)
                }
                .padding(.horizontal, 14).padding(.vertical, 12)
                .background(ShortcutStyle.groupFill, in: RoundedRectangle(cornerRadius: ShortcutStyle.groupCornerRadius))
            }
            .padding(.horizontal, 28).padding(.top, 24).padding(.bottom, 30)
            .frame(maxWidth: .infinity, alignment: .leading)
        }
    }

    private var settings: some View {
        Form {
            LoginItemSettingsSection(settings: presentation.loginItemSettings)
            Section {
                Toggle("仅在菜单栏显示", isOn: Binding(get: { presentation.menuBarOnly }, set: { presentation.setMenuBarOnly($0) }))
                Text("隐藏 Dock 图标并收起主窗口，连接与语音继续运行。可从菜单栏打开窗口或恢复 Dock 显示；重启后保留此选择。")
                    .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            } header: { Text("应用显示") }
            Section {
                HStack(spacing: 12) {
                    Text("键盘控制")
                    Spacer()
                    Label(accessibilityTrusted && postingAllowed ? "已授权" : "未生效",
                          systemImage: accessibilityTrusted && postingAllowed ? "checkmark.circle.fill" : "exclamationmark.circle")
                        .foregroundStyle(accessibilityTrusted && postingAllowed ? .green : .orange)
                    if !accessibilityTrusted || !postingAllowed {
                        Button("打开系统设置…") {
                            NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility")!)
                        }
                    }
                }
            } header: {
                HelpSectionHeader("权限", helpTitle: "权限帮助") {
                    HelpParagraph("键盘控制", "ThinCube 需要辅助功能权限，才能把设备 A/B 键发送到当前应用。语音连接不依赖此权限。")
                    HelpParagraph("授权未生效", "在系统设置的辅助功能中开启 ThinCube。若开关已开启但仍未生效，请关闭再开启该项，并退出重启 ThinCube。")
                }
            }
            Section {
                LabeledContent("ThinCube", value: Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "")
                if model.connected { LabeledContent("设备固件", value: model.version) }
            } header: {
                HelpSectionHeader("关于", helpTitle: "关于 ThinCube") {
                    HelpParagraph("ThinCube", "连接 StickS3 设备，在 Mac 上使用语音输入和设备快捷键。Wi-Fi 与蓝牙共用一次应用配对。")
                    HelpParagraph("Clawd", "设备上的电子伙伴，活泼、好奇、勇于探索，用念力控制对讲机。")
                }
            }
        }
        .formStyle(.grouped)
        .onAppear { refreshPermissions() }
        .onReceive(NotificationCenter.default.publisher(for: NSApplication.didBecomeActiveNotification)) { _ in
            refreshPermissions()
        }
    }
    private func refreshPermissions() {
        model.keyDiagnostics.refreshPermission()
        accessibilityTrusted = model.keyDiagnostics.accessibilityAllowed
        postingAllowed = model.keyDiagnostics.postingAllowed
    }
    private var device: some View {
        Form {
            Section {
                Picker("连接模式", selection: Binding(get: { model.connectionMode }, set: { mode in Task { await model.selectConnectionMode(mode) } })) {
                    ForEach(ConnectionMode.allCases, id: \.self) { Text($0.label).tag($0) }
                }.pickerStyle(.menu).disabled(!model.canSelectConnectionMode)
                if !model.deviceOptions.isEmpty {
                    Picker("设备", selection: Binding(get: { model.selectedDeviceID }, set: { model.selectDevice($0) })) {
                        if model.selectedDeviceID.isEmpty { Text("请选择设备").tag("") }
                        ForEach(model.deviceOptions) { Text($0.label).tag($0.id) }
                    }.pickerStyle(.menu).disabled(model.connected || model.connecting || model.switching || model.updating)
                } else {
                    Text("正在查找 ThinCube…").foregroundStyle(.secondary)
                }
                if model.connected {
                    Label("已连接 · " + model.transportLabel, systemImage: "checkmark.circle.fill").foregroundStyle(.green)
                }
                if let help = model.bluetoothPairingHelp {
                    Label(help.title, systemImage: "exclamationmark.circle.fill").foregroundStyle(.orange)
                    Text(help.instructions).font(.callout).foregroundStyle(.secondary)
                } else if model.switching { ProgressView(model.transportPhase) }
                else if !model.transportPhase.isEmpty { Text(model.transportPhase).font(.callout).foregroundStyle(.secondary) }
                else if model.connecting { ProgressView(model.connectionProgress.stage.label) }
                else if model.reconnecting { ProgressView("正在等待设备重新连接…") }
                if model.connecting || model.connected {
                    ConnectionSteps(stage: model.connectionProgress.stage, transport: model.transportLabel)
                }
                HStack {
                    if model.bluetoothPairingHelp != nil {
                        Button("打开蓝牙设置…") {
                            NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.BluetoothSettings")!)
                        }
                        Button("重试蓝牙") { Task { await model.connect() } }
                        Button("取消恢复") { model.disconnect() }
                    } else {
                        Button(model.connected || model.connecting || model.reconnecting ? "断开" : "连接") {
                            if model.connected || model.connecting || model.reconnecting { model.disconnect() }
                            else { Task { await model.connect() } }
                        }.disabled(model.updating)
                        if model.connectionMode == .wifi && !model.connected {
                            Spacer()
                            Button("通过 IP 连接…") { activeSheet = .manualAddress }
                                .disabled(model.connecting || model.switching || model.updating)
                        }
                    }
                }
                if model.pairingRequired {
                    Label("信道已连接，等待设备配对", systemImage: "exclamationmark.circle.fill").foregroundStyle(.orange)
                    Button("完成配对…") { presentPairingIfNeeded() }
                }
            } header: {
                HStack {
                    Text("设备连接")
                    Spacer()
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
                }
            }
            Section {
                Group {
                    HStack {
                        Button("竖向倒立，A 键在上 → 校准") { Task { await model.calibrate("calibrate_inverted") } }.disabled(model.calibrationBusy)
                        Image(systemName: model.status?.calibrated == true ? "checkmark.circle.fill" : "circle")
                    }
                    HStack {
                        Button("屏幕朝上平放 → 校准") { Task { await model.calibrate("calibrate_faceup") } }.disabled(model.calibrationBusy)
                        Image(systemName: model.status?.faceCalibrated == true ? "checkmark.circle.fill" : "circle")
                    }
                    Text("当前姿态：" + (model.status?.poseDescription ?? "等待设备连接"))
                }.disabled(!model.canEditDeviceSettings)
            } header: {
                HStack {
                    Text("姿态校准")
                    Spacer()
                    HelpPopover(title: "校准帮助") {
                        HelpParagraph("首次使用校准一次", "竖向倒立时让屏幕面向你、A 键在上、显示屏在下，USB 线从顶部引出；平放校准时屏幕朝上。")
                        HelpParagraph("开始语音", "校准后先屏幕朝上平放，再倒立并稍作停稳即可进入语音。屏幕朝下平放会进入休息。")
                    }
                }
            }
            Section("设备设置") {
                SettingsSliderRow(title: "亮度", value: $model.brightness, range: 8...255, step: 1,
                                  valueLabel: "\(Int(model.brightness))") {
                    Task { await model.apply(["brightness": Int(model.brightness)]) }
                }
            }.disabled(!model.canEditDeviceSettings)
            if model.connected || !model.networkConfigurationNote.isEmpty {
                Section {
                    if model.connected {
                        Button("配置 Wi-Fi…") { activeSheet = .changingNetwork }
                            .disabled(!model.canConfigureWiFi)
                        if model.currentTransport == "ble" && model.status?.wifiProvisioning != true {
                            Text("蓝牙配网需要升级设备固件。").font(.callout).foregroundStyle(.secondary)
                        }
                    }
                    if !model.networkConfigurationNote.isEmpty { Text(model.networkConfigurationNote).font(.callout).foregroundStyle(.secondary) }
                } header: {
                    HelpSectionHeader("Wi-Fi 网络", helpTitle: "网络帮助") {
                        HelpParagraph("配置网络", "通过已配对的蓝牙或 Wi-Fi 连接提交新网络。验证成功后使用新 Wi-Fi，Mac 接入同一局域网后自动恢复，无需重新配对。")
                        HelpParagraph("验证失败", "新版设备会恢复原连接和原网络。配置期间停止语音输入；暂时断开属于正常验证过程。")
                    }
                }
            }
        }.formStyle(.grouped)
            .onChange(of: model.connectionMode) { _ in if activeSheet == .manualAddress { activeSheet = nil } }
            .onChange(of: model.connected) { connected in
                if connected && activeSheet == .manualAddress { activeSheet = nil }
                if !connected && activeSheet == .changingNetwork { activeSheet = nil }
            }
            .onChange(of: model.switching) { if $0 && activeSheet == .changingNetwork { activeSheet = nil } }
            .onChange(of: model.updating) { if $0 && activeSheet == .changingNetwork { activeSheet = nil } }
    }
    private var audioStateColor: Color {
        switch model.audioState {
        case .playing: return .green
        case .interrupted, .silenced: return .red
        case .preparing, .unavailable: return .orange
        default: return .secondary
        }
    }
    @ViewBuilder private var microphoneLevel: some View {
        let sending = model.status?.streaming == true
        let local = !sending && model.status?.localSound == true && model.microphoneEnabled
        let meter = model.audioMeter
        let reading = sending ? meter.dBFS.map { String(format: "%.1f dBFS", $0) } ?? "— dBFS" : nil
        HStack {
            Text(local ? "设备本地电平" : "输出电平")
            ProgressView(value: local ? (model.status?.level ?? 0) : meter.level)
                .tint(local ? Color.accentColor : meter.high ? .red : meter.low ? .orange : .green)
                .accessibilityLabel(local ? "设备本地电平" : "送往 BlackHole 的电平")
            if let reading {
                Text(reading).font(.callout.monospacedDigit()).foregroundStyle(.secondary)
                    .frame(width: 88, alignment: .trailing)
            }
        }
        if sending && meter.high {
            Text("电平接近上限，若声音失真请调低输入增益。").font(.callout).foregroundStyle(.red)
        } else if sending && meter.low && model.blackHole?.warning == nil {
            Text("电平偏低，请检查麦克风距离和输入增益。").font(.callout).foregroundStyle(.orange)
        }
    }
    private var audio: some View {
        Form {
            Section {
                Group {
                    Toggle("启用麦克风", isOn: Binding(get: { model.microphoneEnabled }, set: { value in Task { await model.setMicrophoneEnabled(value) } }))
                    VStack(alignment: .leading, spacing: 16) {
                        Toggle("允许向 Mac 传音", isOn: Binding(get: { model.status?.allowed ?? false }, set: { value in Task { await model.apply(["allowed": value]) } }))
                            .help("开启后，可倒置设备或点击“开始持续传音”向 Mac 传音。")
                        SettingsSliderRow(title: "输入增益", value: $model.gain, range: 0.1...4, step: 0.1,
                                          valueLabel: String(format: "%.1f×", model.gain)) {
                            Task { await model.apply(["gain": model.gain]) }
                        }
                        .disabled(!model.canAdjustInputGain)
                        .help("允许向 Mac 传音后可调节输入增益，仅影响传给 Mac 的声音。")
                        microphoneLevel
                        HStack {
                            VoiceActionButton(model: model)
                            Spacer()
                            Label(model.audioState.rawValue, systemImage: model.audioState == .playing ? "waveform" : "mic")
                                .foregroundStyle(audioStateColor)
                        }
                        if model.audioState == .interrupted {
                            Text(model.lastAudioInterruption ?? "正在等待设备恢复传音。").font(.callout).foregroundStyle(.orange)
                        } else if model.status?.muted != true && model.audioState != .stopped {
                            Text(model.connected ? (model.status?.voiceHint ?? "等待设备状态") : "请先连接设备")
                                .font(.callout).foregroundStyle(.secondary)
                        }
                        Divider()
                        Toggle("环境声音互动", isOn: Binding(get: { model.status?.localSound ?? true }, set: { value in Task { await model.apply(["localSound": value]) } }))
                            .disabled(!model.canToggleAmbientSound)
                            .help("设备根据环境声音作出反应，与向 Mac 传音独立。")
                    }
                    .padding(.leading, 16)
                    .disabled(!model.microphoneEnabled)
                    .foregroundStyle(model.canToggleVoiceTransmission ? Color.primary : Color.secondary)
                    if model.connected && model.status?.muted == true {
                        Text("麦克风已关闭，传音和环境声音互动已暂停，相关设置保留。")
                            .font(.callout).foregroundStyle(.secondary)
                    }
                    if model.connected && model.preparingAudio {
                        Text("正在确认 BlackHole 采样率和音频输出…").font(.callout).foregroundStyle(.secondary)
                    } else if model.connected, let warning = model.blackHole?.warning {
                        HStack {
                            Label(warning, systemImage: "exclamationmark.triangle").foregroundStyle(.orange)
                                .fixedSize(horizontal: false, vertical: true)
                            Spacer()
                            if model.blackHole?.needsPreparation != true {
                                Button("声音设置…") {
                                    NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.Sound-Settings.extension?input")!)
                                }
                            }
                        }.font(.callout)
                    } else if model.connected && !model.audioPrepared {
                        Text("Mac 音频输入尚未就绪，请在下方准备音频。").font(.callout).foregroundStyle(.orange)
                    }
                    if model.connected, model.audioPrepared, model.blackHole?.canRestoreVolume == true || model.restoringVolume {
                        HStack {
                            Text("恢复到 0 dB（100%）会提高所有共用 BlackHole 的应用音量。")
                                .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
                            Spacer()
                            Button(model.restoringVolume ? "确认中…" : "恢复标准音量") { model.restoreStandardVolume() }
                                .disabled(!model.canRestoreStandardVolume)
                        }
                    }
                }.disabled(!model.canEditDeviceSettings)
            } header: {
                HelpSectionHeader("麦克风", helpTitle: "麦克风帮助") {
                    HelpParagraph("麦克风总开关", "关闭后停止设备采音、向 Mac 传音及环境声音互动；下方设置保留。重新开启后，已停止的传音需要重新开始。")
                    HelpParagraph("输出电平", "显示 Mac 送往 BlackHole 的峰值，未计入系统音量和接收应用的处理。正常停顿时电平可以归零，音频中断会单独提示。")
                    HelpParagraph("允许向 Mac 传音", "开启后，可倒立传音，或从这里和菜单栏手动开始持续传音。停止本次传音会立即停止 Mac 输出，保留麦克风设置。关闭此项仍可独立使用环境声音互动。")
                    HelpParagraph("姿态与按键", "完成校准后，屏幕朝上平放，再倒立并稍作停稳可开始传音。对讲机内 A/B 只控制各自快捷键，松开不会停止持续语音。")
                    HelpParagraph("环境声音互动", "麦克风开启时，设备在空闲主页根据环境声音显示声纹并作出反应；不向 Mac 发送环境音频。")
                    HelpParagraph("输入增益", "调整麦克风输入幅度后点击保存。")
                }
            }
            Section {
                if model.status?.soundVolume != nil {
                    Group {
                        Toggle("启用扬声器", isOn: Binding(get: { model.speakerEnabled }, set: { value in Task { await model.setSpeakerEnabled(value) } }))
                        SettingsSliderRow(title: "扬声器音量", value: $model.soundVolume, range: 0...100, step: 1,
                                          valueLabel: "\(Int(model.soundVolume))%")
                            .disabled(!model.canAdjustSpeakerVolume)
                            .onChange(of: model.soundVolume) { value in model.scheduleSoundVolume(Int(value)) }
                        Button("试听声音") { Task { await model.command("sound_preview") } }
                            .disabled(!model.canPreviewSpeaker)
                        if !model.speakerEnabled {
                            Text("扬声器已关闭，开启后可调节音量和试听。").font(.callout).foregroundStyle(.secondary)
                        } else if model.status?.streaming == true {
                            Text("正在传音，扬声器播放已暂停。").font(.callout).foregroundStyle(.secondary)
                        }
                    }.disabled(!model.canEditDeviceSettings)
                } else {
                    Text(model.connected ? "此设备固件尚不支持声音设置。" : "连接设备后可调整声音设置。")
                        .foregroundStyle(.secondary)
                }
            } header: {
                HelpSectionHeader("设备声音", helpTitle: "设备声音帮助") {
                    HelpParagraph("设备扬声器", "开启后播放唤醒、互动、扫描和发现等声音，并可调节音量和试听。关闭后保留原音量；音量设为 0% 也会停止播放。")
                    HelpParagraph("保存与传音", "扬声器音量自动保存到设备，断开 Mac 后仍生效。传音时暂停扬声器播放。")
                }
            }
            Section {
                let ready = model.connected && model.audioPrepared && model.blackHole?.silenced != true
                let preparedLabel = ready ? "BlackHole 2ch 已就绪" : "BlackHole 无声"
                Label(!model.connected ? "连接设备后准备音频输入" : model.audioPrepared ? preparedLabel : "Mac 音频输入尚未就绪",
                      systemImage: ready ? "checkmark.circle.fill" : "exclamationmark.circle")
                    .foregroundStyle(ready ? .green : .secondary)
                HStack {
                    if model.connected && !model.audioPrepared {
                        if model.blackHole == nil && !model.preparingAudio {
                            Link("安装 BlackHole…", destination: URL(string: "https://github.com/ExistentialAudio/BlackHole")!)
                        }
                        Button(model.preparingAudio ? "准备中…" : "准备音频") { model.prepareAudio() }
                            .disabled(model.preparingAudio || model.updating || model.switching)
                            .help("将 BlackHole 2ch 准备为 48 kHz。若需要切换采样率，会影响共用此设备的应用。")
                    } else if model.connected && model.audioPrepared {
                        Button("设为系统输入") { model.selectSystemInput() }
                            .disabled(!model.connected || model.updating || model.switching)
                    }
                    Spacer()
                    Button("音频诊断…") { activeSheet = .audioDiagnostics }
                }
            } header: {
                HelpSectionHeader("Mac 音频输入", helpTitle: "音频输入帮助") {
                    HelpParagraph("BlackHole 2ch", "ThinCube 通过 BlackHole 2ch 虚拟音频驱动向其他 Mac 应用提供音频，采样率为 48 kHz。安装驱动后连接设备，点击准备音频。")
                    HelpParagraph("选择输入", "可在语音、会议或录音软件中直接选择 BlackHole 2ch；设为系统输入会修改 Mac 的默认输入设备。")
                    HelpParagraph("共享音量", "BlackHole 2ch 输入与输出共用音量。恢复标准音量只在点击时执行，保持设备增益、系统默认输入及静音设置不变。")
                    HelpParagraph("诊断", "查看本次或上次传音的首帧、输出空档和缓冲统计，不会开始录音。")
                }
            }
        }.formStyle(.grouped)
    }
    private var firmware: some View {
        Form {
            Section {
                if model.connected {
                    LabeledContent("设备固件", value: model.version)
                    if model.status?.bootVerified != true {
                        ProgressView("正在检查设备启动状态…")
                    }
                }
                if model.requestingPhoneUpgrade {
                    Text("正在停止语音并请求进入手机升级…").font(.callout).foregroundStyle(.secondary)
                } else if model.phoneUpgradeActive {
                    Text("手机升级期间，Mac 已暂停连接恢复。").foregroundStyle(.secondary)
                } else if model.updating {
                    ProgressView(value: model.updateProgress)
                    Text("正在升级，请保持设备供电与网络连接。").font(.callout).foregroundStyle(.secondary)
                } else if model.bluetoothPairingHelp != nil {
                    Button("恢复蓝牙连接…") { model.pane = .device }
                } else if model.switching {
                    ProgressView(model.transportPhase)
                } else if model.connecting || model.reconnecting {
                    ProgressView("等待设备连接…")
                } else if !model.connected {
                    Text("连接设备后可升级固件。").foregroundStyle(.secondary)
                    Button("连接设备") { model.pane = .device }
                } else if model.currentTransport == "ble" {
                    Text("从 Mac 上传固件需要 Wi-Fi 连接，也可在下方进入手机升级。").foregroundStyle(.secondary)
                    Button("切换至 Wi-Fi") { Task { await model.selectConnectionMode(.wifi) } }
                        .disabled(!model.canSwitchTransport)
                } else {
                    Button("选择固件并升级…") { model.chooseFirmware() }
                        .disabled(model.switching || model.connecting || model.status?.bootVerified != true)
                }
            } header: {
                HelpSectionHeader("固件升级", helpTitle: "固件升级帮助") {
                    HelpParagraph("升级条件", "通过 Wi-Fi 选择 ThinCube 应用固件 .bin，无需 USB。设备电量须至少 50%，且当前固件的启动健康检查已通过。")
                    HelpParagraph("设备确认", "开始前会停止语音并释放快捷键。在设备上按 A 确认升级，按 B 取消；升级期间保持供电与网络连接。")
                    HelpParagraph("校验与恢复", "升级会校验型号、尺寸及文件完整性，写入备用应用槽。新版本稳定运行 60 秒后确认健康；设备重启后自动恢复连接。")
                }
            }
            Section {
                if model.requestingPhoneUpgrade {
                    ProgressView("正在请求设备开启升级热点…")
                } else if model.phoneUpgradeActive {
                    if model.phoneUpgradeSession.phase == .unconfirmed {
                        Label("设备响应未确认", systemImage: "exclamationmark.circle")
                        Text("请查看设备屏幕；若已开启热点，请按屏幕提示用手机升级。确认设备退出热点后再重新连接。")
                            .font(.callout).foregroundStyle(.secondary)
                    } else {
                        Label("设备已接受手机升级请求", systemImage: "iphone.and.arrow.forward")
                        Text("设备将重启进入临时热点。手机先下载应用固件 .bin，再连接设备屏幕显示的热点，无需 Wi-Fi 密码。用 Safari 或 Chrome 打开 http://192.168.4.1/，输入屏幕上的 6 位升级码，选择固件后按设备 A 键确认。")
                            .font(.callout).foregroundStyle(.secondary).textSelection(.enabled)
                        Text("升级或退出热点后，设备恢复原连接方式；此时可重新连接 Mac。")
                            .font(.callout).foregroundStyle(.secondary)
                    }
                    HStack {
                        Button("退出热点后重新连接") { Task { await model.reconnectAfterPhoneUpgrade() } }
                        Button("结束提示") { model.endPhoneUpgrade() }
                    }
                } else {
                    Button("用手机升级…") { Task { await model.enterPhoneUpgrade() } }
                        .disabled(!model.canEnterPhoneUpgrade)
                    Text("通过当前蓝牙或 Wi-Fi 连接通知设备开启临时热点，并暂时断开 Mac。手机连接热点无需 Wi-Fi 密码，网页输入屏幕上的 6 位升级码，选择固件后按设备 A 键确认。配对、网络和校准设置会保留。")
                        .font(.callout).foregroundStyle(.secondary)
                    if model.connected && !model.supportsPhoneUpgrade {
                        Text("当前设备固件尚不支持此入口，请先通过 Mac 的 Wi-Fi 升级或 USB 安装新版固件。")
                            .font(.callout).foregroundStyle(.secondary)
                    }
                }
                Text("只用手机时：按住设备正面 A，再单击电源/复位键，看到“手机升级”提示后松开 A。")
                    .font(.callout).foregroundStyle(.secondary)
            } header: {
                HelpSectionHeader("手机热点升级", helpTitle: "手机升级帮助") {
                    HelpParagraph("进入模式", "设备按住正面 A 开机或复位；或通过当前已配对的蓝牙、Wi-Fi 连接点击“用手机升级…”。启动健康检查完成后才能从 Mac 发起。")
                    HelpParagraph("手机操作", "先把 ThinCube 应用固件 .bin 下载到手机，再连接设备显示的临时热点，无需 Wi-Fi 密码。用 Safari 或 Chrome 访问 192.168.4.1，在网页输入设备屏幕上的 6 位升级码。选择固件后，按设备 A 键确认写入；保持设备供电，页面完成前不要断开热点。")
                    HelpParagraph("退出与恢复", "等待上传时可按设备 B 退出；上传中按 B 会先中止。闲置五分钟自动退出，升级完成后恢复原连接方式。Mac 会暂停重连，确认设备退出热点后点击“退出热点后重新连接”。“结束提示”后也可从设备页手动连接。")
                    HelpParagraph("恢复出厂入口", "按住 B 开机或复位仍进入恢复出厂确认，不用于手机升级。首次安装、bootloader 或分区表变更需要 USB。")
                }
            }
        }.formStyle(.grouped)
    }

}

private struct ManualWiFiConnectionSheet: View {
    @ObservedObject var model: DeviceModel
    @Environment(\.dismiss) private var dismiss
    @State private var address: String
    @State private var error: String?
    @FocusState private var addressFocused: Bool
    init(model: DeviceModel) {
        self.model = model
        _address = State(initialValue: model.host.hasPrefix("ble://") ? "" : model.host)
    }
    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            Text("通过 IP 连接").font(.title2.bold())
            Text("自动发现不到设备时，输入设备的局域网 IP 或 .local 名称。Mac 与设备需在同一局域网。")
                .foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            VStack(alignment: .leading, spacing: 6) {
                Text("设备地址").fontWeight(.medium)
                TextField("例如 192.168.0.202 或 ThinCube-xxxxxx.local", text: $address)
                    .textFieldStyle(.roundedBorder).focused($addressFocused)
                    .onSubmit { connect() }
                    .onChange(of: address) { _ in error = nil }
                if let error { Text(error).font(.callout).foregroundStyle(.red) }
            }
            HStack {
                Spacer()
                Button("取消") { dismiss() }.keyboardShortcut(.cancelAction)
                Button("连接") { connect() }.keyboardShortcut(.defaultAction)
                    .disabled(address.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty || model.connectionMode != .wifi || model.connected || model.connecting || model.switching || model.updating)
            }
        }.padding(24).frame(width: 420).onAppear { addressFocused = true }
    }
    private func connect() {
        guard model.connectionMode == .wifi, !model.connected, !model.connecting, !model.switching, !model.updating else { return }
        let value = address.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !value.isEmpty else { return }
        if let message = model.wifiAddressError(value) { error = message; return }
        dismiss()
        Task { await model.connectWiFi(at: value) }
    }
}
