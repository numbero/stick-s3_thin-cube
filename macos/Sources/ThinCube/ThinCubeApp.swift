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
        .menuBarExtraStyle(.window)
    }
}

private struct MenuBarIndicator: View {
    @ObservedObject var model: DeviceModel
    var body: some View {
        Image(nsImage: MenuBarIcon.image(for: model.microphoneMenu.icon))
            .accessibilityLabel(Text("ThinCube，" + model.menuStatus))
    }
}

struct VoiceActionButton: View {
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

enum MainPane: String, CaseIterable, Identifiable {
    case device, voice, keys, firmware, settings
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
        case .voice: return "mic"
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
    @ObservedObject var presentation: AppPresentation
    @State private var accessibilityTrusted = false
    @State private var postingAllowed = false
    @State private var activeSheet: MainSheet?
    @State private var presentedPairing: UUID?
    @State private var showSidebar = true

    var body: some View {
        GeometryReader { proxy in
            let small = proxy.size.height < 570
            ScrollViewReader { reader in
                HStack(spacing: 0) {
                    if showSidebar {
                        WindowSidebar(selection: $model.pane, route: model.audioRoute,
                                      collapse: { showSidebar = false }) {
                            model.pane = .voice
                            DispatchQueue.main.async { reader.scrollTo("audio-route", anchor: .bottom) }
                        }
                    }
                    VStack(spacing: 0) {
                        pageTitle.frame(height: small ? 49 : 60)
                        ScrollView {
                            VStack(alignment: .leading, spacing: small ? 10 : 17) { page }
                                .controlSize(small ? .small : .regular)
                                .frame(maxWidth: 820, alignment: .topLeading)
                                .padding(.horizontal, 26).padding(.bottom, small ? 12 : 20)
                                .frame(maxWidth: .infinity)
                        }
                        .id(model.pane)
                        if showNote {
                            Divider()
                            HStack(alignment: .firstTextBaseline, spacing: 7) {
                                Image(systemName: "info.circle")
                                Text(model.note).textSelection(.enabled)
                                    .fixedSize(horizontal: false, vertical: true)
                                    .accessibilityLabel("状态：" + model.note)
                                Spacer()
                            }
                            .font(.callout).foregroundStyle(.secondary)
                            .padding(.horizontal, 26).padding(.vertical, 9)
                        }
                    }
                    .background(Color.windowSurface)
                }
            }
        }
        .ignoresSafeArea(.container, edges: .top)
        .tint(.blue)
        .toggleStyle(.switch)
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

    private var showNote: Bool {
        guard !model.note.isEmpty else { return false }
        if model.pane == .device && model.networkConfigurationNote == model.note { return false }
        return !model.connected || model.note != "设备已连接。"
    }

    private var pageTitle: some View {
        HStack(spacing: 12) {
            if !showSidebar {
                Button { showSidebar = true } label: { Image(systemName: "sidebar.left") }
                    .buttonStyle(.plain).foregroundStyle(.secondary)
                    .help("展开侧边栏").accessibilityLabel("展开侧边栏")
            }
            Text(model.pane.title).font(.system(size: 19, weight: .bold))
            Spacer()
            if model.pane == .keys {
                Button("按键诊断…") { activeSheet = .keyboardDiagnostics }
                    .disabled(model.shortcutRecording || model.connecting || model.updating)
            }
            HelpPopover(title: model.pane.title + "帮助") {
                switch model.pane {
                case .device:
                    HelpParagraph("无线麦克风", "连接设备后，可以倒立设备或点击“开始持续传音”。停止后先平放再倒立，即可重新触发。")
                    HelpParagraph("电量与充电", "充电时电池条会显示流动高光。插拔 USB 后，重新采样期间会短暂显示 --%。")
                case .voice:
                    HelpParagraph("输出电平", "波形显示最近的 Mac 输出峰值。停顿时电平可能归零，连接中断会单独提示。")
                    HelpParagraph("输入设备", "在接收应用中选择 BlackHole 2ch。共享音量会影响使用该设备的所有应用。")
                case .keys:
                    Group {
                        HelpParagraph("设备 A/B 键", "倒置对讲机模式中，A/B 分别触发设置的快捷键，按下保持、松开释放。B 未设置时不执行操作；其他模式 B 保持静音和系统功能。设置为当前设备保存。")
                        HelpParagraph("独立双敲", "倒置对讲时双敲正面面板，执行独立设置的快捷键。绑定按设备独立保存。敲击设置窗口打开或手持实验模式开启时，双敲仅记录，不发送快捷键。")
                        HelpParagraph("录制或选择", "点击录制后按下组合键，松开全部按键即保存，Esc 取消。也可直接选择按键；仅修饰键组合无需主键。")
                        HelpParagraph("按键诊断", "自动记录 A/B 与双敲的设备事件、接受或拦截原因，以及按键提交的时间线。保留权限与设备状态，支持复制、清空日志。")
                    }
                case .firmware:
                    HelpParagraph("选择升级方式", "Mac 通过 Wi-Fi 上传固件，也可以在设备连接时选择用手机升级。升级前请接入 USB 电源。")
                case .settings:
                    HelpParagraph("后台运行", "仅在菜单栏显示时，点击菜单栏图标，选择“详细设置…”可以重新打开主窗口。")
                }
            }
        }
        .frame(maxWidth: 820)
        .padding(.horizontal, 26)
        .padding(.leading, showSidebar ? 0 : 66)
        .frame(maxWidth: .infinity)
    }

    @ViewBuilder private var page: some View {
        switch model.pane {
        case .device:
            DevicePane(model: model, discovery: model.discovery, pair: presentPairingIfNeeded,
                       enterAddress: { activeSheet = .manualAddress },
                       configureNetwork: { activeSheet = .changingNetwork })
                .onChange(of: model.connectionMode) { _ in if activeSheet == .manualAddress { activeSheet = nil } }
                .onChange(of: model.connected) { connected in
                    if connected && activeSheet == .manualAddress { activeSheet = nil }
                    if !connected && activeSheet == .changingNetwork { activeSheet = nil }
                }
                .onChange(of: model.switching) { if $0 && activeSheet == .changingNetwork { activeSheet = nil } }
                .onChange(of: model.updating) { if $0 && activeSheet == .changingNetwork { activeSheet = nil } }
        case .voice:
            SoundPane(model: model, pair: presentPairingIfNeeded) { activeSheet = .audioDiagnostics }
        case .keys:
            ShortcutEditor(model: model).disabled(model.updating || model.connecting)
            WindowSection {
                WindowRow(title: "敲击灵敏度", icon: "hand.tap", detail: "按习惯调整敲击力度、节奏和防误触。") {
                    Button("敲击设置…") { activeSheet = .tapDiagnostics }
                        .disabled(!model.connected || model.updating || model.switching)
                }
            } header: { Text("敲击识别") }
        case .firmware: firmware
        case .settings: settings
        }
    }

    private var settings: some View {
        VStack(alignment: .leading, spacing: 17) {
            WindowSection {
                LoginItemRow(settings: presentation.loginItemSettings)
                Divider()
                WindowRow(title: "仅在菜单栏显示", icon: "menubar.rectangle",
                          detail: "隐藏 Dock 图标并收起主窗口，连接和传音继续运行。") {
                    Toggle("仅在菜单栏显示", isOn: Binding(get: { presentation.menuBarOnly },
                        set: { presentation.setMenuBarOnly($0) })).labelsHidden()
                }
            } header: { Text("启动与显示") }
            WindowSection {
                WindowRow(title: "键盘控制", icon: "lock", detail: "用于发送设备快捷键。") {
                    let trusted = accessibilityTrusted && postingAllowed
                    Label(trusted ? "已授权" : "未生效",
                          systemImage: trusted ? "checkmark.circle" : "exclamationmark.circle")
                        .foregroundStyle(trusted ? Color.outputMint : .orange)
                    if !trusted {
                        Button("打开系统设置…") {
                            NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility")!)
                        }
                    }
                }
            } header: {
                Text("权限")
                HelpPopover(title: "权限帮助") {
                    HelpParagraph("键盘控制", "ThinCube 需要辅助功能权限，才能把设备 A/B 键发送到当前应用。语音连接不依赖此权限。")
                    HelpParagraph("授权未生效", "在系统设置的辅助功能中开启 ThinCube。若开关已开启但仍未生效，请关闭再开启该项，并退出重启 ThinCube。")
                }
            }
            WindowSection {
                WindowRow(title: "ThinCube", icon: "rectangle.portrait") {
                    Text(Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "")
                        .foregroundStyle(.secondary)
                }
                if model.connected {
                    Divider()
                    WindowRow(title: "设备固件", icon: "arrow.down.circle") { Text(model.version).foregroundStyle(.secondary) }
                }
            } header: {
                Text("关于")
                HelpPopover(title: "关于 ThinCube") {
                    HelpParagraph("ThinCube", "连接 StickS3 设备，在 Mac 上使用语音输入和设备快捷键。Wi-Fi 与蓝牙共用一次应用配对。")
                    HelpParagraph("Clawd", "设备上的电子伙伴，活泼、好奇、勇于探索，用念力控制对讲机。")
                }
            }
        }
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

    @ViewBuilder private var firmware: some View {
        WindowSection {
            WindowRow(title: model.connected ? model.name : "未连接设备", icon: "rectangle.portrait") {
                if model.connected { Text(model.version).foregroundStyle(.secondary) }
            }
            Divider()
            if model.connected && model.status?.bootVerified != true {
                ProgressView("正在检查设备启动状态…").padding(.vertical, 10)
            }
            WindowRow(title: "通过 Mac 升级", icon: "wifi",
                      detail: model.currentTransport == "ble" ? "Mac 和设备需要连接到同一 Wi-Fi。" : nil) {
                if model.requestingPhoneUpgrade || model.phoneUpgradeActive {
                    Text("手机升级中").foregroundStyle(.secondary)
                } else if model.updating {
                    VStack(alignment: .leading) {
                        ProgressView(value: model.updateProgress)
                        Text("正在升级，请保持设备供电与网络连接。").font(.callout)
                    }
                } else if model.bluetoothPairingHelp != nil {
                    Button("恢复蓝牙连接…") { model.pane = .device }
                } else if model.switching {
                    ProgressView(model.transportPhase)
                } else if model.connecting || model.reconnecting {
                    ProgressView("等待设备连接…")
                } else if !model.connected {
                    Button("连接设备") { model.pane = .device }
                } else if model.currentTransport == "ble" {
                    Button("切换至 Wi-Fi") { Task { await model.selectConnectionMode(.wifi) } }
                        .disabled(!model.canSwitchTransport)
                } else {
                    Button("选择固件并升级…") { model.chooseFirmware() }
                        .disabled(model.switching || model.connecting || model.status?.bootVerified != true)
                }
            }
            Divider()
            WindowRow(title: "通过手机升级", icon: "iphone",
                      detail: "通过设备的临时热点传输固件。进入热点后会暂停语音和 Mac 连接。") {
                if model.requestingPhoneUpgrade {
                    ProgressView("正在请求设备开启升级热点…")
                } else if !model.phoneUpgradeActive {
                    Button("用手机升级…") { Task { await model.enterPhoneUpgrade() } }
                        .disabled(!model.canEnterPhoneUpgrade)
                }
            }
            if model.connected && !model.supportsPhoneUpgrade {
                Text("当前设备固件尚不支持此入口，请先通过 Mac 的 Wi-Fi 升级或 USB 安装新版固件。")
                    .font(.callout).foregroundStyle(.secondary).padding(.bottom, 12)
            }
        } header: {
            Text("设备固件")
            HelpPopover(title: "固件升级帮助") {
                HelpParagraph("升级条件", "通过 Wi-Fi 选择 ThinCube 应用固件 .bin，无需 USB。设备电量须至少 50%，且当前固件的启动健康检查已通过。")
                HelpParagraph("设备确认", "开始前会停止语音并释放快捷键。在设备上按 A 确认升级，按 B 取消；升级期间保持供电与网络连接。")
                HelpParagraph("校验与恢复", "升级会校验型号、尺寸及文件完整性，写入备用应用槽。新版本稳定运行 60 秒后确认健康；设备重启后自动恢复连接。")
            }
        }
        WindowSection {
            VStack(alignment: .leading, spacing: 10) {
                if model.phoneUpgradeActive {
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
                }
                Text("只用手机时，按住设备正面 A 键，再单击电源 / 复位键，看到“手机升级”后松开 A。按设备 B 键可退出。")
                    .font(.callout).foregroundStyle(.secondary)
            }.padding(.vertical, 14)
        } header: {
            Text("手机热点升级")
            HelpPopover(title: "手机升级帮助") {
                HelpParagraph("进入模式", "设备按住正面 A 开机或复位；或通过当前已配对的蓝牙、Wi-Fi 连接点击“用手机升级…”。启动健康检查完成后才能从 Mac 发起。")
                HelpParagraph("手机操作", "先把 ThinCube 应用固件 .bin 下载到手机，再连接设备显示的临时热点，无需 Wi-Fi 密码。用 Safari 或 Chrome 访问 192.168.4.1，在网页输入设备屏幕上的 6 位升级码。选择固件后，按设备 A 键确认写入；保持设备供电，页面完成前不要断开热点。")
                HelpParagraph("退出与恢复", "等待上传时可按设备 B 退出；上传中按 B 会先中止。闲置五分钟自动退出，升级完成后恢复原连接方式。Mac 会暂停重连，确认设备退出热点后点击“退出热点后重新连接”。“结束提示”后也可从设备页手动连接。")
                HelpParagraph("恢复出厂入口", "按住 B 开机或复位仍进入恢复出厂确认，不用于手机升级。首次安装、bootloader 或分区表变更需要 USB。")
            }
        }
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
