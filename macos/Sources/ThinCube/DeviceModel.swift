import AppKit
import Combine
import Foundation
import Network
import CryptoKit
import ThinCubeCore

enum ClientError: LocalizedError {
    case message(String), transient(String)
    case http(Int, String)
    var errorDescription: String? {
        switch self { case .message(let value), .transient(let value), .http(_, let value): return value }
    }
}
struct DeviceStatus: Decodable {
    typealias Edge = DeviceKeyEdge
    struct TransportTransaction: Decodable { let requestId: String, source: String, target: String, previous: String, phase: String }
    let deviceId: String?, transport: String?, transportSwitch: Bool?, audioRate: Int?, transportAudioReady: Bool?
    let transportTransaction: TransportTransaction?, transportError: String?, rejectedRequest: String?
    let wifiProvisioning: Bool?
    let bleMtu: Int?, bleAudioDropped: UInt32?
    let power: PowerTelemetry?
    let deepSleep, deepSleepAvailable, deepSleepStaged, deepSleepUnified: Bool?
    let sleep: DeviceSleepNotice?
    struct Calibration: Decodable { let seq: UInt32; let op: String; let ok: Bool }
    let epoch: UInt32, allowed: Bool, muted: Bool, localSound: Bool, streaming: Bool, manual: Bool, held: Bool
    let micReady: Bool, inverted: Bool, calibrated: Bool, faceCalibrated: Bool, bootVerified: Bool
    let gain: Double, brightness: Int, level: Double, ota: String, session: String
    let soundVolume: Int?, soundMuted: Bool?, soundPlaying: Bool?, soundCount: UInt32?
    let keyProtocol: Int?, keyMode: Int?, heldB: Bool?
    let gestureProtocol: Int?, gestureMode: Int?, tapProtocol: Int?, tapMode: Int?
    let gesture: DeviceGestureEvent?
    let edge: Edge?
    let pose: String?, voiceBlock: String?, calibration: Calibration?
    var poseDescription: String {
        switch pose {
        case "upright": return "正常竖持 · A 键在下"
        case "inverted": return "竖向倒立 · A 键在上"
        case "face_up": return "屏幕朝上平放"
        case "face_down": return "屏幕朝下平放"
        case "landscape": return "横置探索甲板"
        case "moving": return "移动中或姿态尚未稳定"
        default: return "当前固件未提供姿态状态"
        }
    }
    var voiceHint: String {
        if streaming { return (held || heldB == true) ? "设备正在发送 · 快捷键保持中" : "设备正在发送音频" }
        switch voiceBlock {
        case "disabled": return "向 Mac 传音未开启，环境声音互动可独立使用"
        case "muted": return "麦克风已关闭，开启后可传音和使用环境声音互动"
        case "busy": return "设备正在配网或升级"
        case "disconnected": return "等待 Mac 音频连接就绪"
        case "calibration": return "请先完成竖向倒立校准"
        case "sleeping": return "Clawd 正在休息"
        case "microphone": return "麦克风正在准备"
        case "radio": return "正在恢复语音连接速度"
        case "rearm": return "请屏幕朝上平放，再倒立以开始传音；也可手动开始"
        case "invert": return "待命：竖向倒立并稍作停稳即可传音"
        default: return "待命"
        }
    }
}
private final class UploadProgress: NSObject, URLSessionTaskDelegate {
    var changed: ((Double) -> Void)?
    func urlSession(_ session: URLSession, task: URLSessionTask, didSendBodyData bytesSent: Int64, totalBytesSent: Int64, totalBytesExpectedToSend: Int64) {
        if totalBytesExpectedToSend > 0 { changed?(Double(totalBytesSent)/Double(totalBytesExpectedToSend)) }
    }
}
@MainActor final class DeviceModel: ObservableObject {
    struct PairingSession: Identifiable {
        let id: UUID, deviceName: String, transport: String
    }
    private struct TransportIntent {
        let id: String, target: String, previous: String
        private let started = ProcessInfo.processInfo.systemUptime
        var rebootStarted: TimeInterval?
        var recoveryStarted: TimeInterval { rebootStarted ?? started }
        var elapsed: TimeInterval { ProcessInfo.processInfo.systemUptime - recoveryStarted }
        var sourceDiscovery: (device: FoundDevice, elapsed: TimeInterval)?
    }
    struct BluetoothPairingHelp {
        let guidance: BLEPairingRecovery.Guidance
        let target: ConnectionTarget

        var title: String {
            switch guidance {
            case .confirmed: return "系统蓝牙配对已失效"
            case .suspected: return "已发现设备，蓝牙连接多次超时"
            }
        }

        var instructions: String {
            let device = target.deviceID.map { "“\($0)”" } ?? "这台 ThinCube"
            let action = guidance == .confirmed ? "请在" : "可能需要重新配对。可以在"
            return action + "系统蓝牙设置中忽略\(device)，然后回到 ThinCube 点击“重试蓝牙”。如 macOS 请求连接，请确认。已保存的 ThinCube 应用授权仍可使用。"
        }
    }
    @Published var pane: MainPane = .device
    @Published var host = UserDefaults.standard.string(forKey: "lastHost") ?? ""
    @Published var pin = ""
    @Published private(set) var connectionProgress = ConnectionProgress()
    @Published private(set) var pairingSession: PairingSession?
    @Published private(set) var pairingError = ""
    @Published private(set) var bluetoothPairingHelp: BluetoothPairingHelp?
    var pairingRequired: Bool { pairingSession != nil }
    @Published private(set) var connectionMode = ConnectionMode(rawValue: UserDefaults.standard.string(forKey: "connectionMode") ?? "") ?? .automatic
    @Published var name = "ThinCube"
    @Published var version = ""
    @Published var note = "选择设备后点击连接；自动模式会跟随设备的连接方式。"
    @Published var connected = false
    @Published var connecting = false
    @Published private(set) var reconnecting = false
    @Published private(set) var deviceSleeping = false
    @Published private(set) var stagedDeepSleep = false
    @Published private(set) var unifiedDeepSleep = false
    var sleepPolicyDescription: String {
        if unifiedDeepSleep {
            let schedule = "从最后一次活动起五分钟息屏并保持连接；电池供电下十分钟进入深睡，二十分钟关机。提前活动或唤醒后重新计时。USB供电时保持在线；语音、配对或升级期间暂停自动休眠。"
            if status?.deepSleepAvailable == false {
                return schedule + "当前运动唤醒暂不可用，将保持在线息屏，并在静置满二十分钟后关机。"
            }
            return schedule + "深睡时可拿起或按电源键唤醒并自动重连；关机后需按电源键开机。深睡期间A/B键和Mac指令不能唤醒。"
        }
        if status == nil && !deviceSleeping && !stagedDeepSleep {
            return "连接设备后可查看当前休眠策略。"
        }
        if status?.deepSleep != true && !deviceSleeping {
            return "此设备使用较早固件：静置五分钟息屏，电池供电下十分钟关机。升级固件后将统一为五分钟息屏、十分钟深睡、二十分钟关机。"
        }
        return stagedDeepSleep
          ? "此设备已启用较早固件的分阶段休眠：五分钟息屏，电池供电下十分钟深睡、二十分钟关机。深睡时可拿起或按电源键唤醒；关机后需按电源键开机。升级固件后无需设置，自动执行统一策略。"
          : "此设备已启用较早固件的深睡：电池供电下静置五分钟进入深睡，拿起或按电源键唤醒，不会自动关机。升级固件后将统一为五分钟息屏、十分钟深睡、二十分钟关机。"
    }
    var deviceSleepHint: String {
        stagedDeepSleep
          ? "设备已离线休眠；深睡时可拿起或按电源键唤醒，静置满二十分钟关机后请按电源键开机。"
          : "设备正在深睡，拿起或按机身电源键唤醒后将自动连接。"
    }
    private var sleepTracker = DeviceSleepTracker()
    private var sleepAckInFlight = false
    @Published var audioPrepared = false
    @Published private(set) var switching = false
    @Published private(set) var transportPhase = ""
    var currentTransport: String { status?.transport ?? (host.hasPrefix("ble://") ? "ble" : "wifi") }
    var transportLabel: String { currentTransport == "ble" ? "蓝牙" : "Wi-Fi" }
    var canSwitchTransport: Bool { connected && !connecting && !updating && !switching && status?.transportSwitch == true && status?.bootVerified == true }
    var canSelectConnectionMode: Bool { !updating && !connecting && !switching }
    var selectedDeviceID: String { target.deviceID ?? "" }
    var deviceOptions: [ConnectionDeviceOption] {
        ConnectionDeviceOption.make(endpoints: discovery.devices.map { ConnectionEndpoint(deviceID: $0.id, host: $0.host) },
                                    selectedID: target.deviceID, connectedID: connected ? target.deviceID : nil,
                                    connectedTransport: currentTransport)
    }
    var canSubmitPairingCode: Bool { pairingRequired && connectionProgress.stage == .pairing && PairingCode.isValid(pin) }
    @Published var updating = false
    @Published var updateProgress = 0.0
    @Published private(set) var supportsPhoneUpgrade = false
    @Published private(set) var phoneUpgradeSession = PhoneUpgradeSession(restoring:
        PhoneUpgradeSession.Phase(rawValue: UserDefaults.standard.string(forKey: "phoneUpgradePhase") ?? "") ?? .idle)
    var requestingPhoneUpgrade: Bool { phoneUpgradeSession.phase == .requesting }
    var phoneUpgradeActive: Bool { phoneUpgradeSession.phase == .waitingForPhone || phoneUpgradeSession.phase == .unconfirmed }
    var canEnterPhoneUpgrade: Bool {
        connected && supportsPhoneUpgrade && !connecting && !updating && !switching &&
            !calibrationBusy && status?.bootVerified == true && !phoneUpgradeSession.pausesConnection
    }
    private static let phoneUpgradeNote = "设备已接受手机升级请求，正在重启进入热点。手机连接热点无需 Wi-Fi 密码；打开网页后输入屏幕上的 6 位升级码，选择固件并按设备 A 键确认。退出热点后可重新连接。"
    private static let phoneUpgradeUnconfirmedNote = "未收到设备对手机升级的确认。请查看设备屏幕；若已开启热点，请按提示完成升级，退出热点后再重新连接。"
    @Published var calibrationBusy = false
    @Published var status: DeviceStatus?
    @Published private(set) var shortcut = Shortcut()
    @Published private(set) var shortcutB: Shortcut?
    @Published private(set) var shortcutDoubleTap: Shortcut?
    private var tapTuning = false
    private var tapBlockedUntil: TimeInterval = 0
    var supportsDoubleTap: Bool { status?.gestureProtocol == 1 && status?.tapProtocol == 1 }
    var supportsBShortcut: Bool { status?.keyProtocol == 2 }
    func supportsShortcut(_ trigger: ShortcutTrigger) -> Bool {
        switch trigger { case .a: return true; case .b: return supportsBShortcut; case .doubleTap: return supportsDoubleTap }
    }
    func shortcut(for button: ShortcutTrigger) -> Shortcut? {
        if button == .a { return shortcut }
        let stored: Shortcut?
        switch button { case .a: stored = shortcut; case .b: stored = shortcutB; case .doubleTap: stored = shortcutDoubleTap }
        guard var value = stored else { return nil }
        value.distinguishSides = shortcut.distinguishSides
        return value.distinguishSides ? (ShortcutSelection(shortcut: value).shortcut ?? value) : value
    }
    @Published private(set) var shortcutRecording = false
    private var shortcutRecordingCount = 0
    @Published var wifiSSID = ""
    @Published var wifiPassword = ""
    @Published private(set) var networkConfigurationNote = ""
    var canConfigureWiFi: Bool { connected && !connecting && !updating && !switching && (currentTransport == "wifi" || status?.wifiProvisioning == true) }
    private var pairingV2 = false
    private var networkIntent: (id: String, previous: String, started: Date)?
    @Published var gain = 1.0
    @Published var brightness = 128.0
    @Published var soundVolume = 35.0
    var canEditDeviceSettings: Bool {
        connected && status?.bootVerified == true && !connecting && !updating && !switching &&
            !calibrationBusy && !requestingPhoneUpgrade && !phoneUpgradeActive
    }
    var microphoneEnabled: Bool { status != nil && status?.muted != true }
    var canToggleVoiceTransmission: Bool { canEditDeviceSettings && microphoneEnabled }
    var canAdjustInputGain: Bool { canToggleVoiceTransmission && status?.allowed == true }
    // Ambient capture is independent of transmitting voice, but microphone
    // mute stops both capture paths.
    var canToggleAmbientSound: Bool { canEditDeviceSettings && microphoneEnabled }
    var speakerEnabled: Bool { status?.soundVolume != nil && status?.soundMuted != true }
    var canAdjustSpeakerVolume: Bool {
        canEditDeviceSettings && speakerEnabled && status?.streaming != true
    }
    var canPreviewSpeaker: Bool { canAdjustSpeakerVolume && soundVolume > 0 }
    private var voiceReady: Bool {
        canAdjustInputGain && audioPrepared && status?.transportAudioReady != false &&
            status?.sleep?.phase != "preparing" && status?.streaming == false && !voiceGate.waitingForStandby
    }
    var canStartVoice: Bool { voiceReady && voiceGate.pendingStart == nil }
    var canStopVoice: Bool {
        connected && !switching && !updating && (status?.streaming == true || voiceGate.pendingStart != nil)
    }
    @Published private(set) var audioMeter = AudioMeter()
    @Published private(set) var blackHole: BlackHoleStatus?
    @Published private(set) var preparingAudio = false
    @Published private(set) var restoringVolume = false
    var canRestoreStandardVolume: Bool {
        canEditDeviceSettings && audioPrepared && !restoringVolume && blackHole?.canRestoreVolume == true
    }
    private var volumeTask: Task<Void, Never>?
    @Published private(set) var audioDiagnostics = "尚未开始传音"
    var audioState: MicrophoneMenu.Output {
        guard connected, let status else { return .offline }
        if status.muted { return .muted }
        if !status.allowed { return .idle }
        if status.streaming && voiceGate.blocksOutput(switching: switching, updating: updating) { return .stopped }
        if status.transportAudioReady == false { return .unavailable }
        if !audioPrepared { return preparingAudio ? .preparing : .unavailable }
        if blackHole?.silenced == true { return .silenced }
        guard status.streaming else {
            return voiceGate.pendingStart != nil || status.voiceBlock == "radio" || status.voiceBlock == "microphone" ? .preparing : .idle
        }
        guard monitoringAudio else { return .interrupted }
        switch audioMeter.phase {
        case .preparing: return .preparing
        case .playing: return .playing
        case .interrupted: return .interrupted
        }
    }
    var microphoneMenu: MicrophoneMenu {
        let source: MicrophoneMenu.Source? = status?.streaming == true ? (status?.manual == true ? .manual : .inverted) : nil
        return MicrophoneMenu(output: audioState, source: source, allowed: status?.allowed == true,
                              starting: voiceGate.pendingStart != nil, warning: blackHole?.warning != nil)
    }
    var menuNotice: String? {
        if phoneUpgradeActive { return "手机升级 · 等待重新连接" }
        if pairingRequired { return "等待设备配对" }
        if switching { return "正在切换连接方式…" }
        if updating { return "固件升级中…" }
        if deviceSleeping { return "设备休眠中" }
        if connecting { return "正在连接设备…" }
        return connected ? nil : "设备未连接"
    }
    var menuStatus: String { menuNotice ?? (transportLabel + " · " + microphoneMenu.detail) }
    let keys = KeyInjector()
    let keyDiagnostics = KeyDiagnostics()
    private let powerDiagnostics = PowerDiagnostics()
    private let connectionDiagnostics = ConnectionDiagnostics()
    private let audioPreparation = AudioPreparation()
    let discovery = Discovery()
    private var keyStream = DeviceKeyStream()
    private var gestureStream = DeviceGestureStream()
    private var gestureBlockedUntil: TimeInterval = 0
    private var lastKeyDecodeFailure = Date.distantPast
    private let buffer = JitterBuffer()
    private lazy var bridge = AudioBridge(buffer: buffer)
    private let receiver = DatagramReceiver()
    private let session: URLSession
    private var base: URL?, key = ""
    private var websocket: URLSessionWebSocketTask?, reader: Task<Void, Never>?, timer: Timer?
    private var observers: [NSObjectProtocol] = []
    private var epoch: UInt32 = 0, ack: UInt32 = 0
    private var lastStatus = Date.distantPast, lastHeartbeat = Date.distantPast
    private var sendingHeartbeat = false
    private var generation = UUID()
    @Published private var voiceGate = LocalVoiceGate()
    private var monitoringAudio = false
    private(set) var lastAudioInterruption: String?
    private var lastMeterUpdate = 0.0, lastDiagnostics = 0.0
    private var soundUpdateTask: Task<Void, Never>?
    private var pendingCalibration: (op: String, seq: UInt32, deadline: Date)?
    private var recovery = ConnectionRecovery(enabled: false)
    private var bluetoothPairingRecovery = BLEPairingRecovery()
    private var automaticFallback = AutomaticConnectionFallback()
    private var attemptIsAutomatic = true
    private var target = ConnectionTarget(host: "", deviceID: nil)
    private var reconnectTask: Task<Void, Never>?, connectionTask: Task<Void, Never>?
    private var discoveryObserver: AnyCancellable?
    private let pathMonitor = NWPathMonitor()
    private let bleAudio = BLEAudioDecoder()
    private var activeBLE = false, preferredTransport = "wifi", pathSatisfied = true
    private var transportIntent: TransportIntent?
    private var commitInFlight = false, lastSwitchRetry = Date.distantPast
    private var cachedCredential: (name: String, key: String)?
    private var pairingContinuation: CheckedContinuation<String, Error>?
    private var modeBeforeSwitch: ConnectionMode?

