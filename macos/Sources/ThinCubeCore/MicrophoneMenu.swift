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
    public let detail: String
    public let action: Action

    public init(output: Output, source: Source?, allowed: Bool, starting: Bool, warning: Bool) {
        guard output != .offline, output != .muted else {
            icon = output == .offline ? .offline : .muted
            detail = output.rawValue
            action = .start
            return
        }
        action = source != nil || starting ? .stop : .start
        let issue = warning || output == .interrupted || output == .silenced || output == .unavailable
        if let source {
            icon = issue || output == .stopped ? .liveWarning : .live
            detail = output == .stopped ? "Mac 已停止输出，等待设备确认" : source.rawValue + " · " + output.rawValue
        } else if !allowed {
            icon = .ready
            detail = "未允许向 Mac 传音"
        } else {
            icon = issue ? .warning : .ready
            detail = starting ? "正在请求持续传音…" : output.rawValue
        }
    }

    public static func title(name: String, power: PowerTelemetry?) -> String {
        guard let power else { return name }
        let level = (0...100).contains(power.percent) ? "\(power.percent)%" : "--%"
        let label = power.low ? "低电量 " : "电量 "
        let supply = power.source == 1 ? (power.chargeKnown && power.charging ? " · 充电中" : " · USB 供电") : ""
        return name + " · " + label + level + supply
    }
}
