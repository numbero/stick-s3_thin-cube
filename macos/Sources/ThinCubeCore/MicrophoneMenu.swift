/// Sending and rendering are independent. A quiet room is still a live mic,
/// and a muted BlackHole does not stop the device from sending frames.
public struct MicrophoneMenu: Equatable, Sendable {
    public enum Output: String, Sendable {
        case offline = "设备未连接", idle = "待命", preparing = "准备中", playing = "正在输出"
        case interrupted = "声音中断", muted = "麦克风已关闭", silenced = "BlackHole 无声"
        case unavailable = "音频未就绪", stopped = "已停止"
    }
    public enum Source: String, Sendable {
        case inverted = "倒立传音", manual = "手动持续传音"
    }
    public enum Icon: CaseIterable, Sendable {
        case offline, ready, muted, live, warning, liveWarning
    }
    public enum Action: String, Sendable {
        case start = "开始持续传音", stop = "停止本次传音"
    }
    public let icon: Icon
    public let source: Source?
    public let outputLabel: String
    public var detail: String { (source.map { $0.rawValue + " · " } ?? "") + outputLabel }
    public let action: Action

    public init(output: Output, source: Source?, allowed: Bool, starting: Bool, warning: Bool) {
        guard output != .offline, output != .muted else {
            icon = output == .offline ? .offline : .muted
            self.source = nil
            outputLabel = output.rawValue
            action = .start
            return
        }
        action = source != nil || starting ? .stop : .start
        let issue = warning || output == .interrupted || output == .silenced || output == .unavailable
        self.source = output == .stopped ? nil : source
        if source != nil {
            icon = issue || output == .stopped ? .liveWarning : .live
            outputLabel = output == .stopped ? "Mac 已停止输出，等待设备确认" : output.rawValue
        } else if !allowed {
            icon = .ready
            outputLabel = "未允许向 Mac 传音"
        } else {
            icon = issue ? .warning : .ready
            outputLabel = starting ? "正在请求持续传音…" : output.rawValue
        }
    }

    public struct Battery: Equatable, Sendable {
        public let percent: Int?
        public let low, charging, pluggedIn: Bool
        public init(_ power: PowerTelemetry) {
            percent = (0...100).contains(power.percent) ? power.percent : nil
            low = power.low
            pluggedIn = power.source == 1
            charging = pluggedIn && power.chargeKnown && power.charging
        }
        public var reading: String { percent.map { "\($0)%" } ?? "--%" }
        public var supply: String? { pluggedIn ? (charging ? "充电中" : "USB 供电") : nil }
        public var canAnimateCharge: Bool { charging && (1..<100).contains(percent ?? 0) }
        public var description: String {
            (low ? "低电量 " : "电量 ") + reading + (supply.map { " · " + $0 } ?? "")
        }
    }
}