    init() {
        let config = URLSessionConfiguration.ephemeral
        config.timeoutIntervalForRequest = 5; config.timeoutIntervalForResource = 140
        session = URLSession(configuration: config)
        // The removed gesture must not retain bindings or migrate into tap.
        for key in UserDefaults.standard.dictionaryRepresentation().keys where key.hasPrefix("shortcut.double_flick.") {
            UserDefaults.standard.removeObject(forKey: key)
        }
        loadShortcut()
        keys.onTrace = { [weak self] detail in
            self?.keyDiagnostics.record("快捷键", detail)
            if detail.hasPrefix("拦截：") || detail.hasPrefix("失败：") { self?.note = detail }
        }
        target = ConnectionTarget(host: host, deviceID: UserDefaults.standard.string(forKey: "lastDeviceName"))
        recovery = ConnectionRecovery(enabled: !host.isEmpty && (UserDefaults.standard.object(forKey: "autoReconnect") as? Bool ?? true))
        if phoneUpgradeSession.pausesConnection {
            recovery.suspend(.maintenance)
            note = phoneUpgradeSession.phase == .waitingForPhone ? Self.phoneUpgradeNote : Self.phoneUpgradeUnconfirmedNote
        }
        let center = NSWorkspace.shared.notificationCenter
        for (notification, reason) in [(NSWorkspace.willSleepNotification, ConnectionRecovery.Suspension.sleep),
                                       (NSWorkspace.sessionDidResignActiveNotification, .inactiveSession)] {
            observers.append(center.addObserver(forName: notification, object: nil, queue: .main) { [weak self] _ in
                Task { @MainActor in self?.suspendRecovery(reason, note: "Mac 已休眠或锁定；恢复后将自动连接。") }
            })
        }
        for (notification, reason) in [(NSWorkspace.didWakeNotification, ConnectionRecovery.Suspension.sleep),
                                       (NSWorkspace.sessionDidBecomeActiveNotification, .inactiveSession)] {
            observers.append(center.addObserver(forName: notification, object: nil, queue: .main) { [weak self] _ in
                Task { @MainActor in self?.resumeRecovery(reason) }
            })
        }
        for (notification, locked) in [("com.apple.screenIsLocked", true), ("com.apple.screenIsUnlocked", false)] {
            observers.append(DistributedNotificationCenter.default().addObserver(forName: NSNotification.Name(notification), object: nil, queue: .main) { [weak self] _ in
                Task { @MainActor in
                    if locked { self?.suspendRecovery(.lock, note: "Mac 已锁定；解锁后将自动连接。") }
                    else { self?.resumeRecovery(.lock) }
                }
            })
        }
        observers.append(NotificationCenter.default.addObserver(forName: NSApplication.willTerminateNotification, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated { self?.shutdown() }
        })
        preferredTransport = host.hasPrefix("ble://") ? "ble" : "wifi"
        discovery.ble.onStatus = { [weak self] data in
            guard let self, self.activeBLE, self.connected else { return }; _ = self.receive(data)
        }
        discovery.ble.onAudio = { [weak self] data in
            guard let self, self.activeBLE, self.connected, !self.voiceGate.blocksOutput(switching: self.switching, updating: self.updating),
                  let status = self.status, status.streaming, !status.muted, status.allowed,
                  let cookie = Data(hex: status.session) else { return }
            for frame in self.bleAudio.decodeFrames(data, session: cookie) { self.buffer.accept(frame); self.connectionDiagnostics.mark(.firstAudio, attempt: self.generation) }
        }
        discovery.ble.onDisconnect = { [weak self] reason in
            guard let self, self.activeBLE else { return }; self.connectionFailed(reason)
        }
        discovery.ble.onFailureCode = { [weak self] code in
            guard let self, self.activeBLE else { return }
            self.connectionDiagnostics.captureError(code, attempt: self.generation)
        }
        discovery.ble.onRadioReady = { [weak self] in
            guard let self, self.connectionMode != .wifi || self.transportIntent?.target == "ble" else { return }
            self.scheduleRecovery(immediate: true)
        }
        discovery.ble.onStage = { [weak self] stage in
            guard let self, self.activeBLE, self.connecting else { return }
            self.connectionDiagnostics.mark(stage, attempt: self.generation)
        }
        discovery.ble.onOpeningProgress = { [weak self] hint in
            guard let self, self.activeBLE, self.connecting else { return }; self.note = hint
        }
        discoveryObserver = discovery.$devices.sink { [weak self] devices in
            Task { @MainActor in self?.discovered(devices) }
        }
        discovery.onAvailable = { [weak self] device in self?.deviceAvailable(device) }
        pathMonitor.pathUpdateHandler = { [weak self] path in
            Task { @MainActor in
                guard let self else { return }
                self.pathSatisfied = path.status == .satisfied
                if self.pathSatisfied || self.connectionMode != .wifi || self.transportIntent?.target == "ble" { self.resumeRecovery(.network) }
                else { self.suspendRecovery(.network, note: "网络暂不可用，恢复后将自动连接。") }
            }
        }
        pathMonitor.start(queue: DispatchQueue(label: "ThinCube.connection.path"))
        scheduleRecovery(immediate: true)
        HardwareCheck.startIfRequested(model: self)
    }
    // Explicit developer check: metadata only, no PCM, keys, PINs or session cookies.
    func hardwareSnapshot() -> [String: Any] {
        let stats = buffer.statistics()
        return ["connected": connected, "connecting": connecting, "switching": switching,
                "connectionStage": connectionProgress.stage.rawValue, "pairingRequired": pairingRequired,
                "connectionTiming": connectionDiagnostics.snapshot, "connectionLog": connectionDiagnostics.fileURL.path,
                "transport": currentTransport, "phase": status?.transportTransaction?.phase ?? "",
                "requestId": status?.transportTransaction?.requestId ?? "", "audioPrepared": audioPrepared,
                "audioState": audioState.rawValue, "audioDiagnostics": audioDiagnostics,
                "blackHoleWarning": blackHole?.warning ?? "",
                "streaming": status?.streaming ?? false, "muted": status?.muted ?? false,
                "statusAge": Date().timeIntervalSince(lastStatus), "received": stats.receivedFrames,
                "renderedSamples": stats.renderedSamples, "concealed": stats.concealedFrames,
                "waitingSamples": stats.waitingSamples, "peak": stats.peak,
                "bleMtu": status?.bleMtu ?? 0, "bleAudioDropped": status?.bleAudioDropped ?? 0,
                "brightness": status?.brightness ?? 0, "calibrated": status?.calibrated ?? false,
                "faceCalibrated": status?.faceCalibrated ?? false, "keysActive": keys.isActive,
                "power": status?.power?.dictionary ?? [:], "deepSleep": status?.deepSleep ?? unifiedDeepSleep,
                "deepSleepStaged": stagedDeepSleep,
                "deepSleepUnified": unifiedDeepSleep,
                "phoneUpgradePhase": phoneUpgradeSession.phase.rawValue, "maintenanceOTA": supportsPhoneUpgrade,
                "deepSleepAvailable": status?.deepSleepAvailable ?? false, "deviceSleeping": deviceSleeping, "note": note]
    }
    private func makeBase(_ selectedHost: String) throws -> URL {
        let value = selectedHost.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let parts = URLComponents(string: "http://" + value), let host = parts.host, !host.isEmpty,
              parts.user == nil, parts.password == nil, parts.query == nil, parts.fragment == nil,
              parts.path.isEmpty, parts.port == nil || parts.port == 80, let url = parts.url else {
            throw ClientError.message("请输入设备的局域网 IP 或 .local 名称，不含路径。")
        }
        return url
    }
    func wifiAddressError(_ address: String) -> String? {
        do { _ = try makeBase(address); return nil }
        catch { return error.localizedDescription }
    }
    func connectWiFi(at address: String) async {
        guard connectionMode == .wifi, !connected, !connecting, !switching, !updating else { return }
        if let error = wifiAddressError(address) { note = error; return }
        // An explicit address starts a new target. Editing or cancelling the
        // sheet must not change the selected device or its recovery address.
        disconnect(note: "正在连接…")
        host = address.trimmingCharacters(in: .whitespacesAndNewlines)
        target = ConnectionTarget(host: host, deviceID: nil)
        await connect()
    }
    private func request(_ path: String, body: [String: Any]? = nil, authenticated: Bool = true) throws -> URLRequest {
        guard let base else { throw ClientError.message("请先选择设备") }
        var request = URLRequest(url: base.appendingPathComponent(path))
        if path == "api/tap" { request.timeoutInterval = 3 }
        if authenticated { request.setValue(key, forHTTPHeaderField: "X-ThinCube-Key") }
        if let body { request.httpMethod = "POST"; request.setValue("application/json", forHTTPHeaderField: "Content-Type"); request.httpBody = try JSONSerialization.data(withJSONObject: body) }
        return request
    }
    private func json(_ path: String, body: [String: Any]? = nil, authenticated: Bool = true) async throws -> [String: Any] {
        if activeBLE {
            var value = body ?? [:]
            guard let operation = DeviceBLEOperation.forPath(path) else { throw ClientError.message("此操作需要 Wi-Fi，请先切换连接方式。") }
            value["op"] = operation
            return try await discovery.ble.exchange(value)
        }
        let attempt = generation
        let metrics = ConnectionRequestMetrics(attempt: attempt, endpoint: path) { [weak self] record in
            Task { @MainActor in self?.connectionDiagnostics.http(record) }
        }
        let (data, response) = try await session.data(for: request(path, body: body, authenticated: authenticated), delegate: metrics)
        let value = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any] ?? [:]
        guard let http = response as? HTTPURLResponse, (200..<300).contains(http.statusCode) else {
            throw ClientError.http((response as? HTTPURLResponse)?.statusCode ?? 0,
                                   value["error"] as? String ?? value["err"] as? String ?? "设备请求失败")
        }
        return value
    }
    func selectDevice(_ id: String) {
        guard !connected, !connecting, !switching, !updating else { return }
        if bluetoothPairingHelp != nil { disconnect() }
        bluetoothPairingRecovery.reset()
        target = ConnectionTarget(host: "", deviceID: id.isEmpty ? nil : id)
        sleepTracker.reset(); deviceSleeping = false; stagedDeepSleep = false; unifiedDeepSleep = false
        host = ""; pin = ""; transportPhase = ""
        refreshRecoveryAddress()
    }
    func selectConnectionMode(_ mode: ConnectionMode) async {
        guard canSelectConnectionMode, mode != connectionMode else { return }
        if bluetoothPairingHelp != nil { disconnect() }
        bluetoothPairingRecovery.reset()
        if connected, mode != .automatic, mode.rawValue != currentTransport {
            guard canSwitchTransport else {
                note = status?.bootVerified == false ? "设备启动检查中，请稍候再切换连接方式。" : "当前设备暂不能切换连接方式。"
                return
            }
            modeBeforeSwitch = connectionMode
            setConnectionMode(mode)
            await switchTransport(to: mode.rawValue)
            if !switching { restoreConnectionMode() }
            return
        }
        setConnectionMode(mode)
        transportPhase = ""
        if mode != .automatic { preferredTransport = mode.rawValue }
        if !connected {
            refreshRecoveryAddress()
            if mode != .wifi || pathSatisfied { recovery.resume(.network) }
            else { recovery.suspend(.network) }
            scheduleRecovery(immediate: true)
        }
    }
    private func setConnectionMode(_ mode: ConnectionMode) {
        connectionMode = mode; UserDefaults.standard.set(mode.rawValue, forKey: "connectionMode")
    }
    private func restoreConnectionMode() {
        if let modeBeforeSwitch { setConnectionMode(modeBeforeSwitch) }
        modeBeforeSwitch = nil
    }
    func connect() async {
        guard !updating, !connecting, !connected else { return }
        clearPhoneUpgradePause()
        if let help = bluetoothPairingHelp {
            await retryBluetoothPairing(help)
            return
        }
        bluetoothPairingRecovery.reset()
        let selected = host.trimmingCharacters(in: .whitespacesAndNewlines)
        if selected != target.host { target = ConnectionTarget(host: selected, deviceID: nil) }
        if target.deviceID == nil, let found = discovery.devices.first(where: { $0.host == selected }) { target.deviceID = found.id }
        preferredTransport = connectionMode == .automatic ? (selected.hasPrefix("ble://") ? "ble" : "wifi") : connectionMode.rawValue
        refreshRecoveryAddress()
        guard !target.host.isEmpty, connectionMode.accepts(host: target.host) else {
            note = "尚未发现此设备的" + connectionMode.label + "连接。请在设备上选择对应模式，或使用自动模式。"; return
        }
        if connectionMode != .wifi || pathSatisfied { recovery.resume(.network) }
        recovery.request(); automaticFallback.reset(); UserDefaults.standard.set(true, forKey: "autoReconnect")
        guard recovery.canAttempt else { note = "等待网络或 Mac 会话恢复后自动连接。"; return }
        await beginConnection(automatic: false)?.value
    }
    private func retryBluetoothPairing(_ help: BluetoothPairingHelp) async {
        if discovery.ble.waitingForRadio {
            note = discovery.ble.permissionHint ?? "正在准备 Mac 蓝牙…"
            return
        }
        var selected = help.target
        if let fresh = discovery.ble.devices.first(where: { $0.id == selected.deviceID }) {
            selected.host = fresh.host
        }
        recovery.resume(.network)
        recovery.request()
        guard recovery.canAttempt else {
            recovery.requireUserAction()
            note = "请在 Mac 会话恢复后重试蓝牙。"
            return
        }
        automaticFallback.reset()
        bluetoothPairingRecovery.reset()
        bluetoothPairingHelp = nil
        await beginConnection(automatic: false, endpoint: selected)?.value
    }
    @discardableResult private func beginConnection(automatic: Bool, endpoint: ConnectionTarget? = nil) -> Task<Void, Never>? {
        guard recovery.canAttempt, !connecting, !connected, !updating else { return nil }
        if let endpoint { target = endpoint }
        else { refreshRecoveryAddress() }
        guard !target.host.isEmpty, transportIntent != nil || connectionMode.accepts(host: target.host) else { return nil }
        guard endpoint != nil || switchTargetReady(target.host) else { return nil }
        if target.host.hasPrefix("ble://"), discovery.ble.waitingForRadio {
            if !deviceSleeping { note = discovery.ble.permissionHint ?? "正在准备 Mac 蓝牙…" }
            return nil
        }
        teardown(note: automatic ? "正在自动恢复连接…" : "正在连接…")
        host = target.host; connecting = true; voiceGate.waitForStandby(); attemptIsAutomatic = automatic
        let attempt = generation, selected = target
        connectionProgress.begin(attempt)
        connectionDiagnostics.begin(attempt: attempt, transport: selected.host.hasPrefix("ble://") ? "ble" : "wifi")
        if discovery.devices.contains(where: { $0.host == selected.host }) { connectionDiagnostics.mark(.discovered, attempt: attempt) }
        let task = Task<Void, Never> { [weak self] in
            guard let self else { return }
            await self.performConnection(automatic: automatic, target: selected, attempt: attempt)
        }
        connectionTask = task
        return task
    }
    private func performConnection(automatic: Bool, target selected: ConnectionTarget, attempt: UUID) async {
        defer {
            if generation == attempt {
                connectionTask = nil
            }
        }
        do {
            activeBLE = selected.host.hasPrefix("ble://")
            voiceGate.waitForStandby(); epoch = 0; ack = 0; keyStream = DeviceKeyStream(); gestureStream = DeviceGestureStream()
            lastStatus = Date(); lastHeartbeat = .distantPast
            if activeBLE {
                base = nil; note = "正在连接蓝牙…"
                try await discovery.ble.open(selected.host)
                guard generation == attempt else { return }
                bluetoothPairingRecovery.reset()
            }
            else { base = try makeBase(selected.host) }
            connectionDiagnostics.setPhase(.deviceInfo, attempt: attempt)
            let info = try await json("api/info", authenticated: false)
            connectionDiagnostics.mark(.info, attempt: attempt)
            guard generation == attempt, !Task.isCancelled else { return }
            guard info["protocol"] as? Int == 1, let found = info["name"] as? String, found.hasPrefix("ThinCube-") else { throw ClientError.message("设备协议不兼容，请先安装 ThinCube v0.3 固件。") }
            guard selected.accepts(found) else { throw ClientError.message("此地址上的设备与所选设备不同，请重新选择设备并点击连接。") }
            name = found; version = info["version"] as? String ?? ""
            pairingV2 = info["pairingV2"] as? Bool == true
            supportsPhoneUpgrade = info["maintenanceOTA"] as? Bool == true
            target.deviceID = found
            connectionProgress.advance(.authorization, attempt: attempt)
            loadShortcut()
            connectionDiagnostics.mark(.credentialStarted, attempt: attempt)
            var secret: String
            do {
                if info["paired"] as? Bool == false { throw CredentialError.missing }
                if let cachedCredential, cachedCredential.name == found { secret = cachedCredential.key }
                else {
                    note = "正在读取已保存授权；如出现系统钥匙串提示，请完成确认。"
                    secret = try await Task.detached { try Credentials.load(found) }.value
                }
            } catch CredentialError.missing {
                secret = try await authorizeDevice(found: found, attempt: attempt)
            }
            guard generation == attempt, !Task.isCancelled else { return }
            connectionDiagnostics.mark(.credential, attempt: attempt)
            // Do not open HAL for offline retries, unverified endpoints or PIN prompts.
            // Keep the warm-up parallel to the authenticated handshake.
            prepareAudioInBackground(attempt: attempt)
            // The handshake returns the first valid baseline; it is not thrown away and fetched again.
            var initialStatus: [String: Any]?
            do { initialStatus = try await authenticate(secret: secret, found: found, attempt: attempt) }
            catch ClientError.http(let code, _) where code == 401 || code == 403 {
                guard generation == attempt, !Task.isCancelled else { return }
                cachedCredential = nil
                if PairingRecovery.pauseAutomaticConnection(automatic: automatic, paired: info["paired"] as? Bool == true, windowOpen: info["pairingOpen"] as? Bool == true) {
                    throw ClientError.message("设备正在重新配对，已暂停自动连接以便其他上位机连接。需要继续使用本机时，请在设备上取消重新配对，再点击连接。")
                }
                secret = try await authorizeDevice(found: found, attempt: attempt)
                initialStatus = try await authenticate(secret: secret, found: found, attempt: attempt)
            }
            guard generation == attempt, !Task.isCancelled else { return }
            cachedCredential = (found, secret)
            connectionProgress.advance(.session, attempt: attempt)
            if activeBLE {
                guard let initialStatus,
                      receive(try JSONSerialization.data(withJSONObject: initialStatus)), epoch != 0 else {
                    throw ClientError.transient("BLE 未返回有效设备状态")
                }
                didConnect(found: found, address: selected.host, automatic: automatic)
                startTimer(); return
            }
            var components = URLComponents(url: base!.appendingPathComponent("control"), resolvingAgainstBaseURL: false)!
            components.scheme = "ws"
            var request = URLRequest(url: components.url!); request.setValue(key, forHTTPHeaderField: "X-ThinCube-Key")
            let socket = session.webSocketTask(with: request); websocket = socket; socket.resume()
            // Wait for a decoded control frame before reporting success. Gate
            // old streaming/held snapshots until the new peer is in standby.
            voiceGate.waitForStandby(); epoch = 0; ack = 0; keyStream = DeviceKeyStream(); gestureStream = DeviceGestureStream(); lastStatus = Date(); lastHeartbeat = .distantPast
            let id = generation
            reader = Task { [weak self] in
                while !Task.isCancelled {
                    do {
                        let message = try await socket.receive()
                        let data: Data
                        switch message { case .data(let bytes): data = bytes; case .string(let text): data = Data(text.utf8); @unknown default: continue }
                        guard let self, self.generation == id else { return }
                        if self.receive(data), !self.connected {
                            self.connectionDiagnostics.mark(.status, attempt: id)
                            self.didConnect(found: found, address: selected.host, automatic: automatic)
                        }
                    } catch {
                        guard let self, self.generation == id else { return }
                        self.connectionLost(note: "连接中断，语音与快捷键已释放：" + error.localizedDescription, error: error)
                        return
                    }
                }
            }
            startTimer()
            note = "正在确认控制连接…"
        } catch {
            guard generation == attempt else { return }
            connectionFailed(error)
        }
    }
    private func authenticate(secret: String, found: String, attempt: UUID) async throws -> [String: Any]? {
        connectionDiagnostics.setPhase(.authentication, attempt: attempt)
        key = secret
        if activeBLE {
            do {
                return try await BLESessionHandshake.establish(device: found, secret: secret, exchange: { request in
                    guard self.generation == attempt else { throw CancellationError() }
                    return try await self.discovery.ble.exchange(request)
                }, valid: { snapshot in
                    guard let data = try? JSONSerialization.data(withJSONObject: snapshot),
                          let status = try? JSONDecoder().decode(DeviceStatus.self, from: data) else { return false }
                    return status.epoch != 0 && (status.deviceId == nil || status.deviceId == found)
                }, stage: { self.connectionDiagnostics.mark($0, attempt: attempt) })
            } catch BLESessionHandshake.Failure.invalidChallenge { throw ClientError.message("BLE 认证挑战无效") }
            catch BLESessionHandshake.Failure.invalidStatus { throw ClientError.transient("BLE 未返回有效设备状态") }
        }
        _ = try await json("api/status")
        connectionDiagnostics.mark(.authenticated, attempt: attempt)
        return nil
    }
    private func authorizeDevice(found: String, attempt: UUID) async throws -> String {
        connectionDiagnostics.setPhase(.pairing, attempt: attempt)
        if pairingV2 {
            do { _ = try await json("api/pair/begin", body: [:], authenticated: false) }
            catch ClientError.http(_, let error) where error == "pairing_not_open" {
                throw ClientError.message("设备已配对。请在设备上同时按住 A+B 三秒并松开，再点击连接；现有 Wi-Fi 与设置会保留。")
            }
        }
        var hint = "请输入设备屏幕上的六位配对码；配对后 Wi-Fi 和蓝牙共用已保存的授权。"
        while generation == attempt, !Task.isCancelled {
            pin = ""; connectionProgress.advance(.pairing, attempt: attempt); note = hint
            if pairingSession == nil { pairingSession = PairingSession(id: attempt, deviceName: found, transport: transportLabel) }
            connectionDiagnostics.mark(.pairingRequired, attempt: attempt)
            let code = try await withCheckedThrowingContinuation { pairingContinuation = $0 }
            guard generation == attempt, !Task.isCancelled else { throw CancellationError() }
            note = "正在验证配对码…"
            do {
                let result = try await json("api/pair", body: ["pin": code], authenticated: false)
                guard generation == attempt, !Task.isCancelled else { throw CancellationError() }
                guard let pairedKey = result["key"] as? String, pairedKey.count == 32 else { throw ClientError.message("授权响应无效") }
                try await Task.detached { try Credentials.save(pairedKey, name: found) }.value
                guard generation == attempt, !Task.isCancelled else { throw CancellationError() }
                return pairedKey
            } catch ClientError.http(let status, let error) where (status == 400 || status == 403) && error == "invalid_pin_or_window" {
                if pairingV2 { _ = try await json("api/pair/begin", body: [:], authenticated: false) }
                hint = "配对码有误或已过期。请核对 PAIR PIN；如已过期，同时按住 A+B 3 秒并松开，重新连接后输入新码。"
                pairingError = hint
            }
        }
        throw CancellationError()
    }
    func submitPairingCode() {
        guard canSubmitPairingCode, let continuation = pairingContinuation else { return }
        pairingContinuation = nil; pairingError = ""
        connectionDiagnostics.mark(.pairingSubmitted, attempt: generation)
        connectionProgress.advance(.verifying, attempt: generation)
        let code = pin; pin = ""; continuation.resume(returning: code)
    }
    private func startTimer() {
        timer?.invalidate(); timer = Timer(timeInterval: 0.05, repeats: true) { [weak self] _ in Task { @MainActor in self?.tick() } }
        RunLoop.main.add(timer!, forMode: .common)
    }
    private func didConnect(found: String, address: String, automatic: Bool) {
        guard connectionProgress.advance(.connected, attempt: generation) else { return }
        pairingSession = nil; pairingError = ""; pin = ""
        bluetoothPairingRecovery.reset()
        connected = true; connecting = false; recovery.didConnect(); automaticFallback.reset()
        connectionDiagnostics.mark(.controlReady, attempt: generation)
        target = ConnectionTarget(host: address, deviceID: found); host = address
        preferredTransport = activeBLE ? "ble" : "wifi"
        UserDefaults.standard.set(address, forKey: "lastHost")
        UserDefaults.standard.set(address, forKey: (activeBLE ? "bleHost." : "wifiHost.") + found)
        UserDefaults.standard.set(found, forKey: "lastDeviceName"); UserDefaults.standard.set(true, forKey: "autoReconnect")
        note = audioPrepared ? "设备已连接。" : (preparingAudio ? "控制已连接，正在准备音频…" : "已连接，请在“声音”页检查 BlackHole 2ch。")
        if activeBLE && status?.transportAudioReady == false { note = "BLE 控制已连接，但当前链路 MTU 不足以传输语音。请尝试重新连接或切回 Wi-Fi。" }
        keyDiagnostics.record("连接", "\(automatic ? "自动恢复" : "连接")成功：\(found) · \(transportLabel)")
        // A physical B press can change the mode again while the host is
        // offline. A fresh authenticated connection tells us the actual choice.
        if switching, let intent = transportIntent, let transaction = status?.transportTransaction,
           transaction.phase == "committed", transaction.requestId != intent.id {
            switching = false; transportIntent = nil; modeBeforeSwitch = nil
            if connectionMode != .automatic { setConnectionMode(currentTransport == "ble" ? .ble : .wifi) }
            transportPhase = "已连接设备当前模式：" + transportLabel; note = transportPhase
        }
        if let status { handleTransport(status) }
        if networkIntent != nil {
            let attempt = generation
            Task { [weak self] in
                guard let self else { return }
                do {
                    let value = try await self.json("api/network")
                    let result = try JSONDecoder().decode(NetworkConfigurationStatus.self, from: JSONSerialization.data(withJSONObject: value))
                    if self.generation == attempt { self.handleNetworkConfiguration(result) }
                } catch { if self.generation == attempt { self.networkConfigurationNote = "设备已连接，网络配置结果暂未读取，请重新连接后确认。" } }
            }
        }
    }
    // Opt-in hardware validation: open an encrypted BLE link without proving
    // the saved application key. No credential is read or exposed by this test.
    func checkUnauthenticatedBLEAccess() async throws {
        guard connected, activeBLE, !switching, !updating, status?.streaming == false else {
            throw ClientError.message("请在蓝牙已连接且未传音时验证授权拦截。")
        }
        let address = host, identity = name
        recovery.disconnect(); teardown(note: "正在验证蓝牙授权拦截…")
        defer { discovery.ble.close(); recovery.request(); scheduleRecovery(immediate: true) }
        try await discovery.ble.open(address)
        let info = try await discovery.ble.exchange(["op": "info"])
        guard info["name"] as? String == identity else { throw ClientError.message("授权测试设备身份不匹配") }
        for request: [String: Any] in [["op": "status"], ["op": "settings"], ["op": "start"],
                                       ["op": "transport_switch"], ["op": "auth", "proof": String(repeating: "0", count: 64)],
                                       ["op": "status"]] {
            do {
                _ = try await discovery.ble.exchange(request)
                throw ClientError.message("未授权的蓝牙请求被错误接受")
            } catch ClientError.http(let code, let error) where code == 401 && error == "pairing_required" {
                // Expected: transport encryption alone never grants control.
            }
        }
    }
    private var clockSyncEpoch: UInt32?
    private var clockSyncDate = Date.distantPast
    private func sendControl(_ message: [String: Any]) async throws {
        var payload = message
        if message["op"] as? String == "heartbeat" {
            let now = Date()
            if clockSyncEpoch != epoch || abs(now.timeIntervalSince(clockSyncDate)) >= 15 {
                payload["utcMs"] = Int64(now.timeIntervalSince1970 * 1000)
                payload["tzMin"] = TimeZone.autoupdatingCurrent.secondsFromGMT(for: now) / 60
                clockSyncDate = now
                clockSyncEpoch = epoch
            }
        }
        if activeBLE { try await discovery.ble.send(payload) }
        else if let websocket {
            let data = try JSONSerialization.data(withJSONObject: payload); try await websocket.send(.string(String(decoding: data, as: UTF8.self)))
        } else { throw ClientError.message("控制连接未就绪") }
    }
    func switchTransport(to requested: String? = nil) async {
        guard canSwitchTransport else { return }
        let desired = requested ?? (currentTransport == "ble" ? "wifi" : "ble")
        guard ["wifi", "ble"].contains(desired), desired != currentTransport else { return }
        if desired == "ble", let hint = discovery.ble.permissionHint { note = hint; return }
        guard cachedCredential != nil else { note = "请先完成配对再切换连接方式。"; return }
        let id = UUID().uuidString, attempt = generation
        transportIntent = TransportIntent(id: id, target: desired, previous: currentTransport)
        preferredTransport = desired; switching = true; transportPhase = "正在请求切换…"
        // switching already blocks output. Rejection can leave the device
        // streaming, so it must not create a wait-for-standby stop latch.
        keys.release(); setAudioSession(nil); bleAudio.reset()
        do { try await sendControl(["op": "transport_switch", "epoch": epoch, "target": desired, "requestId": id]) }
        catch {
            if generation == attempt, transportIntent?.id == id {
                connectionLost(note: "切换请求确认暂未收到，正在查找设备状态。", error: error, phase: .transportSwitch)
            }
        }
    }
    private func handleTransport(_ snapshot: DeviceStatus) {
        guard connected else { return }
        if let intent = transportIntent, snapshot.rejectedRequest == intent.id, let error = snapshot.transportError, !error.isEmpty {
            let reason: String
            switch error {
            case "wifi_unconfigured": reason = "尚未配置 Wi-Fi，请开机按住 B 进入配网。"
            case "boot_unverified": reason = "启动健康检查尚未通过，请等待后重试。"
            case "busy": reason = "设备正在处理其他操作，请稍后重试。"
            case "storage_failed": reason = "设备无法保存连接模式，请检查后重试。"
            default: reason = "设备未接受本次切换，请重新连接后重试。"
            }
            switching = false; transportIntent = nil; restoreConnectionMode(); preferredTransport = currentTransport
            transportPhase = "切换未执行：" + reason; note = transportPhase; return
        }
        guard let transaction = snapshot.transportTransaction, !transaction.requestId.isEmpty else { return }
        if transaction.phase == "pending" || transaction.phase == "trial" {
            if transportIntent?.id != transaction.requestId {
                transportIntent = TransportIntent(id: transaction.requestId, target: transaction.target, previous: transaction.previous)
            }
            switching = true; keys.release(); setAudioSession(nil); bleAudio.reset()
            if transaction.phase == "pending" {
                if transportIntent?.rebootStarted == nil {
                    transportIntent?.rebootStarted = ProcessInfo.processInfo.systemUptime
                    transportIntent?.sourceDiscovery = nil
                }
                transportPhase = "设备正在重启，切换至 " + (transaction.target == "ble" ? "蓝牙" : "Wi-Fi")
                preferredTransport = transaction.target
                let id = generation
                Task { [weak self] in
                    try? await Task.sleep(nanoseconds: 150_000_000)
                    guard let self, self.generation == id, self.switching else { return }
                    self.connectionLost(note: self.transportPhase)
                }
            } else if !commitInFlight {
                transportPhase = "已认证目标连接，正在确认切换…"; commitInFlight = true
                let id = generation
                Task { [weak self] in
                    guard let self else { return }
                    defer { if self.generation == id { self.commitInFlight = false } }
                    do { try await self.sendControl(["op": "transport_commit", "epoch": self.epoch, "requestId": transaction.requestId]) }
                    catch {
                        if self.generation == id {
                            self.connectionLost(note: "确认切换时连接中断，正在恢复。", error: error, phase: .transportSwitch)
                        }
                    }
                }
            }
        } else if switching, let intent = transportIntent, transaction.requestId == intent.id {
            switching = false; transportIntent = nil
            if transaction.phase == "rolled_back" { restoreConnectionMode() }
            else { modeBeforeSwitch = nil }
            if connectionMode != .automatic { setConnectionMode(currentTransport == "ble" ? .ble : .wifi) }
            transportPhase = transaction.phase == "rolled_back" ? "目标连接未确认，设备已恢复原连接模式。" : "切换完成：" + transportLabel
            note = transportPhase
        }
    }
    @discardableResult private func receive(_ data: Data) -> Bool {
        let next: DeviceStatus
        do { next = try JSONDecoder().decode(DeviceStatus.self, from: data) }
        catch {
            if Date().timeIntervalSince(lastKeyDecodeFailure) > 2 {
                keyDiagnostics.record("协议", "无法解析设备状态：\(error.localizedDescription)")
                lastKeyDecodeFailure = Date()
            }
            return false
        }
        if let id = next.deviceId, id != name { return false }
        lastStatus = Date()
        sleepTracker.observe(next.sleep, epoch: next.epoch, now: ProcessInfo.processInfo.systemUptime)
        deviceSleeping = false
        if next.sleep?.phase == "preparing" {
            keys.release(); setAudioSession(nil)
            if !sleepAckInFlight, !updating, !switching, !next.streaming, !next.held, next.heldB != true,
               next.deepSleep == true, next.deepSleepAvailable == true,
               let sleepID = sleepTracker.acknowledgementNeeded {
                sleepAckInFlight = true
                let connectionID = generation, sleepEpoch = next.epoch
                Task { [weak self] in
                    guard let self else { return }
                    defer { if self.generation == connectionID { self.sleepAckInFlight = false } }
                    do {
                        try await self.sendControl(["op": "sleep_ack", "epoch": sleepEpoch, "sleepId": sleepID])
                        guard self.generation == connectionID else { return }
                        self.sleepTracker.didAcknowledge(id: sleepID, epoch: sleepEpoch, now: ProcessInfo.processInfo.systemUptime)
                    } catch { /* The device cancels when the sleep acknowledgement is missing. */ }
                }
            }
        }
        let blocked = shortcutBlock(next)
        let keyUpdate = keyStream.receive(session: next.epoch, edge: next.edge, canInject: blocked == nil,
                                          voiceSession: next.streaming ? next.session : nil, mode: next.keyMode ?? 1)
        if keyUpdate.sessionChanged {
            keys.release(); setAudioSession(nil); epoch = next.epoch
            keyDiagnostics.record("连接", "按键上下文更新 epoch=\(next.epoch)，已释放上一上下文按键。")
        }
        // Preserve unsaved slider edits while device snapshots arrive ten times a second.
        if status == nil || gain == status?.gain { gain = next.gain }
        if status == nil || brightness == Double(status!.brightness) { brightness = Double(next.brightness) }
        if status == nil || soundVolume == Double(status?.soundVolume ?? 35) { soundVolume = Double(next.soundVolume ?? 35) }
        status = next
        if !canAdjustSpeakerVolume, soundUpdateTask != nil { cancelSoundVolumeUpdate() }
        stagedDeepSleep = next.deepSleepStaged ?? false
        unifiedDeepSleep = next.deepSleepUnified ?? false
        if let power = next.power {
            powerDiagnostics.sample(power, device: name, transport: currentTransport,
                                    brightness: next.brightness, streaming: next.streaming,
                                    soundPlaying: next.soundPlaying ?? false)
        }
        handleTransport(next)
        if let pending = pendingCalibration, let report = next.calibration,
           report.op == pending.op, report.seq != pending.seq {
            let label = pending.op == "calibrate_faceup" ? "屏幕朝上平放" : "竖向倒立"
            note = report.ok ? label + "校准成功并已保存。屏幕朝上平放后再倒立即可传音。" : label + "校准未通过，请按提示摆正并保持不动后重试；原校准保留。"
            pendingCalibration = nil; calibrationBusy = false
        }
        if !audioPrepared || !next.streaming || next.muted || !next.allowed || next.sleep?.phase == "preparing"
            || voiceGate.blocksOutput(switching: switching, updating: updating) {
            setAudioSession(nil)
        } else { setAudioSession(next.session) }
        if let edge = keyUpdate.edge {
            let binding = shortcut(for: ShortcutTrigger(edge.key))
            let reason = blocked ?? (edge.key == .b && next.keyMode != 2 ? "B 键协议尚未协商" : nil)
                ?? (binding == nil ? "B 键尚未设置快捷键" : nil)
            let action = edge.down ? (reason.map { "拦截：" + $0 } ?? "准备注入 \(binding!.label)") : "释放快捷键"
            keyDiagnostics.record("设备 \(edge.key.rawValue.uppercased())", "\(edge.down ? "按下" : "松开") · seq=\(edge.seq) · inverted=\(next.inverted ? 1 : 0) · streaming=\(next.streaming ? 1 : 0) · \(action)")
        }
        if keyUpdate.releaseAll { keys.release() }
        if let edge = keyUpdate.edge {
            if !edge.down { keys.release(ShortcutTrigger(edge.key)) }
            else if keyUpdate.press, let binding = shortcut(for: ShortcutTrigger(edge.key)) { _ = keys.press(binding, button: ShortcutTrigger(edge.key)) }
        }
        ack = keyStream.acknowledgement
        let gestureTrigger = next.gesture?.trigger
        let gestureBinding = gestureTrigger.flatMap { shortcut(for: $0) }
        let tapBlock: String? = gestureTrigger == .doubleTap
            ? (next.tapProtocol != 1 || next.tapMode != 1 ? "双敲协议尚未协商"
               : tapTuning || ProcessInfo.processInfo.systemUptime < tapBlockedUntil ? "正在调节双敲参数" : nil) : nil
        let gestureBlock = blocked ?? (next.held || next.heldB == true ? "A/B 快捷键正在保持" : nil)
            ?? (ProcessInfo.processInfo.systemUptime < gestureBlockedUntil ? "快捷键刚编辑完成" : nil)
            ?? tapBlock
            ?? (gestureBinding == nil ? (gestureTrigger?.label ?? "未知手势") + "尚未设置快捷键" : nil)
        let gestureUpdate = gestureStream.receive(epoch: next.epoch, voiceSession: next.streaming ? next.session : nil,
            mode: next.gestureProtocol == 1 ? (next.gestureMode ?? 0) : 0, event: next.gesture, canInject: gestureBlock == nil)
        if let event = gestureUpdate.event {
            let source = "设备" + (gestureTrigger?.label ?? "手势")
            let detail = "seq=\(event.seq) · age=\(event.ageMs) ms"
            if gestureUpdate.fire, let gestureBinding, let gestureTrigger {
                keyDiagnostics.record(source, detail + " · 已接受，准备注入 \(gestureBinding.label)")
                _ = keys.pulse(gestureBinding, button: gestureTrigger)
            } else {
                keyDiagnostics.record(source, detail + " · 已丢弃：" + (gestureBlock ?? "事件过期、未协商或上下文已改变"))
            }
        }
        if voiceGate.waitingForStandby || voiceGate.pendingStart != nil {
            voiceGate.observe(streaming: next.streaming)
        }
        return true
    }
    private func shortcutBlock(_ status: DeviceStatus) -> String? {
        if status.sleep?.phase == "preparing" { return "设备正在进入深睡" }
        if !connected || connecting { return "控制连接尚未确认" }
        if updating { return "固件升级中" }
        if switching { return "连接模式切换中" }
        if voiceGate.waitingForStandby { return "已在 Mac 停止语音" }
        if !status.allowed { return "向 Mac 传音未开启" }
        if status.muted { return "麦克风已关闭" }
        if !status.streaming { return "设备未处于传音状态" }
        if !status.inverted { return "设备未处于倒置语音姿态" }
        if shortcutRecording { return "正在编辑快捷键" }
        return nil
    }

    private func setAudioSession(_ id: String?) {
        guard buffer.setSession(id) else { return }
        if id != nil { lastAudioInterruption = nil }
        audioMeter = AudioMeter()
        refreshAudio(force: true)
    }
    private func refreshAudio(force: Bool = false) {
        let now = JitterBuffer.uptime
        guard force || (monitoringAudio && now - lastMeterUpdate >= 0.1),
              let session = buffer.takeSessionSnapshot(at: now) else { return }
        lastMeterUpdate = now
        monitoringAudio = session.active
        var meter = audioMeter
        meter.update(session, at: now)
        let interruption = session.interruption(at: now)
        let changed = interruption != nil && interruption != lastAudioInterruption
        if let interruption { lastAudioInterruption = interruption }
        if meter != audioMeter { audioMeter = meter }
        guard force || changed || now - lastDiagnostics >= 1 else { return }
        lastDiagnostics = now
        let first = session.firstSequence.map(String.init) ?? "—"
        let delay = session.firstOutputMs.map { String(format: "%.0f ms", $0) } ?? "尚无输出"
        let peak = session.sessionPeak > 0 ? String(format: "%.1f dBFS", 20 * log10(session.sessionPeak)) : "—"
        let tail = session.active ? "" : "\n结束时缓存 \(session.queuedAtEnd) 帧（含未播完的帧）"
        let lastPause = lastAudioInterruption.map { "\n最近停顿 · " + $0 } ?? ""
        audioDiagnostics = """
        \(session.active ? "本次传音" : "上次传音") · 接收 \(session.receivedFrames) 帧 · 首帧序号 \(first)
        确认至首次输出 \(delay) · 输出峰值 \(peak)
        有效输出 \(session.renderedSamples) 样本 · 缺帧补零 \(session.concealedFrames) 帧
        启动等待 \(session.initialWait/48) ms · 再次缓冲 \(session.rebufferWait/48) ms
        最长收帧间隔 \(Int(session.longestArrivalMs.rounded())) ms · 回调间隔最长 \(Int(session.longestCallbackMs.rounded())) ms
        最长输出空档 \(Int(session.longestGapMs.rounded())) ms · 缓存峰值 \(session.maxQueuedFrames) 帧
        跳过旧帧 \(session.discardedFrames) 帧 · 回调未获锁 \(session.renderMisses) 次（\(session.missedSamples/48) ms）\(tail)\(lastPause)
        """
    }
    private func tick() {
        let now = Date()
        if voiceGate.startTimedOut(at: ProcessInfo.processInfo.systemUptime) {
            voiceGate.cancelStart()
            note = "设备未确认开始传音，请检查连接后重试。"
        }
        if let pending = pendingCalibration, now > pending.deadline {
            pendingCalibration = nil; calibrationBusy = false
            note = "本次校准没有收到设备确认，请检查连接后重试。"
        }
        if let intent = transportIntent, switching, connected, status?.transportTransaction?.requestId != intent.id {
            let elapsed = intent.elapsed
            if elapsed > 15 {
                switching = false; transportIntent = nil; preferredTransport = currentTransport; restoreConnectionMode()
                transportPhase = "设备未确认切换，请重试。"; note = transportPhase
            } else if elapsed > 4, now.timeIntervalSince(lastSwitchRetry) > 1 {
                lastSwitchRetry = now
                Task { [weak self] in try? await self?.sendControl(["op": "transport_switch", "epoch": self?.epoch ?? 0, "target": intent.target, "requestId": intent.id]) }
            }
        }
        if monitoringAudio { refreshAudio() }
        if now.timeIntervalSince(lastStatus) > 0.4 {
            if keys.isActive { keyDiagnostics.record("保护", "设备状态超过 400 ms 未更新，释放快捷键。") }
            keys.release(); setAudioSession(nil)
        }
        if now.timeIntervalSince(lastStatus) > 2 {
            connectionLost(note: "设备未响应，语音与快捷键已释放。", reason: .statusTimeout)
            return
        }
        guard !sendingHeartbeat, now.timeIntervalSince(lastHeartbeat) >= (activeBLE ? 0.2 : 0.1), activeBLE || websocket != nil else { return }
        sendingHeartbeat = true; lastHeartbeat = now
        let id = generation
        let payload: [String: Any] = ["op": "heartbeat", "epoch": epoch, "ack": ack, "keyProtocol": supportsBShortcut ? 2 : 1, "gestureProtocol": supportsDoubleTap ? 1 : 0, "tapProtocol": supportsDoubleTap ? 1 : 0, "gestureAck": gestureStream.acknowledgement, "port": Int(receiver.port), "ready": connected && audioPrepared && !updating && !switching]
        Task { [weak self] in
            defer { if self?.generation == id { self?.sendingHeartbeat = false } }
            guard let self, self.generation == id else { return }
            do { try await self.sendControl(payload); self.connectionDiagnostics.mark(.heartbeatSent, attempt: id) }
            catch { if self.generation == id { self.connectionLost(note: "控制连接中断，已释放快捷键。", error: error) } }
        }
    }
    func command(_ op: String) async {
        if op == "stop" { voiceGate.waitForStandby(); keys.release(); setAudioSession(nil) }
        guard connected, !switching else { return }
        let attempt = generation, requestedAt = ProcessInfo.processInfo.systemUptime
        do {
            // An immediate click after connection must establish the audio lease
            // before start, even if the first periodic heartbeat has not run yet.
            if op == "start" {
                guard canStartVoice, voiceGate.requestStart(at: requestedAt) else { return }
                try await sendControl(["op": "heartbeat", "epoch": epoch, "ack": ack, "keyProtocol": supportsBShortcut ? 2 : 1, "gestureProtocol": supportsDoubleTap ? 1 : 0, "tapProtocol": supportsDoubleTap ? 1 : 0, "gestureAck": gestureStream.acknowledgement, "port": Int(receiver.port), "ready": true])
                // A stop, reconnect or a new inverted session may have won the race.
                guard generation == attempt, voiceGate.pendingStart == requestedAt else { return }
                guard voiceReady else { voiceGate.cancelStart(); return }
            }
            if op == "sound_preview", !canPreviewSpeaker { return }
            try await sendControl(["op": op, "epoch": epoch])
        } catch {
            guard generation == attempt else { return }
            if op == "start" {
                guard voiceGate.pendingStart == requestedAt else { return }
                voiceGate.cancelStart()
            }
            note = error.localizedDescription
        }
    }
    func calibrate(_ op: String) async {
        guard connected, !updating, !calibrationBusy else { return }
        calibrationBusy = true
        pendingCalibration = (op, status?.calibration?.seq ?? 0, Date().addingTimeInterval(4))
        note = "正在校准，请保持设备不动…"
        await command("stop")
        await command(op)
    }
    func scheduleSoundVolume(_ value: Int) {
        soundUpdateTask?.cancel()
        soundUpdateTask = nil
        guard canAdjustSpeakerVolume, value != status?.soundVolume else { return }
        let connectionID = generation
        soundUpdateTask = Task { [weak self] in
            do { try await Task.sleep(nanoseconds: 300_000_000) } catch { return }
            guard let self, self.generation == connectionID, self.canAdjustSpeakerVolume else { return }
            self.soundUpdateTask = nil
            await self.apply(["soundVolume": value])
        }
    }
    private func cancelSoundVolumeUpdate() {
        soundUpdateTask?.cancel(); soundUpdateTask = nil
        if let value = status?.soundVolume { soundVolume = Double(value) }
    }
    func setSpeakerEnabled(_ enabled: Bool) async {
        await apply(["soundMuted": !enabled])
    }
    func setMicrophoneEnabled(_ enabled: Bool) async {
        await apply(["muted": !enabled])
    }
    func apply(_ settings: [String: Any]) async {
        guard canEditDeviceSettings else { return }
        if settings["allowed"] != nil, !canToggleVoiceTransmission { return }
        if settings["gain"] != nil, !canAdjustInputGain { return }
        if settings["localSound"] != nil, !canToggleAmbientSound { return }
        if settings["soundVolume"] != nil, !canAdjustSpeakerVolume { return }
        if settings["soundMuted"] as? Bool == true { cancelSoundVolumeUpdate() }
        if settings["muted"] as? Bool == true || settings["allowed"] as? Bool == false { voiceGate.waitForStandby(); keys.release(); setAudioSession(nil) }
        do { _ = try await json("api/settings", body: settings) } catch { note = error.localizedDescription }
    }
    func tapRequest(_ body: [String: Any]? = nil) async throws -> [String: Any] {
        guard connected, !connecting, !switching, !updating, !deviceSleeping else { throw ClientError.message("请先连接并唤醒设备，等待升级或连接切换完成。") }
        let connectionID = generation
        let value = try await json("api/tap", body: body)
        guard generation == connectionID, connected else { throw ClientError.message("连接已变化，请重新读取敲击设置。") }
        return value
    }
    private func prepareAudioInBackground(attempt: UUID, allowRateChange: Bool = false) {
        guard !audioPrepared, !audioPreparation.busy else { return }
        preparingAudio = true
        let bridge = bridge, useBLE = activeBLE
        var initial: BlackHoleStatus?
        connectionDiagnostics.mark(.audioStarted, attempt: attempt)
        audioPreparation.start(prepare: {
            initial = try await bridge.start(allowRateChange: allowRateChange)
        }, ready: { [weak self] in
            guard let self, self.generation == attempt else { return }
            self.preparingAudio = false
            self.blackHole = initial
            do {
                if !useBLE {
                    try self.receiver.start(buffer: self.buffer) { [weak self] in
                        Task { @MainActor in self?.connectionDiagnostics.mark(.firstAudio, attempt: attempt) }
                    }
                }
            } catch { bridge.stop(); self.audioPrepared = false; self.note = error.localizedDescription; return }
            self.audioPrepared = true
            bridge.observeOutput { [weak self] state in
                guard let self, self.generation == attempt, self.audioPrepared else { return }
                if self.blackHole != state { self.blackHole = state }
                if state.needsPreparation {
                    self.volumeTask?.cancel()
                    self.audioPrepared = false
                    self.keys.release()
                    self.setAudioSession(nil)
                    self.bleAudio.reset()
                    self.bridge.stop()
                    self.lastHeartbeat = .distantPast
                }
            }
            self.connectionDiagnostics.mark(.audioReady, attempt: attempt)
            self.lastHeartbeat = .distantPast
            if self.connected, !self.switching, !self.updating,
               allowRateChange || self.note == "控制已连接，正在准备音频…" { self.note = "设备已连接。" }
        }, failed: { [weak self] error in
            guard let self, self.generation == attempt else { return }
            self.preparingAudio = false
            self.blackHole = (error as? BlackHoleSetting.Failure)?.status
            bridge.stop(); self.audioPrepared = false; self.note = error.localizedDescription
        })
    }
    func prepareAudio() {
        guard connected, !switching, !updating else { return }
        prepareAudioInBackground(attempt: generation, allowRateChange: true)
    }
    func restoreStandardVolume() {
        guard canRestoreStandardVolume else { return }
        let attempt = generation
        restoringVolume = true
        volumeTask = Task {
            defer { if generation == attempt { restoringVolume = false; volumeTask = nil } }
            do {
                let state = try await bridge.restoreStandardVolume()
                guard generation == attempt, audioPrepared, !Task.isCancelled else { return }
                blackHole = state
                note = "BlackHole 共享音量已恢复至 0 dB（100%）。"
            } catch {
                guard generation == attempt, !Task.isCancelled else { return }
                if let failure = error as? BlackHoleSetting.Failure { blackHole = failure.status }
                note = error.localizedDescription
            }
        }
    }
    func otherAudioWriterCount() async -> Int? {
        let attempt = generation
        guard connected, audioPrepared else { return nil }
        let count = await bridge.otherWriterCount()
        return generation == attempt && audioPrepared ? count : nil
    }
    func selectSystemInput() {
        let attempt = generation
        Task {
            do {
                try await bridge.selectSystemInput()
                guard generation == attempt else { return }
                note = "系统输入已设为 BlackHole 2ch。也可在目标应用中单独选择它。"
            } catch { if generation == attempt { note = error.localizedDescription } }
        }
    }
    func setTapTuning(_ tuning: Bool) {
        tapTuning = tuning
        tapBlockedUntil = ProcessInfo.processInfo.systemUptime + 0.75
    }
    func setShortcutRecording(_ recording: Bool) {
        keys.release()
        shortcutRecordingCount = max(0, shortcutRecordingCount + (recording ? 1 : -1))
        shortcutRecording = shortcutRecordingCount > 0
        gestureBlockedUntil = ProcessInfo.processInfo.systemUptime + 0.75
    }
    private func shortcutStorageKey(_ trigger: ShortcutTrigger) -> String {
        trigger.storageKey(for: name)
    }
    @discardableResult func setShortcut(_ value: Shortcut, button: ShortcutTrigger = .a) -> Bool {
        guard value.isValid, !connecting, !updating, supportsShortcut(button) else { return false }
        do {
            let data = try JSONEncoder().encode(value)
            keys.release()
            UserDefaults.standard.set(data, forKey: shortcutStorageKey(button))
            switch button { case .a: shortcut = value; case .b: shortcutB = value; case .doubleTap: shortcutDoubleTap = value }
            gestureBlockedUntil = ProcessInfo.processInfo.systemUptime + 0.75
            return true
        } catch {
            note = "快捷键保存失败：" + error.localizedDescription
            return false
        }
    }
    func clearShortcut(_ trigger: ShortcutTrigger) {
        guard trigger != .a else { return }
        keys.release()
        UserDefaults.standard.removeObject(forKey: shortcutStorageKey(trigger))
        switch trigger { case .a: break; case .b: shortcutB = nil; case .doubleTap: shortcutDoubleTap = nil }
        gestureBlockedUntil = ProcessInfo.processInfo.systemUptime + 0.75
    }
    private func loadShortcut() {
        keys.release()
        let data = UserDefaults.standard.data(forKey: "shortcut." + name)
            ?? UserDefaults.standard.data(forKey: "shortcut.ThinCube")
        if let data, let value = try? JSONDecoder().decode(Shortcut.self, from: data) { shortcut = value }
        else { shortcut = Shortcut() }
        shortcutB = UserDefaults.standard.data(forKey: "shortcut.b." + name)
            .flatMap { try? JSONDecoder().decode(Shortcut.self, from: $0) }
        shortcutDoubleTap = UserDefaults.standard.data(forKey: shortcutStorageKey(.doubleTap))
            .flatMap { try? JSONDecoder().decode(Shortcut.self, from: $0) }
    }
    @discardableResult func changeWifi() async -> Bool {
        defer { wifiPassword = "" }
        guard canConfigureWiFi else { note = "请先连接设备；通过蓝牙配网需要新版设备固件。"; return false }
        let configuration = WiFiConfiguration(ssid: wifiSSID, password: wifiPassword)
        if let error = configuration.validationError { note = error; return false }
        await command("stop")
        do {
            let id = UUID().uuidString, previous = currentTransport
            _ = try await json("api/wifi", body: ["ssid": configuration.ssid, "password": configuration.password, "requestId": id])
            if status?.wifiProvisioning == true {
                networkIntent = (id, previous, Date()); transportIntent = TransportIntent(id: id, target: "wifi", previous: previous)
                preferredTransport = "wifi"; switching = true
                networkConfigurationNote = "正在验证 Wi-Fi。成功后使用新网络；失败后恢复原连接，配对和原网络会保留。"
            }
            wifiPassword = ""; connectionLost(note: "设备正在验证 Wi-Fi，连接将暂时中断。请让 Mac 接入目标网络，等待设备返回结果。")
            return true
        } catch { note = error.localizedDescription; return false }
    }
    private func handleNetworkConfiguration(_ result: NetworkConfigurationStatus) {
        guard connected, let intent = networkIntent,
              result.requestId == intent.id, result.finished else { return }
        networkIntent = nil; transportIntent = nil; switching = false; modeBeforeSwitch = nil
        preferredTransport = currentTransport
        if connectionMode != .automatic { setConnectionMode(currentTransport == "ble" ? .ble : .wifi) }
        networkConfigurationNote = result.phase == "succeeded" ? "Wi-Fi 配置成功，已保留原配对。" : "Wi-Fi 配置失败：\(result.failureDescription)，已恢复原连接及网络配置，请修改后重试。"
        transportPhase = ""; note = networkConfigurationNote
    }
    func enterPhoneUpgrade() async {
        guard canEnterPhoneUpgrade else {
            if !supportsPhoneUpgrade { note = "此固件尚不支持手机升级入口，请先通过 Mac 的 Wi-Fi 升级或 USB 安装新版固件。" }
            else if status?.bootVerified != true { note = PhoneUpgradeSession.rejectionDescription("boot_unverified") }
            else { note = "请等待设备连接、升级或其他操作完成后再试。" }
            return
        }
        guard let id = phoneUpgradeSession.begin() else { return }
        // If the app quits before a reply arrives, preserve the uncertainty and
        // avoid opening a new session while the phone may be upgrading.
        UserDefaults.standard.set(PhoneUpgradeSession.Phase.unconfirmed.rawValue, forKey: "phoneUpgradePhase")
        updating = true; recovery.suspend(.update); recovery.suspend(.maintenance)
        reconnectTask?.cancel(); reconnectTask = nil; reconnecting = false
        keys.release(); setAudioSession(nil); bleAudio.reset()
        defer { updating = false; recovery.resume(.update); scheduleRecovery() }
        await command("stop")
        note = "正在请求设备进入手机升级，连接将暂时断开…"
        do {
            let value = try await json("api/maintenance", body: ["requestId": id.uuidString])
            let reply = try JSONDecoder().decode(PhoneUpgradeAcceptance.self, from: JSONSerialization.data(withJSONObject: value))
            guard reply.accepted else {
                if phoneUpgradeSession.rejected(id) {
                    clearPhoneUpgradePause()
                    note = "设备未接受手机升级请求，请稍后重试。"
                }
                return
            }
            guard phoneUpgradeSession.accepted(id) else { return }
            UserDefaults.standard.set(PhoneUpgradeSession.Phase.waitingForPhone.rawValue, forKey: "phoneUpgradePhase")
            networkIntent = nil; sleepTracker.reset(); deviceSleeping = false
            teardown(note: Self.phoneUpgradeNote)
        } catch ClientError.http(let code, let reason) {
            guard phoneUpgradeSession.rejected(id) else { return }
            clearPhoneUpgradePause()
            note = code == 404
                ? "此固件尚不支持手机升级入口，请先通过 Mac 的 Wi-Fi 升级或 USB 安装新版固件。"
                : PhoneUpgradeSession.rejectionDescription(reason)
        } catch {
            guard phoneUpgradeSession.unconfirmed(id) else { return }
            UserDefaults.standard.set(PhoneUpgradeSession.Phase.unconfirmed.rawValue, forKey: "phoneUpgradePhase")
            teardown(note: Self.phoneUpgradeUnconfirmedNote)
        }
    }
    func reconnectAfterPhoneUpgrade() async {
        guard phoneUpgradeActive, !updating else { return }
        clearPhoneUpgradePause()
        await connect()
    }
    func endPhoneUpgrade() {
        guard phoneUpgradeActive, !updating else { return }
        clearPhoneUpgradePause()
        recovery.requireUserAction()
        note = "手机升级提示已结束。确认设备已退出热点后，点击“连接”重新连接。"
    }
    private func clearPhoneUpgradePause() {
        phoneUpgradeSession.finish()
        UserDefaults.standard.removeObject(forKey: "phoneUpgradePhase")
        recovery.resume(.maintenance)
    }
    func chooseFirmware() {
        guard !activeBLE, !switching else { note = "固件升级需要 Wi-Fi，请先切换连接模式。"; return }
        let panel = NSOpenPanel(); panel.allowedContentTypes = [.data]; panel.allowsMultipleSelection = false
        guard panel.runModal() == .OK, let url = panel.url else { return }
        Task { await update(url) }
    }
    private func update(_ url: URL) async {
        guard connected, !updating else { return }
        do {
            let image = try FirmwareImage(data: Data(contentsOf: url))
            await command("stop"); updating = true; recovery.suspend(.update)
            reconnectTask?.cancel(); reconnectTask = nil; reconnecting = false
            keys.release(); setAudioSession(nil); updateProgress = 0
            defer { updating = false; recovery.resume(.update); scheduleRecovery() }
            let begin = try await json("ota/begin", body: ["ver": image.version, "size": image.data.count, "sha256": image.sha256])
            guard let token = begin["token"] as? String else { throw ClientError.message("OTA 会话创建失败") }
            note = "请在设备上按 A 确认升级，按 B 取消。"
            let deadline = Date().addingTimeInterval(35)
            var ready = false
            while Date() < deadline {
                let status = try await json("ota/status")
                if status["stage"] as? String == "ready" { ready = true; break }
                if status["stage"] as? String == "failed" { throw ClientError.message(status["err"] as? String ?? "升级已取消") }
                try await Task.sleep(nanoseconds: 500_000_000)
            }
            guard ready else { throw ClientError.message("设备确认超时") }
            note = "正在通过 Wi-Fi 写入固件…"
            var request = try self.request("ota"); request.httpMethod = "POST"; request.timeoutInterval = 130
            request.setValue(token, forHTTPHeaderField: "X-ThinCube-OTA"); request.setValue("application/octet-stream", forHTTPHeaderField: "Content-Type")
            let progress = UploadProgress(); progress.changed = { [weak self] value in Task { @MainActor in self?.updateProgress = value } }
            let (data, response) = try await session.upload(for: request, from: image.data, delegate: progress)
            guard (response as? HTTPURLResponse)?.statusCode == 200,
                  (try? JSONSerialization.jsonObject(with: data) as? [String: Bool])?["ok"] == true else { throw ClientError.message("固件写入或校验失败；原固件仍保留。") }
            updateProgress = 1
            connectionLost(note: "固件写入并校验成功，设备重启后将自动恢复连接；新固件稳定运行 60 秒后才通过启动健康确认。")
        } catch { keys.release(); setAudioSession(nil); note = error.localizedDescription }
    }
    func disconnect(note message: String = "已断开") {
        clearPhoneUpgradePause()
        networkIntent = nil
        bluetoothPairingHelp = nil; bluetoothPairingRecovery.reset()
        sleepTracker.reset(); deviceSleeping = false
        recovery.disconnect(); switching = false; transportIntent = nil; modeBeforeSwitch = nil; transportPhase = ""; UserDefaults.standard.set(false, forKey: "autoReconnect")
        teardown(note: message)
    }
    func shutdown() {
        recovery.suspend(.termination); pathMonitor.cancel()
        teardown(note: "")
    }
    private func connectionLost(note message: String, error: Error? = nil, phase: ConnectionTimeline.Phase? = nil,
                                reason: ConnectionTimeline.FailureReason? = nil) {
        let attempt = generation
        let failed = error != nil || reason != nil
        if failed { connectionDiagnostics.fail(attempt: attempt, error: error, phase: phase, reason: reason ?? .connection) }
        let asleep = sleepTracker.didDisconnect(now: ProcessInfo.processInfo.systemUptime)
        deviceSleeping = asleep
        teardown(note: asleep ? deviceSleepHint : message)
        let delay = scheduleRecovery()
        if failed, let delay { connectionDiagnostics.retryScheduled(after: attempt, delay: delay) }
    }
    private func connectionFailed(_ error: Error) {
        if activeBLE {
            if let failure = error as? BLEPairingRecovery.Failure {
                if let guidance = bluetoothPairingRecovery.record(failure, host: target.host, now: ProcessInfo.processInfo.systemUptime) {
                    let stage: ConnectionTimeline.Stage = guidance == .confirmed ? .blePairingInvalid : .blePairingSuspected
                    connectionDiagnostics.mark(stage, attempt: generation)
                    connectionDiagnostics.fail(attempt: generation, error: error)
                    recovery.requireUserAction()
                    sleepTracker.reset(); deviceSleeping = false
                    bluetoothPairingHelp = BluetoothPairingHelp(guidance: guidance, target: target)
                    teardown(note: "蓝牙自动重连已暂停。")
                    return
                }
            } else {
                bluetoothPairingRecovery.reset()
            }
        }
        let permanent: Bool
        switch error {
        case is CredentialError: permanent = true
        case ClientError.message: permanent = true
        case ClientError.http(let code, _): permanent = [400, 401, 403, 404].contains(code)
        default: permanent = false
        }
        if permanent && !switching { recovery.requireUserAction(); cachedCredential = nil }
        if permanent { sleepTracker.reset(); deviceSleeping = false }
        if !switching && !permanent && !sleepTracker.sleeping && connectionMode == .automatic {
            if transportIntent == nil, networkIntent == nil {
                automaticFallback.wifiFailed(target: target, now: ProcessInfo.processInfo.systemUptime)
            }
            preferredTransport = preferredTransport == "ble" ? "wifi" : "ble"
        }
        connectionLost(note: error.localizedDescription + (permanent ? " 请处理后点击“连接”重试。" : ""), error: error)
    }
    private func suspendRecovery(_ reason: ConnectionRecovery.Suspension, note message: String) {
        recovery.suspend(reason)
        bluetoothPairingRecovery.reset()
        if phoneUpgradeActive {
            teardown(note: phoneUpgradeSession.phase == .waitingForPhone ? Self.phoneUpgradeNote : Self.phoneUpgradeUnconfirmedNote)
        } else {
            teardown(note: recovery.enabled && bluetoothPairingHelp == nil ? message : "")
        }
    }
    private func resumeRecovery(_ reason: ConnectionRecovery.Suspension) {
        recovery.resume(reason)
        scheduleRecovery(immediate: true)
    }
    private func refreshRecoveryAddress() {
        let resolvingMode = recoveryMode(for: discovery.devices)
        if let intent = transportIntent {
            preferredTransport = intent.target
            if intent.elapsed > 15 {
                transportPhase = "已选择" + (intent.target == "ble" ? "蓝牙" : "Wi-Fi") + "，等待设备连接；可长按设备 B 键再次切换。"
            }
        }
        if networkIntent != nil { preferredTransport = resolvingMode.rawValue }
        guard let id = target.deviceID else { return }
        let endpoints = recoveryEndpoints(discovery.devices, mode: resolvingMode)
        if let match = resolvingMode.endpoint(for: id, in: endpoints, preferredTransport: preferredTransport,
                                             wifiAvailable: pathSatisfied, bluetoothAvailable: discovery.ble.permissionHint == nil) {
            target.host = match.host; host = match.host
            preferredTransport = match.host.hasPrefix("ble://") ? "ble" : "wifi"
        } else {
            if resolvingMode != .automatic { preferredTransport = resolvingMode.rawValue }
            else if !pathSatisfied { preferredTransport = "ble" }
            else if discovery.ble.permissionHint != nil { preferredTransport = "wifi" }
            if let cached = UserDefaults.standard.string(forKey: (preferredTransport == "ble" ? "bleHost." : "wifiHost.") + id) {
                target.host = cached; host = cached
            } else if !resolvingMode.accepts(host: target.host) {
                target.host = ""; host = ""
            }
        }
    }
    private func recoveryMode(for devices: [FoundDevice]) -> ConnectionMode {
        if let intent = networkIntent {
            return WiFiConfigurationRecovery.mode(elapsed: Date().timeIntervalSince(intent.started),
                bluetoothRediscovered: devices.contains(where: { $0.id == target.deviceID && $0.host.hasPrefix("ble://") }))
        }
        guard let intent = transportIntent, let mode = ConnectionMode(rawValue: intent.target) else { return connectionMode }
        let rediscovered = intent.sourceDiscovery.flatMap { devices.contains($0.device) ? $0.elapsed : nil }
        return TransportSwitchRecovery.mode(target: mode, preference: connectionMode, elapsed: intent.elapsed,
                                           sourceDiscoveredAt: rediscovered)
    }
    private func canUseRecoveryEndpoint(_ endpoint: ConnectionEndpoint, mode: ConnectionMode) -> Bool {
        switchTargetReady(endpoint.host) && (mode != .automatic || transportIntent != nil || networkIntent != nil ||
            automaticFallback.accepts(endpoint, now: ProcessInfo.processInfo.systemUptime))
    }
    private func switchTargetReady(_ address: String) -> Bool {
        guard networkIntent == nil, let intent = transportIntent, intent.target == "ble", address.hasPrefix("ble://") else { return true }
        // A recent Wi-Fi/BLE round trip can leave the BLE endpoint in the scan
        // cache. Wait for a broadcast from the new boot before dialing it.
        return discovery.ble.hasAdvertisement(for: address, since: intent.recoveryStarted + TransportSwitchRecovery.rebootSettlingTime)
    }
    private func recoveryEndpoints(_ devices: [FoundDevice], mode: ConnectionMode) -> [ConnectionEndpoint] {
        devices.map { ConnectionEndpoint(deviceID: $0.id, host: $0.host) }
            .filter { canUseRecoveryEndpoint($0, mode: mode) }
    }
    private func deviceAvailable(_ device: FoundDevice) {
        if device.id == target.deviceID { connectionDiagnostics.mark(.discovered, attempt: generation) }
        if let intent = transportIntent, networkIntent == nil, device.id == target.deviceID,
           ConnectionMode(rawValue: intent.previous)?.accepts(host: device.host) == true {
            transportIntent?.sourceDiscovery = (device, intent.elapsed)
        }
        if connecting, recovery.canAttempt, !switching, !updating,
           transportIntent == nil, networkIntent == nil, discovery.ble.permissionHint == nil,
           connectionProgress.attempt == generation,
           automaticFallback.redirect(mode: connectionMode, target: target,
                                      advertised: ConnectionEndpoint(deviceID: device.id, host: device.host),
                                      stage: connectionProgress.stage, now: ProcessInfo.processInfo.systemUptime) {
            connectionDiagnostics.mark(.redirected, attempt: generation)
            // Invalidate and cancel the old HTTP task before opening BLE. Its
            // late response/error cannot change the new attempt or show pairing.
            teardown(note: "已发现设备蓝牙，正在连接…")
            target.host = device.host; host = device.host; preferredTransport = "ble"
            beginConnection(automatic: attemptIsAutomatic)
            return
        }
        guard !connected, !connecting, !updating, reconnectTask != nil,
              device.id == target.deviceID, recoveryMode(for: discovery.devices).accepts(host: device.host),
              canUseRecoveryEndpoint(ConnectionEndpoint(deviceID: device.id, host: device.host), mode: recoveryMode(for: discovery.devices)),
              device.host.hasPrefix("ble://") ? discovery.ble.permissionHint == nil : pathSatisfied,
              recovery.deviceAvailable(now: ProcessInfo.processInfo.systemUptime) else { return }
        target.host = device.host; host = device.host
        preferredTransport = device.host.hasPrefix("ble://") ? "ble" : "wifi"
        scheduleRecovery(immediate: true)
    }
    private func discovered(_ devices: [FoundDevice]) {
        guard !connected, !connecting, !updating, bluetoothPairingHelp == nil else { return }
        // The publisher delivers before Discovery.devices changes. Resolve with
        // the delivered snapshot so switching devices can wake recovery immediately.
        guard let id = target.deviceID else { return }
        let mode = recoveryMode(for: devices)
        guard let match = mode.endpoint(for: id, in: recoveryEndpoints(devices, mode: mode),
                                       preferredTransport: preferredTransport, wifiAvailable: pathSatisfied,
                                       bluetoothAvailable: discovery.ble.permissionHint == nil), target.host != match.host else { return }
        target.host = match.host; host = match.host; preferredTransport = match.host.hasPrefix("ble://") ? "ble" : "wifi"
        if connectionMode != .wifi || preferredTransport == "ble" { recovery.resume(.network) }
        if recovery.enabled { scheduleRecovery(immediate: true) }
    }
    private func verifiedPreviousWiFi() async -> ConnectionTarget? {
        // Bonjour can retain the same address across a restart. Only probe
        // that address after the Bluetooth grace period and an absent target.
        guard networkIntent == nil, connectionMode == .automatic, pathSatisfied,
              let intent = transportIntent, intent.previous == "wifi", intent.target == "ble",
              intent.elapsed >= TransportSwitchRecovery.targetOnlyDuration,
              recoveryMode(for: discovery.devices) == .ble,
              let deviceID = target.deviceID,
              !discovery.ble.devices.contains(where: { $0.id == deviceID }),
              let address = UserDefaults.standard.string(forKey: "wifiHost." + deviceID),
              let base = try? makeBase(address) else { return nil }
        let request = URLRequest(url: base.appendingPathComponent("api/info"), timeoutInterval: 1)
        guard let (data, response) = try? await session.data(for: request),
              (response as? HTTPURLResponse)?.statusCode == 200,
              transportIntent?.id == intent.id,
              !discovery.ble.devices.contains(where: { $0.id == deviceID }),
              let info = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              info["name"] as? String == deviceID, info["protocol"] as? Int == 1 else { return nil }
        return ConnectionTarget(host: address, deviceID: deviceID)
    }
    @discardableResult private func scheduleRecovery(immediate: Bool = false) -> TimeInterval? {
        guard recovery.canAttempt, !connected, !connecting, !updating,
              !target.host.isEmpty || transportIntent != nil || networkIntent != nil else { return nil }
        if reconnectTask != nil && !immediate { return nil }
        reconnectTask?.cancel()
        refreshRecoveryAddress()
        if preferredTransport == "ble" { recovery.resume(.network) }
        discovery.refresh(id: target.deviceID)
        let delay = immediate ? 0 : (recovery.nextDelay() ?? 30)
        reconnecting = true
        if sleepTracker.sleeping { note = deviceSleepHint }
        else if delay > 0 { note += " \(Int(delay)) 秒后自动重试。" }
        let id = generation
        reconnectTask = Task { [weak self] in
            do { try await Task.sleep(nanoseconds: UInt64(delay * 1_000_000_000)) } catch { return }
            guard let self, !Task.isCancelled, self.generation == id, self.recovery.canAttempt else { return }
            let endpoint = await self.verifiedPreviousWiFi()
            guard !Task.isCancelled, self.generation == id, self.recovery.canAttempt else { return }
            self.reconnectTask = nil; self.reconnecting = false
            if self.beginConnection(automatic: true, endpoint: endpoint) == nil, self.transportIntent != nil || self.networkIntent != nil {
                self.scheduleRecovery()
            }
        }
        return delay
    }
    private func teardown(note message: String) {
        connectionDiagnostics.mark(.cancelled, attempt: generation)
        audioPreparation.cancel(); preparingAudio = false
        volumeTask?.cancel(); volumeTask = nil; restoringVolume = false
        sleepAckInFlight = false
        pairingSession = nil; pairingError = ""; pin = ""; connectionProgress.reset()
        let authorization = pairingContinuation; pairingContinuation = nil
        authorization?.resume(throwing: CancellationError())
        if connected {
            keyDiagnostics.record("连接", "断开：" + message + "；已释放快捷键。")
            powerDiagnostics.disconnected(device: name)
        }
        soundUpdateTask?.cancel(); soundUpdateTask = nil
        pendingCalibration = nil; calibrationBusy = false
        generation = UUID(); reconnectTask?.cancel(); reconnectTask = nil; reconnecting = false
        connectionTask?.cancel(); connectionTask = nil; connecting = false
        timer?.invalidate(); timer = nil; reader?.cancel(); reader = nil
        websocket?.cancel(with: .goingAway, reason: nil); websocket = nil
        keys.release(); setAudioSession(nil); bleAudio.reset(); receiver.stop(); bridge.stop(); connected = false; audioPrepared = false
        blackHole = nil; lastAudioInterruption = nil; audioDiagnostics = "尚未开始传音"
        activeBLE = false; discovery.ble.close(); commitInFlight = false
        status = nil; supportsPhoneUpgrade = false; sendingHeartbeat = false; voiceGate.reset()
        if !message.isEmpty { note = message }
    }
}
